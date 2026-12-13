#include <sequel/analysis.h>
#include <sequel/binds.h>
#include <sequel/diagnostics.h>
#include <sequel/dialect.h>
#include <sequel/fingerprint.h>
#include <sequel/formatter.h>
#include <sequel/sanitizer.h>
#include <sequel/serialization.h>
#include <sequel/summary.h>
#include <sequel.h>

int main() {
  auto volatile probe_0 = &sequel_analyze;
  if (!probe_0)
    return 1;
  auto volatile probe_1 = &sequel_check_binds;
  if (!probe_1)
    return 1;
  auto volatile probe_2 = &sequel_diagnostic_catalog_count;
  if (!probe_2)
    return 1;
  auto volatile probe_3 = &sequel_dialect_name;
  if (!probe_3)
    return 1;
  auto volatile probe_4 = &sequel_fingerprint_document;
  if (!probe_4)
    return 1;
  auto volatile probe_5 = &sequel_format_options_init;
  if (!probe_5)
    return 1;
  auto volatile probe_6 = &sequel_sanitize_tokens;
  if (!probe_6)
    return 1;
  auto volatile probe_7 = &sequel_serialization_options_init;
  if (!probe_7)
    return 1;
  auto volatile probe_8 = &sequel_summary_options_init;
  if (!probe_8)
    return 1;
  return 0;
}
