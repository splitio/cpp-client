#ifndef SPLIT_CORE_INPUT_HPP_
#define SPLIT_CORE_INPUT_HPP_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/int128.hpp"
#include "core/json.hpp"

namespace split::core {

enum class InputKind { kNull, kBool, kInt, kFloat, kStr, kList, kMap, kKey, kObject };

// A value the host passes to the public API before validation (Rust `Input`). Lists, maps and
// key objects are nested, so the fields a kind does not use stay empty.
class Input {
public:
    static Input Null();
    static Input boolean(bool value);
    static Input Integer(const Int128& value);
    static Input Floating(double value);
    static Input string(std::string value);
    static Input List(std::vector<Input> items);
    // `keys` and `values` are parallel and the keys are unique.
    static Input Map(std::vector<std::string> keys, std::vector<Input> values);
    // A Key object with a matching key and a bucketing key.
    static Input key(Input matching, Input bucketing);
    // Any other host-language object.
    static Input Object();

    // Booleans, numbers, strings, arrays and objects. Integers keep their exact value.
    static Input FromJson(const Json& value);

    InputKind kind() const noexcept { return kind_; }
    bool IsNull() const noexcept { return kind_ == InputKind::kNull; }
    // The text of a Str input, nullopt for every other kind.
    std::optional<std::string_view> AsStr() const noexcept;
    // Python's isinstance(value, Number): bool, int and float.
    bool IsPyNumber() const noexcept;

    // List items, or the values of a Map.
    const std::vector<Input>& items() const noexcept { return items_; }
    // Keys of a Map, in the same order as items().
    const std::vector<std::string>& keys() const noexcept { return keys_; }
    const Input& KeyMatching() const noexcept { return *matching_; }
    const Input& KeyBucketing() const noexcept { return *bucketing_; }

    // JSON form for evaluation and events. Key objects and opaque objects become null.
    Json ToJson() const;
    // The form an evaluation reads. As ToJson, except that a float attribute that is not finite stays a number
    // (a map's top-level values only), so a rule can tell an invalid number from a missing attribute.
    Json ToEvaluationJson() const;
    // The number as JSON: nullopt unless the input is an integer, or a finite float.
    std::optional<Json> AsNumber() const;

    // Python's str(value).
    std::string PyStr() const;
    // Python's repr(value).
    std::string PyRepr() const;

private:
    InputKind kind_ = InputKind::kNull;
    bool boolean_ = false;
    Int128 integer_;
    double floating_ = 0.0;
    std::string text_;
    std::vector<Input> items_;
    std::vector<std::string> keys_;
    std::shared_ptr<const Input> matching_;
    std::shared_ptr<const Input> bucketing_;
};

}  // namespace split::core

#endif
