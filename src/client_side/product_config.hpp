#ifndef SPLIT_CLIENT_SIDE_PRODUCT_CONFIG_HPP_
#define SPLIT_CLIENT_SIDE_PRODUCT_CONFIG_HPP_

#include "sdk/edition.hpp"
#include "split/client_side/config.hpp"

namespace split::detail {

// The client-side settings, handed to the SDK core as an opaque `ProductConfig` and read back by the client-side
// edition. It only refers to the caller's configuration, which outlives the call that creates the factory.
struct ClientProductConfig final : ProductConfig {
    explicit ClientProductConfig(const client_side::Config& config) : config(config) {}
    const client_side::Config& config;
};

}  // namespace split::detail

#endif
