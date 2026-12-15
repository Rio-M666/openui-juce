#ifndef OPENUI_JUCE_BRIDGE_C_H
#define OPENUI_JUCE_BRIDGE_C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Opaque OpenUI Lang streaming parser + runtime session handle.
 *
 * Threading contract:
 * - Single-threaded per handle. All calls for a given session MUST be serialized
 *   (e.g., called exclusively from the JUCE message thread).
 * - NEVER call any openui_* function from a real-time audio callback thread.
 *
 * Ownership & safety contract:
 * - All returned `char*` values are heap-allocated UTF-8 NUL-terminated JSON strings
 *   and MUST be freed by the caller with `openui_string_free()`.
 * - Invalid pointers, non-UTF-8 byte slices, invalid JSON inputs, or internal Rust
 *   panics never unwind across the FFI boundary.
 */
typedef struct OpenUiSession OpenUiSession;

#define OPENUI_BRIDGE_SCHEMA_VERSION 1

/**
 * Create a new session from a LibrarySpec JSON document (UTF-8).
 * Returns NULL on failure. If `error_out` is non-NULL and creation fails,
 * `*error_out` is set to a heap-allocated UTF-8 message to be freed with `openui_string_free()`.
 */
OpenUiSession* openui_session_new(const char* library_spec_json,
                                  size_t spec_len,
                                  char** error_out);

/** Destroy a session handle. Passing NULL is a safe no-op. */
void openui_session_destroy(OpenUiSession* session);

/**
 * Reset the stream parser, parsed program, state store, queries, mutations, and action table
 * while retaining the session's LibrarySpec. Returns a Snapshot JSON string, or NULL if `session` is NULL.
 */
char* openui_session_reset(OpenUiSession* session);

/**
 * Push a UTF-8 OpenUI Lang chunk into the streaming parser and update the runtime.
 * If `is_final` is true, finalizes the pending tail and allows deferred queries to run.
 * Returns a Snapshot JSON string (schema_version=1), or NULL on fatal handle error.
 */
char* openui_session_push(OpenUiSession* session,
                          const char* chunk,
                          size_t chunk_len,
                          bool is_final);

/**
 * Apply an OpenUI incremental edit patch (spec section 7) onto the current program
 * and re-evaluate. Returns a Snapshot JSON string.
 */
char* openui_session_apply_patch(OpenUiSession* session,
                                 const char* patch,
                                 size_t patch_len);

/**
 * Stream an OpenUI incremental edit patch chunk-by-chunk onto the current program
 * while preserving live runtime state and existing statement IDs. Complete lines
 * are merged incrementally; `is_final = true` commits the merged source (or
 * restores the pre-patch program if the final patch produced no valid root).
 */
char* openui_session_push_patch(OpenUiSession* session,
                                const char* chunk,
                                size_t chunk_len,
                                bool is_final);

/**
 * Abort an in-flight streaming patch and restore the pre-patch program without
 * clearing user state in the runtime store. Returns a Snapshot JSON string.
 */
char* openui_session_cancel_patch(OpenUiSession* session);

/**
 * Return the session's current committed OpenUI Lang source (UTF-8, freed with
 * `openui_string_free()`), or NULL if `session` is invalid.
 */
char* openui_session_source(OpenUiSession* session);

/**
 * Write a `$name` reactive state variable from a JSON-encoded value.
 * Marks the variable as user-modified (non-pristine) so later stream chunks do not overwrite it.
 * `name` may include or omit the leading `$` (normalized to `$name`).
 * Returns a Snapshot JSON string.
 */
char* openui_session_write_state(OpenUiSession* session,
                                 const char* name,
                                 size_t name_len,
                                 const char* value_json,
                                 size_t value_len);

/**
 * Set a form field value (`{value, componentType}`) in `form_name` (or page-level if NULL/empty).
 * Returns a Snapshot JSON string.
 */
char* openui_session_set_field(OpenUiSession* session,
                               const char* form_name,
                               size_t form_name_len,
                               const char* component_type,
                               size_t component_type_len,
                               const char* field_name,
                               size_t field_name_len,
                               const char* value_json,
                               size_t value_len);

/**
 * Trigger a control action by `plan_id` (from the latest Snapshot JSON), or with `plan_id == 0`
 * emit the default fallback event using `label` (spec section 6.3).
 * `form_name` may be NULL/empty.
 * Returns a Snapshot JSON string containing resulting `effects`.
 */
char* openui_session_act(OpenUiSession* session,
                         uint64_t plan_id,
                         const char* label,
                         size_t label_len,
                         const char* form_name,
                         size_t form_name_len);

/**
 * Deliver a host tool result for a pending `fetch` effect (Query or Mutation).
 * When `ok` is true, `payload_json` is parsed as JSON value.
 * When `ok` is false, `payload_json` is treated as UTF-8 error text (or `{"not_found": true, "tools": [...]}`).
 * Returns a Snapshot JSON string.
 */
char* openui_session_deliver_tool(OpenUiSession* session,
                                  uint64_t fetch_id,
                                  bool ok,
                                  const char* payload_json,
                                  size_t payload_len,
                                  uint64_t now_ms);

/** Advance runtime clock for due query refreshes (`wake` effects). Returns a Snapshot JSON string. */
char* openui_session_tick(OpenUiSession* session, uint64_t now_ms);

/** Force-refresh all queries in the runtime. Returns a Snapshot JSON string. */
char* openui_session_refresh(OpenUiSession* session);

/** Read the current Snapshot JSON without mutating state (effects array is empty). */
char* openui_session_snapshot(OpenUiSession* session);

/**
 * Validate a JSON-encoded value against a JSON-encoded OpenUI rules object (spec section 5.4).
 * Returns JSON: `{"valid": true}` or `{"valid": false, "error": "..."}`.
 */
char* openui_validate_rules(const char* value_json,
                            size_t value_len,
                            const char* rules_json,
                            size_t rules_len);

/** Free any string returned by `openui_*` functions. Passing NULL is a safe no-op. */
void openui_string_free(char* ptr);

#ifdef __cplusplus
}
#endif

#endif /* OPENUI_JUCE_BRIDGE_C_H */
