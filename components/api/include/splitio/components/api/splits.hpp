#include <splitio/components/api/client.hpp>
#include <string>

namespace splitio {
namespace components {
namespace api {

class SplitFetcher
{

    public:
    std::string fetch(int64_t change_number);

    private:
    HttpClient client_;
};

} // namespace api
} // namespace components
} // namespace splitio
