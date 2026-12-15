#include "split/openfeature.hpp"

#include <any>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include <locale.h>
#include <stdlib.h>
#if defined(__APPLE__) || defined(__FreeBSD__)
#include <xlocale.h>
#endif

#include "core/json.hpp"
#include "core/labels.hpp"

namespace split {

namespace {

using openfeature::ErrorCode;
using openfeature::Reason;

constexpr const char* kConfigMetadataKey = "config";

template <typename T>
std::unique_ptr<openfeature::ResolutionDetails<T>> MakeFailure(T value, ErrorCode code, Reason reason,
                                                               std::optional<std::string> variant,
                                                               std::string message) {
    return std::make_unique<openfeature::ResolutionDetails<T>>(std::move(value), reason, std::move(variant),
                                                               openfeature::FlagMetadata{}, code, std::move(message));
}

// strconv.ParseInt(s, 10, 64): an optional sign and decimal digits.
std::optional<int64_t> ParseInt(const std::string& s) {
    const char* first = s.data();
    const char* last = s.data() + s.size();
    if (first != last && *first == '+') {
        ++first;
        if (first != last && *first == '-') return std::nullopt;
    }
    if (first == last || *first == '+') return std::nullopt;
    int64_t v = 0;
    const auto [end, ec] = std::from_chars(first, last, v, 10);
    if (ec != std::errc() || end != last) return std::nullopt;
    return v;
}

bool IsDigit(char c, bool hex) {
    return (c >= '0' && c <= '9') || (hex && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')));
}

bool Iequals(const char* a, const char* b, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
        const char c = a[i] >= 'A' && a[i] <= 'Z' ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        if (c != b[i]) return false;
    }
    return true;
}

// strtod in the "C" locale, so the decimal point is always '.'.
double StrtodC(const char* s, char** end) {
#if defined(_WIN32)
    static const _locale_t c = _create_locale(LC_NUMERIC, "C");
    return c ? _strtod_l(s, end, c) : std::strtod(s, end);
#else
    static const locale_t c = newlocale(LC_NUMERIC_MASK, "C", static_cast<locale_t>(0));
    return c ? strtod_l(s, end, c) : std::strtod(s, end);
#endif
}

// strconv.ParseFloat(s, 64): Go float syntax (decimal, or hexadecimal with a 'p' exponent,
// '_' between digits), "inf"/"infinity" with an optional sign and "nan", in any case. Overflow
// is an error; underflow rounds towards zero.
std::optional<double> ParseDouble(const std::string& s) {
    std::size_t i = 0;
    const bool sign = !s.empty() && (s[0] == '+' || s[0] == '-');
    if (sign) i = 1;
    const std::size_t rest = s.size() - i;
    if ((rest == 3 && Iequals(s.data() + i, "inf", 3)) || (rest == 8 && Iequals(s.data() + i, "infinity", 8))) {
        return s[0] == '-' ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
    }
    if (!sign && s.size() == 3 && Iequals(s.data(), "nan", 3)) return std::numeric_limits<double>::quiet_NaN();

    std::string clean(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(i));
    const bool hex = s.size() - i > 2 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X');
    char saw = '^';  // Last character class, as in Go's underscoreOK: digit '0', '_', other '!'.
    if (hex) {
        clean += "0x";
        i += 2;
        saw = '0';
    }
    bool digits = false;
    bool dot = false;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (IsDigit(c, hex)) {
            digits = true;
            saw = '0';
        } else if (c == '_') {
            if (saw != '0') return std::nullopt;
            saw = '_';
            continue;
        } else if (c == '.' && !dot) {
            if (saw == '_') return std::nullopt;
            dot = true;
            saw = '!';
        } else {
            break;
        }
        clean += c;
    }
    if (!digits) return std::nullopt;
    if (i < s.size() && (hex ? (s[i] == 'p' || s[i] == 'P') : (s[i] == 'e' || s[i] == 'E'))) {
        if (saw == '_') return std::nullopt;
        clean += s[i++];
        saw = '!';
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) clean += s[i++];
        if (i >= s.size() || !IsDigit(s[i], false)) return std::nullopt;
        for (; i < s.size(); ++i) {
            if (IsDigit(s[i], false)) {
                saw = '0';
                clean += s[i];
            } else if (s[i] == '_' && saw == '0') {
                saw = '_';
            } else {
                return std::nullopt;
            }
        }
    } else if (hex) {
        return std::nullopt;
    }
    if (i != s.size() || saw == '_') return std::nullopt;

