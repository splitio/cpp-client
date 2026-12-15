// Another PCRE2 and hiredis in the same process: it defines the entry points the SDK uses, and
// every call only counts itself and fails. Used by shared_isolation_test.cpp.

#include <sys/time.h>

#include <cstddef>
#include <cstdint>

namespace {
int calls = 0;
}

extern "C" {

int split_isolation_other_calls() { return calls; }

// PCRE2, 8-bit code units.
void* pcre2_compile_8(const unsigned char*, std::size_t, std::uint32_t, int* error, std::size_t* offset, void*) {
    ++calls;
    if (error) *error = 100;
    if (offset) *offset = 0;
    return nullptr;
}
void pcre2_code_free_8(void*) { ++calls; }
int pcre2_get_error_message_8(int, unsigned char* buffer, std::size_t size) {
    ++calls;
    if (buffer && size) buffer[0] = 0;
    return -1;
}
int pcre2_match_8(const void*, const unsigned char*, std::size_t, std::size_t, std::uint32_t, void*, void*) {
    ++calls;
    return -1;
}
void* pcre2_match_context_create_8(void*) {
    ++calls;
    return nullptr;
}
void pcre2_match_context_free_8(void*) { ++calls; }
void* pcre2_match_data_create_from_pattern_8(const void*, void*) {
    ++calls;
    return nullptr;
}
void pcre2_match_data_free_8(void*) { ++calls; }
int pcre2_set_depth_limit_8(void*, std::uint32_t) {
    ++calls;
    return -1;
}
int pcre2_set_heap_limit_8(void*, std::uint32_t) {
    ++calls;
    return -1;
}
int pcre2_set_match_limit_8(void*, std::uint32_t) {
    ++calls;
    return -1;
}

// hiredis, and the SDS strings it uses internally.
void* redisConnectWithTimeout(const char*, int, timeval) {
    ++calls;
    return nullptr;
}
void* redisConnectWithOptions(const void*) {
    ++calls;
    return nullptr;
}
int redisSetTimeout(void*, timeval) {
    ++calls;
    return -1;
}
void redisFree(void*) { ++calls; }
void* redisCommandArgv(void*, int, const char**, const std::size_t*) {
    ++calls;
    return nullptr;
}
int redisAppendCommandArgv(void*, int, const char**, const std::size_t*) {
    ++calls;
    return -1;
}
int redisGetReply(void*, void**) {
    ++calls;
    return -1;
}
void freeReplyObject(void*) { ++calls; }
char* sdsnew(const char*) {
    ++calls;
    return nullptr;
}
char* sdsnewlen(const void*, std::size_t) {
    ++calls;
    return nullptr;
}
char* sdsempty() {
    ++calls;
    return nullptr;
}
char* sdscatlen(char*, const void*, std::size_t) {
    ++calls;
    return nullptr;
}
void sdsfree(char*) { ++calls; }
}
