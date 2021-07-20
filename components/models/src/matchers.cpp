#include <splitio/components/models/matchers.hpp>

namespace splitio {
namespace components {
namespace models {

// Matcher
Matcher::Matcher(Type type, bool negate, std::string attribute) :
    negate_{negate},
    type_{type},
    attribute_{std::move(attribute)}
{}

Matcher::Type Matcher::type() const
{
    return type_;
}

bool Matcher::negate() const
{
    return negate_;
}

const std::string& Matcher::attribute() const
{
    return attribute_;
}


// All keys
AllKeysMatcher::AllKeysMatcher(Matcher::Type type, bool negate, std::string attribute) :
    Matcher{type, negate, std::move(attribute)}
{}


// Segment
InSegmentMatcher::InSegmentMatcher(Matcher::Type type, bool negate, std::string attribute, std::string segment_name) :
    Matcher{type, negate, std::move(attribute)},
    segment_name_{std::move(segment_name)}
{}

const std::string& InSegmentMatcher::segment_name() const
{
    return segment_name_;
}


// UnaryNumericMatcher
UnaryNumericMatcher::UnaryNumericMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type) :
    Matcher{type, negate, std::move(attribute)},
    value_{value},
    data_type_{data_type}
{}

int64_t UnaryNumericMatcher::value() const
{
    return value_;
}

NumericDataType UnaryNumericMatcher::data_type() const
{
    return data_type_;
}


// EqualToMatcher
EqualToMatcher::EqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type) :
    UnaryNumericMatcher{type, negate, std::move(attribute), value, data_type}
{}


// GreaterThanOrEqualToMatcher
GreaterThanOrEqualToMatcher::GreaterThanOrEqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type) :
    UnaryNumericMatcher{type, negate, std::move(attribute), value, data_type}
{}


// LessThanOrEqualToMatcher
LessThanOrEqualToMatcher::LessThanOrEqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type) :
    UnaryNumericMatcher{type, negate, std::move(attribute), value, data_type}
{}


// BetweenMatcher
BetweenMatcher::BetweenMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t start, int64_t end, NumericDataType data_type) :
    Matcher{type, negate, std::move(attribute)},
    start_{start},
    end_{end},
    data_type_{data_type}
{}

int64_t BetweenMatcher::start() const
{
    return start_;
}

int64_t BetweenMatcher::end() const
{
    return end_;
}

NumericDataType BetweenMatcher::data_type() const
{
    return data_type_;
}


// SetMatcher
SetMatcher::SetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set) :
    Matcher{type, negate, std::move(attribute)},
    set_{std::move(set)}
{}

const SetMatcher::set_t& SetMatcher::set() const
{
    return set_;
}


// EqualToSetMatcher
EqualToSetMatcher::EqualToSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set) :
    SetMatcher{type, negate, std::move(attribute), std::move(set)}
{}


// PartOfSetMatcher
PartOfSetMatcher::PartOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set) :
    SetMatcher{type, negate, std::move(attribute), std::move(set)}
{}


// ContainsAllOfSetMatcher
ContainsAllOfSetMatcher::ContainsAllOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set) :
    SetMatcher{type, negate, std::move(attribute), std::move(set)}
{}


// ContainsAnyOfSetMatcher
ContainsAnyOfSetMatcher::ContainsAnyOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set) :
    SetMatcher{type, negate, std::move(attribute), std::move(set)}
{}


// StringMatcher
StringMatcher::StringMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist) :
    Matcher{type, negate, std::move(attribute)},
    whitelist_{std::move(whitelist)}
{}

const StringMatcher::whitelist_t& StringMatcher::whitelist() const
{
    return whitelist_;
}


// WhitelistMatcher
WhitelistMatcher::WhitelistMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist) :
    StringMatcher{type, negate, std::move(attribute), std::move(whitelist)}
{}


// StartsWithMatcher
StartsWithMatcher::StartsWithMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist) :
    StringMatcher{type, negate, std::move(attribute), std::move(whitelist)}
{}


// StartsWithMatcher
EndsWithMatcher::EndsWithMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist) :
    StringMatcher{type, negate, std::move(attribute), std::move(whitelist)}
{}


// StartsWithMatcher
ContainsStringMatcher::ContainsStringMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist) :
    StringMatcher{type, negate, std::move(attribute), std::move(whitelist)}
{}


// DependencyMatcher
DependencyMatcher::DependencyMatcher(Matcher::Type type, bool negate, std::string attribute, std::string split, std::string treatment) :
    Matcher{type, negate, std::move(attribute)},
    split_{std::move(split)},
    treatment_{std::move(treatment)}
{}

const std::string& DependencyMatcher::split() const
{
    return split_;
}

const std::string& DependencyMatcher::treatment() const
{
    return treatment_;
}


// BooleanMatcher
BooleanMatcher::BooleanMatcher(Matcher::Type type, bool negate, std::string attribute, bool value) :
    Matcher{type, negate, std::move(attribute)},
    value_{value}
{}

 bool BooleanMatcher::value() const
{
    return value_;
}

// RegexMatcher
RegexMatcher::RegexMatcher(Matcher::Type type, bool negate, std::string attribute, std::regex regex) : 
    Matcher{type, negate, std::move(attribute)},
    regex_{std::move(regex)}
{}

const std::regex& RegexMatcher::regex() const
{
    return regex_;
}

} // namespace models
} // namespace components
} // namespace splitio