    errno = 0;
    char* end = nullptr;
    const double v = StrtodC(clean.c_str(), &end);
    if (end != clean.c_str() + clean.size() || (errno == ERANGE && std::isinf(v))) return std::nullopt;
    return v;
}

openfeature::Value ToValue(const core::Json& j) {
    switch (j.type()) {
        case core::Json::value_t::boolean: return openfeature::Value(j.get<bool>());
        case core::Json::value_t::number_integer: return openfeature::Value(j.get<int64_t>());
        case core::Json::value_t::number_unsigned: {
            const auto u = j.get<std::uint64_t>();
            if (u <= static_cast<std::uint64_t>(INT64_MAX)) return openfeature::Value(static_cast<int64_t>(u));
            return openfeature::Value(static_cast<double>(u));
        }
        case core::Json::value_t::number_float: return openfeature::Value(j.get<double>());
        case core::Json::value_t::string: return openfeature::Value(j.get<std::string>());
        case core::Json::value_t::array: {
            std::vector<openfeature::Value> list;
            for (const auto& item : j) list.push_back(ToValue(item));
            return openfeature::Value(list);
        }
        case core::Json::value_t::object: {
            std::map<std::string, openfeature::Value> map;
            for (const auto& [k, v] : j.items()) map.emplace(k, ToValue(v));
            return openfeature::Value(map);
        }
        default: return openfeature::Value();
    }
}

template <typename T>
bool Put(Attributes& out, const std::string& key, const std::any& value) {
    if (const T* v = std::any_cast<T>(&value)) {
        if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, std::string> || std::is_same_v<T, double>) {
            out[key] = *v;
        } else if constexpr (std::is_same_v<T, float>) {
            out[key] = static_cast<double>(*v);
        } else if constexpr (std::is_same_v<T, const char*> || std::is_same_v<T, std::string_view>) {
            out[key] = std::string(*v);
        } else if constexpr (std::is_same_v<T, std::vector<std::string>>) {
            out[key] = *v;
        } else if constexpr (std::is_same_v<T, std::chrono::system_clock::time_point>) {
            out[key] = static_cast<std::int64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(v->time_since_epoch()).count());
        } else if constexpr (std::is_same_v<T, openfeature::Value>) {
            if (auto b = v->AsBool()) {
                out[key] = *b;
            } else if (auto s = v->AsString()) {
                out[key] = *s;
            } else if (auto d = v->AsDouble()) {
                // The vendored Value has no IsInt/IsDouble: AsInt() rounds a double and AsDouble()
                // widens an int. A fractional (or out of int64 range) number can only be a double and
                // is kept as is; a whole number in range is an integer attribute.
                constexpr double kTwo63 = 9223372036854775808.0;
                if (std::isfinite(*d) && *d == std::floor(*d) && *d >= -kTwo63 && *d < kTwo63) {
                    out[key] = *v->AsInt();
                } else {
                    out[key] = *d;
                }
            } else if (auto t = v->AsDateTime()) {
                out[key] = static_cast<std::int64_t>(
                    std::chrono::duration_cast<std::chrono::milliseconds>(t->time_since_epoch()).count());
            } else if (const auto* list = v->AsList()) {
                std::vector<std::string> strings;
                for (const auto& item : *list) {
                    auto s = item.AsString();
                    if (!s) return true;
                    strings.push_back(std::move(*s));
                }
                out[key] = std::move(strings);
            }
        } else {
            if constexpr (std::is_unsigned_v<T> && sizeof(T) >= sizeof(std::int64_t)) {
                if (*v > static_cast<T>(std::numeric_limits<std::int64_t>::max())) return true;
            }
            out[key] = static_cast<std::int64_t>(*v);
        }
        return true;
    }
    return false;
}

