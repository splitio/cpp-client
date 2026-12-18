// Links the client-side SDK and nothing of the server-side one: see cmake/expect-absent-symbols.cmake.
// An invalid SDK key never starts the factory, so no network is used.
#include <cstdio>

#include "split/client_side.hpp"

int main() {
    split::client_side::Config config;
    config.set_logger([](split::LogLevel, const std::string&) {});
    auto factory = split::client_side::SplitFactory::Create("", "device-1", config);
    const bool control = factory.client().GetTreatment("flag") == "control";
    factory.Destroy();
    std::puts(control ? "ok" : "unexpected treatment");
    return control ? 0 : 1;
}
