#ifndef MPSPP_COREUTIL_EXPECTED
#define MPSPP_COREUTIL_EXPECTED

#include <type_traits>
#include <utility>
#include <functional>

namespace splitio {
namespace foundation {
namespace coreutil {

template<typename ErrorType>
class Unexpected
{
    private:
    ErrorType error_;

    public:
    explicit Unexpected(ErrorType rhs) : error_{std::move(rhs)} {}

    Unexpected() = delete;
    Unexpected(const Unexpected<ErrorType>&) = delete;
    Unexpected& operator=(const Unexpected<ErrorType>&) = delete;
    Unexpected(Unexpected<ErrorType>&&) noexcept = default;
    Unexpected& operator=(Unexpected<ErrorType>&&) noexcept = default;
    ~Unexpected() = default;

    ErrorType& error() & { return error_; }
    const ErrorType& error() const& { return error_; }
    ErrorType&& error() && { return error_; }
};


template<typename ResultType, typename ErrorType>
class Expected
{
    public:
    using result_t = ResultType;
    using error_t = ErrorType;

    private:
    union
    {
        result_t result_;
        error_t error_;
    };
    bool ok_{false};

    public:
    Expected() = delete;

    // Perfect forwarding constructor.
    // This is meant to be used when:
    // - Constructing an Expected from a result_t&&
    // - Constructing an Expected from a reference to an object that converts to result_t
    // - Passing an r-value argument to a result_t constructer
    // - It's explicitly disabled for objets of type Expecter<result_t, error_t> (that's why we have copy/move ctors)
    // - Classes derived from Expected<result_t, error_t> in case someone is drunk and attempts such a thing.
    template<typename U = result_t, typename = typename std::enable_if<
        !std::is_same<Expected<result_t, error_t>, typename std::decay<U>::type>::value
        && !std::is_base_of<Expected<result_t, error_t>, U>::value>::type>
    explicit Expected(U&& rhs) : ok_{true}
    {
        new (&result_) result_t(std::forward<U>(rhs));
    }

    Expected(const result_t&);            // NOLINT(google-explicit-constructor)
    Expected(const Unexpected<error_t>&); // NOLINT(google-explicit-constructor)
    Expected(Unexpected<error_t>&&);      // NOLINT(google-explicit-constructor)
    Expected(const Expected& rhs);          // NOLINT(google-explicit-constructor)
    Expected(Expected&& rhs) noexcept;      // NOLINT(google-explicit-constructor)
    Expected& operator=(const Expected&);
    Expected& operator=(Expected&&) noexcept;
    ~Expected();

    bool has_result() const { return ok_; }

    result_t&         result() &      { return result_; }
    result_t&&        result() &&     { return result_; }
    const result_t&   result() const& { return result_; }

    error_t& error() & { return error_; }
    const error_t& error() const& { return error_; }
    error_t&& error() && { return error_; }

    Expected& on_success(std::function<void(const result_t&)> callback) const;
    Expected& on_success(std::function<void(result_t&&)> callback);
    Expected& on_error(std::function<void(const error_t&)> callback) const;
    Expected& on_error(std::function<void(error_t&&)> callback);
    result_t result_or(result_t fallback);

