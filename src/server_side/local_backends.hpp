#ifndef SPLIT_SERVER_SIDE_LOCAL_BACKENDS_HPP_
#define SPLIT_SERVER_SIDE_LOCAL_BACKENDS_HPP_

#include <chrono>
#include <memory>
#include <optional>

#include "runtime/config.hpp"
#include "runtime/local_backend.hpp"
#include "runtime/sync.hpp"
#include "server_side/consumer.hpp"
#include "server_side/localhost.hpp"

namespace split::runtime {

// Localhost mode: definitions from a file; impressions only reach the listener, nothing is stored or sent.
std::unique_ptr<LocalBackend> MakeLocalFileBackend(LocalhostConfig config, EventSink sink, Logger logger,
                                                   core::ImpressionsMode impressions_mode);

// Consumer mode: definitions read from `backend`, recordings written to it.
std::unique_ptr<LocalBackend> MakeSharedStoreBackend(RuntimeConfig config, std::shared_ptr<ConsumerBackend> backend,
                                                     std::optional<Millis> local_cache_ttl);

}  // namespace split::runtime

#endif
