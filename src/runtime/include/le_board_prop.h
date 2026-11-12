/**
 * @file le_board_prop.h
 * @brief Declarative board-level configuration properties and runtime query engine.
 */

#ifndef LE_BOARD_PROP_H
#define LE_BOARD_PROP_H

#include "le_types.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef LE_WEAK
#if defined(_MSC_VER)
#define LE_WEAK __declspec(selectany)
#elif defined(__GNUC__) || defined(__clang__)
#define LE_WEAK __attribute__((weak))
#else
#define LE_WEAK
#endif
#endif

/**
 * @brief Data types supported by board-level configuration properties.
 */
typedef enum {
    LE_PROP_TYPE_INT    = 0,
    LE_PROP_TYPE_FLOAT  = 1,
    LE_PROP_TYPE_BOOL   = 2,
    LE_PROP_TYPE_STRING = 3
} le_board_prop_type_t;

/**
 * @brief Multi-type value container for board property default and query values.
 */
typedef union {
    int32_t     val_int;
    float       val_float;
    bool        val_bool;
    const char* val_str;
} le_board_prop_val_t;

/**
 * @brief Descriptor for a declared board-level hardware property.
 */
typedef struct {
    const char*          key;           /**< Machine identifier (e.g. "nominal_freq", "modbus_address"). */
    const char*          display_name;  /**< Human-readable UI label. */
    const char*          category;      /**< Grouping category (e.g. "Power System", "Communications"). */
    const char*          description;   /**< Documentation and parameter tooltip. */
    le_board_prop_type_t type;          /**< Data type of the property. */
    le_board_prop_val_t  default_val;   /**< Default value when omitted in circuit JSON. */
    float                min_val;       /**< Minimum bound (for numeric properties). */
    float                max_val;       /**< Maximum bound (for numeric properties). */
    bool                 has_range;     /**< True if min_val and max_val constraints apply. */
} le_board_prop_desc_t;

/**
 * @brief Board-level property table declared in le_board_config.c.
 */
extern const le_board_prop_desc_t g_board_properties[];
extern const size_t               g_board_property_count;

/**
 * @brief Finds a declared board property descriptor by programmatic key.
 *
 * @param key Property key string.
 * @return Pointer to matching descriptor, or NULL if not found.
 */
const le_board_prop_desc_t* le_board_prop_find_desc(const char* key);

/**
 * @brief Sets the active loaded BPRP binary chunk payload for runtime queries.
 *
 * @param payload Pointer to raw BPRP chunk payload.
 * @param size Byte length of the BPRP chunk payload.
 */
void le_board_prop_set_active_chunk(const uint8_t* payload, size_t size);

/**
 * @brief Gets the active loaded BPRP binary chunk payload pointer.
 *
 * @param out_size Optional pointer to receive the byte length of the chunk.
 * @return Pointer to raw BPRP chunk payload, or NULL if none active.
 */
const uint8_t* le_board_prop_get_active_chunk(size_t* out_size);

/**
 * @brief Reads an integer board property from the active loaded program.
 *
 * Checks the active container's 'BPRP' chunk first; falls back to the declared
 * descriptor's default value in g_board_properties[], then to @p default_val.
 *
 * @param key Property key name.
 * @param default_val Fallback value if property is not found.
 * @return Resolved integer property value.
 */
int32_t le_board_get_prop_int(const char* key, int32_t default_val);

/**
 * @brief Reads a floating-point board property from the active loaded program.
 *
 * @param key Property key name.
 * @param default_val Fallback value if property is not found.
 * @return Resolved float property value.
 */
float le_board_get_prop_float(const char* key, float default_val);

/**
 * @brief Reads a boolean board property from the active loaded program.
 *
 * @param key Property key name.
 * @param default_val Fallback value if property is not found.
 * @return Resolved boolean property value.
 */
bool le_board_get_prop_bool(const char* key, bool default_val);

/**
 * @brief Reads a string board property from the active loaded program.
 *
 * Returns a direct pointer to the string stored inside the active binary chunk,
 * or the default string if not found. Zero memory allocation.
 *
 * @param key Property key name.
 * @param default_val Fallback string if property is not found.
 * @return Resolved string property value (valid as long as binary remains loaded).
 */
const char* le_board_get_prop_string(const char* key, const char* default_val);

#ifdef __cplusplus
}
#endif

#endif /* LE_BOARD_PROP_H */
