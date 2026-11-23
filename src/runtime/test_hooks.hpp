#ifndef SPLIT_RUNTIME_TEST_HOOKS_HPP_
#define SPLIT_RUNTIME_TEST_HOOKS_HPP_

#include <functional>
#include <mutex>
#include <string>
#include <utility>

namespace split::runtime {

// Test seam: when set, called with the key after a membership fetch stored its result and before the
// loaded-notification goes out, with no lock held. Empty in production.
class MembershipsStoredHook {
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

}  // namespace split::runtime

#endif  // SPLIT_RUNTIME_TEST_HOOKS_HPP_
