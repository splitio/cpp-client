#ifndef SPLIT_RUNTIME_FORK_HPP_
#define SPLIT_RUNTIME_FORK_HPP_

#include <cstdint>

namespace split::runtime {

// fork() copies only the calling thread. In the child, every SDK thread of an inherited factory is
// gone, a lock one of them held stays locked forever, and joining a thread that no longer exists
// hangs or terminates. The only supported use of an inherited factory is to leave it alone.
//
// `ForkGeneration` counts the forks this process went through as the child. It is 0 in the
// original process and never decreases. An object records the value when it starts threads; a
// different value later means the object was inherited through a fork, so it must not take any of
// its locks or join any of its threads. The first call installs the `pthread_atfork` handler, so
// the first factory made in a process does it. On Windows, which has no fork, it is always 0.
std::uint64_t ForkGeneration() noexcept;

// Gives up `object` for good: it is never destroyed. For what a factory inherited through a fork
// owns, whose destructor would join a thread that does not exist (pass `unique_ptr::Release()`).
// The memory is a copy of the parent's and stays allocated; a child that keeps a stale factory
// around is short-lived, or replaces it with one of its own. The pointer stays reachable, so leak
// checkers do not report it. Lock-free, so it is safe whatever the vanished threads held.
void AbandonAfterFork(const void* object) noexcept;

}  // namespace split::runtime

#endif
