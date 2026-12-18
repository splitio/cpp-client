#ifndef SPLIT_TESTS_SANITIZE_HELPERS_HPP_
#define SPLIT_TESTS_SANITIZE_HELPERS_HPP_

#include <optional>
#include <string>

#include "client_side/product_config.hpp"
#include "sdk/inner.hpp"
#include "server_side/product_config.hpp"

// Sanitize and Inner::Create take the common settings and a product's own; these supply the product's defaults, for
// tests that look at the common settings only.
inline split::detail::Sanitized SanitizeServer(const split::CommonSettings& common, const std::string& sdk_key,
                                               split::core::Logs& logs, bool consumer = false) {
    const split::server_side::Settings product;
    return split::detail::Sanitize(split::detail::ServerSideEdition(), common,
                                   split::detail::ServerProductConfig(product), sdk_key, logs, consumer);
}

inline split::detail::Sanitized SanitizeClient(const split::CommonSettings& common, const std::string& sdk_key,
                                               split::core::Logs& logs, const std::string& device_key) {
    const split::client_side::Settings product;
    return split::detail::Sanitize(split::detail::ClientSideEdition(), common,
                                   split::detail::ClientProductConfig(product), sdk_key, logs, false, device_key);
}

// The same, for a public Config: the settings it holds are what the factory would sanitize.
inline split::detail::Sanitized SanitizeServer(const split::CommonConfig& config, const std::string& sdk_key,
                                               split::core::Logs& logs, bool consumer = false) {
    return SanitizeServer(split::detail::ConfigAccess::Settings(config), sdk_key, logs, consumer);
}

inline split::detail::Sanitized SanitizeClient(const split::CommonConfig& config, const std::string& sdk_key,
                                               split::core::Logs& logs, const std::string& device_key) {
    return SanitizeClient(split::detail::ConfigAccess::Settings(config), sdk_key, logs, device_key);
}

#endif
