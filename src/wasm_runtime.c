// wasm_runtime.c — the six string/memory primitives the library needs, plus
// the assertion trap, in a freestanding wasm build.
//
// No libc is linked: build.zig compiles this file and wasm_main.c only for the
// freestanding wasm target and keeps both out of the native library. These
// implementations are intentionally simple; the parser and pool copies are the
// dominant callers and the compiler can vectorise the byte loops at -O2.
//
// SPDX-License-Identifier: MIT

#include <assert.h>
#include <stddef.h>

void *memcpy(void *target, const void *source, size_t length)
{
    assert(target != NULL);
    assert(source != NULL || length == 0);
    unsigned char *to = (unsigned char *)target;
    const unsigned char *from = (const unsigned char *)source;
    for (size_t index = 0; index < length; index += 1) {
        to[index] = from[index];
    }
    return target;
}

void *memset(void *target, int value, size_t length)
{
    assert(target != NULL);
    assert(sizeof(unsigned char) == 1);
    // C11 converts value to unsigned char; a negative int is not an error.
    unsigned char *to = (unsigned char *)target;
    for (size_t index = 0; index < length; index += 1) {
        to[index] = (unsigned char)value;
    }
    return target;
}

int memcmp(const void *left, const void *right, size_t length)
{
    assert(left != NULL);
    assert(right != NULL);
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;
    for (size_t index = 0; index < length; index += 1) {
        if (a[index] != b[index]) {
            return a[index] < b[index] ? -1 : 1;
        }
    }
    return 0;
}

void *memchr(const void *bytes, int value, size_t length)
{
    assert(bytes != NULL);
    assert(sizeof(unsigned char) == 1);
    // The comparison is between unsigned bytes, as C11 specifies for memchr.
    const unsigned char *source = (const unsigned char *)bytes;
    for (size_t index = 0; index < length; index += 1) {
        if (source[index] == (unsigned char)value) {
            return (void *)(source + index);
        }
    }
    return NULL;
}

size_t strlen(const char *bytes)
{
    assert(bytes != NULL);
    assert(sizeof(bytes[0]) == 1);
    size_t length = 0;
    while (bytes[length] != '\0') {
        length += 1;
    }
    return length;
}

int strcmp(const char *left, const char *right)
{
    assert(left != NULL);
    assert(right != NULL);
    while (*left != '\0' && *left == *right) {
        left += 1;
        right += 1;
    }
    return (int)(unsigned char)*left - (int)(unsigned char)*right;
}

void __assert_fail(const char *expression, const char *file, unsigned line,
    const char *function)
{
    // The wasm runtime has no stderr or exit; a trap is the only honest
    // response to a violated library invariant. Calling assert here would
    // recurse straight back into this trap, so every argument is ignored.
    (void)expression;
    (void)file;
    (void)line;
    (void)function;
    __builtin_trap();
}
