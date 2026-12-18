#include "split/server_side.hpp"

#include "sdk/inner.hpp"
#include "sdk/try_create.hpp"
#include "server_side/product_config.hpp"

namespace split::server_side {

SplitFactory::SplitFactory(const std::string& sdk_key, const Config& config)
    : Factory(detail::Inner::Create(detail::ServerSideEdition(), sdk_key, SettingsOf(config),
                                    detail::ServerProductConfig(SettingsOf(config)), std::nullopt)) {}

CreateResult<SplitFactory> SplitFactory::TryCreate(const std::string& sdk_key, const Config& config) {
    return detail::TryCreate<SplitFactory>([&] { return SplitFactory(sdk_key, config); });
}

SplitClient SplitFactory::client() const { return SplitClient(inner()); }

void SplitFactory::BlockUntilReady(std::chrono::milliseconds timeout) const { inner()->BlockUntilReady(timeout); }

SplitFactory SplitFactory::Create(const std::string& sdk_key, const Config& config) {
    auto created = TryCreate(sdk_key, config);
    if (created.value) return std::move(*created.value);
    const runtime::Logger logger = detail::MakeLogger(SettingsOf(config).logger);
    logger.Error(std::string("factory instantiation failed, the factory does nothing: ") +
                 (created.error ? created.error->what() : "unknown error"));
    return SplitFactory(detail::Inner::CreateNoOp(SettingsOf(config), false));
}

}  // namespace split::server_side
