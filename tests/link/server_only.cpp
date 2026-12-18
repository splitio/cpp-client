// Links the server-side SDK and nothing of the client-side one: see cmake/expect-absent-symbols.cmake.
// Runs localhost mode against a missing file, which needs no network.
#include <cstdio>

#include "split/server_side.hpp"

int main() {
    split::server_side::Config config;
    config.set_split_file("/nonexistent/split-link-test.json");
    config.set_logger([](split::LogLevel, const std::string&) {});
    auto factory = split::server_side::SplitFactory::Create("localhost", config);
    const bool control = factory.client().GetTreatment("user", "flag") == "control";
    factory.Destroy();
    std::puts(control ? "ok" : "unexpected treatment");
    return control ? 0 : 1;
}
