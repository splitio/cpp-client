#ifndef SPLIT_RUNTIME_NET_HPP_
#define SPLIT_RUNTIME_NET_HPP_

#include <optional>
#include <string>

namespace split::runtime {

// Address of the interface used for outbound IPv4 traffic, found by connecting a UDP socket
// (which sends nothing). nullopt when there is no route.
std::optional<std::string> OutboundIp();

}  // namespace split::runtime

#endif
