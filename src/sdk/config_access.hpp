#ifndef SPLIT_SDK_CONFIG_ACCESS_HPP_
#define SPLIT_SDK_CONFIG_ACCESS_HPP_

#include <memory>
#include <utility>

#include "sdk/settings.hpp"
#include "split/config.hpp"

namespace split::detail {

// The library's way into a public Config: the settings it points to, and a Config made from settings (the tests
// build settings field by field and hand them to a factory this way).
struct ConfigAccess {
    static const CommonSettings& Settings(const CommonConfig& config) noexcept { return *config.settings_; }
    static CommonSettings& Settings(CommonConfig& config) noexcept { return *config.settings_; }

    template <class Config, class ProductSettings>
    static Config Make(ProductSettings settings) {
        return Config(std::make_unique<ProductSettings>(std::move(settings)));
    }
};

}  // namespace split::detail

#endif
