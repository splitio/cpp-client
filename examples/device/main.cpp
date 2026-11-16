#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include <split/split.hpp>
#include "split/client_side.hpp"

#ifdef SPLIT_SAMPLE_OPENFEATURE
#include <openfeature/openfeature_api.h>
#include <memory>
#include <split/openfeature.hpp>
#endif

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: split_device_sample FLAG_NAME\n"
                     "Set SPLIT_DEVICE_SDK_KEY_FILE to a protected client-side key file\n"
                     "and SPLIT_DEVICE_MATCHING_KEY to an approved test target.\n";
        return 2;
    }
    const char* key_file = std::getenv("SPLIT_DEVICE_SDK_KEY_FILE");
    const char* matching_key = std::getenv("SPLIT_DEVICE_MATCHING_KEY");
    if (!key_file || !*key_file || !matching_key || !*matching_key) {
        std::cerr << "A credential file and matching key are required.\n";
        return 2;
    }
    std::ifstream input(key_file);
    std::string sdk_key;
    if (!input || !std::getline(input, sdk_key)) {
        std::cerr << "Cannot read the client-side SDK credential file.\n";
        return 2;
    }
    if (!sdk_key.empty() && sdk_key.back() == '\r') sdk_key.pop_back();
    if (sdk_key.empty()) {
        std::cerr << "The client-side SDK credential file is empty.\n";
        return 2;
    }
    try {
        split::client_side::Config config;
        config.streaming_enabled = false;
        // Never print messages that could contain request details or credentials.
        config.logger = [](split::LogLevel, const std::string&) {};
        split::client_side::SplitFactory factory(sdk_key, matching_key, config);
        try {
#ifdef SPLIT_SAMPLE_OPENFEATURE
            auto& api = openfeature::OpenFeatureAPI::GetInstance();
            api.SetProviderAndWait(std::make_shared<split::SplitProvider>(factory, std::chrono::seconds(10)));
            // With no context target, the provider uses the factory's fixed device identity.
            const auto result = api.GetClient()->GetStringDetails(argv[1], "control");
            const bool succeeded = !result.GetErrorCode().has_value();
            api.Shutdown();
#else
            factory.BlockUntilReady(std::chrono::seconds(10));
            const auto result = factory.client().GetTreatmentDetails(argv[1]);
            const bool succeeded = !result.error.has_value();
#endif
            std::cout << (succeeded ? "Evaluation succeeded.\n" : "Evaluation used a safe fallback.\n");
            factory.Destroy();
            return succeeded ? 0 : 1;
        } catch (...) {
#ifdef SPLIT_SAMPLE_OPENFEATURE
            try {
                openfeature::OpenFeatureAPI::GetInstance().Shutdown();
            } catch (...) {
            }
#endif
            factory.Destroy();
            throw;
        }
    } catch (...) {
        std::cerr << "Device SDK initialization or readiness failed.\n";
        return 1;
    }
}