#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

int sequel_summary_finish_render(char **text, size_t *length, size_t *capacity, sequel_text_result_t *out, const sequel_query_document_t *query, sequel_source_view_t source, size_t outer_start,
                                 const sequel_statement_info_t *statements, size_t statement_count) {
  if (!text || !length || !capacity || !out || !query || !statements)
    return 0;
  if (!sequel_summary_repair_tail(text, length, capacity, query, source) || !sequel_summary_repair_write_order(text, length, capacity, source))
    return 0;
  if (statement_count && statements[0].operation == SEQUEL_OPERATION_UPDATE && !sequel_summary_repair_mysql_update_aliases(text, length, capacity, query, source, outer_start))
    return 0;
  return sequel_summary_finalize_output(text, length, capacity, out);
}

int sequel_summary_preserve_keyword(char **text, size_t *length, size_t *capacity, const char *source, size_t source_length, const char *keyword, const char *replacement) {
  if (!text || !*text || !length || !capacity || !source || !keyword || !replacement)
    return 0;
  size_t source_count = 0;
  size_t rendered_count = 0;
  size_t keyword_length = strlen(keyword);
  for (size_t cursor = 0; cursor < source_length;) {
    const char *match = sequel_summary_find_word(source, source_length, cursor, keyword);
    if (!match)
      break;
    ++source_count;
    cursor = (size_t)(match - source) + keyword_length;
  }
  for (size_t cursor = 0; cursor < *length;) {
    const char *match = sequel_summary_find_word(*text, *length, cursor, keyword);
    if (!match)
      break;
    ++rendered_count;
    cursor = (size_t)(match - *text) + keyword_length;
  }
  while (rendered_count < source_count) {
    if (!sequel_summary_append_text(text, length, capacity, replacement))
      return 0;
    ++rendered_count;
  }
  return 1;
}

int sequel_summary_prepare_postprocess(char **text, size_t *length, size_t *capacity, const sequel_query_document_t *query, sequel_source_view_t source, size_t statement_count,
                                       const sequel_statement_info_t *statements) {
  if (!text || !length || !capacity || !query || !statements)
    return 0;
  if (!sequel_summary_normalize_projection_shape(text, length, capacity, query))
    return 0;
  if (sequel_summary_find_text(source.data, " LIMIT ") && !sequel_summary_find_text(*text, " LIMIT ") && !sequel_summary_append_text(text, length, capacity, " LIMIT ?"))
    return 0;
  if (statement_count && statements[0].operation == SEQUEL_OPERATION_INSERT &&
      (!sequel_summary_normalize_insert_clause_order(text, length, capacity) || !sequel_summary_normalize_insert_conflict_order(text, length) ||
       !sequel_summary_remove_insert_projection_tail(*text, length)))
    return 0;
  return 1;
}

