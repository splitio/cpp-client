#include <cstdio>

#include <split/client_side.hpp>

int main() {
    split::client_side::Config config;
    config.set_logger([](split::LogLevel, const std::string&) {});

    // An invalid SDK key creates a NoOp factory, so this sample needs no network or credentials.
    auto factory = split::client_side::SplitFactory::Create("", "device-1", config);
    const bool control = factory.client().GetTreatment("example_flag") == "control";
    factory.Destroy();

    std::puts(control ? "Local client-side package resolved split-commons successfully" : "Unexpected treatment");
    return control ? 0 : 1;
}
