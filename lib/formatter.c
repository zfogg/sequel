#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include <sequel/formatter.h>
#include <sequel/limits.h>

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

enum {
  SEQUEL_WRAP_NONE = 0,
  SEQUEL_WRAP_BOOL = 1,
  SEQUEL_WRAP_CONCAT = 2,
};

static bool sequel_formatter_select_fits_inline(const sequel_source_view_t source, const sequel_token_t *tokens, size_t start, size_t count, size_t indent_width) {
  size_t depth = 0;
  size_t span = indent_width + (tokens[start].range.end - tokens[start].range.start);
  size_t prev_end = tokens[start].range.end;
  size_t expr_tokens = 0;
  for (size_t i = start + 1; i < count; ++i) {
    const sequel_token_t *tok = &tokens[i];
    if (tok->kind == SEQUEL_TOKEN_EOF)
      break;
    if (tok->kind == SEQUEL_TOKEN_WHITESPACE) {
      if (tok->range.start == prev_end)
        span += 1;
      prev_end = tok->range.end;
      continue;
    }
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
    if (sequel_formatter_is_open_paren(source, tok))
      ++depth;
    else if (sequel_formatter_is_close_paren(source, tok) && depth)
      --depth;
    if (tok->range.start > prev_end)
      span += 1;
    span += tok->range.end - tok->range.start;
    prev_end = tok->range.end;
    ++expr_tokens;
    if (span > 80)
      return false;
  }
  return expr_tokens > 0 && depth == 0;
}

