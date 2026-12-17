#ifndef SPLIT_SERVER_SIDE_PRODUCT_CONFIG_HPP_
#define SPLIT_SERVER_SIDE_PRODUCT_CONFIG_HPP_

#include "sdk/edition.hpp"
#include "split/server_side/config.hpp"

namespace split::detail {

// The server-side settings, handed to the SDK core as an opaque `ProductConfig` and read back by the server-side
// edition. It only refers to the caller's configuration, which outlives the call that creates the factory.
struct ServerProductConfig final : ProductConfig {
    explicit ServerProductConfig(const server_side::Config& config) : config(config) {}
    const server_side::Config& config;
};

}  // namespace split::detail

#endif
