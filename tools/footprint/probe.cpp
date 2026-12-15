// Measures what the client-side SDK costs in memory and threads on this machine (Linux only: it
// reads /proc/self/status). It creates a client_side::SplitFactory against a fake service that serves
// N_FLAGS flags (see fake_service.py), waits for ready, evaluates every flag several times, and
// prints resident memory (VmRSS) and its high-water mark (VmHWM) at each stage, in kB.
//
//   probe BASE_URL N_FLAGS [ROUNDS]
#include <malloc.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include "split/client_side.hpp"

namespace {

// One numeric field of /proc/self/status, such as "VmRSS" (kB) or "Threads".
long ReadStatus(const std::string& field) {
    std::ifstream in("/proc/self/status");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind(field + ":", 0) == 0) return std::atol(line.c_str() + field.size() + 1);
    }
    return -1;
}

// glibc's view of the heap: bytes the program still holds ("live"), and the heap size including
// freed memory the allocator has kept ("heap"). Live far below rss means the allocator is retaining
// freed memory, not that the SDK holds it.
void Report(const char* stage) {
    const struct mallinfo2 heap = mallinfo2();
    std::printf("%-22s rss %7ld kB   peak %7ld kB   live %7zu kB   heap %7zu kB   threads %ld\n", stage,
                ReadStatus("VmRSS"), ReadStatus("VmHWM"), (heap.uordblks + heap.hblkhd) / 1024,
                (heap.arena + heap.hblkhd) / 1024, ReadStatus("Threads"));
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: probe BASE_URL N_FLAGS [ROUNDS]\n";
        return 2;
    }
    const std::string url = argv[1];
    const int flags = std::atoi(argv[2]);
    const int rounds = argc > 3 ? std::atoi(argv[3]) : 5;
    try {
        Report("before the SDK");
        split::client_side::Config config;
        config.urls = split::ServiceUrls::FromSplitProxy(url);
        config.streaming_enabled = false;
        config.logger = [](split::LogLevel, const std::string&) {};
        split::client_side::SplitFactory factory("probe-sdk-key", "device-1", config);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
        while (!factory.IsReady()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::cerr << "probe failed: readiness timed out\n";
                return 1;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        Report("ready");
        // Hand freed memory back: what is left is close to what the SDK really holds.
        malloc_trim(0);
        Report("ready, after trim");
        auto client = factory.client();
        int on = 0;
        for (int r = 0; r < rounds; ++r) {
            for (int i = 0; i < flags; ++i) on += client.GetTreatment("flag_" + std::to_string(i)) == "on";
        }
        Report("after evaluations");
        std::printf("%d flags, %d evaluation rounds, %d treatments were \"on\"\n", flags, rounds, on);
        factory.Destroy();
        Report("after Destroy");
    } catch (const std::exception& e) {
        std::cerr << "probe failed: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
