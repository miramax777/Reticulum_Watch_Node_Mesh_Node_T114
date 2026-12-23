/* Codec2 built with __EMBEDDED__ (its tables stay const, in flash) calls these instead of
 * malloc; on the node they are the system heap, as everything else (build-t114.sh wraps
 * malloc for FreeRTOS). Part of libreticulimcodecs.a (build-codecs.sh). */
#include <stdlib.h>

void* codec2_malloc(size_t size) { return malloc(size); }
void* codec2_calloc(size_t count, size_t size) { return calloc(count, size); }
void codec2_free(void* p) { free(p); }
