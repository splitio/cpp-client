#include "split/version.hpp"

#include <string>

#include "check.hpp"

SPLIT_TEST(version_is_reported) {
    const char* reported = split::Version();
    CHECK(reported != nullptr);
    CHECK_EQ(std::string(reported), std::string("0.0.0"));
}
