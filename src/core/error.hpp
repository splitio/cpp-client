#ifndef SPLIT_CORE_ERROR_HPP_
#define SPLIT_CORE_ERROR_HPP_

#include <stdexcept>
#include <string>

namespace split::core {

// A definition (flag, rule-based segment, matcher) that cannot be compiled.
class ParseError : public std::runtime_error {
public:
    explicit ParseError(const std::string& message) : std::runtime_error(message) {}
};

}  // namespace split::core

#endif
