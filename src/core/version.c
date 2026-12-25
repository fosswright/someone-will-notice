/* The three version numbers, as functions so they survive into a linked binary
 * and can be read back from one. TW_PRODUCT_VERSION comes from the build
 * (-D from the VERSION file), so the file stays the single source of truth. */

#include "version.h"

uint32_t tw_magic(void)
{
    return TW_MAGIC;
}

uint32_t tw_save_schema(void)
{
    return TW_SAVE_SCHEMA;
}

uint32_t tw_chronicle_schema(void)
{
    return TW_CHRONICLE_SCHEMA;
}

const char *tw_product_version(void)
{
    return TW_PRODUCT_VERSION;
}