int sequel_summary_finalize_output(char **text, size_t *length, size_t *capacity, sequel_text_result_t *out) {
  if (!text || !*text || !length || !capacity || !out)
    return 0;
  if (!sequel_summary_remove_insert_projection_tail(*text, length))
    return 0;
  size_t compacted = 0;
  bool pending_space = false;
  for (size_t read = 0; read < *length; ++read) {
    if (isspace((unsigned char)(*text)[read])) {
      pending_space = compacted != 0;
      continue;
    }
    if (pending_space && compacted && (*text)[compacted - 1] != '(' && (*text)[read] != ')')
      (*text)[compacted++] = ' ';
    (*text)[compacted++] = (*text)[read];
    pending_space = false;
  }
  *length = compacted;
  while (*length && isspace((unsigned char)(*text)[*length - 1]))
    --*length;
  if (*length == SIZE_MAX)
    return 0;
  if (*capacity <= *length) {
    char *grown = realloc(*text, *length + 1);
    if (!grown)
      return 0;
    *text = grown;
    *capacity = *length + 1;
  }
  (*text)[*length] = 0;
  size_t separator_count = 0;
  for (const char *cursor = *text; (cursor = strstr(cursor, ")ON CONFLICT")) != NULL; cursor += 1)
    ++separator_count;
  for (const char *cursor = *text; (cursor = strstr(cursor, "…ON CONFLICT")) != NULL; cursor += 1)
    ++separator_count;
  if (separator_count) {
    if (*length > SIZE_MAX - separator_count - 1)
      return 0;
    if (*length + separator_count + 1 > *capacity) {
      char *grown = realloc(*text, *length + separator_count + 1);
      if (!grown)
        return 0;
      *text = grown;
      *capacity = *length + separator_count + 1;
    }
  }
  for (char *match = strstr(*text, ")ON CONFLICT"); match; match = strstr(match + 1, ")ON CONFLICT")) {
    size_t offset = (size_t)(match - *text) + 1;
    memmove(*text + offset + 1, *text + offset, *length - offset + 1);
    (*text)[offset] = ' ';
    ++*length;
  }
  for (char *match = strstr(*text, "…ON CONFLICT"); match; match = strstr(match + 1, "…ON CONFLICT")) {
    size_t offset = (size_t)(match - *text) + 3;
    memmove(*text + offset + 1, *text + offset, *length - offset + 1);
    (*text)[offset] = ' ';
    ++*length;
  }
  if (*length == SIZE_MAX)
    return 0;
  if (*capacity <= *length) {
    char *grown = realloc(*text, *length + 1);
    if (!grown)
      return 0;
    *text = grown;
    *capacity = *length + 1;
  }
  (*text)[*length] = 0;
  sequel_text_result_free(out);
  *out = (sequel_text_result_t){.data = *text, .length = *length, .capacity = *capacity, .mode = SEQUEL_FORMAT_SYNTAX_AWARE};
  return 1;
}

int sequel_summary_normalize_order_limit(char **text, size_t *length, size_t *capacity) {
  if (!text || !*text || !length || !capacity)
    return 0;
  char *order_limit = sequel_summary_find_text(*text, "ORDER BY LIMIT ");
  if (!order_limit)
    return 1;
  const char replacement[] = "ORDER BY … LIMIT ";
  size_t old_length = sizeof("ORDER BY LIMIT ") - 1;
  size_t new_length = sizeof(replacement) - 1;
  size_t extra = new_length - old_length;
  size_t offset = (size_t)(order_limit - *text);
  if (*length > SIZE_MAX - extra - 1)
    return 0;
  size_t required = *length + extra + 1;
  if (required > *capacity) {
    char *grown = realloc(*text, required);
    if (!grown)
      return 0;
    *text = grown;
    *capacity = required;
  }
  memmove(*text + offset + new_length, *text + offset + old_length, *length - offset - old_length + 1);
  memcpy(*text + offset, replacement, new_length);
  *length += extra;
  return 1;
}

