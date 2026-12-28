#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include <sequel/formatter.h>
#include <sequel/limits.h>
#include <sequel/syntax.h>

#include "format_buffer.h"
#include "format_rules.h"
#include "tokens.h"

void sequel_format_options_init(sequel_format_options_t *options) {
  if (options)
    *options = (sequel_format_options_t){.mode = SEQUEL_FORMAT_SYNTAX_AWARE, .preserve_comments = true, .preserve_literals = true};
}

void sequel_text_result_free(sequel_text_result_t *result) {
  if (!result)
    return;
  free(result->data);
  *result = (sequel_text_result_t){0};
}

static sequel_status_t sequel_formatter_copy_source(sequel_source_view_t source, sequel_format_mode_t mode, sequel_text_result_t *out) {
  if (source.length == SIZE_MAX)
    return SEQUEL_ERR_OVERFLOW;
  char *data = malloc(source.length + 1);
  if (!data)
    return SEQUEL_ERR_NOMEM;
  memcpy(data, source.data, source.length);
  data[source.length] = 0;
  sequel_text_result_free(out);
  out->data = data;
  out->length = source.length;
  out->capacity = source.length + 1;
  out->mode = mode;
  return SEQUEL_OK;
}

static const char *sequel_formatter_token_text(sequel_source_view_t source, const sequel_token_t *token, size_t *length) {
  *length = token->range.end - token->range.start;
  return source.data + token->range.start;
}

static int sequel_formatter_is_by_keyword(const sequel_source_view_t source, const sequel_token_t *token) {
  size_t length = 0;
  const char *text = sequel_formatter_token_text(source, token, &length);
  return length == 2 && toupper((unsigned char)text[0]) == 'B' && toupper((unsigned char)text[1]) == 'Y';
}

static int sequel_formatter_is_join_modifier(const sequel_source_view_t source, const sequel_token_t *token) {
  size_t length = 0;
  const char *text = sequel_formatter_token_text(source, token, &length);
  if (length == 4)
    return (toupper((unsigned char)text[0]) == 'L' && toupper((unsigned char)text[1]) == 'E') || (toupper((unsigned char)text[0]) == 'R' && toupper((unsigned char)text[1]) == 'I') ||
           (toupper((unsigned char)text[0]) == 'F' && toupper((unsigned char)text[1]) == 'U') || (toupper((unsigned char)text[0]) == 'C' && toupper((unsigned char)text[1]) == 'R');
  return (length == 5 && toupper((unsigned char)text[0]) == 'O' && toupper((unsigned char)text[1]) == 'U') ||
         (length == 5 && toupper((unsigned char)text[0]) == 'I' && toupper((unsigned char)text[1]) == 'N');
}

static int sequel_formatter_token_is_word(const sequel_source_view_t source, const sequel_token_t *token, const char *word) {
  size_t length = 0;
  const char *text = sequel_formatter_token_text(source, token, &length);
  size_t expected = strlen(word);
  if (length != expected)
    return 0;
  for (size_t i = 0; i < length; ++i)
    if (toupper((unsigned char)text[i]) != toupper((unsigned char)word[i]))
      return 0;
  return 1;
}

static int sequel_formatter_is_join_lead(const sequel_source_view_t source, const sequel_token_t *token) {
  return sequel_formatter_token_is_word(source, token, "LEFT") || sequel_formatter_token_is_word(source, token, "RIGHT") || sequel_formatter_token_is_word(source, token, "FULL") ||
         sequel_formatter_token_is_word(source, token, "CROSS") || sequel_formatter_token_is_word(source, token, "INNER");
}

static int sequel_formatter_is_upsert_on(const sequel_source_view_t source, const sequel_token_t *tokens, size_t index, size_t count) {
  size_t next = index + 1;
  while (next < count && tokens[next].kind == SEQUEL_TOKEN_WHITESPACE)
    ++next;
  return next < count && sequel_formatter_token_is_word(source, &tokens[next], "DUPLICATE");
}

static int sequel_formatter_has_case_before_matching_close(sequel_source_view_t source, const sequel_token_t *tokens, size_t start, size_t count) {
  size_t depth = 0;
  for (size_t i = start + 1; i < count; ++i) {
    const sequel_token_t *token = &tokens[i];
    if (token->kind == SEQUEL_TOKEN_KEYWORD && token->keyword_id == SEQUEL_KEYWORD_CASE)
      return 1;
    if (!sequel_token_is_single_punctuation(token))
      continue;
    char symbol = source.data[token->range.start];
    if (symbol == '(')
      ++depth;
    else if (symbol == ')') {
      if (depth == 0)
        return 0;
      --depth;
    }
  }
  return 0;
}

static int sequel_formatter_no_space_before_punctuation(const char *text, size_t length, int punctuation) {
  return punctuation && length == 1 &&
         (text[0] == '(' || text[0] == '[' || text[0] == '{' || text[0] == '.' || text[0] == ',' || text[0] == ':' || text[0] == ')' || text[0] == ';' || text[0] == ']' || text[0] == '}');
}

static int sequel_formatter_no_space_after_punctuation(sequel_token_kind_t previous, const char *data, size_t length) {
  return previous == SEQUEL_TOKEN_PUNCTUATION && length && (data[length - 1] == '(' || data[length - 1] == '[' || data[length - 1] == '{' || data[length - 1] == '.' || data[length - 1] == ':');
}

static int sequel_formatter_compact_json_operator(const sequel_token_t *token, sequel_source_view_t source, const char *data, size_t length) {
  size_t text_length = 0;
  const char *text = sequel_formatter_token_text(source, token, &text_length);
  return token->kind == SEQUEL_TOKEN_OPERATOR && ((text_length && (text[0] == '#' || text[0] == '?' || text[0] == '@')) || (length && data[length - 1] == '#'));
}

static int sequel_formatter_is_as_before_open_paren(const char *data, size_t length, const char *text, size_t text_length) {
  return text_length == 1 && text[0] == '(' && length >= 2 && data[length - 2] == 'A' && data[length - 1] == 'S';
}

static int sequel_formatter_colon_before_literal_needs_space(sequel_token_kind_t previous, const char *data, size_t length, sequel_token_kind_t current, size_t bracket_depth, size_t brace_depth) {
  return (previous == SEQUEL_TOKEN_PUNCTUATION || previous == SEQUEL_TOKEN_OPERATOR) && length && data[length - 1] == ':' && (bracket_depth == 0 || brace_depth > 0) &&
         (current == SEQUEL_TOKEN_NUMBER || current == SEQUEL_TOKEN_STRING || current == SEQUEL_TOKEN_BOOLEAN || current == SEQUEL_TOKEN_NULL);
}

static int sequel_formatter_is_line_comment(const sequel_token_t *token) { return token->kind == SEQUEL_TOKEN_LINE_COMMENT; }

static int sequel_formatter_is_block_comment(const sequel_token_t *token) { return token->kind == SEQUEL_TOKEN_BLOCK_COMMENT; }

static int sequel_formatter_is_open_paren(const sequel_source_view_t source, const sequel_token_t *token) {
  return sequel_token_is_single_punctuation(token) && source.data[token->range.start] == '(';
}

static int sequel_formatter_is_close_paren(const sequel_source_view_t source, const sequel_token_t *token) {
  return sequel_token_is_single_punctuation(token) && source.data[token->range.start] == ')';
}

static int sequel_formatter_is_comma(const sequel_source_view_t source, const sequel_token_t *token) { return sequel_token_is_single_punctuation(token) && source.data[token->range.start] == ','; }

static int sequel_formatter_is_semicolon(const sequel_source_view_t source, const sequel_token_t *token) { return sequel_token_is_single_punctuation(token) && source.data[token->range.start] == ';'; }

/** @brief Wrapping strategy active for a parenthesized expression group. */
typedef enum {
  SEQUEL_WRAP_NONE = 0,
  SEQUEL_WRAP_BOOL = 1,
  SEQUEL_WRAP_CONCAT = 2,
} sequel_wrap_kind_t;

/** @brief DDL target object currently being formatted in CREATE/ALTER statements. */
typedef enum {
  SEQUEL_OBJ_NONE = 0,
  SEQUEL_OBJ_INDEX,
  SEQUEL_OBJ_TABLE,
  SEQUEL_OBJ_TABLE_BODY,
} sequel_object_kind_t;

/** @brief Growable output text buffer used during formatting. */
typedef struct {
  char *data;
  size_t length;
  size_t capacity;
} sequel_fmt_buf_t;

/** @brief Bounded stack of parenthesis depths for active formatting contexts. */
typedef struct {
  size_t *items;
  size_t count;
  size_t cap;
} sequel_depth_stack_t;

