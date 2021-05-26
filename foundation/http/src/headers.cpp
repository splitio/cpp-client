#include <splitio/foundation/http/headers.hpp>

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::Headers& headers) {
    if (headers.empty()) {
        return os << "{}";
    }

    os << "{\n";
    for (const auto& item : headers) {
        os << '\t' << item.first << ": " << item.second << '\n';
    }
    return os << "}";

}
 
} // namespace std
