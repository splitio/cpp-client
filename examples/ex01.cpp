#include <chrono>
#include <iostream>

#include <splitio/components/client/factory.hpp>

using splitio::components::client::Factory;
using splitio::components::client::models::SplitView;

void print_sv(const SplitView& sv)
{
    std::cout << "name: " << sv.name() << "\ncn: " << sv.change_number() << '\n';
    std::cout << "killed: " << sv.killed() << "\ntraffic_type: " << sv.traffic_type_name() << '\n';
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::cout << "need an apikey...\n";
        return 1;
    }
    std::string apikey{argv[1]};

    auto factory{Factory<>::build(apikey)};
    if (!factory.block_until_ready(std::chrono::seconds{5})) {
        std::cout << "sdk not ready after 5 secs.\n";
        return 2;
    }

    const auto& manager{factory.manager()};

    // Split names
    auto names{manager.split_names()};
    std::cout << "split names: [ ";
    for (const auto& s : names) {
        std::cout << s << " ";
    }
    std::cout << "]\n";

    // Print first split
    print_sv(manager.split(names[0]));
    std::cout << std::endl;

    // Print all SVs
    for (const auto& sv : manager.splits()) {
        print_sv(sv);
    }

    return 0;
}