/** @brief Mutable state carried across tokens while formatting a lexed document. */
typedef struct {
  const sequel_lexed_document_t *lexed;
  const sequel_format_options_t *settings;
  sequel_source_view_t source;
  const sequel_token_t *tokens;
  size_t token_count;
  size_t stack_cap;
  sequel_fmt_buf_t buf;
  bool expand_groups;
  sequel_token_kind_t previous;
  const sequel_token_t *previous_token;
  uint32_t clause;
  size_t paren_depth;
  size_t bracket_depth;
  size_t brace_depth;
  sequel_depth_stack_t query_depths;
  sequel_depth_stack_t window_depths;
  sequel_depth_stack_t within_group_depths;
  sequel_depth_stack_t case_fn_depths;
  size_t cte_paren_depth;
  bool nested_query;
  bool distinct_on_group;
  bool *between_stack;
  size_t between_overflow_depth;
  bool projection_subquery;
  bool cte_just_closed;
  size_t case_depth;
  bool list_clause_context_active;
  bool pending_clause_body;
  sequel_syntax_kind_t stmt_kind;
  sequel_object_kind_t object_kind;
  sequel_wrap_kind_t *wrap_stack;
  uint32_t *clause_stack;
} sequel_fmt_state_t;

/** @brief Per-token classification flags computed before emitting breaks and spacing. */
typedef struct {
  const sequel_token_t *token;
  size_t index;
  bool follows_closed_cte;
  bool keyword;
  bool join_modifier;
  bool upsert_on;
  bool in_window;
  bool window_boundary;
  bool values_function;
  bool create_index_header_kw;
  bool ddl_on_delete;
  bool in_within_group;
  bool clause_start;
  bool in_between;
  bool condition_operator;
  bool concat_wrap;
  bool select_start;
  bool nested_case_start;
  bool function_case_start;
  bool ends_case_branch;
  bool grouped_condition;
} sequel_fmt_tok_t;

static int sequel_formatter_is_cast_operator(const char *text, size_t length) { return length == 2 && text[0] == ':' && text[1] == ':'; }

static int sequel_formatter_is_range_colon(const char *text, size_t length) { return length == 1 && text[0] == ':'; }

/**
 * @brief Predicts whether formatting will emit a space between two adjacent inline tokens.
 * @param source Source text view.
 * @param settings Effective formatting options.
 * @param prev_tok Previous non-whitespace token on the same line.
 * @param tok Current non-whitespace token.
 * @param bracket_depth Active square-bracket nesting depth.
 * @param brace_depth Active curly-brace nesting depth.
 * @return 1 if a space will be emitted between @p prev_tok and @p tok, or 0 otherwise.
 */
static size_t sequel_formatter_inline_token_gap(const sequel_source_view_t source, const sequel_format_options_t *settings, const sequel_token_t *prev_tok, const sequel_token_t *tok,
                                                size_t bracket_depth, size_t brace_depth) {
  if (!prev_tok || !tok)
    return 0;
  size_t prev_length = 0;
  const char *prev_text = sequel_formatter_token_text(source, prev_tok, &prev_length);
  if (sequel_format_is_literal_replacement(prev_tok, settings))
    prev_text = "?", prev_length = 1;
  size_t text_length = 0;
  const char *text = sequel_formatter_token_text(source, tok, &text_length);
  if (sequel_format_is_literal_replacement(tok, settings))
    text = "?", text_length = 1;
  if (!prev_length || !text_length)
    return 0;
  char prev_last = prev_text[prev_length - 1];
  if ((text[0] == '>' || text[0] == '<' || text[0] == '=' || text[0] == '+' || text[0] == '-') && prev_last != '(' && prev_last != '[' && prev_last != '{')
    return 1;
  bool punctuation = tok->kind == SEQUEL_TOKEN_PUNCTUATION;
  bool no_space_before = sequel_formatter_no_space_before_punctuation(text, text_length, punctuation);
  if (text_length == 1 && text[0] == ':')
    no_space_before = true;
  if (text_length == 1 && text[0] == '(' && prev_tok->kind == SEQUEL_TOKEN_KEYWORD && !sequel_formatter_token_is_word(source, prev_tok, "VALUES"))
    no_space_before = false;
  if (sequel_formatter_is_as_before_open_paren(prev_text, prev_length, text, text_length))
    no_space_before = false;
  bool cast_operator = sequel_token_is_operator(tok) && sequel_formatter_is_cast_operator(text, text_length);
  bool range_colon = sequel_token_is_operator(tok) && sequel_formatter_is_range_colon(text, text_length);
  bool after_cast_operator = prev_tok->kind == SEQUEL_TOKEN_OPERATOR && prev_length == 2 && prev_text[0] == ':' && prev_text[1] == ':';
  bool colon_before_literal = sequel_formatter_colon_before_literal_needs_space(prev_tok->kind, prev_text, prev_length, tok->kind, bracket_depth, brace_depth);
  bool after_range_colon = prev_tok->kind == SEQUEL_TOKEN_OPERATOR && prev_length == 1 && prev_text[0] == ':' && !colon_before_literal;
  bool no_space_after_previous = sequel_formatter_no_space_after_punctuation(prev_tok->kind, prev_text, prev_length) && !colon_before_literal;
  if (text[0] == '@' && prev_last == '@')
    no_space_after_previous = true;
  if ((prev_tok->kind == SEQUEL_TOKEN_PUNCTUATION || prev_tok->kind == SEQUEL_TOKEN_OPERATOR) && prev_length == 1 && prev_text[0] == ':' && prev_tok->range.end < source.length &&
      isspace((unsigned char)source.data[prev_tok->range.end]) &&
      (tok->kind == SEQUEL_TOKEN_NUMBER || tok->kind == SEQUEL_TOKEN_STRING || tok->kind == SEQUEL_TOKEN_BOOLEAN || tok->kind == SEQUEL_TOKEN_NULL))
    no_space_after_previous = false;
  if (sequel_token_is_operator(prev_tok) && prev_length == 1 && prev_text[0] == '#')
    no_space_after_previous = true;
  if (sequel_token_is_operator(prev_tok) && tok->kind == SEQUEL_TOKEN_NUMBER && prev_length == 1 && prev_text[0] == '-')
    no_space_after_previous = true;
  if (tok->kind == SEQUEL_TOKEN_OPERATOR && prev_tok->range.end == tok->range.start && (sequel_token_is_operator(prev_tok) || sequel_token_is_single_punctuation(prev_tok)))
    no_space_after_previous = true;
  bool question_after_equals = tok->kind == SEQUEL_TOKEN_OPERATOR && text_length == 1 && text[0] == '?' && prev_tok->kind == SEQUEL_TOKEN_OPERATOR && prev_length == 1 && prev_text[0] == '=';
  if (sequel_token_is_operator(tok) && !range_colon && !no_space_after_previous && !sequel_formatter_compact_json_operator(tok, source, prev_text, prev_length) && !cast_operator)
    return 1;
  if (!cast_operator && !range_colon && !after_cast_operator && !after_range_colon && !no_space_before && (!no_space_after_previous || question_after_equals) &&
      (sequel_token_kind_is_word(prev_tok->kind) || sequel_token_kind_is_word(tok->kind) || question_after_equals))
    return 1;
  return 0;
}

static bool sequel_formatter_select_fits_inline(const sequel_fmt_state_t *st, size_t start, size_t indent_width) {
  const sequel_source_view_t source = st->source;
  const sequel_token_t *tokens = st->tokens;
  size_t count = st->token_count;
  size_t depth = 0;
  size_t bracket_depth = st->bracket_depth;
  size_t brace_depth = st->brace_depth;
  size_t span = indent_width + (tokens[start].range.end - tokens[start].range.start);
  size_t expr_tokens = 0;
  const sequel_token_t *prev_tok = &tokens[start];
  for (size_t i = start + 1; i < count; ++i) {
    const sequel_token_t *tok = &tokens[i];
    if (tok->kind == SEQUEL_TOKEN_EOF)
      break;
    if (tok->kind == SEQUEL_TOKEN_WHITESPACE)
      continue;
    if (sequel_token_kind_is_comment(tok->kind))
      return false;
    if (depth == 0) {
      if (sequel_formatter_is_semicolon(source, tok) || sequel_formatter_is_close_paren(source, tok))
        break;
      if (sequel_token_is_clause_keyword(tok) && tok->keyword_id != SEQUEL_KEYWORD_SELECT)
        break;
      if (sequel_formatter_is_comma(source, tok))
        return false;
    }
    if (tok->kind == SEQUEL_TOKEN_KEYWORD && (tok->keyword_id == SEQUEL_KEYWORD_SELECT || tok->keyword_id == SEQUEL_KEYWORD_CASE))
      return false;
    if (sequel_formatter_is_open_paren(source, tok)) {
      if (sequel_formatter_token_is_word(source, prev_tok, "OVER"))
        return false;
      ++depth;
    } else if (sequel_formatter_is_close_paren(source, tok) && depth) {
      --depth;
    } else if (sequel_token_is_single_punctuation(tok)) {
      char sym = source.data[tok->range.start];
      if (sym == '[')
        ++bracket_depth;
      else if (sym == ']' && bracket_depth)
        --bracket_depth;
      else if (sym == '{')
        ++brace_depth;
      else if (sym == '}' && brace_depth)
        --brace_depth;
    }
    span += sequel_formatter_inline_token_gap(source, st->settings, prev_tok, tok, bracket_depth, brace_depth);
    span += sequel_format_is_literal_replacement(tok, st->settings) ? 1 : (tok->range.end - tok->range.start);
    prev_tok = tok;
    ++expr_tokens;
    if (span > 80)
      return false;
  }
  return expr_tokens > 0 && depth == 0;
}

