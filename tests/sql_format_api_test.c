#include <sequel.h>
#include "sql_indent.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                                                                                                                                    \
  do {                                                                                                                                                                                                 \
    if (!(expr)) {                                                                                                                                                                                     \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #expr);                                                                                                                                        \
      return 1;                                                                                                                                                                                        \
    }                                                                                                                                                                                                  \
  } while (0)

int main(void) {
  const char *sql = "SELECT a,b FROM t WHERE id=$1; -- trailing  ";
  char out[256] = "old";
  size_t length = 999;
  CHECK(sequel_format(NULL, SEQUEL_POSTGRESQL, out, sizeof(out), &length) == SEQUEL_ERR_NULL);
  CHECK(!*out);
  CHECK(sequel_format(sql, SEQUEL_POSTGRESQL, out, sizeof(out), NULL) == SEQUEL_ERR_NULL);
  CHECK(sequel_format(sql, (sequel_dialect_t)-1, out, sizeof(out), &length) == SEQUEL_ERR_INVALID_ARGUMENT);
  CHECK(sequel_format(sql, SEQUEL_POSTGRESQL, NULL, 1, &length) == SEQUEL_ERR_INVALID_ARGUMENT);
  CHECK(sequel_format(sql, SEQUEL_POSTGRESQL, out, 0, &length) == SEQUEL_ERR_INVALID_ARGUMENT);
  CHECK(sequel_format(sql, SEQUEL_POSTGRESQL, NULL, 0, &length) == SEQUEL_OK);
  size_t required = length;
  CHECK(required > strlen(sql));
  CHECK(sequel_format(sql, SEQUEL_POSTGRESQL, out, required, &length) == SEQUEL_ERR_OVERFLOW);
  CHECK(!*out && length == required);
  CHECK(sequel_format(sql, SEQUEL_POSTGRESQL, out, required + 1, &length) == SEQUEL_OK);
  CHECK(length == strlen(out) && length == required);
  CHECK(strstr(out, "$1") && strstr(out, "-- trailing  "));
  CHECK(sequel_format("SELECT \xff", SEQUEL_POSTGRESQL, out, sizeof(out), &length) == SEQUEL_ERR_INVALID_ARGUMENT);
  CHECK(!*out);
  CHECK(sequel_format("", SEQUEL_POSTGRESQL, out, 1, &length) == SEQUEL_OK && length == 0 && !*out);
  char nested[512] = "SELECT ";
  size_t used = strlen(nested);
  for (int i = 0; i < 40; ++i) {
    memcpy(nested + used, "(SELECT ", 8);
    used += 8;
  }
  nested[used++] = '1';
  for (int i = 0; i < 40; ++i)
    nested[used++] = ')';
  nested[used] = 0;
  CHECK(sequel_format(nested, SEQUEL_POSTGRESQL, NULL, 0, &length) == SEQUEL_OK);
  CHECK(length > strlen(nested) * 8 + 1024);
  required = length;
  CHECK(sequel_format(nested, SEQUEL_POSTGRESQL, out, sizeof(out), &length) == SEQUEL_ERR_OVERFLOW);
  CHECK(!*out && length == required);
  char *expanded = malloc(required + 1);
  CHECK(expanded);
  CHECK(sequel_format(nested, SEQUEL_POSTGRESQL, expanded, required + 1, &length) == SEQUEL_OK);
  CHECK(strlen(expanded) == required);
  CHECK(sequel_format(expanded, SEQUEL_POSTGRESQL, NULL, 0, &length) == SEQUEL_OK);
  CHECK(length == required);
  free(expanded);

  /* Nested parenthesized WHERE condition + concat chain wrapping. */
  const char *search_sql = "SELECT 1 FROM ranked WHERE (:search::text = '' AND rank IS NOT NULL) "
                           "OR (:search::text <> '' AND ((position('#' IN :search::text) = 0 "
                           "AND strpos(lower(display_name), lower(:search::text)) > 0) "
                           "OR lower(display_name || '#' || lpad(public_tag::text, greatest(6, length(public_tag::text)), '0')) = lower(:search::text)))";
  const char *search_expected = "SELECT 1\n"
                                "FROM ranked\n"
                                "WHERE\n" SQL_INDENT "(:search::text = '' AND rank IS NOT NULL)\n" SQL_INDENT "OR (\n" SQL_INDENT2 ":search::text <> ''\n" SQL_INDENT2 "AND (\n" SQL_INDENT3
                                "(\n" SQL_INDENT4 "position('#' IN :search::text) = 0\n" SQL_INDENT4 "AND strpos(lower(display_name), lower(:search::text)) > 0\n" SQL_INDENT3 ")\n" SQL_INDENT3
                                "OR lower(\n" SQL_INDENT4 "display_name\n" SQL_INDENT4 "|| '#'\n" SQL_INDENT4 "|| lpad(public_tag::text, greatest(6, length(public_tag::text)), '0')\n" SQL_INDENT3
                                ") = lower(:search::text)\n" SQL_INDENT2 ")\n" SQL_INDENT ")";
  char wrapped[1024];
  CHECK(sequel_format(search_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(length == strlen(search_expected) && strcmp(wrapped, search_expected) == 0);
  /* Idempotency check. */
  char wrapped_twice[1024];
  CHECK(sequel_format(wrapped, SEQUEL_POSTGRESQL, wrapped_twice, sizeof(wrapped_twice), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, wrapped_twice) == 0);

  /* Short parenthesized conditions stay compact. */
  const char *short_sql = "SELECT 1 FROM t WHERE (a = 1 AND b = 2) OR (c = 3 AND d = 4)";
  const char *short_expected = "SELECT 1\n"
                               "FROM t\n"
                               "WHERE\n" SQL_INDENT "(a = 1 AND b = 2)\n" SQL_INDENT "OR (c = 3 AND d = 4)";
  CHECK(sequel_format(short_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, short_expected) == 0);

  /* Long single-expression SELECT overflows to the next indented line. */
  const char *long_select_sql = "SELECT coalesce(very_long_column_name_one, very_long_column_name_two, very_long_column_name_three) AS result_value FROM t";
  CHECK(sequel_format(long_select_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strncmp(wrapped, "SELECT\n" SQL_INDENT, strlen("SELECT\n" SQL_INDENT)) == 0);

  /* Indentation width counts toward the 80-column limit:
   * 80-char SELECT stays inline at indent 0 (col 80), wraps at indent 2 (col 84). */
  const char *edge_select_sql = "SELECT coalesce(alpha_beta_gamma_delta_eps_zeta_eta_theta_iota_kappa_ab, 1) AS x";
  CHECK(strlen(edge_select_sql) == 80);
  CHECK(sequel_format(edge_select_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strncmp(wrapped, "SELECT coalesce(", 16) == 0);
  const char *nested_edge_sql = "SELECT 1 FROM t WHERE EXISTS (SELECT 1 FROM u WHERE EXISTS ("
                                "SELECT coalesce(alpha_beta_gamma_delta_eps_zeta_eta_theta_iota_kappa_ab, 1) AS x))";
  CHECK(sequel_format(nested_edge_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strstr(wrapped, "SELECT\n" SQL_INDENT3 "coalesce(") != NULL);

  /* Window specifications (OVER (...)) expand across multiple lines, so SELECT must break onto its own line;
   * named window references (OVER w) stay inline when within the 80-column limit. */
  const char *window_select_sql = "SELECT SUM(amount) OVER (PARTITION BY team,region ORDER BY created_at DESC,id) FROM sales";
  const char *window_select_expected = "SELECT\n" SQL_INDENT "SUM(amount) OVER (\n" SQL_INDENT2 "PARTITION BY team, region\n" SQL_INDENT2 "ORDER BY created_at DESC, id\n" SQL_INDENT ")\n"
                                       "FROM sales";
  CHECK(sequel_format(window_select_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(length == strlen(window_select_expected) && strcmp(wrapped, window_select_expected) == 0);
  CHECK(sequel_format(wrapped, SEQUEL_POSTGRESQL, wrapped_twice, sizeof(wrapped_twice), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, wrapped_twice) == 0);

  const char *named_window_sql = "SELECT SUM(amount) OVER w FROM sales";
  const char *named_window_expected = "SELECT SUM(amount) OVER w\nFROM sales";
  CHECK(sequel_format(named_window_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, named_window_expected) == 0);

  /* Compact unspaced operators inside parenthesized WHERE groups count normalized spacing
   * toward the 80-column wrap limit so pass 1 and pass 2 agree (idempotency). */
  const char *compact_where_sql = "SELECT id FROM p WHERE p.a = 1 AND (p.effective_to IS NULL OR p.effective_to>sqlc.arg(at_time)::timestamptz)";
  const char *compact_where_expected =
      "SELECT id\n"
      "FROM p\n"
      "WHERE\n" SQL_INDENT "p.a = 1\n" SQL_INDENT "AND (\n" SQL_INDENT2 "p.effective_to IS NULL\n" SQL_INDENT2 "OR p.effective_to > sqlc.arg(at_time)::timestamptz\n" SQL_INDENT ")";
  CHECK(sequel_format(compact_where_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, compact_where_expected) == 0);
  CHECK(sequel_format(wrapped, SEQUEL_POSTGRESQL, wrapped_twice, sizeof(wrapped_twice), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, wrapped_twice) == 0);

  /* Over-spaced SELECT expressions that normalize to <= 80 columns stay inline on pass 1. */
  const char *overspaced_select_sql = "SELECT coalesce ( alpha_beta_gamma_delta_eps_zeta_eta_theta_iota_kappa_ab , 1 ) AS x";
  CHECK(strlen(overspaced_select_sql) > 80);
  CHECK(sequel_format(overspaced_select_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, edge_select_sql) == 0);
  CHECK(sequel_format(wrapped, SEQUEL_POSTGRESQL, wrapped_twice, sizeof(wrapped_twice), &length) == SEQUEL_OK);
  CHECK(strcmp(wrapped, wrapped_twice) == 0);

  /* Verify compile-time indent defaults/macros match formatted output. */
  const char *indent_sql = "SELECT a, b FROM t";
  CHECK(sequel_format(indent_sql, SEQUEL_POSTGRESQL, wrapped, sizeof(wrapped), &length) == SEQUEL_OK);
  CHECK(SQL_INDENT_LEN == SEQUEL_FORMAT_INDENT_SIZE);
#if SEQUEL_FORMAT_INDENT_STYLE_TABS
  CHECK(strcmp(SEQUEL_FORMAT_INDENT_STYLE, "tabs") == 0);
  CHECK(strcmp(wrapped, "SELECT\n" SQL_INDENT "a,\n" SQL_INDENT "b\nFROM t") == 0);
#else
  CHECK(strcmp(SEQUEL_FORMAT_INDENT_STYLE, "spaces") == 0);
  CHECK(SEQUEL_FORMAT_INDENT_SIZE > 0);
  CHECK(strcmp(wrapped, "SELECT\n" SQL_INDENT "a,\n" SQL_INDENT "b\nFROM t") == 0);
#endif

  /* SEQUEL_FORMAT_DEPTH_MAX boundary via sequel_format_tokens: exact succeeds, +1 fails with SEQUEL_ERR_LIMIT. */
  size_t exact_depth = (size_t)SEQUEL_FORMAT_DEPTH_MAX;
  char *at_limit = malloc(exact_depth * 2 + 2);
  CHECK(at_limit);
  memset(at_limit, '(', exact_depth);
  at_limit[exact_depth] = '1';
  memset(at_limit + exact_depth + 1, ')', exact_depth);
  at_limit[exact_depth * 2 + 1] = 0;
  sequel_source_view_t exact_view = {at_limit, exact_depth * 2 + 1};
  sequel_parse_options_t parse_opts;
  sequel_parse_options_init(&parse_opts);
  parse_opts.dialect = SEQUEL_POSTGRESQL;
  sequel_lexed_document_t *exact_lexed = NULL;
  CHECK(sequel_lex(&exact_view, &parse_opts, NULL, &exact_lexed) == SEQUEL_OK);
  sequel_text_result_t exact_result = {0};
  CHECK(sequel_format_tokens(exact_lexed, NULL, &exact_result) == SEQUEL_OK);
  CHECK(exact_result.data != NULL && exact_result.length > 0);
  sequel_text_result_free(&exact_result);
  sequel_lexed_document_free(exact_lexed);
  free(at_limit);

  size_t over_depth = (size_t)SEQUEL_FORMAT_DEPTH_MAX + 1;
  char *too_deep = malloc(over_depth * 2 + 2);
  CHECK(too_deep);
  memset(too_deep, '(', over_depth);
  too_deep[over_depth] = '1';
  memset(too_deep + over_depth + 1, ')', over_depth);
  too_deep[over_depth * 2 + 1] = 0;
  sequel_source_view_t deep_view = {too_deep, over_depth * 2 + 1};
  sequel_lexed_document_t *deep_lexed = NULL;
  CHECK(sequel_lex(&deep_view, &parse_opts, NULL, &deep_lexed) == SEQUEL_OK);
  sequel_text_result_t deep_result = {0};
  CHECK(sequel_format_tokens(deep_lexed, NULL, &deep_result) == SEQUEL_ERR_LIMIT);
  CHECK(deep_result.data == NULL && deep_result.length == 0);
  sequel_text_result_free(&deep_result);
  sequel_lexed_document_free(deep_lexed);
  free(too_deep);
  return 0;
}