    std::enable_if<std::is_nothrow_move_constructible<result_t>::value
        && std::is_nothrow_constructible<error_t>::value>
    //    && std::is_swappable<result_t&>::value
    //    && std::is_swappable<error_t&>>
    swap(Expected<result_t, error_t>& rhs);
};

template<class ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(const ResultType& rhs)
    : ok_{true}
{
    new (&result_) ResultType(rhs);
}

template<class ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(const Unexpected<ErrorType>& err) 
{
    new (&error_) ErrorType(err);
}

template<class ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(Unexpected<ErrorType>&& err) {
    new (&error_) ErrorType(std::move(err.error()));
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::~Expected()
{
    if (ok_) {
        result_.~ResultType();
    } else {
        error_.~ErrorType();
    }
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(const Expected& rhs) :
    ok_{rhs.ok_}
{
    if (rhs.ok_) {
        new (&result_) ResultType(rhs.result_);
    } else {
        new (&error_) ErrorType(rhs.error_);
    }
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(Expected&& rhs) noexcept :
    ok_{rhs.ok_}
{
    if (rhs.ok_) {
        new (&result_) ResultType(std::move(rhs.result_));
    } else {
        new (&error_) ErrorType(std::move(rhs.error_));
    }
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::operator=(const Expected& rhs)
{
    Expected<ResultType, ErrorType> tmp{rhs};
    tmp.swap(*this);
    return *this;
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::operator=(Expected&& rhs) noexcept
{
    Expected<ResultType, ErrorType> tmp{std::move(rhs)};
    tmp.swap(*this);
    return *this;
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::on_success(std::function<void(const ResultType&)> callback) const
{
    if (has_result()) callback(result_);
    return *this;
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::on_success(std::function<void(ResultType&&)> callback)
{
    if (has_result()) callback(std::move(result_));
    return *this;
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::on_error(std::function<void(const ErrorType&)> callback) const
{
    if (!has_result()) callback(error_);
    return *this;
}

template<typename ResultType, typename ErrorType>
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::on_error(std::function<void(ErrorType&&)> callback)
{
    if (!has_result()) callback(std::move(error_));
    return *this;
}

template<typename ResultType, typename ErrorType>
typename Expected<ResultType, ErrorType>::result_t Expected<ResultType, ErrorType>::result_or(result_t fallback)
{
    if (has_result()) {
        return result();
    }
    return fallback;
}


template<typename ResultType, typename ErrorType>
std::enable_if<std::is_nothrow_move_constructible<ResultType>::value
    && std::is_nothrow_constructible<ErrorType>::value>
//    && std::is_swappable<ResultType&>::value
//    && std::is_swappable<ErrorType&>::value>
Expected<ResultType, ErrorType>::swap(Expected<ResultType, ErrorType>& rhs)
{
    if (ok_ && rhs.ok_) {
        using std::swap; 
        swap(result_, rhs.result_); 
    } else if (!ok_ && !rhs.ok_) {
        using std::swap;
        swap(error_, rhs.error_);
    } 
    else if (ok_ && !rhs.ok_) {
        swap(*this); // recursive call to this function to invert the swapee. Case implemented below
    } else { // !ok && rhs.ok_
        ErrorType my_error{std::move(error_)};
        error_.~ErrorType();
        new (&result_) ResultType(std::move(rhs.result_));
        ok_ = true;
        rhs.result_.~ResultType();
        new (*rhs.error_) ErrorType(std::move(my_error));
        rhs.ok_ = false;
    }
}

template<typename E>
void if_both(E e1, E e2, std::function<void(typename E::result_t&&, typename E::result_t&&)> f)
{
    if (e1.has_result() && e2.has_result()) f(std::move(e1.result()), std::move(e2.result()));
}

// C++11 compliant if_all<T, Ts...> implementation for Expected<R, E>

namespace detail {

template <typename TF, typename... Ts>
void for_each_argument(TF&& f, Ts&&... xs)
{
    (void)(int[]){(f(std::forward<Ts>(xs)), 0)...};  //NOLINT(modernize-avoid-c-arrays) -- just forcing an init_list expansion. no array really involved.
}

class SuccessExpectedAccum
{
    public:
    template<typename E>
    void operator()(const E& e) { accum_ &= e.has_result(); }
    bool accum() const { return accum_; }
    private:
    bool accum_{true};
};
} // namespace detail

template <typename Exp, typename ...Exps>
void if_all(std::function<void(typename Exp::result_t&&, typename Exps::result_t&&...)> op, Exp first, Exps... rest)
{
    detail::SuccessExpectedAccum acc;
    for_each_argument(acc, rest...);
    if (acc.accum())
        op(std::forward<typename Exp::result_t>(first.result()), std::forward<typename Exps::result_t>(rest.result())...);
}
    
} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