static sequel_wrap_kind_t sequel_formatter_group_wrap_kind(const sequel_fmt_state_t *st, size_t start, size_t indent_width, bool allow_bool_wrap) {
  const sequel_source_view_t source = st->source;
  const sequel_token_t *tokens = st->tokens;
  size_t count = st->token_count;
  size_t depth = 1;
  size_t bracket_depth = st->bracket_depth;
  size_t brace_depth = st->brace_depth;
  bool has_direct_bool = false;
  bool has_direct_concat = false;
  bool has_direct_comma = false;
  bool has_nested_clause = false;
  bool between_pending = false;
  size_t span = indent_width + (tokens[start].range.end - tokens[start].range.start);
  const sequel_token_t *prev_tok = &tokens[start];
  for (size_t i = start + 1; i < count && depth > 0; ++i) {
    const sequel_token_t *tok = &tokens[i];
    if (tok->kind == SEQUEL_TOKEN_EOF)
      return SEQUEL_WRAP_NONE;
    if (tok->kind == SEQUEL_TOKEN_WHITESPACE)
      continue;
    if (sequel_token_kind_is_comment(tok->kind))
      return SEQUEL_WRAP_NONE;
    if (sequel_token_is_single_punctuation(tok)) {
      char sym = source.data[tok->range.start];
      if (sym == '[')
        ++bracket_depth;
      else if (sym == ']' && bracket_depth)
        --bracket_depth;
      else if (sym == '{')
        ++brace_depth;
      else if (sym == '}' && brace_depth)
        --brace_depth;
    }
    span += sequel_formatter_inline_token_gap(source, st->settings, prev_tok, tok, bracket_depth, brace_depth);
    span += sequel_format_is_literal_replacement(tok, st->settings) ? 1 : (tok->range.end - tok->range.start);
    prev_tok = tok;
    if (sequel_formatter_is_open_paren(source, tok)) {
      if (++depth > (size_t)SEQUEL_FORMAT_DEPTH_MAX)
        return SEQUEL_WRAP_NONE;
      continue;
    }
    if (sequel_formatter_is_close_paren(source, tok)) {
      --depth;
      continue;
    }
    if (depth == 1) {
      if (sequel_formatter_is_comma(source, tok))
        has_direct_comma = true;
      if (tok->kind == SEQUEL_TOKEN_KEYWORD) {
        if (tok->keyword_id == SEQUEL_KEYWORD_SELECT || tok->keyword_id == SEQUEL_KEYWORD_CASE)
          has_nested_clause = true;
        else if (tok->keyword_id == SEQUEL_KEYWORD_BETWEEN)
          between_pending = true;
        else if (tok->keyword_id == SEQUEL_KEYWORD_AND && between_pending)
          between_pending = false;
        else if (tok->keyword_id == SEQUEL_KEYWORD_AND || tok->keyword_id == SEQUEL_KEYWORD_OR)
          has_direct_bool = true;
      } else if (tok->kind == SEQUEL_TOKEN_OPERATOR && tok->range.end == tok->range.start + 2 && source.data[tok->range.start] == '|' && source.data[tok->range.start + 1] == '|') {
        has_direct_concat = true;
      }
    }
  }
  if (depth != 0 || has_nested_clause || has_direct_comma)
    return SEQUEL_WRAP_NONE;
  if (allow_bool_wrap && has_direct_bool && span > 80)
    return SEQUEL_WRAP_BOOL;
  if (has_direct_concat && span > 80)
    return SEQUEL_WRAP_CONCAT;
  return SEQUEL_WRAP_NONE;
}

static int sequel_formatter_is_dot(const char *text, size_t length) { return length == 1 && text[0] == '.'; }

static int sequel_formatter_is_open_brace(const char *text, size_t length) { return length == 1 && text[0] == '{'; }

static int sequel_formatter_is_close_brace(const char *text, size_t length) { return length == 1 && text[0] == '}'; }

static int sequel_formatter_is_newline_terminated(const char *data, size_t length) { return length && data[length - 1] == '\n'; }

static int sequel_formatter_is_space_terminated(const char *data, size_t length) { return length && data[length - 1] == ' '; }

static int sequel_formatter_is_clause_header(uint32_t keyword) {
  return keyword == SEQUEL_KEYWORD_WHERE || keyword == SEQUEL_KEYWORD_HAVING || keyword == SEQUEL_KEYWORD_SET || keyword == SEQUEL_KEYWORD_VALUES || keyword == SEQUEL_KEYWORD_RETURNING ||
         keyword == SEQUEL_KEYWORD_GROUP || keyword == SEQUEL_KEYWORD_ORDER || keyword == SEQUEL_KEYWORD_QUALIFY;
}

static void sequel_formatter_update_parenthesis_depth(const sequel_source_view_t source, const sequel_token_t *token, size_t *depth) {
  if (!sequel_token_is_single_punctuation(token))
    return;
  char symbol = source.data[token->range.start];
  if (symbol == '(')
    ++*depth;
  else if (symbol == ')' && *depth)
    --*depth;
}

static int sequel_formatter_append_comment(char **data, size_t *length, size_t *capacity, sequel_source_view_t source, const sequel_token_t *token) {
  size_t pos = token->range.start;
  while (pos > 0 && (source.data[pos - 1] == ' ' || source.data[pos - 1] == '\t' || source.data[pos - 1] == '\r'))
    --pos;
  bool inline_after_semicolon = pos > 0 && source.data[pos - 1] == ';';
  bool inline_line_comment = inline_after_semicolon && *length &&
                             ((*data)[*length - 1] == ';' || (*length > 1 && (*data)[*length - 1] == '\n' && (*data)[*length - 2] == ';') ||
                              (*length > 2 && (*data)[*length - 1] == '\n' && (*data)[*length - 2] == '\n' && (*data)[*length - 3] == ';'));
  while (inline_line_comment && *length && (*data)[*length - 1] == '\n')
    (*data)[--*length] = 0;
  if ((token->kind == SEQUEL_TOKEN_LINE_COMMENT && !inline_line_comment ? (*length && (*data)[*length - 1] != '\n' && !sequel_format_append_text(data, length, capacity, "\n", 1))
                                                                        : !sequel_format_append_space(data, length, capacity)) ||
      !sequel_format_append_text(data, length, capacity, source.data + token->range.start, token->range.end - token->range.start) ||
      (token->kind == SEQUEL_TOKEN_LINE_COMMENT && !sequel_format_append_text(data, length, capacity, "\n", 1)))
    return 0;
  return 1;
}

/**
 * @brief Pushes a parenthesis depth onto a stack if capacity permits.
 * @param stack Target depth stack.
 * @param value Depth value to push.
 * @param dedup_top When true, skip pushing if the stack top already equals @p value.
 * @return True if @p value was pushed, false if full or deduplicated.
 */
static bool fmt_depth_push(sequel_depth_stack_t *stack, size_t value, bool dedup_top) {
  if (stack->count >= stack->cap)
    return false;
  if (dedup_top && stack->count && stack->items[stack->count - 1] == value)
    return false;
  stack->items[stack->count++] = value;
  return true;
}

/**
 * @brief Pops the top entry of a depth stack if it matches @p expected.
 * @param stack Target depth stack.
 * @param expected Depth value that must be at the top to pop.
 * @return True if an entry was popped.
 */
static bool fmt_depth_pop_if(sequel_depth_stack_t *stack, size_t expected) {
  if (!stack->count || stack->items[stack->count - 1] != expected)
    return false;
  --stack->count;
  return true;
}

/**
 * @brief Returns the top entry of a depth stack, or 0 when empty.
 * @param stack Depth stack to inspect.
 * @return Top depth value, or 0 if the stack is empty.
 */
static size_t fmt_depth_top(const sequel_depth_stack_t *stack) { return stack->count ? stack->items[stack->count - 1] : 0; }

static bool fmt_in_create_index(const sequel_fmt_state_t *st) { return st->stmt_kind == SEQUEL_SYNTAX_CREATE_STATEMENT && st->object_kind == SEQUEL_OBJ_INDEX; }

static bool fmt_in_create_table(const sequel_fmt_state_t *st) {
  return st->stmt_kind == SEQUEL_SYNTAX_CREATE_STATEMENT && (st->object_kind == SEQUEL_OBJ_TABLE || st->object_kind == SEQUEL_OBJ_TABLE_BODY);
}

