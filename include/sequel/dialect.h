/** @file
 * @brief Dialect descriptors, keyword tables, operators, and clauses.
 */
#pragma once
#include <sequel/api.h>

#include <stdbool.h>
#include <stddef.h>

#include <sequel/status.h>

SEQUEL_EXTERN_C_BEGIN

/** Dialect-specific lexical and syntactic rules. */
typedef enum { SEQUEL_GENERIC, SEQUEL_SQLITE, SEQUEL_POSTGRESQL, SEQUEL_DUCKDB, SEQUEL_MYSQL, SEQUEL_CLICKHOUSE } sequel_dialect_t;

typedef struct {
  const char *name;
  unsigned id;
} sequel_keyword_definition_t;

typedef struct {
  const char *text;
  unsigned precedence;
  bool right_associative;
  bool unary;
} sequel_operator_definition_t;

typedef struct {
  const char *name;
  unsigned keyword_id;
  bool repeatable;
} sequel_clause_definition_t;

/** Stable keyword identifiers shared by lexer, parser and query consumers. */
enum {
  SEQUEL_KEYWORD_SELECT = 1,
  SEQUEL_KEYWORD_INSERT = 2,
  SEQUEL_KEYWORD_UPDATE = 3,
  SEQUEL_KEYWORD_DELETE = 4,
  SEQUEL_KEYWORD_TRUE = 19,
  SEQUEL_KEYWORD_FALSE = 20,
  SEQUEL_KEYWORD_NULL = 21,
  SEQUEL_KEYWORD_EXPLAIN = 22,
  SEQUEL_KEYWORD_CREATE = 23,
  SEQUEL_KEYWORD_ALTER = 24,
  SEQUEL_KEYWORD_DROP = 25,
  SEQUEL_KEYWORD_BEGIN = 26,
  SEQUEL_KEYWORD_COMMIT = 27,
  SEQUEL_KEYWORD_ROLLBACK = 28,
  SEQUEL_KEYWORD_MERGE = 34,
  SEQUEL_KEYWORD_WITH = 5,
  SEQUEL_KEYWORD_FROM = 6,
  SEQUEL_KEYWORD_WHERE = 7,
  SEQUEL_KEYWORD_GROUP = 8,
  SEQUEL_KEYWORD_ORDER = 9,
  SEQUEL_KEYWORD_LIMIT = 11,
  SEQUEL_KEYWORD_OFFSET = 12,
  SEQUEL_KEYWORD_JOIN = 13,
  SEQUEL_KEYWORD_ON = 14,
  SEQUEL_KEYWORD_UNION = 15,
  SEQUEL_KEYWORD_HAVING = 16,
  SEQUEL_KEYWORD_RETURNING = 17,
  SEQUEL_KEYWORD_VALUES = 18,
  SEQUEL_KEYWORD_SET = 29,
  SEQUEL_KEYWORD_INTO = 30,
  SEQUEL_KEYWORD_USING = 31,
  SEQUEL_KEYWORD_WINDOW = 32,
  SEQUEL_KEYWORD_QUALIFY = 33,
  SEQUEL_KEYWORD_AND = 35,
  SEQUEL_KEYWORD_OR = 36,
  SEQUEL_KEYWORD_IN = 37,
  SEQUEL_KEYWORD_BETWEEN = 38,
  SEQUEL_KEYWORD_LIKE = 39,
  SEQUEL_KEYWORD_IS = 40,
  SEQUEL_KEYWORD_NOT = 41,
  SEQUEL_KEYWORD_CASE = 42,
  SEQUEL_KEYWORD_WHEN = 43,
  SEQUEL_KEYWORD_THEN = 44,
  SEQUEL_KEYWORD_ELSE = 45,
  SEQUEL_KEYWORD_END = 46,
  SEQUEL_KEYWORD_CAST = 47,
  SEQUEL_KEYWORD_EXISTS = 48,
  SEQUEL_KEYWORD_OVER = 49,
  SEQUEL_KEYWORD_AS = 50,
  SEQUEL_KEYWORD_PREWHERE = 51
};

typedef struct {
  sequel_dialect_t id;
  const char *name;
  bool supports_nested_block_comments;
  bool supports_dollar_quoted_strings;
  bool supports_backtick_identifiers;
  bool supports_bracket_identifiers;
  bool supports_named_parameters;
  bool supports_numbered_parameters;
  bool supports_typed_parameters;
  const sequel_keyword_definition_t *keywords;
  size_t keyword_count;
  const sequel_operator_definition_t *operators;
  size_t operator_count;
  const sequel_clause_definition_t *clauses;
  size_t clause_count;
} sequel_dialect_definition_t;

/**
 * @brief Dialect definition.
 * @param dialect Argument supplied by the caller.
 */
SEQUEL_API const sequel_dialect_definition_t *sequel_dialect_definition(sequel_dialect_t dialect);
/**
 * @brief Dialect name.
 * @param dialect Argument supplied by the caller.
 */
SEQUEL_API const char *sequel_dialect_name(sequel_dialect_t dialect);
/**
 * @brief Dialect keyword id.
 * @param dialect Argument supplied by the caller.
 * @param text Argument supplied by the caller.
 * @param length Argument supplied by the caller.
 */
SEQUEL_API unsigned sequel_dialect_keyword_id(sequel_dialect_t dialect, const char *text, size_t length);
/**
 * @brief Dialect operator.
 * @param dialect Argument supplied by the caller.
 * @param text Argument supplied by the caller.
 * @param length Argument supplied by the caller.
 */
SEQUEL_API const sequel_operator_definition_t *sequel_dialect_operator(sequel_dialect_t dialect, const char *text, size_t length);
/**
 * @brief Dialect clause.
 * @param dialect Argument supplied by the caller.
 * @param keyword_id Argument supplied by the caller.
 */
SEQUEL_API const sequel_clause_definition_t *sequel_dialect_clause(sequel_dialect_t dialect, unsigned keyword_id);

SEQUEL_EXTERN_C_END