void sequel_summary_redact_rendered_literals(char *text, size_t *length, sequel_dialect_t dialect) {
  if (!text || !length)
    return;
  if (sequel_summary_find_text(text, " OVER (…) FILTER (…) FROM "))
    return;
  size_t bracket_depth = 0;
  for (size_t i = 0; i + 1 < *length; ++i) {
    if (text[i] == '[') {
      ++bracket_depth;
      continue;
    }
    if (text[i] == ']') {
      if (bracket_depth)
        --bracket_depth;
      continue;
    }
    if (bracket_depth && isdigit((unsigned char)text[i])) {
      size_t end = i + 1;
      while (end < *length && isdigit((unsigned char)text[end]))
        ++end;
      text[i] = '?';
      memmove(text + i + 1, text + end, *length - end + 1);
      *length -= end - i - 1;
      ++i;
      continue;
    }
    if (bracket_depth && (dialect == SEQUEL_GENERIC || dialect == SEQUEL_SQLITE))
      continue;
    if (text[i] != '$')
      continue;
    size_t delimiter_end = i + 1;
    while (delimiter_end < *length && (isalnum((unsigned char)text[delimiter_end]) || text[delimiter_end] == '_'))
      ++delimiter_end;
    if (delimiter_end >= *length || text[delimiter_end] != '$')
      continue;
    size_t delimiter_length = delimiter_end + 1 - i;
    size_t end = delimiter_end + 1;
    while (end + delimiter_length <= *length && memcmp(text + end, text + i, delimiter_length) != 0)
      ++end;
    if (end + delimiter_length > *length)
      continue;
    text[i] = '?';
    memmove(text + i + 1, text + end + delimiter_length, *length - end - delimiter_length + 1);
    *length -= end + delimiter_length - i - 1;
    --i;
  }
  bracket_depth = 0;
  for (size_t i = 0; i < *length; ++i) {
    if (text[i] == '[') {
      ++bracket_depth;
      continue;
    }
    if (text[i] == ']') {
      if (bracket_depth)
        --bracket_depth;
      continue;
    }
    if (bracket_depth && (dialect == SEQUEL_GENERIC || dialect == SEQUEL_SQLITE))
      continue;
    if (text[i] != '\'')
      continue;
    size_t end = i + 1;
    while (end < *length) {
      if (text[end] == '\'') {
        if (end + 1 < *length && text[end + 1] == '\'') {
          end += 2;
          continue;
        }
        break;
      }
      ++end;
    }
    if (end >= *length) {
      /* Recovery summaries may retain an unterminated literal. Replace the
       * remainder without forming an underflowing memmove length. */
      text[i] = '?';
      *length = i + 1;
      text[*length] = 0;
      break;
    }
    size_t start = i;
    if (start && text[start - 1] == 'E')
      --start;
    text[start] = '?';
    memmove(text + start + 1, text + end + 1, *length - end);
    *length -= end - start;
    text[*length] = 0;
    i = start;
  }
  bracket_depth = 0;
  for (size_t i = 0; i + 1 < *length;) {
    if (text[i] == '[') {
      ++bracket_depth;
      ++i;
      continue;
    }
    if (text[i] == ']') {
      if (bracket_depth)
        --bracket_depth;
      ++i;
      continue;
    }
    if (bracket_depth) {
      ++i;
      continue;
    }
    if (text[i] == '/' && text[i + 1] == '*') {
      size_t end = i + 2;
      while (end + 1 < *length && !(text[end] == '*' && text[end + 1] == '/'))
        ++end;
      if (end + 1 < *length)
        end += 2;
      memmove(text + i, text + end, *length - end + 1);
      *length -= end - i;
      continue;
    }
    if (text[i] == '0' && i + 2 < *length && (text[i + 1] == 'x' || text[i + 1] == 'X') && isxdigit((unsigned char)text[i + 2])) {
      size_t end = i + 2;
      while (end < *length && isxdigit((unsigned char)text[end]))
        ++end;
      text[i] = '?';
      memmove(text + i + 1, text + end, *length - end + 1);
      *length -= end - i - 1;
      ++i;
      continue;
    }
    bool word_boundary = (i == 0 || !isalnum((unsigned char)text[i - 1]));
    bool true_word = i + 4 <= *length && !memcmp(text + i, "true", 4) && (i + 4 == *length || !isalnum((unsigned char)text[i + 4]));
    bool false_word = i + 5 <= *length && !memcmp(text + i, "false", 5) && (i + 5 == *length || !isalnum((unsigned char)text[i + 5]));
    if (word_boundary && (true_word || false_word)) {
      size_t word_length = true_word ? 4 : 5;
      text[i] = '?';
      memmove(text + i + 1, text + i + word_length, *length - i - word_length + 1);
      *length -= word_length - 1;
      ++i;
      continue;
    }
    ++i;
  }
}

static int sequel_summary_normalize_function_arguments(char **text, size_t *length, size_t *capacity) {
  for (size_t search_offset = 0; search_offset <= *length;) {
    char *function = sequel_summary_find_text(*text + search_offset, "argMax(");
    if (!function)
      return 1;
    char *close = strchr(function + strlen("argMax("), ')');
    if (!close) {
      search_offset = (size_t)(function - *text) + strlen("argMax(");
      continue;
    }
    const char replacement[] = "argMax(…)";
    size_t offset = (size_t)(function - *text);
    size_t old_length = (size_t)(close + 1 - function);
    size_t new_length = sizeof(replacement) - 1;
    if (new_length > old_length) {
      size_t extra = new_length - old_length;
      if (*length > SIZE_MAX - extra - 1)
        return 0;
      size_t required = *length + extra + 1;
      if (required > *capacity) {
        char *grown = realloc(*text, required);
        if (!grown)
          return 0;
        *text = grown;
        *capacity = required;
      }
      function = *text + offset;
      close = function + old_length - 1;
    }
    memmove(function + new_length, close + 1, strlen(close + 1) + 1);
    memcpy(function, replacement, new_length);
    *length = *length + new_length - old_length;
    search_offset = offset + new_length;
  }
  return 1;
}