static bool fmt_in_create_table_body(const sequel_fmt_state_t *st) { return st->stmt_kind == SEQUEL_SYNTAX_CREATE_STATEMENT && st->object_kind == SEQUEL_OBJ_TABLE_BODY; }

static bool fmt_in_alter_table(const sequel_fmt_state_t *st) { return st->stmt_kind == SEQUEL_SYNTAX_ALTER_STATEMENT && st->object_kind == SEQUEL_OBJ_TABLE; }

/**
 * @brief Appends a newline and clamped indentation to the formatter buffer.
 * @param st Formatter state.
 * @param indent Requested indentation level (clamped to SEQUEL_DEPTH_MAX).
 * @return SEQUEL_OK on success or an error status on allocation failure.
 */
static sequel_status_t fmt_line_start(sequel_fmt_state_t *st, size_t indent) {
  if (indent > (size_t)SEQUEL_DEPTH_MAX)
    indent = (size_t)SEQUEL_DEPTH_MAX;
  return sequel_format_append_line_start(&st->buf.data, &st->buf.length, &st->buf.capacity, indent);
}

/**
 * @brief Pre-scans structural parenthesis nesting and enables deep group expansion.
 * @param st Formatter state containing source and token slice.
 * @return SEQUEL_OK, SEQUEL_ERR_INVALID_ARGUMENT for bad token ranges, or SEQUEL_ERR_LIMIT if nesting exceeds SEQUEL_FORMAT_DEPTH_MAX.
 */
static sequel_status_t fmt_scan_paren_depth(sequel_fmt_state_t *st) {
  /* Expand only structural parentheses. Raw bytes may belong to comments,
   * quoted values or bind parameters. */
  st->expand_groups = false;
  for (size_t i = 0, depth = 0; i < st->token_count; ++i) {
    if (!sequel_token_has_range(&st->tokens[i], st->source.length))
      return SEQUEL_ERR_INVALID_ARGUMENT;
    if (sequel_formatter_is_open_paren(st->source, &st->tokens[i])) {
      if (++depth > (size_t)SEQUEL_FORMAT_DEPTH_MAX)
        return SEQUEL_ERR_LIMIT;
      if (depth > 16)
        st->expand_groups = true;
    } else if (depth && sequel_formatter_is_close_paren(st->source, &st->tokens[i])) {
      --depth;
    }
  }
  return SEQUEL_OK;
}

/**
 * @brief Releases all heap buffers owned by a formatter state and zeroes it.
 * @param st Formatter state to clean up.
 */
static void fmt_state_free(sequel_fmt_state_t *st) {
  free(st->query_depths.items);
  free(st->window_depths.items);
  free(st->within_group_depths.items);
  free(st->case_fn_depths.items);
  free(st->between_stack);
  free(st->wrap_stack);
  free(st->clause_stack);
  free(st->buf.data);
  *st = (sequel_fmt_state_t){0};
}

/**
 * @brief Initializes formatter state, validates parenthesis depth, and allocates context stacks.
 * @param[out] st Formatter state to initialize.
 * @param lexed Input lexed document.
 * @param settings Effective formatting options.
 * @return SEQUEL_OK on success, or an error status on invalid input, depth limit, or OOM.
 */
static sequel_status_t fmt_state_init(sequel_fmt_state_t *st, const sequel_lexed_document_t *lexed, const sequel_format_options_t *settings) {
  *st = (sequel_fmt_state_t){
      .lexed = lexed,
      .settings = settings,
      .source = sequel_lexed_source(lexed),
      .stack_cap = (size_t)SEQUEL_DEPTH_MAX + 1,
      .previous = SEQUEL_TOKEN_EOF,
      .stmt_kind = SEQUEL_SYNTAX_UNKNOWN_STATEMENT,
      .object_kind = SEQUEL_OBJ_NONE,
  };
  st->tokens = sequel_lexed_tokens(lexed, &st->token_count);
  sequel_status_t status = fmt_scan_paren_depth(st);
  if (status != SEQUEL_OK)
    return status;
  st->query_depths = (sequel_depth_stack_t){.items = calloc(st->stack_cap, sizeof(*st->query_depths.items)), .cap = st->stack_cap};
  st->window_depths = (sequel_depth_stack_t){.items = calloc(st->stack_cap, sizeof(*st->window_depths.items)), .cap = st->stack_cap};
  st->within_group_depths = (sequel_depth_stack_t){.items = calloc(st->stack_cap, sizeof(*st->within_group_depths.items)), .cap = st->stack_cap};
  st->case_fn_depths = (sequel_depth_stack_t){.items = calloc(st->stack_cap, sizeof(*st->case_fn_depths.items)), .cap = st->stack_cap};
  st->between_stack = calloc(st->stack_cap, sizeof(*st->between_stack));
  st->wrap_stack = calloc(st->stack_cap, sizeof(*st->wrap_stack));
  st->clause_stack = calloc(st->stack_cap, sizeof(*st->clause_stack));
  if (!st->query_depths.items || !st->window_depths.items || !st->within_group_depths.items || !st->case_fn_depths.items || !st->between_stack || !st->wrap_stack || !st->clause_stack) {
    fmt_state_free(st);
    return SEQUEL_ERR_NOMEM;
  }
  return SEQUEL_OK;
}

/**
 * @brief Resets per-statement tracking state after emitting a semicolon.
 * @param st Formatter state to reset.
 */
static void fmt_state_reset_statement(sequel_fmt_state_t *st) {
  memset(st->between_stack, 0, st->stack_cap * sizeof(*st->between_stack));
  st->between_overflow_depth = 0;
  st->clause = 0;
  memset(st->clause_stack, 0, st->stack_cap * sizeof(*st->clause_stack));
  st->nested_query = false;
  st->projection_subquery = false;
  st->cte_paren_depth = 0;
  memset(st->query_depths.items, 0, st->stack_cap * sizeof(*st->query_depths.items));
  st->query_depths.count = 0;
  memset(st->window_depths.items, 0, st->stack_cap * sizeof(*st->window_depths.items));
  st->window_depths.count = 0;
  memset(st->within_group_depths.items, 0, st->stack_cap * sizeof(*st->within_group_depths.items));
  st->within_group_depths.count = 0;
  st->case_depth = 0;
  memset(st->case_fn_depths.items, 0, st->stack_cap * sizeof(*st->case_fn_depths.items));
  st->case_fn_depths.count = 0;
  st->distinct_on_group = false;
  st->pending_clause_body = false;
  st->list_clause_context_active = false;
  memset(st->wrap_stack, 0, st->stack_cap * sizeof(*st->wrap_stack));
  st->cte_just_closed = false;
  st->stmt_kind = SEQUEL_SYNTAX_UNKNOWN_STATEMENT;
  st->object_kind = SEQUEL_OBJ_NONE;
  st->previous_token = NULL;
  st->previous = SEQUEL_TOKEN_EOF;
}

/**
 * @brief Updates the active statement and DDL object kind at top-level parenthesis depth.
 * @param st Formatter state.
 * @param token Current token.
 * @param index Index of @p token in the token array.
 * @param keyword True when @p token is a SQL keyword.
 */
static void fmt_update_stmt_kind(sequel_fmt_state_t *st, const sequel_token_t *token, size_t index, bool keyword) {
  if (st->paren_depth != 0)
    return;
  if (keyword && token->keyword_id == SEQUEL_KEYWORD_CREATE) {
    st->stmt_kind = SEQUEL_SYNTAX_CREATE_STATEMENT;
    st->object_kind = SEQUEL_OBJ_NONE;
  } else if (st->stmt_kind == SEQUEL_SYNTAX_CREATE_STATEMENT && st->object_kind == SEQUEL_OBJ_NONE && sequel_formatter_token_is_word(st->source, token, "INDEX")) {
    st->object_kind = SEQUEL_OBJ_INDEX;
  } else if (st->stmt_kind == SEQUEL_SYNTAX_CREATE_STATEMENT && st->object_kind == SEQUEL_OBJ_NONE && sequel_formatter_token_is_word(st->source, token, "TABLE")) {
    st->object_kind = SEQUEL_OBJ_TABLE;
  } else if (keyword && token->keyword_id == SEQUEL_KEYWORD_ALTER && !fmt_in_alter_table(st)) {
    size_t next = index + 1;
    while (next < st->token_count && st->tokens[next].kind == SEQUEL_TOKEN_WHITESPACE)
      ++next;
    if (next < st->token_count && sequel_formatter_token_is_word(st->source, &st->tokens[next], "TABLE")) {
      st->stmt_kind = SEQUEL_SYNTAX_ALTER_STATEMENT;
      st->object_kind = SEQUEL_OBJ_TABLE;
    }
  } else if (st->stmt_kind == SEQUEL_SYNTAX_UNKNOWN_STATEMENT && keyword) {
    if (token->keyword_id == SEQUEL_KEYWORD_WITH) {
      st->stmt_kind = SEQUEL_SYNTAX_STATEMENT;
    } else {
      sequel_syntax_kind_t kind = sequel_keyword_statement_kind(token->keyword_id);
      if (kind != SEQUEL_SYNTAX_UNKNOWN_STATEMENT)
        st->stmt_kind = kind;
    }
  }
}

