/** @file
 * @brief Lexical-preserving and syntax-aware SQL formatting APIs.
 */
#pragma once
#include <sequel/api.h>

#include <stddef.h>
#include <stdbool.h>

#include <sequel/parser.h>
#include <sequel/status.h>

/** Single indentation unit emitted by the formatter (2 spaces). */
#ifndef SQL_INDENT
#define SQL_INDENT "  "
#endif
#define SQL_INDENT_LEN (sizeof(SQL_INDENT) - 1)
#define SQL_INDENT2 SQL_INDENT SQL_INDENT
#define SQL_INDENT3 SQL_INDENT2 SQL_INDENT
#define SQL_INDENT4 SQL_INDENT3 SQL_INDENT
#define SQL_INDENT5 SQL_INDENT4 SQL_INDENT
#define SQL_INDENT6 SQL_INDENT5 SQL_INDENT
#define SQL_INDENT7 SQL_INDENT6 SQL_INDENT
#define SQL_INDENT8 SQL_INDENT7 SQL_INDENT
#define SQL_INDENT9 SQL_INDENT8 SQL_INDENT
#define SQL_INDENT10 SQL_INDENT9 SQL_INDENT
#define SQL_INDENT11 SQL_INDENT10 SQL_INDENT
#define SQL_INDENT12 SQL_INDENT11 SQL_INDENT
#define SQL_INDENT13 SQL_INDENT12 SQL_INDENT
#define SQL_INDENT14 SQL_INDENT13 SQL_INDENT
#define SQL_INDENT15 SQL_INDENT14 SQL_INDENT
#define SQL_INDENT16 SQL_INDENT15 SQL_INDENT

SEQUEL_EXTERN_C_BEGIN

/** @brief Selects the formatter's preservation and recovery strategy. */
typedef enum { SEQUEL_FORMAT_LEXICAL = 0, SEQUEL_FORMAT_SYNTAX_AWARE, SEQUEL_FORMAT_RECOVERED } sequel_format_mode_t;

typedef struct {
  sequel_format_mode_t mode;
  bool preserve_comments;
  bool preserve_literals;
} sequel_format_options_t;

typedef struct {
  char *data;
  size_t length;
  size_t capacity;
  sequel_format_mode_t mode;
} sequel_text_result_t;

/**
 * @brief Initializes formatting options with library defaults.
 * @param[out] options Options to initialize.
 */
SEQUEL_API void sequel_format_options_init(sequel_format_options_t *options);

/** @brief Releases text owned by a formatting result. */
SEQUEL_API void sequel_text_result_free(sequel_text_result_t *result);

/** @brief Formats a lossless lexical document. */
SEQUEL_API sequel_status_t sequel_format_tokens(const sequel_lexed_document_t *lexed, const sequel_format_options_t *options, sequel_text_result_t *out);

/** @brief Formats a recovered syntax document. */
SEQUEL_API sequel_status_t sequel_format_syntax(const sequel_syntax_document_t *syntax, const sequel_format_options_t *options, sequel_text_result_t *out);

SEQUEL_EXTERN_C_END
