#ifndef SPLIT_TESTS_SERVER_CONFIG_HPP_
#define SPLIT_TESTS_SERVER_CONFIG_HPP_

#include <string>
#include <utility>

#include "runtime/config.hpp"
#include "server_side/flavor.hpp"
#include "server_side/flavor.hpp"
#include "split/version.hpp"

// A runtime configuration for the server-side product, which most runtime tests use.
inline split::runtime::RuntimeConfig ServerRuntimeConfig(std::string key) {
    return split::runtime::RuntimeConfig(std::move(key), split::runtime::MakeServerSideFlavor(),
                                         split::ServerSideSdkVersion());
}

#endif
