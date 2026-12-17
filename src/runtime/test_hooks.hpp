#ifndef SPLIT_RUNTIME_TEST_HOOKS_HPP_
#define SPLIT_RUNTIME_TEST_HOOKS_HPP_

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <utility>

namespace split::runtime {

// A test seam called with a key. Each `Tag` is its own hook. Empty in production.
template <typename Tag>
class KeyHook {
public:
    static void Set(std::function<void(const std::string&)> hook) {
        std::lock_guard<std::mutex> lock(Mutex());
        Hook() = std::move(hook);
    }
    static void Run(const std::string& key) {
        std::function<void(const std::string&)> hook;
        {
            std::lock_guard<std::mutex> lock(Mutex());
            hook = Hook();
        }
        if (hook) hook(key);
    }

private:
    static std::mutex& Mutex() {
        static std::mutex mutex;
        return mutex;
    }
    static std::function<void(const std::string&)>& Hook() {
        static std::function<void(const std::string&)> hook;
        return hook;
    }
};

// Called with the key after a membership fetch stored its result and before the loaded-notification goes
// out, with no lock held.
using MembershipsStoredHook = KeyHook<struct MembershipsStoredTag>;
// Called with the key after a membership fetch received its result and before it is stored. The feed's fetch
// lock is held, its commit lock is not: a Retire of the key is not blocked by a fetch parked here.
using MembershipsBeforeStoreHook = KeyHook<struct MembershipsBeforeStoreTag>;
// Called with the key from Inner::AddKey once the key is registered with the runtime and before its ready
// timer is armed. The key operation lock is held.
using KeyRegisteredHook = KeyHook<struct KeyRegisteredTag>;

// Test seam: the client-side membership loader threads running now, and the most that ever ran at once, in this
// process. Only counted; nothing reads them in production.
inline std::atomic<std::size_t>& MembershipLoadersRunning() {
    static std::atomic<std::size_t> running{0};
    return running;
}
inline std::atomic<std::size_t>& MembershipLoadersPeak() {
    static std::atomic<std::size_t> peak{0};
    return peak;
}

}  // namespace split::runtime

#endif  // SPLIT_RUNTIME_TEST_HOOKS_HPP_
