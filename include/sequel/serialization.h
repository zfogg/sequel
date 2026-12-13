/** @file
 * @brief Versioned syntax/query serialization and deserialization.
 */
#pragma once
#include <sequel/api.h>

#include <stdint.h>

#include <sequel/query.h>
#include <sequel/diagnostics.h>
#include <sequel/status.h>

SEQUEL_EXTERN_C_BEGIN

typedef struct {
  unsigned major;
  unsigned minor;
} sequel_schema_version_t;

typedef struct {
  uint8_t *data;
  size_t length;
  size_t capacity;
} sequel_buffer_t;

typedef struct {
  const uint8_t *data;
  size_t length;
} sequel_buffer_view_t;

typedef struct {
  sequel_schema_version_t schema;
} sequel_serialization_options_t;

/** @brief Opaque owned bundle returned by deserialization. */
typedef struct sequel_document_bundle sequel_document_bundle_t;

/** @brief Initializes serialization options with the current schema version. */
SEQUEL_API void sequel_serialization_options_init(sequel_serialization_options_t *options);

/** @brief Releases bytes owned by a serialization buffer. */
SEQUEL_API void sequel_buffer_free(sequel_buffer_t *buffer);

/** @brief Serializes syntax and query documents into a versioned buffer. */
SEQUEL_API sequel_status_t sequel_document_serialize(const sequel_syntax_document_t *syntax, const sequel_query_document_t *query, const sequel_serialization_options_t *options, sequel_buffer_t *out);

/** @brief Deserializes a versioned buffer into an owned document bundle. */
SEQUEL_API sequel_status_t sequel_document_deserialize(const sequel_source_view_t *source, const sequel_buffer_view_t *serialized, const sequel_serialization_options_t *options,
                                                       sequel_document_bundle_t **out);

/** @brief Releases an owned deserialized document bundle. */
SEQUEL_API void sequel_document_bundle_free(sequel_document_bundle_t *bundle);

/** @brief Returns the bundle's borrowed syntax document. */
SEQUEL_API const sequel_syntax_document_t *sequel_document_bundle_syntax(const sequel_document_bundle_t *bundle);

/** @brief Returns the bundle's borrowed query document. */
SEQUEL_API const sequel_query_document_t *sequel_document_bundle_query(const sequel_document_bundle_t *bundle);

/** @brief Returns diagnostics retained by the bundle. */
SEQUEL_API const sequel_diagnostic_list_t *sequel_document_bundle_diagnostics(const sequel_document_bundle_t *bundle);

SEQUEL_EXTERN_C_END