struct ControlError {
    ErrorCode code;
    Reason reason;
    const char* message;
};

// Why the SDK returned control. A missing flag keeps the DEFAULT reason, as in the Go provider.
// Without an error the flag exists and its rules produced control (for example an unsupported
// matcher, or a killed flag whose default treatment is control).
ControlError MakeControlError(std::optional<EvaluationError> error) {
    if (!error) return {ErrorCode::kGeneral, Reason::kError, "the flag exists but evaluated to control"};
    switch (*error) {
        case EvaluationError::kNotReady:
            return {ErrorCode::kProviderNotReady, Reason::kError, "the Split SDK is not ready"};
        case EvaluationError::kFlagNotFound: return {ErrorCode::kFlagNotFound, Reason::kDefault, "flag not found"};
        case EvaluationError::kInvalidInput:
            return {ErrorCode::kGeneral, Reason::kError, "invalid targeting key or flag name"};
        case EvaluationError::kException: break;
    }
    return {ErrorCode::kGeneral, Reason::kError, "exception during evaluation"};
}

Reason SuccessReason(const TreatmentDetails& details) {
    if (details.error) return Reason::kDefault;
    if (details.label && details.label->rfind(core::labels::kFallbackPrefix, 0) == 0) return Reason::kDefault;
    if (details.label == std::optional<std::string>("killed")) return Reason::kDisabled;
    if (details.label == std::optional<std::string>("default rule")) return Reason::kDefault;
    return Reason::kTargetingMatch;
}

}  // namespace

SplitProvider::SplitProvider(EvaluationTarget target, std::chrono::milliseconds ready_timeout)
    : target_(std::move(target)), ready_timeout_(ready_timeout) {}

openfeature::Metadata SplitProvider::GetMetadata() const { return openfeature::Metadata{"Split"}; }

absl::Status SplitProvider::Init(const openfeature::EvaluationContext&) {
    if (target_.factory.IsDestroyed()) return absl::FailedPreconditionError("the Split SDK has been destroyed");
    try {
        target_.factory.BlockUntilReady(ready_timeout_);
    } catch (const SdkError& e) {
        // A device that started offline with a persisted cache can still evaluate, from data
        // that may be stale, so the provider is usable; it becomes current once the sync works.
        if (target_.factory.status().ready_from_cache) return absl::OkStatus();
        return absl::UnavailableError(e.what());
    }
    return absl::OkStatus();
}

absl::Status SplitProvider::Shutdown() { return absl::OkStatus(); }

Attributes SplitProvider::attributes(const openfeature::EvaluationContext& ctx) {
    Attributes out;
    for (const auto& [key, value] : ctx.GetAttributes()) {
        (void)(Put<bool>(out, key, value) || Put<std::string>(out, key, value) || Put<const char*>(out, key, value) ||
               Put<int>(out, key, value) || Put<long>(out, key, value) || Put<long long>(out, key, value) ||
               Put<short>(out, key, value) || Put<unsigned short>(out, key, value) || Put<unsigned>(out, key, value) ||
               Put<unsigned long>(out, key, value) || Put<unsigned long long>(out, key, value) ||
               Put<double>(out, key, value) || Put<float>(out, key, value) || Put<std::string_view>(out, key, value) ||
               Put<std::vector<std::string>>(out, key, value) ||
               Put<std::chrono::system_clock::time_point>(out, key, value) || Put<openfeature::Value>(out, key, value));
    }
    return out;
}