static int sequel_formatter_group_wrap_kind(const sequel_source_view_t source, const sequel_token_t *tokens, size_t start, size_t count, size_t indent_width, bool allow_bool_wrap) {
  size_t depth = 1;
  bool has_direct_bool = false;
  bool has_direct_concat = false;
  bool has_direct_comma = false;
  bool has_nested_clause = false;
  bool between_pending = false;
  size_t span = indent_width + (tokens[start].range.end - tokens[start].range.start);
  size_t prev_end = tokens[start].range.end;
  for (size_t i = start + 1; i < count && depth > 0; ++i) {
    const sequel_token_t *tok = &tokens[i];
    if (tok->kind == SEQUEL_TOKEN_EOF)
      return SEQUEL_WRAP_NONE;
    if (tok->kind == SEQUEL_TOKEN_WHITESPACE) {
      if (tok->range.start == prev_end)
        span += 1;
      prev_end = tok->range.end;
      continue;
    }
    if (sequel_token_kind_is_comment(tok->kind))
      return SEQUEL_WRAP_NONE;
    if (tok->range.start > prev_end)
      span += 1;
    span += tok->range.end - tok->range.start;
    prev_end = tok->range.end;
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
      } else if (tok->kind == SEQUEL_TOKEN_OPERATOR && tok->range.end == tok->range.start + 2 &&
                 source.data[tok->range.start] == '|' && source.data[tok->range.start + 1] == '|') {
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

static int sequel_formatter_is_cast_operator(const char *text, size_t length) { return length == 2 && text[0] == ':' && text[1] == ':'; }

static int sequel_formatter_is_range_colon(const char *text, size_t length) { return length == 1 && text[0] == ':'; }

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

static sequel_status_t format_lexed(const sequel_lexed_document_t *lexed, const sequel_format_options_t *settings, sequel_text_result_t *out) {
  size_t token_count = 0;
  const sequel_token_t *tokens = sequel_lexed_tokens(lexed, &token_count);
  sequel_source_view_t source = sequel_lexed_source(lexed);
  char *data = NULL;
  size_t length = 0, capacity = 0;
  sequel_token_kind_t previous = SEQUEL_TOKEN_EOF;
  const sequel_token_t *previous_token = NULL;
  uint32_t clause = 0;
  /* Expand only structural parentheses. Raw bytes may belong to comments,
   * quoted values or bind parameters. */
  bool expand_groups = false;
  for (size_t i = 0, depth = 0; i < token_count; ++i) {
    if (!sequel_token_has_range(&tokens[i], source.length))
      goto invalid;
    if (sequel_formatter_is_open_paren(source, &tokens[i])) {
      if (++depth > (size_t)SEQUEL_FORMAT_DEPTH_MAX)
        return SEQUEL_ERR_LIMIT;
      if (depth > 16)
        expand_groups = true;
    } else if (depth && sequel_formatter_is_close_paren(source, &tokens[i]))
      --depth;
  }
  size_t paren_depth = 0;
  size_t bracket_depth = 0;
  size_t brace_depth = 0;
  size_t stack_cap = (size_t)SEQUEL_DEPTH_MAX + 1;
  size_t *query_depth_stack = calloc(stack_cap, sizeof(*query_depth_stack));
  size_t query_depth_count = 0;
  size_t cte_paren_depth = 0;
  bool nested_query = false;
  bool distinct_on_group = false;
  bool *between_stack = calloc(stack_cap, sizeof(*between_stack));
  size_t between_overflow_depth = 0;
  bool projection_subquery = false;
  size_t *window_depth_stack = calloc(stack_cap, sizeof(*window_depth_stack));
  size_t window_depth_count = 0;
  size_t *within_group_depth_stack = calloc(stack_cap, sizeof(*within_group_depth_stack));
  size_t within_group_depth_count = 0;
  bool cte_just_closed = false;
  size_t *case_fn_depth_stack = calloc(stack_cap, sizeof(*case_fn_depth_stack));
  size_t case_fn_depth_count = 0;
  size_t case_depth = 0;
  bool list_clause_context_active = false;
  bool pending_clause_body = false;
  bool in_create_stmt = false;
  bool in_create_index = false;
  bool in_create_table = false;
  bool in_create_table_body = false;
  sequel_status_t line_status = SEQUEL_OK;
#define APPEND_LINE_START(ind)                                                                       \
  do {                                                                                               \
    size_t append_indent = (ind);                                                                    \
    if (append_indent > (size_t)SEQUEL_DEPTH_MAX)                                                    \
      append_indent = (size_t)SEQUEL_DEPTH_MAX;                                                      \
    line_status = sequel_format_append_line_start(&data, &length, &capacity, append_indent);         \
    if (line_status != SEQUEL_OK)                                                                    \
      goto line_error;                                                                               \
  } while (0)
  bool in_alter_table = false;
  int *wrap_stack = calloc(stack_cap, sizeof(*wrap_stack));
  uint32_t *clause_stack = calloc(stack_cap, sizeof(*clause_stack));
  if (!query_depth_stack || !between_stack || !window_depth_stack || !within_group_depth_stack ||
      !case_fn_depth_stack || !wrap_stack || !clause_stack)
    goto no_memory;
  for (size_t i = 0; i < token_count; ++i) {
    const sequel_token_t *token = &tokens[i];
    if (token->kind == SEQUEL_TOKEN_EOF)
      break;
    if (!sequel_token_has_range(token, source.length))
      goto invalid;
    if (token->kind == SEQUEL_TOKEN_WHITESPACE)
      continue;
    bool follows_closed_cte = cte_just_closed && !sequel_formatter_is_comma(source, token);
    if (follows_closed_cte)
      cte_just_closed = false;
    if ((token->kind == SEQUEL_TOKEN_LINE_COMMENT || token->kind == SEQUEL_TOKEN_BLOCK_COMMENT) && !settings->preserve_comments)
      continue;
    if (sequel_token_kind_is_comment(token->kind)) {
      if (!sequel_formatter_append_comment(&data, &length, &capacity, source, token))
        goto no_memory;
      previous = token->kind;
      previous_token = NULL;
      continue;
    }
    bool keyword = sequel_token_is_keyword(token);
    if (paren_depth == 0) {
      if (keyword && token->keyword_id == SEQUEL_KEYWORD_CREATE)
        in_create_stmt = true;
      else if (in_create_stmt && sequel_formatter_token_is_word(source, token, "INDEX")) {
        in_create_index = true;
        in_create_stmt = false;
      } else if (in_create_stmt && sequel_formatter_token_is_word(source, token, "TABLE")) {
        in_create_table = true;
        in_create_stmt = false;
      } else if (keyword && token->keyword_id == SEQUEL_KEYWORD_ALTER && !in_alter_table) {
        size_t next = i + 1;
        while (next < token_count && tokens[next].kind == SEQUEL_TOKEN_WHITESPACE)
          ++next;
        if (next < token_count && sequel_formatter_token_is_word(source, &tokens[next], "TABLE"))
          in_alter_table = true;
      }
    }
    bool join_modifier = sequel_formatter_is_join_lead(source, token);
    bool upsert_on = sequel_formatter_token_is_word(source, token, "ON") && sequel_formatter_is_upsert_on(source, tokens, i, token_count);
    bool in_window = window_depth_count && window_depth_stack[window_depth_count - 1] == paren_depth;
    bool window_boundary = in_window && (sequel_formatter_token_is_word(source, token, "PARTITION") || sequel_formatter_token_is_word(source, token, "ORDER"));
    bool values_function = sequel_formatter_token_is_word(source, token, "VALUES") && previous_token && previous_token->kind == SEQUEL_TOKEN_OPERATOR &&
                           previous_token->range.end > previous_token->range.start && source.data[previous_token->range.start] == '=';
    bool create_index_header_kw = in_create_index && (sequel_formatter_token_is_word(source, token, "INDEX") || token->keyword_id == SEQUEL_KEYWORD_ON);
    bool ddl_on_delete = (in_create_table || in_alter_table) && token->keyword_id == SEQUEL_KEYWORD_ON && !upsert_on;
    bool in_within_group = within_group_depth_count && within_group_depth_stack[within_group_depth_count - 1] == paren_depth;
    bool clause_start = sequel_token_is_clause_keyword(token) && !(token->keyword_id == SEQUEL_KEYWORD_JOIN && previous_token && sequel_formatter_is_join_modifier(source, previous_token)) &&
                        !(token->keyword_id == SEQUEL_KEYWORD_ON && previous_token && sequel_formatter_token_is_word(source, previous_token, "DISTINCT")) &&
                        !create_index_header_kw && !ddl_on_delete &&
                        !(token->keyword_id == SEQUEL_KEYWORD_GROUP && previous_token && sequel_formatter_token_is_word(source, previous_token, "WITHIN")) &&
                        !(token->keyword_id == SEQUEL_KEYWORD_ORDER && in_within_group) && !upsert_on && !values_function && !(token->keyword_id == SEQUEL_KEYWORD_VALUES && paren_depth > 0) &&
                        !(in_window && (token->keyword_id == SEQUEL_KEYWORD_ORDER || token->keyword_id == SEQUEL_KEYWORD_GROUP));
    bool in_between = paren_depth < stack_cap ? between_stack[paren_depth] : (between_overflow_depth == paren_depth);
    bool condition_operator = (sequel_format_is_condition_operator(token, paren_depth, cte_paren_depth) ||
                               (paren_depth > 0 && paren_depth < stack_cap && wrap_stack[paren_depth] == SEQUEL_WRAP_BOOL &&
                                keyword && (token->keyword_id == SEQUEL_KEYWORD_AND || token->keyword_id == SEQUEL_KEYWORD_OR))) &&
                              !in_between;
    bool concat_wrap = paren_depth > 0 && paren_depth < stack_cap && wrap_stack[paren_depth] == SEQUEL_WRAP_CONCAT &&
                       token->kind == SEQUEL_TOKEN_OPERATOR && token->range.end == token->range.start + 2 &&
                       source.data[token->range.start] == '|' && source.data[token->range.start + 1] == '|';
    if (keyword && token->keyword_id == SEQUEL_KEYWORD_BETWEEN) {
      if (paren_depth < stack_cap)
        between_stack[paren_depth] = true;
      else
        between_overflow_depth = paren_depth;
    } else if (keyword && token->keyword_id == SEQUEL_KEYWORD_AND && in_between) {
      if (paren_depth < stack_cap)
        between_stack[paren_depth] = false;
      else
        between_overflow_depth = 0;
    }
    bool select_start = keyword && token->keyword_id == SEQUEL_KEYWORD_SELECT;
    if (select_start) {
      distinct_on_group = false;
      size_t next = i + 1;
      while (next < token_count && tokens[next].kind == SEQUEL_TOKEN_WHITESPACE)
        ++next;
      if (next < token_count && sequel_formatter_token_is_word(source, &tokens[next], "DISTINCT")) {
        size_t after_distinct = next + 1;
        while (after_distinct < token_count && tokens[after_distinct].kind == SEQUEL_TOKEN_WHITESPACE)
          ++after_distinct;
        distinct_on_group = after_distinct < token_count && sequel_formatter_token_is_word(source, &tokens[after_distinct], "ON");
      }
    }
    bool nested_case_start = keyword && token->keyword_id == SEQUEL_KEYWORD_CASE && previous_token && previous_token->kind == SEQUEL_TOKEN_KEYWORD && previous_token->keyword_id == SEQUEL_KEYWORD_THEN;
    bool function_case_start = keyword && token->keyword_id == SEQUEL_KEYWORD_CASE && previous_token && sequel_token_is_single_punctuation(previous_token) &&
                               source.data[previous_token->range.start] == '(' && paren_depth > 0;
    if (select_start && paren_depth) {
      if (query_depth_count < stack_cap && (!query_depth_count || query_depth_stack[query_depth_count - 1] != paren_depth))
        query_depth_stack[query_depth_count++] = paren_depth;
      nested_query = true;
    }
    bool ends_case_branch = keyword && sequel_keyword_ends_case_branch(token->keyword_id);
    bool grouped_condition = sequel_formatter_is_open_paren(source, token) && previous_token &&
                             (sequel_formatter_token_is_word(source, previous_token, "AND") || sequel_formatter_token_is_word(source, previous_token, "OR") ||
                              sequel_formatter_token_is_word(source, previous_token, "NOT"));
    if (pending_clause_body && !upsert_on && !sequel_formatter_is_by_keyword(source, token) && !grouped_condition) {
      APPEND_LINE_START(paren_depth + 1 + (projection_subquery ? 1 : 0));
      pending_clause_body = false;
    }
    if (select_start || clause_start || upsert_on || window_boundary || condition_operator || concat_wrap || ends_case_branch || nested_case_start || function_case_start || join_modifier) {
      size_t indent = (select_start || clause_start || upsert_on) ? paren_depth : paren_depth + 1;
      if (window_boundary)
        indent = paren_depth + 1;
      if (select_start && projection_subquery)
        indent = paren_depth + 1;
      else if (projection_subquery)
        ++indent;
      if (token->keyword_id == SEQUEL_KEYWORD_ON && !upsert_on)
        indent = paren_depth + 1;
      if (join_modifier)
        indent = paren_depth;
      if (nested_case_start)
        indent = paren_depth + case_depth * 2 + 1;
      else if (function_case_start)
        indent = paren_depth + 1;
      else if (token->keyword_id == SEQUEL_KEYWORD_WHEN || token->keyword_id == SEQUEL_KEYWORD_ELSE)
        indent = paren_depth + case_depth * 2;
      else if (token->keyword_id == SEQUEL_KEYWORD_END && case_depth)
        indent = paren_depth + case_depth * 2 - 1;
      APPEND_LINE_START(indent);
      if ((select_start && !distinct_on_group && !sequel_formatter_select_fits_inline(source, tokens, i, token_count, indent * (size_t)SEQUEL_FORMAT_INDENT_SIZE)) ||
          (sequel_formatter_is_clause_header(token->keyword_id) && !select_start && !upsert_on && !window_boundary))
        pending_clause_body = true;
    }
    if (sequel_token_is_single_punctuation(token)) {
      if (sequel_formatter_is_open_paren(source, token) && previous_token && sequel_formatter_is_comma(source, previous_token) && clause != SEQUEL_KEYWORD_VALUES)
        projection_subquery = true;
      if (sequel_formatter_is_open_paren(source, token) && previous_token && sequel_formatter_token_is_word(source, previous_token, "AS"))
        cte_paren_depth = paren_depth + 1;
      size_t prev_paren_depth = paren_depth;
      if (sequel_formatter_is_open_paren(source, token) && prev_paren_depth < stack_cap)
        clause_stack[prev_paren_depth] = clause;
      sequel_formatter_update_parenthesis_depth(source, token, &paren_depth);
      char symbol = source.data[token->range.start];
      if (symbol == '(' && previous_token && sequel_formatter_token_is_word(source, previous_token, "GROUP")) {
        size_t before_group = i - 1;
        while (before_group > 0 && tokens[before_group].kind == SEQUEL_TOKEN_WHITESPACE)
          --before_group;
        if (sequel_formatter_token_is_word(source, &tokens[before_group], "GROUP")) {
          while (before_group > 0 && tokens[before_group - 1].kind == SEQUEL_TOKEN_WHITESPACE)
            --before_group;
          if (before_group > 0 && sequel_formatter_token_is_word(source, &tokens[before_group - 1], "WITHIN") && within_group_depth_count < stack_cap)
            within_group_depth_stack[within_group_depth_count++] = paren_depth;
        }
      } else if (symbol == ')' && within_group_depth_count && within_group_depth_stack[within_group_depth_count - 1] == prev_paren_depth)
        --within_group_depth_count;
      if (symbol == '[')
        ++bracket_depth;
      else if (symbol == ']' && bracket_depth)
        --bracket_depth;
      else if (symbol == '{')
        ++brace_depth;
      else if (symbol == '}' && brace_depth)
        --brace_depth;
      size_t active_query_depth = query_depth_count ? query_depth_stack[query_depth_count - 1] : 0;
      if (sequel_formatter_is_close_paren(source, token) && length && data[length - 1] != '\n' &&
          (active_query_depth == paren_depth + 1 || (nested_query && paren_depth == 0) || (projection_subquery && paren_depth == 0)))
        APPEND_LINE_START(projection_subquery ? 1 : paren_depth);
      if (sequel_formatter_is_close_paren(source, token) && active_query_depth == paren_depth + 1)
        --query_depth_count;
      if (sequel_formatter_is_close_paren(source, token) && cte_paren_depth == paren_depth + 1)
        cte_paren_depth = 0, cte_just_closed = true, pending_clause_body = false;
      if (sequel_formatter_is_close_paren(source, token) && nested_query && paren_depth == 0)
        nested_query = false;
      if (sequel_formatter_is_close_paren(source, token) && projection_subquery && paren_depth == 0)
        projection_subquery = false;
      if (sequel_formatter_is_close_paren(source, token) && window_depth_count && window_depth_stack[window_depth_count - 1] == prev_paren_depth) {
        if (length && data[length - 1] != '\n')
          APPEND_LINE_START(paren_depth + 1);
        --window_depth_count;
      }
      if (sequel_formatter_is_close_paren(source, token) && case_fn_depth_count && case_fn_depth_stack[case_fn_depth_count - 1] == prev_paren_depth) {
        if (length && data[length - 1] != '\n')
          APPEND_LINE_START(paren_depth + 1);
        --case_fn_depth_count;
      }
      if (sequel_formatter_is_close_paren(source, token) && in_create_table_body && paren_depth == 0) {
        if (length && data[length - 1] != '\n')
          APPEND_LINE_START(0);
        in_create_table_body = false;
      }
      if (sequel_formatter_is_close_paren(source, token) && prev_paren_depth > 0) {
        if (prev_paren_depth < stack_cap)
          between_stack[prev_paren_depth] = false;
        else if (between_overflow_depth >= prev_paren_depth)
          between_overflow_depth = 0;
      }
      if (sequel_formatter_is_close_paren(source, token) && prev_paren_depth > 0 && prev_paren_depth < stack_cap && wrap_stack[prev_paren_depth] != SEQUEL_WRAP_NONE) {
        if (length && data[length - 1] != '\n')
          APPEND_LINE_START(prev_paren_depth);
        wrap_stack[prev_paren_depth] = SEQUEL_WRAP_NONE;
      }
      if (sequel_formatter_is_close_paren(source, token) && prev_paren_depth > 0 && paren_depth < stack_cap)
        clause = clause_stack[paren_depth];
      if (sequel_formatter_is_close_paren(source, token) && distinct_on_group && paren_depth == 0)
        pending_clause_body = true;
    }
    bool punctuation = token->kind == SEQUEL_TOKEN_PUNCTUATION;
    size_t text_length = 0;
    const char *text = sequel_formatter_token_text(source, token, &text_length);
    if (sequel_format_is_literal_replacement(token, settings)) {
      text = "?";
      text_length = 1;
    }
    bool no_space_before = sequel_formatter_no_space_before_punctuation(text, text_length, punctuation);
    if (text_length == 1 && text[0] == ':')
      no_space_before = true;
    if (text_length && (text[0] == '>' || text[0] == '<' || text[0] == '=' || text[0] == '+' || text[0] == '-') && length && data[length - 1] != ' ' && data[length - 1] != '\t' &&
        data[length - 1] != '\n' && data[length - 1] != '(' && data[length - 1] != '[' && data[length - 1] != '{' && !sequel_format_append_space(&data, &length, &capacity))
      goto no_memory;
    if (text_length == 1 && text[0] == '(' && previous == SEQUEL_TOKEN_KEYWORD && !(previous_token && sequel_formatter_token_is_word(source, previous_token, "VALUES")))
      no_space_before = false;
    if (text_length == 1 && text[0] == '(' && in_create_table && !in_create_table_body && paren_depth == 1)
      no_space_before = false;
    if (sequel_formatter_is_as_before_open_paren(data, length, text, text_length))
      no_space_before = false;
    bool cast_operator = sequel_token_is_operator(token) && sequel_formatter_is_cast_operator(text, text_length);
    bool range_colon = sequel_token_is_operator(token) && sequel_formatter_is_range_colon(text, text_length);
    bool after_cast_operator = previous_token && previous_token->kind == SEQUEL_TOKEN_OPERATOR && previous_token->range.end == previous_token->range.start + 2 &&
                               source.data[previous_token->range.start] == ':' && source.data[previous_token->range.start + 1] == ':';
    bool after_range_colon = previous_token && previous_token->kind == SEQUEL_TOKEN_OPERATOR && previous_token->range.end == previous_token->range.start + 1 &&
                             source.data[previous_token->range.start] == ':' && !sequel_formatter_colon_before_literal_needs_space(previous, data, length, token->kind, bracket_depth, brace_depth);
    bool no_space_after_previous =
        sequel_formatter_no_space_after_punctuation(previous, data, length) && !sequel_formatter_colon_before_literal_needs_space(previous, data, length, token->kind, bracket_depth, brace_depth);
    if (previous_token && text_length && text[0] == '@') {
      size_t previous_length = 0;
      const char *previous_text = sequel_formatter_token_text(source, previous_token, &previous_length);
      if (previous_length && previous_text[previous_length - 1] == '@')
        no_space_after_previous = true;
    }
    if (previous_token && (previous_token->kind == SEQUEL_TOKEN_PUNCTUATION || previous_token->kind == SEQUEL_TOKEN_OPERATOR) && previous_token->range.end == previous_token->range.start + 1 &&
        source.data[previous_token->range.start] == ':' && previous_token->range.end < source.length && isspace((unsigned char)source.data[previous_token->range.end]) &&
        (token->kind == SEQUEL_TOKEN_NUMBER || token->kind == SEQUEL_TOKEN_STRING || token->kind == SEQUEL_TOKEN_BOOLEAN || token->kind == SEQUEL_TOKEN_NULL)) {
      no_space_after_previous = false;
    }
    if (previous_token && sequel_token_is_operator(previous_token) && previous_token->range.end == previous_token->range.start + 1 && source.data[previous_token->range.start] == '#')
      no_space_after_previous = true;
    if (previous_token && sequel_token_is_operator(previous_token) && token->kind == SEQUEL_TOKEN_NUMBER && previous_token->range.end == previous_token->range.start + 1 &&
        source.data[previous_token->range.start] == '-')
      no_space_after_previous = true;
    if (previous_token && token->kind == SEQUEL_TOKEN_OPERATOR && previous_token->range.end == token->range.start &&
        (sequel_token_is_operator(previous_token) || sequel_token_is_single_punctuation(previous_token)))
      no_space_after_previous = true;
    bool question_after_equals = previous_token && token->kind == SEQUEL_TOKEN_OPERATOR && text_length == 1 && text[0] == '?' && previous_token->kind == SEQUEL_TOKEN_OPERATOR &&
                                 previous_token->range.end == previous_token->range.start + 1 && source.data[previous_token->range.start] == '=';
    bool adjacent_string_newline = previous_token && previous_token->kind == SEQUEL_TOKEN_STRING && token->kind == SEQUEL_TOKEN_STRING &&
                                   memchr(source.data + previous_token->range.end, '\n', token->range.start - previous_token->range.end);
    if (sequel_token_is_operator(token) && !range_colon && !no_space_after_previous && !sequel_formatter_compact_json_operator(token, source, data, length) && !cast_operator && !range_colon &&
        length && data[length - 1] != ' ' && data[length - 1] != '\t' && data[length - 1] != '\n' && !sequel_format_append_space(&data, &length, &capacity))
      goto no_memory;
    if (!cast_operator && !range_colon && !after_cast_operator && !after_range_colon && !no_space_before && (!no_space_after_previous || question_after_equals) &&
        (sequel_token_kind_is_word(previous) || sequel_token_kind_is_word(token->kind) || question_after_equals) &&
        !(follows_closed_cte && previous == SEQUEL_TOKEN_PUNCTUATION && length && data[length - 1] == ','))
      if (adjacent_string_newline ? !sequel_format_append_text(&data, &length, &capacity, "\n", 1) : !sequel_format_append_space(&data, &length, &capacity))
        goto no_memory;
    if (expand_groups && (sequel_formatter_is_open_paren(source, token) || sequel_formatter_is_close_paren(source, token))) {
      size_t expand_indent = paren_depth <= (size_t)SEQUEL_FORMAT_DEPTH_MAX / 4 ? paren_depth * 4 : (size_t)SEQUEL_FORMAT_DEPTH_MAX;
      APPEND_LINE_START(expand_indent);
    }
    if (!sequel_format_append_text(&data, &length, &capacity, text, text_length))
      goto no_memory;
    if (punctuation && text_length == 1 && text[0] == '(' && !grouped_condition && sequel_formatter_has_case_before_matching_close(source, tokens, i, token_count)) {
      if (case_fn_depth_count < stack_cap)
        case_fn_depth_stack[case_fn_depth_count++] = paren_depth;
      APPEND_LINE_START(paren_depth + 1);
    }
    if (punctuation && text_length == 1 && text[0] == '(' && previous_token && sequel_formatter_token_is_word(source, previous_token, "OVER")) {
      if (window_depth_count < stack_cap)
        window_depth_stack[window_depth_count++] = paren_depth;
      APPEND_LINE_START(paren_depth + 1);
    }
    if (punctuation && text_length == 1 && text[0] == '(' && in_create_table && !in_create_table_body && paren_depth == 1) {
      in_create_table_body = true;
      APPEND_LINE_START(1);
    }
    if (!expand_groups && punctuation && text_length == 1 && text[0] == '(' && paren_depth > 0 && paren_depth < stack_cap &&
        !in_create_table && !in_alter_table && !in_create_index &&
        (clause == SEQUEL_KEYWORD_WHERE || clause == SEQUEL_KEYWORD_HAVING || clause == SEQUEL_KEYWORD_ON)) {
      bool allow_bool_wrap = !previous_token || !sequel_token_kind_is_word(previous_token->kind) ||
                             sequel_formatter_token_is_word(source, previous_token, "AND") ||
                             sequel_formatter_token_is_word(source, previous_token, "OR") ||
                             sequel_formatter_token_is_word(source, previous_token, "NOT") ||
                             sequel_formatter_token_is_word(source, previous_token, "WHERE") ||
                             sequel_formatter_token_is_word(source, previous_token, "HAVING") ||
                             sequel_formatter_token_is_word(source, previous_token, "ON");
      size_t col = 0;
      size_t before_paren = length >= text_length ? length - text_length : 0;
      for (size_t pos = before_paren; pos > 0 && data[pos - 1] != '\n'; --pos)
        col += (SEQUEL_FORMAT_INDENT_STYLE_TABS && data[pos - 1] == '\t') ? (size_t)SEQUEL_FORMAT_INDENT_SIZE : 1;
      int kind = sequel_formatter_group_wrap_kind(source, tokens, i, token_count, col, allow_bool_wrap);
      if (kind != SEQUEL_WRAP_NONE) {
        wrap_stack[paren_depth] = kind;
        APPEND_LINE_START(paren_depth + 1);
      }
    }
    size_t current_query_depth = query_depth_count ? query_depth_stack[query_depth_count - 1] : 0;
    bool in_case_function = case_fn_depth_count && case_fn_depth_stack[case_fn_depth_count - 1] == paren_depth;
    if (sequel_formatter_is_comma(source, token) && bracket_depth == 0 && in_create_table_body && paren_depth == 1) {
      APPEND_LINE_START(1);
    } else if (sequel_formatter_is_comma(source, token) && bracket_depth == 0 && in_alter_table && paren_depth == 0) {
      APPEND_LINE_START(1);
    } else if (sequel_formatter_is_comma(source, token) && bracket_depth == 0 && (in_case_function || paren_depth == 0 || paren_depth == current_query_depth) &&
               (list_clause_context_active || (length >= 2 && data[length - 2] == ')'))) {
      size_t indent = (cte_just_closed || (projection_subquery && length >= 2 && data[length - 2] == ')' && clause != SEQUEL_KEYWORD_VALUES && !in_case_function)) ? 0 : paren_depth + 1;
      APPEND_LINE_START(indent);
    }
    if (sequel_formatter_is_semicolon(source, token)) {
      bool has_more = false;
      for (size_t j = i + 1; j < token_count; ++j) {
        if (tokens[j].kind != SEQUEL_TOKEN_WHITESPACE && tokens[j].kind != SEQUEL_TOKEN_EOF) {
          has_more = true;
          break;
        }
      }
      if (!sequel_format_append_text(&data, &length, &capacity, has_more ? "\n\n" : "\n", has_more ? 2 : 1))
        goto no_memory;
      memset(between_stack, 0, stack_cap * sizeof(*between_stack));
      between_overflow_depth = 0;
      clause = 0;
      memset(clause_stack, 0, stack_cap * sizeof(*clause_stack));
      nested_query = false;
      projection_subquery = false;
      cte_paren_depth = 0;
      memset(query_depth_stack, 0, stack_cap * sizeof(*query_depth_stack));
      query_depth_count = 0;
      memset(window_depth_stack, 0, stack_cap * sizeof(*window_depth_stack));
      window_depth_count = 0;
      memset(within_group_depth_stack, 0, stack_cap * sizeof(*within_group_depth_stack));
      within_group_depth_count = 0;
      case_depth = 0;
      memset(case_fn_depth_stack, 0, stack_cap * sizeof(*case_fn_depth_stack));
      case_fn_depth_count = 0;
      distinct_on_group = false;
      pending_clause_body = false;
      list_clause_context_active = false;
      memset(wrap_stack, 0, stack_cap * sizeof(*wrap_stack));
      cte_just_closed = false;
      in_create_stmt = false;
      in_create_index = false;
      in_create_table = false;
      in_create_table_body = false;
      in_alter_table = false;
      previous_token = NULL;
      previous = SEQUEL_TOKEN_EOF;
      continue;
    }
    previous = token->kind;
    previous_token = token;
    if (select_start || clause_start)
      clause = token->keyword_id;
    if (token->keyword_id == SEQUEL_KEYWORD_CASE)
      ++case_depth;
    else if (token->keyword_id == SEQUEL_KEYWORD_END && case_depth)
      --case_depth;
    list_clause_context_active = sequel_keyword_uses_comma_separated_list(clause);
  }
  if (!data) {
    data = malloc(1);
    if (!data)
      goto no_memory;
    data[0] = 0;
    capacity = 1;
  }
  if (source.length && source.data[source.length - 1] != '\n' && length && data[length - 1] == '\n')
    data[--length] = 0;
  if (sequel_lexed_dialect(lexed) == SEQUEL_DUCKDB && settings->preserve_comments && settings->preserve_literals && strstr(source.data, "':")) {
    const char *source_key = source.data;
    char *formatted_key = data;
    while ((source_key = strstr(source_key, "':")) != NULL && (formatted_key = strstr(formatted_key, "':")) != NULL) {
      if (source_key[2] != ' ' && source_key[2] != '\t' && source_key[2] != '\n' && formatted_key[2] == ' ') {
        memmove(formatted_key + 2, formatted_key + 3, length - (size_t)(formatted_key - data) - 2);
        --length;
      } else {
        formatted_key += 2;
      }
      source_key += 2;
    }
  }
  free(query_depth_stack);
  free(between_stack);
  free(window_depth_stack);
  free(within_group_depth_stack);
  free(case_fn_depth_stack);
  free(wrap_stack);
  free(clause_stack);
  sequel_text_result_free(out);
  *out = (sequel_text_result_t){data, length, capacity, settings->mode};
  return SEQUEL_OK;
#undef APPEND_LINE_START
invalid:
  line_status = SEQUEL_ERR_INVALID_ARGUMENT;
  goto line_error;
no_memory:
  line_status = SEQUEL_ERR_NOMEM;
line_error:
  free(query_depth_stack);
  free(between_stack);
  free(window_depth_stack);
  free(within_group_depth_stack);
  free(case_fn_depth_stack);
  free(wrap_stack);
  free(clause_stack);
  free(data);
  return line_status;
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
