#ifndef SPLIT_SDK_EVALUATION_ARGS_HPP_
#define SPLIT_SDK_EVALUATION_ARGS_HPP_

#include "split/types.hpp"

namespace split::detail {

// The public evaluation calls take their attributes and options by reference, with an empty default. The
// core takes "none" as a null pointer. An empty map and an options struct without properties both mean
// "none", so they are passed on as null and evaluate, record and report exactly as a call without them.
// Properties of a tracked event is the same type as Attributes, so this overload serves Track too.
inline const Attributes* Optional(const Attributes& attributes) {
    return attributes.empty() ? nullptr : &attributes;
}
inline const EvaluationOptions* Optional(const EvaluationOptions& options) {
    return options.properties ? &options : nullptr;
}
}  // namespace split::detail

#endif  // SPLIT_SDK_EVALUATION_ARGS_HPP_
