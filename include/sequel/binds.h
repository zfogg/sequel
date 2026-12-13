/** @file
 * @brief Value-free parameter descriptors and bind-arity validation.
 */
#pragma once
#include <sequel/api.h>

#include <stddef.h>

#include <sequel/status.h>

SEQUEL_EXTERN_C_BEGIN

/** @brief Syntax style used to spell a parameter marker. */
typedef enum { SEQUEL_BIND_POSITIONAL = 0, SEQUEL_BIND_NUMBERED, SEQUEL_BIND_NAMED, SEQUEL_BIND_TYPED, SEQUEL_BIND_FORMAT, SEQUEL_BIND_UNKNOWN } sequel_bind_style_t;

/** Value-free parameter metadata with source coordinates and driver slot. */
typedef struct {
  size_t ordinal;
  size_t slot;
  size_t statement_index;
  size_t offset;
  size_t end_offset;
  sequel_bind_style_t style;
} sequel_bind_descriptor_t;

/** Validate supplied arity for one statement without reading values. */
SEQUEL_API sequel_status_t sequel_check_binds(const sequel_bind_descriptor_t *binds, size_t count, size_t statement_index, size_t supplied_slots);

SEQUEL_EXTERN_C_END
