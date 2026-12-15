#include <cstdio>
#include <type_traits>

#include <split/client_side.hpp>
#include <split/openfeature.hpp>

// The provider accepts this product's factory (found through the product header) and links with Abseil and the
// bundled OpenFeature C++ SDK.
static_assert(std::is_constructible_v<split::SplitProvider, const split::client_side::SplitFactory&>);

int main() {
    auto ctx = openfeature::EvaluationContext::Builder().WithTargetingKey("user-1").build();
    std::printf("%zu attribute(s)\n", split::SplitProvider::attributes(ctx).size());
    return 0;
}
