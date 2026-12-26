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
  if (indent > 0) {
    if (indent > SIZE_MAX / (size_t)SEQUEL_FORMAT_INDENT_SIZE)
      return 0;
    size_t total = indent * (size_t)SEQUEL_FORMAT_INDENT_SIZE;
    char ch = SEQUEL_FORMAT_INDENT_STYLE_TABS ? '\t' : ' ';
    char stack_buf[256];
    char *buf = total <= sizeof(stack_buf) ? stack_buf : malloc(total);
    if (!buf)
      return 0;
    memset(buf, ch, total);
    int ok = sequel_format_append_text(data, length, capacity, buf, total);
    if (buf != stack_buf)
      free(buf);
    if (!ok)
      return 0;
  }
  return 1;
}
