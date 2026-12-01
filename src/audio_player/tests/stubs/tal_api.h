#ifndef TEST_TAL_API_H
#define TEST_TAL_API_H

#include "tuya_cloud_types.h"
#include "tuya_error_code.h"

#include <stddef.h>

void *tal_malloc(size_t size);
void tal_free(void *ptr);

#define PR_ERR(...) ((void)0)
#define PR_DEBUG(...) ((void)0)
#define PR_TRACE(...) ((void)0)

#endif