template <typename T, typename Parse>
std::unique_ptr<openfeature::ResolutionDetails<T>> SplitProvider::Evaluate(std::string_view flag, T default_value,
                                                                           const openfeature::EvaluationContext& ctx,
                                                                           Parse parse) {
    auto key = ctx.GetTargetingKey();
    if (target_.bound_key) {
        if (!key || key->empty()) {
            key = *target_.bound_key;
        } else if (*key != *target_.bound_key) {
            return MakeFailure<T>(std::move(default_value), ErrorCode::kInvalidContext, Reason::kError, std::nullopt,
                                  "targeting key does not match the device key of this factory");
        }
    } else if (!key || key->empty()) {
        return MakeFailure<T>(std::move(default_value), ErrorCode::kTargetingKeyMissing, Reason::kError, std::nullopt,
                              "targeting key is required and missing");
    }
    if (target_.factory.IsDestroyed()) {
        return MakeFailure<T>(std::move(default_value), ErrorCode::kProviderFatal, Reason::kError, std::nullopt,
                              "the Split SDK has been destroyed");
    }
    const Attributes attrs = attributes(ctx);
    const TreatmentDetails result = target_.evaluate(std::string(*key), std::string(flag), attrs);
    if (result.treatment.empty() || result.treatment == "control") {
        const ControlError e = MakeControlError(result.error);
        return MakeFailure<T>(std::move(default_value), e.code, e.reason, std::nullopt, e.message);
    }
    std::optional<T> value = parse(result.treatment);
    if (!value) {
        return MakeFailure<T>(std::move(default_value), ErrorCode::kParseError, Reason::kError, result.treatment,
                              "error parsing treatment to requested type");
    }
    openfeature::FlagMetadata metadata;
    if (result.config && !result.config->empty()) metadata.data.emplace(kConfigMetadataKey, *result.config);
    return std::make_unique<openfeature::ResolutionDetails<T>>(std::move(*value), SuccessReason(result),
                                                               result.treatment, metadata);
}

absl::StatusOr<std::unique_ptr<openfeature::BoolResolutionDetails>> SplitProvider::GetBooleanEvaluation(
    std::string_view flag, bool default_value, const openfeature::EvaluationContext& ctx) {
    return Evaluate<bool>(flag, default_value, ctx, [](const std::string& t) -> std::optional<bool> {
        if (t == "on" || t == "true") return true;
        if (t == "off" || t == "false") return false;
        return std::nullopt;
    });
}

absl::StatusOr<std::unique_ptr<openfeature::StringResolutionDetails>> SplitProvider::GetStringEvaluation(
    std::string_view flag, std::string_view default_value, const openfeature::EvaluationContext& ctx) {
    return Evaluate<std::string>(flag, std::string(default_value), ctx,
                                 [](const std::string& t) -> std::optional<std::string> { return t; });
}

absl::StatusOr<std::unique_ptr<openfeature::IntResolutionDetails>> SplitProvider::GetIntegerEvaluation(
    std::string_view flag, int64_t default_value, const openfeature::EvaluationContext& ctx) {
    return Evaluate<int64_t>(flag, default_value, ctx, ParseInt);
}

absl::StatusOr<std::unique_ptr<openfeature::DoubleResolutionDetails>> SplitProvider::GetDoubleEvaluation(
    std::string_view flag, double default_value, const openfeature::EvaluationContext& ctx) {
    return Evaluate<double>(flag, default_value, ctx, ParseDouble);
}

absl::StatusOr<std::unique_ptr<openfeature::ObjectResolutionDetails>> SplitProvider::GetObjectEvaluation(
    std::string_view flag, openfeature::Value default_value, const openfeature::EvaluationContext& ctx) {
    return Evaluate<openfeature::Value>(flag, std::move(default_value), ctx,
                                        [](const std::string& t) -> std::optional<openfeature::Value> {
                                            const core::Json parsed = core::Json::parse(t, nullptr, false);
                                            if (!parsed.is_object()) return std::nullopt;
                                            return ToValue(parsed);
                                        });
}

}  // namespace split