/**
 * @brief Classifies the current token into formatting flags and updates pre-emit context.
 * @param st Formatter state.
 * @param token Current token.
 * @param index Index of @p token in the token array.
 * @param follows_closed_cte True when the token immediately follows a closed CTE group (and is not a comma).
 * @param[out] tok Populated per-token classification record.
 */
static void fmt_classify_token(sequel_fmt_state_t *st, const sequel_token_t *token, size_t index, bool follows_closed_cte, sequel_fmt_tok_t *tok) {
  bool keyword = sequel_token_is_keyword(token);
  bool join_modifier = sequel_formatter_is_join_lead(st->source, token);
  bool upsert_on = sequel_formatter_token_is_word(st->source, token, "ON") && sequel_formatter_is_upsert_on(st->source, st->tokens, index, st->token_count);
  bool in_window = st->window_depths.count && fmt_depth_top(&st->window_depths) == st->paren_depth;
  bool window_boundary = in_window && (sequel_formatter_token_is_word(st->source, token, "PARTITION") || sequel_formatter_token_is_word(st->source, token, "ORDER"));
  bool values_function = sequel_formatter_token_is_word(st->source, token, "VALUES") && st->previous_token && st->previous_token->kind == SEQUEL_TOKEN_OPERATOR &&
                         st->previous_token->range.end > st->previous_token->range.start && st->source.data[st->previous_token->range.start] == '=';
  bool create_index_header_kw = fmt_in_create_index(st) && (sequel_formatter_token_is_word(st->source, token, "INDEX") || token->keyword_id == SEQUEL_KEYWORD_ON);
  bool ddl_on_delete = (fmt_in_create_table(st) || fmt_in_alter_table(st)) && token->keyword_id == SEQUEL_KEYWORD_ON && !upsert_on;
  bool in_within_group = st->within_group_depths.count && fmt_depth_top(&st->within_group_depths) == st->paren_depth;
  bool clause_start = sequel_token_is_clause_keyword(token) && !(token->keyword_id == SEQUEL_KEYWORD_JOIN && st->previous_token && sequel_formatter_is_join_modifier(st->source, st->previous_token)) &&
                      !(token->keyword_id == SEQUEL_KEYWORD_ON && st->previous_token && sequel_formatter_token_is_word(st->source, st->previous_token, "DISTINCT")) && !create_index_header_kw &&
                      !ddl_on_delete && !(token->keyword_id == SEQUEL_KEYWORD_GROUP && st->previous_token && sequel_formatter_token_is_word(st->source, st->previous_token, "WITHIN")) &&
                      !(token->keyword_id == SEQUEL_KEYWORD_ORDER && in_within_group) && !upsert_on && !values_function && !(token->keyword_id == SEQUEL_KEYWORD_VALUES && st->paren_depth > 0) &&
                      !(in_window && (token->keyword_id == SEQUEL_KEYWORD_ORDER || token->keyword_id == SEQUEL_KEYWORD_GROUP));
  bool in_between = st->paren_depth < st->stack_cap ? st->between_stack[st->paren_depth] : (st->between_overflow_depth == st->paren_depth);
  bool condition_operator = (sequel_format_is_condition_operator(token, st->paren_depth, st->cte_paren_depth) ||
                             (st->paren_depth > 0 && st->paren_depth < st->stack_cap && st->wrap_stack[st->paren_depth] == SEQUEL_WRAP_BOOL && keyword &&
                              (token->keyword_id == SEQUEL_KEYWORD_AND || token->keyword_id == SEQUEL_KEYWORD_OR))) &&
                            !in_between;
  bool concat_wrap = st->paren_depth > 0 && st->paren_depth < st->stack_cap && st->wrap_stack[st->paren_depth] == SEQUEL_WRAP_CONCAT && token->kind == SEQUEL_TOKEN_OPERATOR &&
                     token->range.end == token->range.start + 2 && st->source.data[token->range.start] == '|' && st->source.data[token->range.start + 1] == '|';
  if (keyword && token->keyword_id == SEQUEL_KEYWORD_BETWEEN) {
    if (st->paren_depth < st->stack_cap)
      st->between_stack[st->paren_depth] = true;
    else
      st->between_overflow_depth = st->paren_depth;
  } else if (keyword && token->keyword_id == SEQUEL_KEYWORD_AND && in_between) {
    if (st->paren_depth < st->stack_cap)
      st->between_stack[st->paren_depth] = false;
    else
      st->between_overflow_depth = 0;
  }
  bool select_start = keyword && token->keyword_id == SEQUEL_KEYWORD_SELECT;
  if (select_start) {
    st->distinct_on_group = false;
    size_t next = index + 1;
    while (next < st->token_count && st->tokens[next].kind == SEQUEL_TOKEN_WHITESPACE)
      ++next;
    if (next < st->token_count && sequel_formatter_token_is_word(st->source, &st->tokens[next], "DISTINCT")) {
      size_t after_distinct = next + 1;
      while (after_distinct < st->token_count && st->tokens[after_distinct].kind == SEQUEL_TOKEN_WHITESPACE)
        ++after_distinct;
      st->distinct_on_group = after_distinct < st->token_count && sequel_formatter_token_is_word(st->source, &st->tokens[after_distinct], "ON");
    }
  }
  bool nested_case_start =
      keyword && token->keyword_id == SEQUEL_KEYWORD_CASE && st->previous_token && st->previous_token->kind == SEQUEL_TOKEN_KEYWORD && st->previous_token->keyword_id == SEQUEL_KEYWORD_THEN;
  bool function_case_start = keyword && token->keyword_id == SEQUEL_KEYWORD_CASE && st->previous_token && sequel_token_is_single_punctuation(st->previous_token) &&
                             st->source.data[st->previous_token->range.start] == '(' && st->paren_depth > 0;
  if (select_start && st->paren_depth) {
    fmt_depth_push(&st->query_depths, st->paren_depth, true);
    st->nested_query = true;
  }
  bool ends_case_branch = keyword && sequel_keyword_ends_case_branch(token->keyword_id);
  bool grouped_condition = sequel_formatter_is_open_paren(st->source, token) && st->previous_token &&
                           (sequel_formatter_token_is_word(st->source, st->previous_token, "AND") || sequel_formatter_token_is_word(st->source, st->previous_token, "OR") ||
                            sequel_formatter_token_is_word(st->source, st->previous_token, "NOT"));
  *tok = (sequel_fmt_tok_t){
      .token = token,
      .index = index,
      .follows_closed_cte = follows_closed_cte,
      .keyword = keyword,
      .join_modifier = join_modifier,
      .upsert_on = upsert_on,
      .in_window = in_window,
      .window_boundary = window_boundary,
      .values_function = values_function,
      .create_index_header_kw = create_index_header_kw,
      .ddl_on_delete = ddl_on_delete,
      .in_within_group = in_within_group,
      .clause_start = clause_start,
      .in_between = in_between,
      .condition_operator = condition_operator,
      .concat_wrap = concat_wrap,
      .select_start = select_start,
      .nested_case_start = nested_case_start,
      .function_case_start = function_case_start,
      .ends_case_branch = ends_case_branch,
      .grouped_condition = grouped_condition,
  };
}

/**
 * @brief Emits leading line breaks and indentation required before the classified token.
 * @param st Formatter state.
 * @param tok Classified current token.
 * @return SEQUEL_OK on success or an error status on allocation failure.
 */
static sequel_status_t fmt_emit_line_break(sequel_fmt_state_t *st, const sequel_fmt_tok_t *tok) {
  const sequel_token_t *token = tok->token;
  if (st->pending_clause_body && !tok->upsert_on && !sequel_formatter_is_by_keyword(st->source, token) && !tok->grouped_condition) {
    sequel_status_t status = fmt_line_start(st, st->paren_depth + 1 + (st->projection_subquery ? 1 : 0));
    if (status != SEQUEL_OK)
      return status;
    st->pending_clause_body = false;
  }
  if (tok->select_start || tok->clause_start || tok->upsert_on || tok->window_boundary || tok->condition_operator || tok->concat_wrap || tok->ends_case_branch || tok->nested_case_start ||
      tok->function_case_start || tok->join_modifier) {
    size_t indent = (tok->select_start || tok->clause_start || tok->upsert_on) ? st->paren_depth : st->paren_depth + 1;
    if (tok->window_boundary)
      indent = st->paren_depth + 1;
    if (tok->select_start && st->projection_subquery)
      indent = st->paren_depth + 1;
    else if (st->projection_subquery)
      ++indent;
    if (token->keyword_id == SEQUEL_KEYWORD_ON && !tok->upsert_on)
      indent = st->paren_depth + 1;
    if (tok->join_modifier)
      indent = st->paren_depth;
    if (tok->nested_case_start)
      indent = st->paren_depth + st->case_depth * 2 + 1;
    else if (tok->function_case_start)
      indent = st->paren_depth + 1;
    else if (token->keyword_id == SEQUEL_KEYWORD_WHEN || token->keyword_id == SEQUEL_KEYWORD_ELSE)
      indent = st->paren_depth + st->case_depth * 2;
    else if (token->keyword_id == SEQUEL_KEYWORD_END && st->case_depth)
      indent = st->paren_depth + st->case_depth * 2 - 1;
    sequel_status_t status = fmt_line_start(st, indent);
    if (status != SEQUEL_OK)
      return status;
    if ((tok->select_start && !st->distinct_on_group && !sequel_formatter_select_fits_inline(st, tok->index, indent * (size_t)SEQUEL_FORMAT_INDENT_SIZE)) ||
        (sequel_formatter_is_clause_header(token->keyword_id) && !tok->select_start && !tok->upsert_on && !tok->window_boundary))
      st->pending_clause_body = true;
  }
  return SEQUEL_OK;
}

