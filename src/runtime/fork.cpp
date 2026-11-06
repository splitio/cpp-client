#include "runtime/fork.hpp"

#include <atomic>
#include <new>

#ifndef _WIN32
#include <pthread.h>
#endif

namespace split::runtime {

namespace {

std::atomic<std::uint64_t> generation{0};

#ifndef _WIN32
// Runs in the child, on the forking thread, before fork() returns there.
void InChild() { generation.fetch_add(1, std::memory_order_release); }

bool Install() noexcept { return pthread_atfork(nullptr, nullptr, InChild) == 0; }
#endif

struct Abandoned {
    const void* object;
    Abandoned* next;
};

// A list head only ever pushed to. The objects stay reachable from here.
std::atomic<Abandoned*> abandoned{nullptr};

}  // namespace

std::uint64_t ForkGeneration() noexcept {
#ifndef _WIN32
    // A function-local static is initialised once, thread-safely.
    static const bool installed = Install();
    (void)installed;
#endif
    return generation.load(std::memory_order_acquire);
}

void AbandonAfterFork(const void* object) noexcept {
    if (object == nullptr) return;
    // If this allocation fails the pointer is simply dropped: still never destroyed.
    auto* node = new (std::nothrow) Abandoned{object, abandoned.load(std::memory_order_relaxed)};
    if (node == nullptr) return;
    while (!abandoned.compare_exchange_weak(node->next, node, std::memory_order_release, std::memory_order_relaxed)) {
    }
}

}  // namespace split::runtime
