#ifndef SPLITIO_FOUNDATION_COREUTIL_CACHE_HPP
#define SPLITIO_FOUNDATION_COREUTIL_CACHE_HPP

#include <chrono>
#include <list>
#include <mutex>
#include <unordered_map>
#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

namespace policies {

namespace expiration {

/// @brief  Cache policy that doesn't expire items
///
/// @tparam Key Cache-key type
template<typename Key>
class NoExpiration
{
    public:
    void refresh(const Key&)  {}
    bool is_valid(const Key&) { return true; }
    void remove(const Key&) {}
};

/// @brief Time-based expiration policy
///
/// @tparam Milliseconds    Item TTL.
/// @tparam Key             Cache key type
template<int64_t Milliseconds, typename Key>
class TimedExpiration
{

    public:
    using ms_t = std::chrono::milliseconds;
    using time_point_t = std::chrono::steady_clock::time_point;

    void refresh(const Key& key)
    {
        last_updated_[key] = next_expiration();
    }

    bool is_valid(const Key& key)
    {
        auto it{last_updated_.find(key)};
        return  it != last_updated_.end() && std::chrono::steady_clock::now() < it->second;
    }

    void remove(const Key& key)
    {
        last_updated_.erase(key);
    }

    time_point_t next_expiration()
    {
        return std::chrono::steady_clock::now() + ms_t{Milliseconds};
    }

    private:
    std::unordered_map<Key, time_point_t> last_updated_;
};

} // namespace expiration

namespace eviction {

/// @brief  No-eviction policy for Cache template
///
/// @tparam Key Cache-key type
template<typename Key>
class None
{
    public:
    void notify_usage(const Key&) {}
    Expected<Key, bool> next_eviction() { return Unexpected<bool>{false}; }
};

/// @brief LRU-based eviction policy for the Cache template
///
/// @tparam MaxItems    How many items to handle at most
/// @tparam Key         Cache-key type
template<size_t MaxItems, typename Key>
class LRUEviction
{
    public:

    static constexpr const size_t MaxItemsToHold = MaxItems;

    void notify_usage(const Key& key)
    {
        auto map_it{key_mapping_.find(key)};
        if (map_it != key_mapping_.end()) {
            move_to_front(map_it->second);
            return;
        }

        priorities_.push_back(key);

        // get an iterator to the last element
        auto end{priorities_.end()};
        std::advance(end, -1);
        key_mapping_[key] = end;
    }

    Expected<Key, bool> next_eviction()
    {
        if (key_mapping_.size() <= MaxItemsToHold) {
            return Unexpected<bool>{false};
        }

        auto to_evict{priorities_.front()};
        priorities_.pop_front();
        key_mapping_.erase(to_evict);
        return to_evict;
    }

    private:
    using list_t = std::list<Key>;
    using map_t = std::unordered_map<Key, typename list_t::iterator>;

    void move_to_front(typename list_t::iterator element)
    {
        if (element != priorities_.begin()) {
            priorities_.splice(priorities_.begin(), priorities_, element, std::next(element));
        }
    }

    list_t priorities_;
    map_t key_mapping_;
};

} // namespace eviction

namespace concurrency {

/// @brief No-concurrency handling policy
class None
{
    public:
    using locker_t = const void *;
    inline locker_t locker() { return nullptr; } //NOLINT(readability-convert-member-functions-to-static)
};

/// @brief Lock-based concurrency policy
///
/// @tparam Mutex   Mutex type to use
/// @tparam Locker  Template to use to obtain & release locks using RAII
template<
    typename Mutex = std::mutex,
    template<typename> class Locker = std::lock_guard
>
class LockBased
{
    public:
    using locker_t = Locker<Mutex>;

    inline locker_t locker() { return locker_t{mutex_}; }

    private:
    Mutex mutex_;
};

} // namespace concurrency

} // namespace policies

/// @brief Policy-based Cache implementation
///
/// The cache design is intended to be as flexible as possible and accomodate the various use
/// cases that may arise in different modules of our SDK.
///
/// @tparam Key                 Type of the cache key used to refer to elements
/// @tparam Value               Type of the value stored in the cache associated to a key
/// @tparam Populator           Type of the function that will populate the cache when a request Key is missing
/// @tparam EvictionPolicy      Eviction-policy to use
/// @tparam ExpirationPolicy    Expiration-policy to use
/// @tparam Container           Underlying container to use
template<
    typename Key,
    typename Value,
    typename Populator,
    typename ConcurrencyPolicy = policies::concurrency::None,
    template<typename> class EvictionPolicy = policies::eviction::None,
    template<typename> class ExpirationPolicy = policies::expiration::NoExpiration,
    template<typename...> class Container = std::unordered_map
>
class Cache
{
    public:

    using key_t = Key;
    using value_t = Value;
    using error_t = typename Populator::error_t;

    /// @brief Main constructor, accepting a populator function
    ///
    /// @param populator function that returns an element associated to a specific Key
    explicit Cache(Populator populator) :
        populator_{populator}
    {}

    /// @brief Fetches a value if available, and not expired
    ///
    /// This method makes use of all the policies specified upon construction.
    /// It may or may not support concurrency
    /// It may or may not handle expiration
    /// It may or may not evict records
    ///
    /// @param  key Item to fetch
    ///
    /// @return Item associated to the supplied key, or an error indicating what went wrong
    Expected<Value, error_t> get(Key&& key)
    {
        auto locker{concurrency_.locker()};
        eviction_.notify_usage(key);

        auto it{container_.find(key)};
        if (it != container_.end() && expiration_.is_valid(key)) {
            return it->second;
        }

        auto res{populator_.get(key)};
        if (res.has_result()) {
            expiration_.refresh(key);
            container_.emplace(std::forward<key_t>(key), res.result());
        }

        auto to_evict{eviction_.next_eviction()};
        if (to_evict.has_result()) {
            container_.erase(to_evict.result());
            expiration_.remove(to_evict.result());
        }

        return res;
    }

    private:
    Populator populator_;
    ConcurrencyPolicy concurrency_;
    Container<key_t, value_t> container_;
    ExpirationPolicy<key_t> expiration_;
    EvictionPolicy<key_t> eviction_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