/**
 * @brief Updates delimiter depths and closes nested formatting scopes for single-character punctuation.
 * @param st Formatter state.
 * @param tok Classified current token.
 * @return SEQUEL_OK on success or an error status on allocation failure.
 */
static sequel_status_t fmt_handle_punctuation(sequel_fmt_state_t *st, const sequel_fmt_tok_t *tok) {
  const sequel_token_t *token = tok->token;
  if (!sequel_token_is_single_punctuation(token))
    return SEQUEL_OK;
  if (sequel_formatter_is_open_paren(st->source, token) && st->previous_token && sequel_formatter_is_comma(st->source, st->previous_token) && st->clause != SEQUEL_KEYWORD_VALUES)
    st->projection_subquery = true;
  if (sequel_formatter_is_open_paren(st->source, token) && st->previous_token && sequel_formatter_token_is_word(st->source, st->previous_token, "AS"))
    st->cte_paren_depth = st->paren_depth + 1;
  size_t prev_paren_depth = st->paren_depth;
  if (sequel_formatter_is_open_paren(st->source, token) && prev_paren_depth < st->stack_cap)
    st->clause_stack[prev_paren_depth] = st->clause;
  sequel_formatter_update_parenthesis_depth(st->source, token, &st->paren_depth);
  char symbol = st->source.data[token->range.start];
  if (symbol == '(' && st->previous_token && sequel_formatter_token_is_word(st->source, st->previous_token, "GROUP")) {
    size_t before_group = tok->index - 1;
    while (before_group > 0 && st->tokens[before_group].kind == SEQUEL_TOKEN_WHITESPACE)
      --before_group;
    if (sequel_formatter_token_is_word(st->source, &st->tokens[before_group], "GROUP")) {
      while (before_group > 0 && st->tokens[before_group - 1].kind == SEQUEL_TOKEN_WHITESPACE)
        --before_group;
      if (before_group > 0 && sequel_formatter_token_is_word(st->source, &st->tokens[before_group - 1], "WITHIN"))
        fmt_depth_push(&st->within_group_depths, st->paren_depth, false);
    }
  } else if (symbol == ')') {
    fmt_depth_pop_if(&st->within_group_depths, prev_paren_depth);
  }
  if (symbol == '[')
    ++st->bracket_depth;
  else if (symbol == ']' && st->bracket_depth)
    --st->bracket_depth;
  else if (symbol == '{')
    ++st->brace_depth;
  else if (symbol == '}' && st->brace_depth)
    --st->brace_depth;
  if (!sequel_formatter_is_close_paren(st->source, token))
    return SEQUEL_OK;
  size_t active_query_depth = fmt_depth_top(&st->query_depths);
  if (st->buf.length && st->buf.data[st->buf.length - 1] != '\n' &&
      (active_query_depth == st->paren_depth + 1 || (st->nested_query && st->paren_depth == 0) || (st->projection_subquery && st->paren_depth == 0))) {
    sequel_status_t status = fmt_line_start(st, st->projection_subquery ? 1 : st->paren_depth);
    if (status != SEQUEL_OK)
      return status;
  }
  fmt_depth_pop_if(&st->query_depths, st->paren_depth + 1);
  if (st->cte_paren_depth == st->paren_depth + 1)
    st->cte_paren_depth = 0, st->cte_just_closed = true, st->pending_clause_body = false;
  if (st->nested_query && st->paren_depth == 0)
    st->nested_query = false;
  if (st->projection_subquery && st->paren_depth == 0)
    st->projection_subquery = false;
  if (st->window_depths.count && fmt_depth_top(&st->window_depths) == prev_paren_depth) {
    if (st->buf.length && st->buf.data[st->buf.length - 1] != '\n') {
      sequel_status_t status = fmt_line_start(st, st->paren_depth + 1);
      if (status != SEQUEL_OK)
        return status;
    }
    --st->window_depths.count;
  }
  if (st->case_fn_depths.count && fmt_depth_top(&st->case_fn_depths) == prev_paren_depth) {
    if (st->buf.length && st->buf.data[st->buf.length - 1] != '\n') {
      sequel_status_t status = fmt_line_start(st, st->paren_depth + 1);
      if (status != SEQUEL_OK)
        return status;
    }
    --st->case_fn_depths.count;
  }
  if (fmt_in_create_table_body(st) && st->paren_depth == 0) {
    if (st->buf.length && st->buf.data[st->buf.length - 1] != '\n') {
      sequel_status_t status = fmt_line_start(st, 0);
      if (status != SEQUEL_OK)
        return status;
    }
    st->object_kind = SEQUEL_OBJ_TABLE;
  }
  if (prev_paren_depth > 0) {
    if (prev_paren_depth < st->stack_cap)
      st->between_stack[prev_paren_depth] = false;
    else if (st->between_overflow_depth >= prev_paren_depth)
      st->between_overflow_depth = 0;
  }
  if (prev_paren_depth > 0 && prev_paren_depth < st->stack_cap && st->wrap_stack[prev_paren_depth] != SEQUEL_WRAP_NONE) {
    if (st->buf.length && st->buf.data[st->buf.length - 1] != '\n') {
      sequel_status_t status = fmt_line_start(st, prev_paren_depth);
      if (status != SEQUEL_OK)
        return status;
    }
    st->wrap_stack[prev_paren_depth] = SEQUEL_WRAP_NONE;
  }
  if (prev_paren_depth > 0 && st->paren_depth < st->stack_cap)
    st->clause = st->clause_stack[st->paren_depth];
  if (st->distinct_on_group && st->paren_depth == 0)
    st->pending_clause_body = true;
  return SEQUEL_OK;
}

/**
 * @brief Appends spacing or expanded-group line breaks immediately before emitting token text.
 * @param st Formatter state.
 * @param tok Classified current token.
 * @param text Effective token text to be emitted.
 * @param text_length Length of @p text in bytes.
 * @return SEQUEL_OK on success or an error status on allocation failure.
 */
