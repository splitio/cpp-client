#ifndef MPSPP_DRIVERS_CURL_HEADERS
#define MPSPP_DRIVERS_CURL_HEADERS

#include <memory>
#include <map>
#include <string>

extern "C" {
    struct curl_slist;
}

namespace splitio {
namespace foundation {
namespace mpspp_curl {

using Headers = std::map<std::string, std::string>;

class HeaderList    
{    
    public:    
    /// \brief  Default constructs a HeaderList    
    HeaderList(const Headers&);    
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
    const curl_slist* get() const;    
    private:    
    std::unique_ptr<curl_slist, void(*)(curl_slist*)> headers_;    
};

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
