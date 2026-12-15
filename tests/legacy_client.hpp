#ifndef SPLIT_TESTS_LEGACY_CLIENT_HPP_
#define SPLIT_TESTS_LEGACY_CLIENT_HPP_

#include "split/split.hpp"

// The handle every factory has through the split::Factory base: it takes the key on every call, and on a
// client-side factory accepts the keys that factory serves. client_side::SplitFactory::client() hides it
// with the key-bound client, so a test that wants the per-call form (the OpenFeature provider uses it) asks
// for it through the base.
inline split::SplitClient LegacyClient(const split::Factory& factory) { return factory.client(); }

#endif