static sequel_status_t fmt_append_spacing(sequel_fmt_state_t *st, const sequel_fmt_tok_t *tok, const char *text, size_t text_length) {
  const sequel_token_t *token = tok->token;
  bool punctuation = token->kind == SEQUEL_TOKEN_PUNCTUATION;
  bool no_space_before = sequel_formatter_no_space_before_punctuation(text, text_length, punctuation);
  if (text_length == 1 && text[0] == ':')
    no_space_before = true;
  if (text_length && (text[0] == '>' || text[0] == '<' || text[0] == '=' || text[0] == '+' || text[0] == '-') && st->buf.length && st->buf.data[st->buf.length - 1] != ' ' &&
      st->buf.data[st->buf.length - 1] != '\t' && st->buf.data[st->buf.length - 1] != '\n' && st->buf.data[st->buf.length - 1] != '(' && st->buf.data[st->buf.length - 1] != '[' &&
      st->buf.data[st->buf.length - 1] != '{' && !sequel_format_append_space(&st->buf.data, &st->buf.length, &st->buf.capacity))
    return SEQUEL_ERR_NOMEM;
  if (text_length == 1 && text[0] == '(' && st->previous == SEQUEL_TOKEN_KEYWORD && !(st->previous_token && sequel_formatter_token_is_word(st->source, st->previous_token, "VALUES")))
    no_space_before = false;
  if (text_length == 1 && text[0] == '(' && fmt_in_create_table(st) && !fmt_in_create_table_body(st) && st->paren_depth == 1)
    no_space_before = false;
  if (sequel_formatter_is_as_before_open_paren(st->buf.data, st->buf.length, text, text_length))
    no_space_before = false;
  bool cast_operator = sequel_token_is_operator(token) && sequel_formatter_is_cast_operator(text, text_length);
  bool range_colon = sequel_token_is_operator(token) && sequel_formatter_is_range_colon(text, text_length);
  bool after_cast_operator = st->previous_token && st->previous_token->kind == SEQUEL_TOKEN_OPERATOR && st->previous_token->range.end == st->previous_token->range.start + 2 &&
                             st->source.data[st->previous_token->range.start] == ':' && st->source.data[st->previous_token->range.start + 1] == ':';
  bool after_range_colon = st->previous_token && st->previous_token->kind == SEQUEL_TOKEN_OPERATOR && st->previous_token->range.end == st->previous_token->range.start + 1 &&
                           st->source.data[st->previous_token->range.start] == ':' &&
                           !sequel_formatter_colon_before_literal_needs_space(st->previous, st->buf.data, st->buf.length, token->kind, st->bracket_depth, st->brace_depth);
  bool no_space_after_previous = sequel_formatter_no_space_after_punctuation(st->previous, st->buf.data, st->buf.length) &&
                                 !sequel_formatter_colon_before_literal_needs_space(st->previous, st->buf.data, st->buf.length, token->kind, st->bracket_depth, st->brace_depth);
  if (st->previous_token && text_length && text[0] == '@') {
    size_t previous_length = 0;
    const char *previous_text = sequel_formatter_token_text(st->source, st->previous_token, &previous_length);
    if (previous_length && previous_text[previous_length - 1] == '@')
      no_space_after_previous = true;
  }
  if (st->previous_token && (st->previous_token->kind == SEQUEL_TOKEN_PUNCTUATION || st->previous_token->kind == SEQUEL_TOKEN_OPERATOR) &&
      st->previous_token->range.end == st->previous_token->range.start + 1 && st->source.data[st->previous_token->range.start] == ':' && st->previous_token->range.end < st->source.length &&
      isspace((unsigned char)st->source.data[st->previous_token->range.end]) &&
      (token->kind == SEQUEL_TOKEN_NUMBER || token->kind == SEQUEL_TOKEN_STRING || token->kind == SEQUEL_TOKEN_BOOLEAN || token->kind == SEQUEL_TOKEN_NULL)) {
    no_space_after_previous = false;
  }
  if (st->previous_token && sequel_token_is_operator(st->previous_token) && st->previous_token->range.end == st->previous_token->range.start + 1 &&
      st->source.data[st->previous_token->range.start] == '#')
    no_space_after_previous = true;
  if (st->previous_token && sequel_token_is_operator(st->previous_token) && token->kind == SEQUEL_TOKEN_NUMBER && st->previous_token->range.end == st->previous_token->range.start + 1 &&
      st->source.data[st->previous_token->range.start] == '-')
    no_space_after_previous = true;
  if (st->previous_token && token->kind == SEQUEL_TOKEN_OPERATOR && st->previous_token->range.end == token->range.start &&
      (sequel_token_is_operator(st->previous_token) || sequel_token_is_single_punctuation(st->previous_token)))
    no_space_after_previous = true;
  bool question_after_equals = st->previous_token && token->kind == SEQUEL_TOKEN_OPERATOR && text_length == 1 && text[0] == '?' && st->previous_token->kind == SEQUEL_TOKEN_OPERATOR &&
                               st->previous_token->range.end == st->previous_token->range.start + 1 && st->source.data[st->previous_token->range.start] == '=';
  bool adjacent_string_newline = st->previous_token && st->previous_token->kind == SEQUEL_TOKEN_STRING && token->kind == SEQUEL_TOKEN_STRING &&
                                 memchr(st->source.data + st->previous_token->range.end, '\n', token->range.start - st->previous_token->range.end);
  if (sequel_token_is_operator(token) && !range_colon && !no_space_after_previous && !sequel_formatter_compact_json_operator(token, st->source, st->buf.data, st->buf.length) && !cast_operator &&
      !range_colon && st->buf.length && st->buf.data[st->buf.length - 1] != ' ' && st->buf.data[st->buf.length - 1] != '\t' && st->buf.data[st->buf.length - 1] != '\n' &&
      !sequel_format_append_space(&st->buf.data, &st->buf.length, &st->buf.capacity))
    return SEQUEL_ERR_NOMEM;
  if (!cast_operator && !range_colon && !after_cast_operator && !after_range_colon && !no_space_before && (!no_space_after_previous || question_after_equals) &&
      (sequel_token_kind_is_word(st->previous) || sequel_token_kind_is_word(token->kind) || question_after_equals) &&
      !(tok->follows_closed_cte && st->previous == SEQUEL_TOKEN_PUNCTUATION && st->buf.length && st->buf.data[st->buf.length - 1] == ',')) {
    if (adjacent_string_newline ? !sequel_format_append_text(&st->buf.data, &st->buf.length, &st->buf.capacity, "\n", 1)
                                : !sequel_format_append_space(&st->buf.data, &st->buf.length, &st->buf.capacity))
      return SEQUEL_ERR_NOMEM;
  }
  if (st->expand_groups && (sequel_formatter_is_open_paren(st->source, token) || sequel_formatter_is_close_paren(st->source, token))) {
    size_t expand_indent = st->paren_depth <= (size_t)SEQUEL_FORMAT_DEPTH_MAX / 4 ? st->paren_depth * 4 : (size_t)SEQUEL_FORMAT_DEPTH_MAX;
    sequel_status_t status = fmt_line_start(st, expand_indent);
    if (status != SEQUEL_OK)
      return status;
  }
  return SEQUEL_OK;
}

/**
 * @brief Updates post-token context, emits trailing line breaks (commas, groups, semicolons), and advances previous-token state.
 * @param st Formatter state.
 * @param tok Classified current token.
 * @param text Effective token text that was emitted.
 * @param text_length Length of @p text in bytes.
 * @return SEQUEL_OK on success or an error status on allocation failure.
 */
static sequel_status_t fmt_handle_after_token(sequel_fmt_state_t *st, const sequel_fmt_tok_t *tok, const char *text, size_t text_length) {
  const sequel_token_t *token = tok->token;
  bool punctuation = token->kind == SEQUEL_TOKEN_PUNCTUATION;
  if (punctuation && text_length == 1 && text[0] == '(' && !tok->grouped_condition && sequel_formatter_has_case_before_matching_close(st->source, st->tokens, tok->index, st->token_count)) {
    fmt_depth_push(&st->case_fn_depths, st->paren_depth, false);
    sequel_status_t status = fmt_line_start(st, st->paren_depth + 1);
    if (status != SEQUEL_OK)
      return status;
  }
  if (punctuation && text_length == 1 && text[0] == '(' && st->previous_token && sequel_formatter_token_is_word(st->source, st->previous_token, "OVER")) {
    fmt_depth_push(&st->window_depths, st->paren_depth, false);
    sequel_status_t status = fmt_line_start(st, st->paren_depth + 1);
    if (status != SEQUEL_OK)
      return status;
  }
  if (punctuation && text_length == 1 && text[0] == '(' && fmt_in_create_table(st) && !fmt_in_create_table_body(st) && st->paren_depth == 1) {
    st->object_kind = SEQUEL_OBJ_TABLE_BODY;
    sequel_status_t status = fmt_line_start(st, 1);
    if (status != SEQUEL_OK)
      return status;
  }
  if (!st->expand_groups && punctuation && text_length == 1 && text[0] == '(' && st->paren_depth > 0 && st->paren_depth < st->stack_cap && !fmt_in_create_table(st) && !fmt_in_alter_table(st) &&
      !fmt_in_create_index(st) && (st->clause == SEQUEL_KEYWORD_WHERE || st->clause == SEQUEL_KEYWORD_HAVING || st->clause == SEQUEL_KEYWORD_ON)) {
    bool allow_bool_wrap = !st->previous_token || !sequel_token_kind_is_word(st->previous_token->kind) || sequel_formatter_token_is_word(st->source, st->previous_token, "AND") ||
                           sequel_formatter_token_is_word(st->source, st->previous_token, "OR") || sequel_formatter_token_is_word(st->source, st->previous_token, "NOT") ||
                           sequel_formatter_token_is_word(st->source, st->previous_token, "WHERE") || sequel_formatter_token_is_word(st->source, st->previous_token, "HAVING") ||
                           sequel_formatter_token_is_word(st->source, st->previous_token, "ON");
    size_t col = 0;
    size_t before_paren = st->buf.length >= text_length ? st->buf.length - text_length : 0;
    for (size_t pos = before_paren; pos > 0 && st->buf.data[pos - 1] != '\n'; --pos)
      col += (SEQUEL_FORMAT_INDENT_STYLE_TABS && st->buf.data[pos - 1] == '\t') ? (size_t)SEQUEL_FORMAT_INDENT_SIZE : 1;
    sequel_wrap_kind_t kind = sequel_formatter_group_wrap_kind(st, tok->index, col, allow_bool_wrap);
    if (kind != SEQUEL_WRAP_NONE) {
      st->wrap_stack[st->paren_depth] = kind;
      sequel_status_t status = fmt_line_start(st, st->paren_depth + 1);
      if (status != SEQUEL_OK)
        return status;
    }
  }
  size_t current_query_depth = fmt_depth_top(&st->query_depths);
  bool in_case_function = st->case_fn_depths.count && fmt_depth_top(&st->case_fn_depths) == st->paren_depth;
  if (sequel_formatter_is_comma(st->source, token) && st->bracket_depth == 0 && fmt_in_create_table_body(st) && st->paren_depth == 1) {
    sequel_status_t status = fmt_line_start(st, 1);
    if (status != SEQUEL_OK)
      return status;
  } else if (sequel_formatter_is_comma(st->source, token) && st->bracket_depth == 0 && fmt_in_alter_table(st) && st->paren_depth == 0) {
    sequel_status_t status = fmt_line_start(st, 1);
    if (status != SEQUEL_OK)
      return status;
  } else if (sequel_formatter_is_comma(st->source, token) && st->bracket_depth == 0 && (in_case_function || st->paren_depth == 0 || st->paren_depth == current_query_depth) &&
             (st->list_clause_context_active || (st->buf.length >= 2 && st->buf.data[st->buf.length - 2] == ')'))) {
    size_t indent = (st->cte_just_closed || (st->projection_subquery && st->buf.length >= 2 && st->buf.data[st->buf.length - 2] == ')' && st->clause != SEQUEL_KEYWORD_VALUES && !in_case_function))
                        ? 0
                        : st->paren_depth + 1;
    sequel_status_t status = fmt_line_start(st, indent);
    if (status != SEQUEL_OK)
      return status;
  }
  if (sequel_formatter_is_semicolon(st->source, token)) {
    bool has_more = false;
    for (size_t j = tok->index + 1; j < st->token_count; ++j) {
      if (st->tokens[j].kind != SEQUEL_TOKEN_WHITESPACE && st->tokens[j].kind != SEQUEL_TOKEN_EOF) {
        has_more = true;
        break;
      }
    }
    if (!sequel_format_append_text(&st->buf.data, &st->buf.length, &st->buf.capacity, has_more ? "\n\n" : "\n", has_more ? 2 : 1))
      return SEQUEL_ERR_NOMEM;
    fmt_state_reset_statement(st);
    return SEQUEL_OK;
  }
  st->previous = token->kind;
  st->previous_token = token;
  if (tok->select_start || tok->clause_start)
    st->clause = token->keyword_id;
  if (token->keyword_id == SEQUEL_KEYWORD_CASE)
    ++st->case_depth;
  else if (token->keyword_id == SEQUEL_KEYWORD_END && st->case_depth)
    --st->case_depth;
  st->list_clause_context_active = sequel_keyword_uses_comma_separated_list(st->clause);
  return SEQUEL_OK;
}

