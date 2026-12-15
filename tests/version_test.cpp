#include "split/version.hpp"

#include <fstream>
#include <regex>
#include <sstream>
#include <string>

#include "check.hpp"

#ifndef SPLIT_TEST_CMAKE_LISTS
#error "SPLIT_TEST_CMAKE_LISTS is defined by CMakeLists.txt"
#endif
#ifndef SPLIT_TEST_PROJECT_VERSION
#error "SPLIT_TEST_PROJECT_VERSION is defined by CMakeLists.txt"
#endif

namespace {

// The VERSION given to project() in CMakeLists.txt, read from the file itself so that the compiled-in
// constant is compared with the source of truth and not with a second copy of the same variable.
std::string VersionDeclaredInCMakeLists() {
    std::ifstream in(SPLIT_TEST_CMAKE_LISTS);
    std::stringstream text;
    text << in.rdbuf();
    const std::string source = text.str();
    std::smatch match;
    if (!std::regex_search(source, match, std::regex(R"(project\([^)]*?\bVERSION\s+([0-9][0-9A-Za-z.+-]*))"))) {
        return {};
    }
    return match[1];
}

}  // namespace

SPLIT_TEST(version_is_reported) {
    const char* reported = split::Version();
    CHECK(reported != nullptr);
    if (reported == nullptr) return;
    CHECK(std::regex_match(reported, std::regex(R"(\d+\.\d+\.\d+)")));
}

SPLIT_TEST(version_matches_the_cmake_project_version) {
    const std::string declared = VersionDeclaredInCMakeLists();
    CHECK(!declared.empty());
    CHECK_EQ(std::string(split::Version()), declared);
    CHECK_EQ(std::string(split::Version()), std::string(SPLIT_TEST_PROJECT_VERSION));
}

SPLIT_TEST(each_flavor_has_its_own_well_formed_sdk_version) {
    const std::string version = split::Version();
    const std::string client = split::ClientSideSdkVersion();
    const std::string server = split::ServerSideSdkVersion();
    CHECK_EQ(client, "cpp_st-" + version);
    CHECK_EQ(server, "cpp_mt-" + version);
    CHECK(client != server);
    const std::regex form(R"(cpp_(st|mt)-\d+\.\d+\.\d+)");
    CHECK(std::regex_match(client, form));
    CHECK(std::regex_match(server, form));
}
