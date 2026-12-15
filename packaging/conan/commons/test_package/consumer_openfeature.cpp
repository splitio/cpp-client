#include <cstdio>

#include <split/openfeature.hpp>
#include <split/version.hpp>

// Links the provider, the OpenFeature C++ SDK it bundles and Abseil, without needing a product factory.
int main() {
    auto ctx = openfeature::EvaluationContext::Builder().WithTargetingKey("user-1").WithAttribute("plan", "pro").build();
    const split::Attributes attributes = split::SplitProvider::attributes(ctx);
    std::printf("split-commons %s with the OpenFeature provider, %zu attribute(s)\n", split::CommonsVersion(),
                attributes.size());
    return attributes.size() == 1 ? 0 : 1;
}
