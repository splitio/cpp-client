#ifndef MPSPP_COREUTIL_EXPECTED
#define MPSPP_COREUTIL_EXPECTED

#include <type_traits>
#include <utility>

namespace splitio {
namespace foundation {
namespace coreutil {

template<typename ErrorType>
class Unexpected
{
    private:
    ErrorType error_;

    public:
    Unexpected(const ErrorType& rhs) : error_{rhs} {}
    Unexpected(ErrorType&& rhs) : error_{rhs} {}

    Unexpected() = delete;
    Unexpected(const Unexpected<ErrorType>&) = delete;
    Unexpected& operator=(const Unexpected<ErrorType>&) = delete;
    Unexpected(Unexpected<ErrorType>&&) = default;
    Unexpected& operator=(Unexpected<ErrorType>&&) = default;
    ~Unexpected() = default;

    ErrorType& error() & { return error_; }
    const ErrorType error() const& { return error_; }
    ErrorType&& error() && { return error_; }
};


template<typename ResultType, typename ErrorType>
class Expected
{
    private:
    union
    {
        ResultType result_;
        ErrorType error_;
    };
    bool ok_{false};

    public:
    Expected() = delete;

    template<typename U = ResultType> explicit Expected(U&&); // Accept things that convert to ResultType in explicit constructor
    Expected(const ResultType&);
    Expected(const Unexpected<ErrorType>&);
    Expected(Unexpected<ErrorType>&&);
    Expected(const Expected& rhs);
    Expected(Expected&& rhs);
    Expected& operator=(const Expected&);
    Expected& operator=(Expected&&);
    ~Expected();

    bool has_result() const { return ok_; }

    ResultType& result() & { return result_; }
    const ResultType& result() const& { return result_; }
    ResultType&& result() && { return result_; }

    ErrorType& error() & { return error_; }
    const ErrorType error() const& { return error_; }
    ErrorType&& error() && { return error_; }

    std::enable_if<std::is_nothrow_move_constructible<ResultType>::value
        && std::is_nothrow_constructible<ErrorType>::value>
    //    && std::is_swappable<ResultType&>::value
    //    && std::is_swappable<ErrorType&>>
    swap(Expected<ResultType, ErrorType>& rhs);

};

template<class ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(const ResultType& rhs)
    : ok_{true}
{
    new (&result_) ResultType(rhs);
}

template<class ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(const Unexpected<ErrorType>& err) :
    ok_{false}
{
    new (&error_) ErrorType(err);
}

template<class ResultType, typename ErrorType>
Expected<ResultType, ErrorType>::Expected(Unexpected<ErrorType>&& err) :
    ok_{false}
{
    new (&error_) ErrorType(std::move(err.error()));
}

template<typename ResultType, typename ErrorType>
template<typename U> Expected<ResultType, ErrorType>::Expected(U&& rhs) :
    ok_{true}
{
    new (&result_) ResultType(std::forward<U>(rhs));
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
Expected<ResultType, ErrorType>::Expected(Expected&& rhs) :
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
Expected<ResultType, ErrorType>& Expected<ResultType, ErrorType>::operator=(Expected&& rhs)
{
    Expected<ResultType, ErrorType> tmp{std::move(rhs)};
    tmp.swap(*this);
    return *this;
}

template<typename ResultType, typename ErrorType>
std::enable_if<std::is_nothrow_move_constructible<ResultType>::value
    && std::is_nothrow_constructible<ErrorType>::value>
//    && std::is_swappable<ResultType&>::value
//    && std::is_swappable<ErrorType&>>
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
    
} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
