#include <cstdio>
#include <split/client_side.hpp>

// Links the product and the commons it needs; the factory is refused (no such key) and does nothing.
int main() {
    split::client_side::Config config;
    config.set_logger([](split::LogLevel, const std::string&) {});
    auto factory = split::client_side::SplitFactory::Create("not-a-real-key", "device-1", config);
    std::printf("%s on %s\n", split::ClientSideSdkVersion(), split::CommonsVersion());
    factory.Destroy();
    return 0;
}
