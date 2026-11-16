// The same local flags through the OpenFeature C++ API and the Split provider.
#include <split/openfeature.hpp>
#include "split/server_side.hpp"

#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

#include "openfeature/openfeature_api.h"

int main(int argc, char** argv) {
    split::server_side::Config config;
    config.split_file = argc > 1 ? argv[1] : SPLIT_SAMPLE_FLAGS;
    split::server_side::SplitFactory factory("localhost", config);

    auto& api = openfeature::OpenFeatureAPI::GetInstance();
    api.SetProviderAndWait(std::make_shared<split::SplitProvider>(factory, std::chrono::seconds(5)));
    auto client = api.GetClient();

    const auto user1 = openfeature::EvaluationContext::Builder().WithTargetingKey("user-1").build();
    const auto user2 = openfeature::EvaluationContext::Builder().WithTargetingKey("user-2").build();
    const bool on1 = client->GetBooleanValue("new_checkout", false, user1);
    const bool on2 = client->GetBooleanValue("new_checkout", true, user2);
    const std::string missing = client->GetStringValue("not_defined", "default", user1);
    std::printf("new_checkout user-1: %d, user-2: %d, not_defined: %s\n", on1, on2, missing.c_str());

    api.Shutdown();
    factory.Destroy();
    return on1 && !on2 && missing == "default" ? 0 : 1;
}
