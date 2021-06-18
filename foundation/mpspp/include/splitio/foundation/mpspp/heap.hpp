#ifndef __MPSPP_UTIL_EVENT_TRACKER
#define __MPSPP_UTIL_EVENT_TRACKER

#include <algorithm>
#include <functional>
#include <deque>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace util {

/// \brief  PriorityQueue with iteration support
///
/// \tparam T   Type stored in the queue
/// \tparam     Underlying container 
///
/// TODO(mredolatti): use a template-template param for the container!
template<typename T, typename Container = std::deque<T>,
         typename Comparator = std::less<typename Container::value_type>>
class IterablePriorityQueue
{
    public:
    using ContainerType = Container;
    using ComparatorType = Comparator;
    using Iterator = typename Container::iterator;
    using ConstIterator = typename Container::const_iterator;

    /// \brief  Constructor
    ///
    /// \param cmp  Comparison function to determine ordering in the heap
    explicit IterablePriorityQueue(const Comparator& cmp);

    /// \name Special functions
    /// \{
    IterablePriorityQueue() = default;
    IterablePriorityQueue(const IterablePriorityQueue&) = default;
    IterablePriorityQueue(IterablePriorityQueue&&) noexcept = default;
    IterablePriorityQueue& operator=(const IterablePriorityQueue&) = default;
    IterablePriorityQueue& operator=(IterablePriorityQueue&&) noexcept = default;
    ~IterablePriorityQueue() = default;
    /// \}

    /// \brief  Get the size of the queue
    ///
    /// \return the amount of elements in the queue
    std::size_t size() const;

    /// \brief  Check whether the queue is empty
    ///
    /// \return true if the queue is empty
    bool empty() const;

    /// \brief  Access the first element
    ///
    /// \return const ref to the first element
    const T& peek() const;

    /// \brief  Adds a new item to the queue
    ///
    /// \param item Item to push
    void add (T item);

    /// \brief  Pop an item from the queue
    ///
    /// \return the top item in the queue
    T pop();

    /// \brief  Remove an item from the queue
    ///
    /// \param ref const reference to an elemente equal to what we're removing
    void remove(const T& ref);

    /// \brief  Construct an element in-place
    ///
    /// \tparam Args    Type of arguments to be passed to T's constructor
    /// \param args     Arguments to be passed to T's constructor
    ///
    /// \return ?
    template<typename... Args>
    T emplace (Args&&... args);

    /// \name Iterator functions
    /// \{
    Iterator begin();
    Iterator end();
    ConstIterator cbegin() const;
    ConstIterator cend() const;
    /// \}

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
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif /* ifndef __MPSPP_UTIL_EVENT_TRACKER */
