// Workaround for an AddressSanitizer startup deadlock on macOS 26.4.
// https://github.com/llvm/llvm-project/issues/182943
//
// macOS 26.4 reimplemented dyld_shared_cache_iterate_text as a call into a Swift
// version that allocates. ASan calls it from InitializeShadowMemory, before its
// malloc interceptor is ready, so the allocation re-enters ASan's startup and
// spins forever on its own init lock. Every sanitizer binary hangs before main.
//
// The upstream fix (LLVM 22, llvm/llvm-project#188913) switches to
// _dyld_get_dyld_header, which does not allocate. This shim does the same by
// interposing the allocating call. It is only built and loaded for the Apple
// address-sanitizer configuration, and it can be removed once the toolchain
// ships the fix.
//
// Adapted from oven-sh/bun scripts/build/shims/asan-dyld-shim.c.

#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <stdint.h>
#include <string.h>
#include <uuid/uuid.h>

// compiler-rt's GetDyldImageHeaderViaSharedCache walks the entries this
// callback reports and keeps the one whose header is dyld's. It only reads
// `version` and `textSegmentOffset`; the rest are here so the struct matches.
struct dyld_shared_cache_dylib_text_info {
    uint64_t version;
    uint64_t loadAddressUnslid;
    uint64_t textSegmentSize;
    uuid_t dylibUuid;
    const char* path;
    uint64_t textSegmentOffset;
};

typedef void (^dsc_callback)(const struct dyld_shared_cache_dylib_text_info*);

extern const void* _dyld_get_shared_cache_range(size_t* length);
extern int dyld_shared_cache_iterate_text(const uuid_t uuid, dsc_callback callback);

// _dyld_get_dyld_header is private: present in libdyld at runtime, absent from
// the SDK stubs, so a direct reference does not link. It is resolved at runtime.
static int shim_iterate(const uuid_t uuid, dsc_callback callback) {
    (void)uuid;
    typedef const struct mach_header* (*get_hdr_fn)(void);
    get_hdr_fn get_hdr = (get_hdr_fn)dlsym(RTLD_DEFAULT, "_dyld_get_dyld_header");
    const struct mach_header* hdr = get_hdr ? get_hdr() : NULL;
    size_t length = 0;
    const void* cache_start = _dyld_get_shared_cache_range(&length);
    if (!hdr || !cache_start || !callback) {
        return -1;
    }

    struct dyld_shared_cache_dylib_text_info info;
    memset(&info, 0, sizeof(info));
    info.version = 2;
    info.textSegmentOffset = (uint64_t)((uintptr_t)hdr - (uintptr_t)cache_start);
    info.path = "/usr/lib/dyld";
    callback(&info);
    return 0;
}

// Redirect every call to dyld_shared_cache_iterate_text, including the ASan
// runtime's, to the shim. The original pointer is resolved by the linker and
// never called.
__attribute__((used, section("__DATA,__interpose"))) static struct {
    const void* replacement;
    const void* original;
} interpose_table[] = {
    {(const void*)(uintptr_t)&shim_iterate, (const void*)(uintptr_t)&dyld_shared_cache_iterate_text},
};
