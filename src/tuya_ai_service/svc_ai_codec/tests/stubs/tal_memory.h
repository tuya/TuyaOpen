#ifndef TEST_TAL_MEMORY_H
#define TEST_TAL_MEMORY_H

#include <stddef.h>

void *tal_malloc(size_t size);
void *tal_calloc(size_t count, size_t size);
void tal_free(void *ptr);

#endif
