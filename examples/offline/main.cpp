// Evaluates flags from a local file with the SDK key "localhost". Nothing is sent over the network.
#include <split/split.hpp>
#include "split/server_side.hpp"

#include <chrono>
#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    split::server_side::Config config;
    config.split_file = argc > 1 ? argv[1] : SPLIT_SAMPLE_FLAGS;

    try {
        split::server_side::SplitFactory factory("localhost", config);
        factory.BlockUntilReady(std::chrono::seconds(5));
        split::SplitClient client = factory.client();

        const std::string for_user1 = client.GetTreatment("user-1", "new_checkout");
        const std::string for_user2 = client.GetTreatment("user-2", "new_checkout");
        const split::TreatmentWithConfig with_config = client.GetTreatmentWithConfig("user-1", "new_checkout");
        const std::string missing = client.GetTreatment("user-1", "not_defined");
        std::printf("new_checkout user-1: %s %s\n", for_user1.c_str(), with_config.config.value_or("").c_str());
        std::printf("new_checkout user-2: %s\n", for_user2.c_str());
        std::printf("not_defined: %s\n", missing.c_str());
        factory.Destroy();

        const bool ok = for_user1 == "on" && for_user2 == "off" && missing == "control" && with_config.config;
        return ok ? 0 : 1;
    } catch (const split::SdkError& error) {
        std::fprintf(stderr, "split: %s\n", error.what());
        return 2;
    }
}
