#include <stdlib.h>
#include <string.h>

#include <stdint.h>

#include <sequel/formatter.h>

#include "format_buffer.h"

int sequel_format_append_text(char **data, size_t *length, size_t *capacity, const char *text, size_t amount) {
  if (amount > SIZE_MAX - *length - 1)
    return 0;
  size_t required = *length + amount + 1;
  if (required > *capacity) {
    size_t next = *capacity ? *capacity : 64;
    while (next < required) {
      if (next > SIZE_MAX / 2)
        return 0;
      next *= 2;
    }
    char *grown = realloc(*data, next);
    if (!grown)
      return 0;
    *data = grown;
    *capacity = next;
  }
  memcpy(*data + *length, text, amount);
  *length += amount;
  (*data)[*length] = 0;
  return 1;
}

int sequel_format_append_space(char **data, size_t *length, size_t *capacity) {
  return !*length || (*data)[*length - 1] == ' ' || (*data)[*length - 1] == '\t' || (*data)[*length - 1] == '\n' || sequel_format_append_text(data, length, capacity, " ", 1);
}

int sequel_format_append_line_start(char **data, size_t *length, size_t *capacity, size_t indent) {
  while (*length && ((*data)[*length - 1] == ' ' || (*data)[*length - 1] == '\t'))
    --*length;
  if (*length && (*data)[*length - 1] != '\n' && !sequel_format_append_text(data, length, capacity, "\n", 1))
    return 0;
  for (size_t i = 0; i < indent; ++i) {
#if SEQUEL_SQL_FORMAT_INDENT_STYLE_TABS
    if (!sequel_format_append_text(data, length, capacity, "\t", 1))
      return 0;
#else
    for (size_t s = 0; s < (size_t)SEQUEL_SQL_FORMAT_INDENT_SIZE; ++s)
      if (!sequel_format_append_text(data, length, capacity, " ", 1))
        return 0;
#endif
  }
  return 1;
}
