#ifndef MPSPP_DRIVERS_CURL_HEADERS
#define MPSPP_DRIVERS_CURL_HEADERS

#include <memory>
#include <map>
#include <string>

#include <splitio/foundation/http/headers.hpp>

extern "C" {
    struct curl_slist;
}

namespace splitio {
namespace foundation {
namespace mpspp_curl {

/// \brief Wrapper for curl's own header implementation
class HeaderList    
{    
    public:    
    /// \brief  Default constructs a HeaderList    
    explicit HeaderList(const http::Headers&);    
    /// \brief  Copy-constructs a HeaderList    
    HeaderList(const HeaderList&) = delete;    
    /// \brief Move constructs a HeaderList    
    HeaderList(HeaderList&&) noexcept = default;    
    /// \brief Copy assignment operator    
    HeaderList& operator=(const HeaderList&) = delete;    
    /// \brief Move assignment operator    
    HeaderList& operator=(HeaderList&&) noexcept = default;    
    /// \brief  Default destructor    
    ~HeaderList() noexcept = default;    

    /// \brief  Access the raw headers pointer
    ///
    /// \return 
    const curl_slist* raw() const;

    /// \brief  Check whether the headers are empty
    ///
    /// \return true if there are no headers
    bool empty() const;

    private:
    std::unique_ptr<curl_slist, void(*)(curl_slist*)> headers_;    
    bool empty_{true};
};

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
