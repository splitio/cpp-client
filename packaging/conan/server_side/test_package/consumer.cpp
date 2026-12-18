#include <cstdio>
#include <split/server_side.hpp>

// Links the product and the commons it needs: a factory in localhost mode with no file does nothing.
int main() {
    split::server_side::Config config;
    config.set_logger([](split::LogLevel, const std::string&) {});
    auto factory = split::server_side::SplitFactory::Create("localhost", config);
    std::printf("%s on %s\n", split::ServerSideSdkVersion(), split::CommonsVersion());
    factory.Destroy();
    return 0;
}
