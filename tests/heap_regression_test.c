#include <sequel.h>

int main(void) {
  const struct {
    const char *sql;
    sequel_dialect_t dialect;
  } cases[] = {
      {"SELECT Y',Y/ (a:/\n-+.@\";,\nY'0\n\\?[3-+Z3\\.1Zb2:/Z[+", SEQUEL_POSTGRESQL},
      {"SELECT * FROM a SEMI JOIN b ON a.id=b.id ANTI JOIN c ON a.id=c.id", SEQUEL_DUCKDB},
      {"UPDATE users u JOIN flags f ON u.id=f.user_id SET u.active=1 WHERE f.secret='SECRET'", SEQUEL_MYSQL},
      {"SELECT true", SEQUEL_POSTGRESQL},
      {"SELECT false", SEQUEL_POSTGRESQL},
      {" (SELECT * FROM accounts WHERE token='secret' LIMIT 1) b ON a.id=b.id LIMIT $1", SEQUEL_GENERIC},
      {"SELECT * FROM a LIMIT 5, 10", SEQUEL_CLICKHOUSE},
      {"INSERT INTO tradebot_inventory_states (scope_id, symbol)\n"
       "SELECT p.scope_id, p.symbol\n"
       "FROM jsonb_to_recordset(sqlc.arg(states)::jsonb) AS p(\n"
       "  scope_id text, symbol text)\n"
       "ORDER BY p.scope_id, p.symbol\n"
       "ON CONFLICT (scope_id, symbol) DO UPDATE SET\n"
       "  replay_lineage_key = CASE WHEN EXCLUDED.replay_lineage_key <> '' THEN EXCLUDED.replay_lineage_key ELSE tradebot_inventory_states.replay_lineage_key END",
       SEQUEL_POSTGRESQL},
      {"SELECT * FROM items WHERE id IN (SELECT a FROM table_alpha JOIN table_beta USING(id) WHERE status = 'ok' LIMIT 1)", SEQUEL_POSTGRESQL},
      {"SELECT a FROM b POSITIONAL JOIN c WHERE d=1 ORDER BY e LIMIT 1", SEQUEL_DUCKDB},
      {"SELECT * FROM a JOIN (SELECT 1 FROM table_alpha_long_name_for_realloc_triggering) AS b ON a.id = b.id", SEQUEL_POSTGRESQL},
      {"SELECT * FROM a JOIN (SELECT 1 FROM table_alpha_0123456789_0123456789_0123456789_x) AS b ON a.id = b.id", SEQUEL_POSTGRESQL},
      {"EXPLAIN SELECT 1 FROM", SEQUEL_POSTGRESQL},
      {"SELECT argMax() FROM t", SEQUEL_CLICKHOUSE},
      {"SELECT (FROM t", SEQUEL_POSTGRESQL},
      {"SELECT * FROM a LIMIT (SELECT x FROM t)", SEQUEL_POSTGRESQL},
      {"SELECT 1 LIMIT ", SEQUEL_POSTGRESQL},
      {"SELECT 1; SELECT * FROM t WHERE a=1; SELECT * FROM u WHERE b=2", SEQUEL_CLICKHOUSE},
  };

  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    sequel_metadata_options_t options = {.dialect = cases[i].dialect};
    sequel_analysis_options_t analysis_options = {.dialect = cases[i].dialect, .omit_source_maps = true, .omit_bind_descriptors = true};
    for (size_t repeat = 0; repeat < 16; ++repeat) {
      sequel_metadata_t metadata = {0};
      (void)sequel_metadata(cases[i].sql, &options, &metadata);
      sequel_metadata_free(&metadata);
      sequel_analysis_t analysis = {0};
      (void)sequel_analyze(cases[i].sql, &analysis_options, &analysis);
      sequel_analysis_free(&analysis);
    }
    /* Exercise summary truncation with max_length set. */
    sequel_source_view_t source = {cases[i].sql, 0};
    while (cases[i].sql[source.length])
      ++source.length;
    sequel_parse_options_t parse_options;
    sequel_parse_options_init(&parse_options);
    parse_options.dialect = cases[i].dialect;
    parse_options.tolerant = true;
    parse_options.recover_errors = true;
    sequel_syntax_document_t *syntax = NULL;
    if (sequel_parse_sql(&source, &parse_options, NULL, &syntax) == SEQUEL_OK) {
      sequel_query_document_t *query = NULL;
      if (sequel_build_query_document(syntax, &parse_options, &query) == SEQUEL_OK) {
        sequel_summary_options_t summary_options;
        sequel_summary_options_init(&summary_options);
        summary_options.max_length = 24;
        sequel_text_result_t summary = {0};
        (void)sequel_summarize_query(query, &summary_options, &summary);
        sequel_text_result_free(&summary);
        sequel_query_document_free(query);
      }
      sequel_syntax_document_free(syntax);
    }
  }
  return 0;
}
