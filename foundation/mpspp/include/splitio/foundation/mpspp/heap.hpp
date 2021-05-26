#ifndef __MPSPP_UTIL_EVENT_TRACKER
#define __MPSPP_UTIL_EVENT_TRACKER

#include <algorithm>
#include <functional>
#include <deque>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace util {

template<typename T, typename Container = std::deque<T>,
         typename Comparator = std::less<typename Container::value_type>>
class IterablePriorityQueue
{
    public:
    using ContainerType = Container;
    using ComparatorType = Comparator;
    using Iterator = typename Container::iterator;
    using ConstIterator = typename Container::const_iterator;

    // Special members
    IterablePriorityQueue() = default;
    explicit IterablePriorityQueue(const Comparator& cmp);
    IterablePriorityQueue(const IterablePriorityQueue&) = default;
    IterablePriorityQueue(IterablePriorityQueue&&) = default;
    IterablePriorityQueue& operator=(const IterablePriorityQueue&) = default;
    IterablePriorityQueue& operator=(IterablePriorityQueue&&) = default;
    ~IterablePriorityQueue() = default;

    // Observers
    std::size_t size() const;
    bool empty() const;
    const T& peek() const;

    // Modifiers
    void add (T item);
    T pop();
    void remove(const T& ref);

    template<typename... Args>
    T emplace (Args&&... args);

    // Iterators
    Iterator begin();
    Iterator end();
    ConstIterator cbegin() const;
    ConstIterator cend() const;

    private:
    Container container_;
    Comparator comparator_;
};


template<typename T, typename Container, typename Comparator>
IterablePriorityQueue<T, Container, Comparator>::IterablePriorityQueue(const Comparator& cmp) : comparator_{cmp}
{}

template<typename T, typename Container, typename Comparator>
void IterablePriorityQueue<T, Container, Comparator>::add(T item)
{
    container_.push_back(std::move(item));
    std::push_heap(container_.begin(), container_.end(), comparator_);
}

template<typename T, typename Container, typename Comparator>
template<typename... Args>
T IterablePriorityQueue<T, Container, Comparator>::emplace(Args&&... args)
{
    container_.emplace_back(std::forward<Args>(args)...);
    auto ref{container_.back()};
    std::push_heap(container_.begin(), container_.end(), comparator_);
    return ref;
}

template<typename T, typename Container, typename Comparator>
T IterablePriorityQueue<T, Container, Comparator>::pop()
{
    std::pop_heap(container_.begin(), container_.end(), comparator_);
    auto res{std::move(container_.back())};
    container_.pop_back();
    return res;
}

template<typename T, typename Container, typename Comparator>
const T& IterablePriorityQueue<T, Container, Comparator>::peek() const
{
    return container_.front();
}

template<typename T, typename Container, typename Comparator>
std::size_t IterablePriorityQueue<T, Container, Comparator>::size() const
{
    return container_.size();
}

template<typename T, typename Container, typename Comparator>
bool IterablePriorityQueue<T, Container, Comparator>::empty() const
{
    return container_.empty();
}

template<typename T, typename Container, typename Comparator>
typename IterablePriorityQueue<T, Container, Comparator>::Iterator IterablePriorityQueue<T, Container, Comparator>::begin()
{
    return container_.begin();
}

template<typename T, typename Container, typename Comparator>
typename IterablePriorityQueue<T, Container, Comparator>::Iterator IterablePriorityQueue<T, Container, Comparator>::end()
{
    return container_.end();
}

template<typename T, typename Container, typename Comparator>
typename IterablePriorityQueue<T, Container, Comparator>::ConstIterator IterablePriorityQueue<T, Container, Comparator>::cbegin() const
{
    return container_.cbegin();
}

template<typename T, typename Container, typename Comparator>
typename IterablePriorityQueue<T, Container, Comparator>::ConstIterator IterablePriorityQueue<T, Container, Comparator>::cend() const
{
    return container_.cend();
}

template<typename T, typename Container, typename Comparator>
void IterablePriorityQueue<T, Container, Comparator>::remove(const T& ref)
{
    const auto it{std::find(container_.begin(), container_.end(), ref)};
    if (it != container_.end()) {
        container_.erase(it);
    }
}

} // namespace util
} // namespace mspp
} // namespace foundation
} // namespace splitio

#endif /* ifndef __MPSPP_UTIL_EVENT_TRACKER */
