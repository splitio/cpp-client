#ifndef SPLIT_CLIENT_SIDE_FLAVOR_HPP_
#define SPLIT_CLIENT_SIDE_FLAVOR_HPP_

#include <memory>
#include <string>

#include "runtime/flavor.hpp"

namespace split::runtime {

// The client-side flavor: serves the matching keys of one device and keeps a persistent cache.
std::shared_ptr<const Flavor> MakeClientSideFlavor(std::string matching_key);

}  // namespace split::runtime

#endif
