// assert.h — freestanding assertion shim for the wasm build.
//
// The wasm artifact is built in ReleaseSafe mode, so assertions stay active.
// __assert_fail is implemented in src/wasm_runtime.c as a trap: a violated
// library invariant stops the module instead of silently reading stale data.

#ifndef USFX_WASM_ASSERT_H
#define USFX_WASM_ASSERT_H

void __assert_fail(const char *expression, const char *file, unsigned line,
    const char *function);

#ifdef NDEBUG
#define assert(condition) ((void)0)
#else
#define assert(condition) \
    ((condition) ? (void)0 : __assert_fail(#condition, __FILE__, __LINE__, __func__))
#endif

#endif // USFX_WASM_ASSERT_H