/**
 * @brief Removes extraneous spaces inserted after `':` sequences in DuckDB when preserving comments and literals.
 * @param st Formatter state holding the finalized output buffer.
 */
static void fmt_apply_duckdb_colon_fix(sequel_fmt_state_t *st) {
  if (sequel_lexed_dialect(st->lexed) != SEQUEL_DUCKDB || !st->settings->preserve_comments || !st->settings->preserve_literals || !strstr(st->source.data, "':"))
    return;
  const char *source_key = st->source.data;
  char *formatted_key = st->buf.data;
  while ((source_key = strstr(source_key, "':")) != NULL && (formatted_key = strstr(formatted_key, "':")) != NULL) {
    if (source_key[2] != ' ' && source_key[2] != '\t' && source_key[2] != '\n' && formatted_key[2] == ' ') {
      memmove(formatted_key + 2, formatted_key + 3, st->buf.length - (size_t)(formatted_key - st->buf.data) - 2);
      --st->buf.length;
    } else {
      formatted_key += 2;
    }
    source_key += 2;
  }
}

/**
 * @brief Formats a lexed SQL document using syntax-aware rules.
 * @param lexed Input lexed document.
 * @param settings Effective formatting options.
 * @param[out] out Destination receiving the formatted text result on success.
 * @return SEQUEL_OK on success or an error status on invalid input, depth limit, or OOM.
 */
static sequel_status_t format_lexed(const sequel_lexed_document_t *lexed, const sequel_format_options_t *settings, sequel_text_result_t *out) {
  sequel_fmt_state_t st;
  sequel_status_t status = fmt_state_init(&st, lexed, settings);
  if (status != SEQUEL_OK)
    return status;
  for (size_t i = 0; i < st.token_count; ++i) {
    const sequel_token_t *token = &st.tokens[i];
    if (token->kind == SEQUEL_TOKEN_EOF)
      break;
    if (!sequel_token_has_range(token, st.source.length)) {
      status = SEQUEL_ERR_INVALID_ARGUMENT;
      goto fail;
    }
    if (token->kind == SEQUEL_TOKEN_WHITESPACE)
      continue;
    bool follows_closed_cte = st.cte_just_closed && !sequel_formatter_is_comma(st.source, token);
    if (follows_closed_cte)
      st.cte_just_closed = false;
    if ((token->kind == SEQUEL_TOKEN_LINE_COMMENT || token->kind == SEQUEL_TOKEN_BLOCK_COMMENT) && !st.settings->preserve_comments)
      continue;
    if (sequel_token_kind_is_comment(token->kind)) {
      if (!sequel_formatter_append_comment(&st.buf.data, &st.buf.length, &st.buf.capacity, st.source, token)) {
        status = SEQUEL_ERR_NOMEM;
        goto fail;
      }
      st.previous = token->kind;
      st.previous_token = NULL;
      continue;
    }
    fmt_update_stmt_kind(&st, token, i, sequel_token_is_keyword(token));
    sequel_fmt_tok_t tok;
    fmt_classify_token(&st, token, i, follows_closed_cte, &tok);
    if ((status = fmt_emit_line_break(&st, &tok)) != SEQUEL_OK || (status = fmt_handle_punctuation(&st, &tok)) != SEQUEL_OK)
      goto fail;
    size_t text_length = 0;
    const char *text = sequel_formatter_token_text(st.source, token, &text_length);
    if (sequel_format_is_literal_replacement(token, st.settings))
      text = "?", text_length = 1;
    if ((status = fmt_append_spacing(&st, &tok, text, text_length)) != SEQUEL_OK)
      goto fail;
    if (!sequel_format_append_text(&st.buf.data, &st.buf.length, &st.buf.capacity, text, text_length)) {
      status = SEQUEL_ERR_NOMEM;
      goto fail;
    }
    if ((status = fmt_handle_after_token(&st, &tok, text, text_length)) != SEQUEL_OK)
      goto fail;
  }
  if (!st.buf.data) {
    st.buf.data = malloc(1);
    if (!st.buf.data) {
      status = SEQUEL_ERR_NOMEM;
      goto fail;
    }
    st.buf.data[0] = 0;
    st.buf.capacity = 1;
  }
  if (st.source.length && st.source.data[st.source.length - 1] != '\n' && st.buf.length && st.buf.data[st.buf.length - 1] == '\n')
    st.buf.data[--st.buf.length] = 0;
  fmt_apply_duckdb_colon_fix(&st);
  sequel_text_result_free(out);
  *out = (sequel_text_result_t){st.buf.data, st.buf.length, st.buf.capacity, settings->mode};
  st.buf.data = NULL;
  fmt_state_free(&st);
  return SEQUEL_OK;
fail:
  fmt_state_free(&st);
  return status;
}

sequel_status_t sequel_format_tokens(const sequel_lexed_document_t *lexed, const sequel_format_options_t *options, sequel_text_result_t *out) {
  if (!lexed || !out)
    return SEQUEL_ERR_NULL;
  sequel_format_options_t defaults;
  sequel_format_options_init(&defaults);
  const sequel_format_options_t *settings = options ? options : &defaults;
  if (settings->mode == SEQUEL_FORMAT_SYNTAX_AWARE)
    return format_lexed(lexed, settings, out);
  return sequel_formatter_copy_source(sequel_lexed_source(lexed), settings->mode == SEQUEL_FORMAT_SYNTAX_AWARE ? SEQUEL_FORMAT_LEXICAL : settings->mode, out);
}

sequel_status_t sequel_format_syntax(const sequel_syntax_document_t *syntax, const sequel_format_options_t *options, sequel_text_result_t *out) {
  if (!syntax || !out)
    return SEQUEL_ERR_NULL;
  sequel_format_options_t defaults;
  sequel_format_options_init(&defaults);
  const sequel_format_options_t *settings = options ? options : &defaults;
  size_t issues = 0;
  (void)sequel_syntax_issues(syntax, &issues);
  if (!issues && settings->mode == SEQUEL_FORMAT_SYNTAX_AWARE)
    return format_lexed(sequel_syntax_lexed(syntax), settings, out);
  return sequel_formatter_copy_source(sequel_lexed_source(sequel_syntax_lexed(syntax)), issues ? SEQUEL_FORMAT_RECOVERED : settings->mode, out);
}
