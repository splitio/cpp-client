#include "split/version.hpp"

#include <fstream>
#include <regex>
#include <string>

#include "check.hpp"

#ifndef SPLIT_TEST_VERSIONS_DIR
#error "SPLIT_TEST_VERSIONS_DIR is defined by CMakeLists.txt"
#endif

namespace {

// A library's version as written in its file in versions/, read from the file itself so that the compiled-in
// constant is compared with the source of truth and not with a second copy of the same variable.
std::string DeclaredVersion(const std::string& library) {
    std::ifstream in(std::string(SPLIT_TEST_VERSIONS_DIR) + "/" + library);
    std::string line;
    std::getline(in, line);
    return line;
}

const std::regex kVersionForm(R"(\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?)");

}  // namespace

SPLIT_TEST(every_library_reports_a_well_formed_version) {
    CHECK(std::regex_match(std::string(split::CommonsVersion()), kVersionForm));
    CHECK(std::regex_match(std::string(split::ServerSideVersion()), kVersionForm));
    CHECK(std::regex_match(std::string(split::ClientSideVersion()), kVersionForm));
}

SPLIT_TEST(commons_retains_the_legacy_version_entry_point) {
    CHECK_EQ(std::string(split::version()), std::string(split::CommonsVersion()));
}

SPLIT_TEST(no_library_uses_the_placeholder_version) {
    CHECK(std::string(split::CommonsVersion()) != "0.0.0");
    CHECK(std::string(split::ServerSideVersion()) != "0.0.0");
    CHECK(std::string(split::ClientSideVersion()) != "0.0.0");
}

SPLIT_TEST(each_library_version_matches_its_file_in_versions) {
    CHECK(!DeclaredVersion("commons").empty());
    CHECK_EQ(std::string(split::CommonsVersion()), DeclaredVersion("commons"));
    CHECK_EQ(std::string(split::ServerSideVersion()), DeclaredVersion("server_side"));
    CHECK_EQ(std::string(split::ClientSideVersion()), DeclaredVersion("client_side"));
}

SPLIT_TEST(each_flavor_has_its_own_well_formed_sdk_version) {
    const std::string client = split::ClientSideSdkVersion();
    const std::string server = split::ServerSideSdkVersion();
    CHECK_EQ(client, "cpp_st-" + std::string(split::ClientSideVersion()));
    CHECK_EQ(server, "cpp_mt-" + std::string(split::ServerSideVersion()));
    CHECK(client != server);
    const std::regex form(R"(cpp_(st|mt)-\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?)");
    CHECK(std::regex_match(client, form));
    CHECK(std::regex_match(server, form));
}
