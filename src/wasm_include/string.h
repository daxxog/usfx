// string.h — freestanding declaration shim for the wasm build.
//
// wasm32-freestanding has no libc headers. The library only needs these six
// functions; src/wasm_runtime.c provides them. Do not add this directory to a
// native build.

#ifndef USFX_WASM_STRING_H
#define USFX_WASM_STRING_H

#include <stddef.h>

void *memcpy(void *target, const void *source, size_t length);
void *memset(void *target, int value, size_t length);
int memcmp(const void *left, const void *right, size_t length);
void *memchr(const void *bytes, int value, size_t length);
size_t strlen(const char *bytes);
int strcmp(const char *left, const char *right);

#endif // USFX_WASM_STRING_H
