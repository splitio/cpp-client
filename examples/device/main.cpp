#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>

#include "split/client_side.hpp"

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
        config.set_streaming_enabled(false);
        // SDK lines go to stderr at WARN and above; they never contain the SDK key, keys or credentials.
        // Run with SPLIT_LOG_LEVEL=debug to see every request and update.
        split::client_side::SplitFactory factory(sdk_key, matching_key, config);
        try {
            // The client-side SDK has no blocking wait (as in the Dart and JavaScript SDKs): wait for the events.
            std::mutex mutex;
            std::condition_variable changed;
            bool ready = false;
            bool timed_out = false;
            auto client = factory.client();
            client.On(split::SdkEvent::kSdkReady, [&](auto, auto) {
                std::lock_guard<std::mutex> lock(mutex);
                ready = true;
                changed.notify_all();
            });
            client.On(split::SdkEvent::kSdkReadyTimedOut, [&](auto, auto) {
                std::lock_guard<std::mutex> lock(mutex);
                timed_out = true;
                changed.notify_all();
            });
            {
                std::unique_lock<std::mutex> lock(mutex);
                changed.wait(lock, [&] { return ready || timed_out; });  // Config::ready_timeout bounds it
            }
            if (!ready)
                throw split::SdkError(split::SdkError::Kind::kTimeout, "not ready within Config::ready_timeout");
            const bool succeeded = client.GetTreatment(argv[1]) != "control";
            std::cout << (succeeded ? "Evaluation succeeded.\n" : "Evaluation used a safe fallback.\n");
            factory.Destroy();
            return succeeded ? 0 : 1;
        } catch (...) {
            factory.Destroy();
            throw;
        }
    } catch (...) {
        std::cerr << "Device SDK initialization or readiness failed.\n";
        return 1;
    }
}