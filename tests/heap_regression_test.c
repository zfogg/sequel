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
  }
  return 0;
}
