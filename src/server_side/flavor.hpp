#ifndef SPLIT_SERVER_SIDE_FLAVOR_HPP_
#define SPLIT_SERVER_SIDE_FLAVOR_HPP_

#include <memory>
#include <string>

#include "runtime/flavor.hpp"

namespace split::runtime {

// The server-side flavor: serves any key, polls segment definitions, no persistent cache.
std::shared_ptr<const Flavor> MakeServerSideFlavor();

}  // namespace split::runtime

#endif
