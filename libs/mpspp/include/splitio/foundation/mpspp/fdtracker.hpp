#ifndef __MPSPSS_FD_TRACKER
#define __MPSPSS_FD_TRACKER

#include <unordered_map>
#include <map>
#include <deque>
#include <functional>
#include <memory>

#include <splitio/foundation/mpspp/event.hpp>
#include <splitio/foundation/mpspp/eventhandle.hpp>
#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

class FDTracker
{
    public:

        /*
    template<typename PointerType>
    class Iterator
    {
        protected:
        PointerType i;
    
        using tr = std::iterator_traits<PointerType>;
    
        public:
        using iterator_type     = PointerType;
        using iterator_category = typename tr::iterator_category;
        using value_type        = typename tr::value_type;
        using difference_type   = typename tr::difference_type;
        using reference         = typename tr::reference;
        using pointer           = typename tr::pointer;
    
        Iterator() : i{PointerType()} { }
        explicit Iterator(const PointerType& i) : i(i) { }
    
        // Forward iterator requirements
        reference operator*() const { return *i; }
        pointer operator->() const { return i; }
        Iterator& operator++() { ++i; return *this; }
        Iterator operator++(int) { return Iterator(i++); }
    
        // Bidirectional Iterator requirements
        Iterator& operator--() { --i; return *this; }
        Iterator operator--(int) { return Iterator(i--); }
    
        // Random access Iterator requirements
        reference operator[](const difference_type& n) const { return i[n]; }
        Iterator& operator+=(const difference_type& n) { i += n; return *this; }
        Iterator operator+(const difference_type& n) const { return Iterator(i + n); }
        Iterator& operator-=(const difference_type& n) { i -= n; return *this; }
        Iterator operator-(const difference_type& n) const { return Iterator(i - n); }
        const PointerType& base() const { return i; }

    };
    */

    using EventPointer = std::shared_ptr<FileDescriptorEvent>;
    using HandlePointer = std::unique_ptr<EventHandle<FileDescriptorEvent>>;

    private:
    using FDMap = std::map<platform::Handle, EventPointer>;

    public:
    using iterator_type = FDMap::iterator;
    using const_iterator_type = FDMap::const_iterator;

    FDTracker() = delete;
    explicit FDTracker(logging::Logger logger);
    ~FDTracker() = default;
    FDTracker(const FDTracker&) = default;
    FDTracker(FDTracker&&) = default;
    FDTracker& operator=(const FDTracker&) = default;
    FDTracker& operator=(FDTracker&&) = default;

    platform::Handle highest_fd() const;
    HandlePointer track(platform::Handle handle, FileDescriptorEvent::Handler handler);
    void untrack(HandlePointer&&);
    void set(platform::Handle, bool read, bool write);
    bool has_pending() const;
    EventPointer pop_pending();

    iterator_type begin();
    iterator_type end();
    const_iterator_type cbegin() const;
    const_iterator_type cend() const;
 
    private:
    platform::Handle highest_fd_{0};
    FDMap tracked_;
    std::deque<platform::Handle> pending_;
    logging::Logger logger_;
};
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