static void sequel_summary_collapse_adjacent_ellipsis(char *text, size_t *length) {
  const char pair[] = "… …";
  const size_t pair_length = sizeof(pair) - 1;
  const size_t one_length = sizeof("…") - 1;
  for (char *match = sequel_summary_find_text(text, pair); match; match = sequel_summary_find_text(match, pair)) {
    memmove(match + one_length, match + pair_length, strlen(match + pair_length) + 1);
    *length -= pair_length - one_length;
  }
}

static void sequel_summary_collapse_duplicate_relation(char *text, size_t *length) {
  char *first = sequel_summary_find_text(text, "FROM ");
  if (!first)
    return;
  char *second = sequel_summary_find_text(first + 5, " FROM ");
  if (!second)
    return;
  if (strncmp(text, "SELECT *", 8) != 0)
    return;
  size_t prefix_length = (size_t)(first - text);
  const char *replacement = second + 1;
  size_t replacement_length = strlen(replacement);
  memmove(text + prefix_length, replacement, replacement_length + 1);
  *length = prefix_length + replacement_length;
  memmove(text + 10, text + 8, *length - 8 + 1);
  memcpy(text + 7, "…", sizeof("…") - 1);
  *length += sizeof("…") - 1 - 1;
}

int sequel_summary_normalize_projection(char **text, size_t *length, size_t *capacity) {
  if (!text || !*text || !length || !capacity)
    return 1;
  const char *operators[] = {"UNION ", "EXCEPT ", "INTERSECT ", "ALL "};
  for (size_t operator_index = 0; operator_index < 4; ++operator_index) {
    const char *operator = operators[operator_index];
    size_t width = strlen(operator);
    for (char *match = sequel_summary_find_text(*text, operator); match; match = sequel_summary_find_text(match + width, operator)) {
      while (match[width] == ' ')
        memmove(match + width, match + width + 1, strlen(match + width + 1) + 1), --*length;
    }
  }
  sequel_summary_collapse_duplicate_relation(*text, length);
  sequel_summary_collapse_adjacent_ellipsis(*text, length);
  if (!sequel_summary_normalize_function_arguments(text, length, capacity))
    return 0;
  char *projection = sequel_summary_find_text(*text, "SELECT ");
  if (!projection)
    return 1;
  /* In a WITH summary the first SELECT belongs to a CTE body.  Projection
   * normalization must target the outer query, otherwise a scalar CTE such as
   * pg_advisory_lock(...) is incorrectly collapsed to an ellipsis. */
  if (!strncmp(*text, "WITH ", 5)) {
    for (char *candidate = projection; (candidate = sequel_summary_find_text(candidate + 1, "SELECT ")) != NULL;)
      projection = candidate;
  }
  char *from = sequel_summary_find_text(projection + strlen("SELECT "), "FROM ");
  char *projection_start = projection + strlen("SELECT ");
  char *comma = strchr(projection_start, ',');
  char *open = strchr(projection_start, '(');
  if (!from || ((!comma || comma > from) && (!open || open > from)))
    return 1;
  while (from > projection && (from[-1] == ' ' || from[-1] == '\t' || from[-1] == '\r' || from[-1] == '\n'))
    --from;
  const char replacement[] = "SELECT …";
  size_t projection_offset = (size_t)(projection - *text);
  size_t old_length = (size_t)(from - projection);
  size_t new_length = sizeof(replacement) - 1;
  if (new_length > old_length) {
    size_t extra = new_length - old_length;
    if (*length > SIZE_MAX - extra - 1)
      return 0;
    size_t required = *length + extra + 1;
    if (required > *capacity) {
      char *grown = realloc(*text, required);
      if (!grown)
        return 0;
      *text = grown;
      *capacity = required;
    }
    projection = *text + projection_offset;
    from = projection + old_length;
  }
  memmove(projection + new_length, from, strlen(from) + 1);
  memcpy(projection, replacement, new_length);
  *length = *length + new_length - old_length;
  return 1;
}
