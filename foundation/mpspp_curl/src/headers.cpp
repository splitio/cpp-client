#include <splitio/foundation/mpspp_curl/headers.hpp>
#include <iostream>
#include <curl/curl.h>

namespace splitio {
namespace foundation {
namespace mpspp_curl {

HeaderList::HeaderList(const http::Headers& headers) : 
    headers_{nullptr, &curl_slist_free_all},
    empty_{headers.empty()}
{
    curl_slist* slist{nullptr};
    for (const auto& header: headers) {
        std::string tmp;
        tmp.reserve(header.first.size() + header.second.size() + 4);
        tmp+= header.first;
        tmp+= ": ";
        tmp+= header.second;
        slist = curl_slist_append(slist, (header.first + ": " + header.second).c_str());
    }
    headers_.reset(slist);
}
const curl_slist* HeaderList::raw() const
{
    return headers_.get();
}

bool HeaderList::empty() const
{
    return empty_;
}

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio
