/** @file
 * @brief Test-only indentation string macros matching the formatter configuration.
 */
#pragma once

#include <sequel/formatter.h>

/** Single indentation unit emitted by the formatter. */
#ifndef SQL_INDENT
#if SEQUEL_FORMAT_INDENT_STYLE_TABS
#if SEQUEL_FORMAT_INDENT_SIZE == 1
#define SQL_INDENT "\t"
#elif SEQUEL_FORMAT_INDENT_SIZE == 2
#define SQL_INDENT "\t\t"
#elif SEQUEL_FORMAT_INDENT_SIZE == 3
#define SQL_INDENT "\t\t\t"
#elif SEQUEL_FORMAT_INDENT_SIZE == 4
#define SQL_INDENT "\t\t\t\t"
#else
#error "Unsupported SEQUEL_FORMAT_INDENT_SIZE for tabs (expected 1..4)"
#endif
#elif SEQUEL_FORMAT_INDENT_SIZE == 1
#define SQL_INDENT " "
#elif SEQUEL_FORMAT_INDENT_SIZE == 2
#define SQL_INDENT "  "
#elif SEQUEL_FORMAT_INDENT_SIZE == 4
#define SQL_INDENT "    "
#elif SEQUEL_FORMAT_INDENT_SIZE == 8
#define SQL_INDENT "        "
#else
#error "Unsupported SEQUEL_FORMAT_INDENT_SIZE for spaces (expected 1, 2, 4, or 8)"
#endif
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
