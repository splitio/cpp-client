#ifndef SPLITIO_COMPONENTS_MODELS_MATCHERS_HPP
#define SPLITIO_COMPONENTS_MODELS_MATCHERS_HPP

#include <string>
#include <set>
#include <regex>

#include <splitio/foundation/coreutil/expected.hpp>


namespace splitio {
namespace components {
namespace models {

enum class NumericDataType
{
    Number,
    Datetime
};

class Matcher
{
    public:
    enum class Type
    {
        AllKeys,
        InSegment,
        Whitelist,
        EqualTo,
        GreaterThanOrEqualTo,
        LessThanOrEqualTo,
        Between,
        EqualToSet,
        PartOfSet,
        ContainsAllOfSet,
        ContainsAnyOfSet,
        StartsWith,
        EndsWith,
        ContainsString,
        InSplitTreatment,
        EqualToBoolean,
        MatchesString,
    };

    Matcher(Type type, bool negate, std::string attribute);
    virtual ~Matcher() = default;
    Matcher(const Matcher&) = default;
    Matcher(Matcher&&) = default;
    Matcher& operator=(const Matcher&) = default;
    Matcher& operator=(Matcher&&) noexcept = default;

    Type type() const;
    bool negate() const;
    const std::string& attribute() const;

    private:
    bool negate_;
    Type type_;
    std::string attribute_;
};


class AllKeysMatcher : public Matcher
{
    public:
    AllKeysMatcher(Matcher::Type type, bool negate, std::string attribute);
    AllKeysMatcher() = delete;
    ~AllKeysMatcher() override = default;
    AllKeysMatcher(const AllKeysMatcher&) = default;
    AllKeysMatcher(AllKeysMatcher&&) noexcept = default;
    AllKeysMatcher& operator=(const AllKeysMatcher&) = default;
    AllKeysMatcher& operator=(AllKeysMatcher&&) noexcept = default;
};


class InSegmentMatcher : public Matcher
{
    public:
    InSegmentMatcher(Matcher::Type type, bool negate, std::string attribute, std::string segment_name);
    InSegmentMatcher() = delete;
    ~InSegmentMatcher() override = default;
    InSegmentMatcher(const InSegmentMatcher&) = default;
    InSegmentMatcher(InSegmentMatcher&&) noexcept = default;
    InSegmentMatcher& operator=(const InSegmentMatcher&) = default;
    InSegmentMatcher& operator=(InSegmentMatcher&&) = default;

    const std::string& segment_name() const;

    private:
    std::string segment_name_;
};


class UnaryNumericMatcher : public Matcher
{
    public:

    UnaryNumericMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);
    UnaryNumericMatcher() = delete;
    ~UnaryNumericMatcher() override = default;
    UnaryNumericMatcher(const UnaryNumericMatcher&) = default;
    UnaryNumericMatcher(UnaryNumericMatcher&&) noexcept = default;
    UnaryNumericMatcher& operator=(const UnaryNumericMatcher&) = default;
    UnaryNumericMatcher& operator=(UnaryNumericMatcher&&) = default;

    int64_t value() const;
    NumericDataType data_type() const;

    protected:
    int64_t value_;
    NumericDataType data_type_;
};

class BetweenMatcher : public Matcher
{
    public:

    BetweenMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t start, int64_t end, NumericDataType data_type);
    BetweenMatcher() = delete;
    ~BetweenMatcher() override = default;
    BetweenMatcher(const BetweenMatcher&) = default;
    BetweenMatcher(BetweenMatcher&&) noexcept = default;
    BetweenMatcher& operator=(const BetweenMatcher&) = default;
    BetweenMatcher& operator=(BetweenMatcher&&) = default;

    int64_t start() const;
    int64_t end() const;
    NumericDataType data_type() const;

    protected:
    int64_t start_;
    int64_t end_;
    NumericDataType data_type_;
};


class EqualToMatcher : public UnaryNumericMatcher
{
    public:
    EqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);
    EqualToMatcher() = delete;
    ~EqualToMatcher() override = default;
    EqualToMatcher(const EqualToMatcher&) = default;
    EqualToMatcher(EqualToMatcher&&) noexcept = default;
    EqualToMatcher& operator=(const EqualToMatcher&) = default;
    EqualToMatcher& operator=(EqualToMatcher&&) = default;
};


class GreaterThanOrEqualToMatcher : public UnaryNumericMatcher
{
    public:
    GreaterThanOrEqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);
    GreaterThanOrEqualToMatcher() = delete;
    ~GreaterThanOrEqualToMatcher() override = default;
    GreaterThanOrEqualToMatcher(const GreaterThanOrEqualToMatcher&) = default;
    GreaterThanOrEqualToMatcher(GreaterThanOrEqualToMatcher&&) noexcept = default;
    GreaterThanOrEqualToMatcher& operator=(const GreaterThanOrEqualToMatcher&) = default;
    GreaterThanOrEqualToMatcher& operator=(GreaterThanOrEqualToMatcher&&) = default;
};


class LessThanOrEqualToMatcher : public UnaryNumericMatcher
{
    public:
    LessThanOrEqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);
    LessThanOrEqualToMatcher() = delete;
    ~LessThanOrEqualToMatcher() override = default;
    LessThanOrEqualToMatcher(const LessThanOrEqualToMatcher&) = default;
    LessThanOrEqualToMatcher(LessThanOrEqualToMatcher&&) noexcept = default;
    LessThanOrEqualToMatcher& operator=(const LessThanOrEqualToMatcher&) = default;
    LessThanOrEqualToMatcher& operator=(LessThanOrEqualToMatcher&&) = default;
};


class SetMatcher : public Matcher
{
    public:

    using set_t = std::set<std::string>;

    SetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);
    SetMatcher() = delete;
    ~SetMatcher() override = default;
    SetMatcher(const SetMatcher&) = default;
    SetMatcher(SetMatcher&&) noexcept = default;
    SetMatcher& operator=(const SetMatcher&) = default;
    SetMatcher& operator=(SetMatcher&&) = default;

    const set_t& set() const;

    protected:
    std::set<std::string> set_;
};


class EqualToSetMatcher : public SetMatcher
{
    public:
    EqualToSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);
    EqualToSetMatcher() = delete;
    ~EqualToSetMatcher() override = default;
    EqualToSetMatcher(const EqualToSetMatcher&) = default;
    EqualToSetMatcher(EqualToSetMatcher&&) noexcept = default;
    EqualToSetMatcher& operator=(const EqualToSetMatcher&) = default;
    EqualToSetMatcher& operator=(EqualToSetMatcher&&) = default;
};


class PartOfSetMatcher : public SetMatcher
{
    public:
    PartOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);
    PartOfSetMatcher() = delete;
    ~PartOfSetMatcher() override = default;
    PartOfSetMatcher(const PartOfSetMatcher&) = default;
    PartOfSetMatcher(PartOfSetMatcher&&) noexcept = default;
    PartOfSetMatcher& operator=(const PartOfSetMatcher&) = default;
    PartOfSetMatcher& operator=(PartOfSetMatcher&&) = default;
};


class ContainsAllOfSetMatcher : public SetMatcher
{
    public:
    ContainsAllOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);
    ContainsAllOfSetMatcher() = delete;
    ~ContainsAllOfSetMatcher() override = default;
    ContainsAllOfSetMatcher(const ContainsAllOfSetMatcher&) = default;
    ContainsAllOfSetMatcher(ContainsAllOfSetMatcher&&) noexcept = default;
    ContainsAllOfSetMatcher& operator=(const ContainsAllOfSetMatcher&) = default;
    ContainsAllOfSetMatcher& operator=(ContainsAllOfSetMatcher&&) = default;
};


class ContainsAnyOfSetMatcher : public SetMatcher
{
    public:
    ContainsAnyOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);
    ContainsAnyOfSetMatcher() = delete;
    ~ContainsAnyOfSetMatcher() override = default;
    ContainsAnyOfSetMatcher(const ContainsAnyOfSetMatcher&) = default;
    ContainsAnyOfSetMatcher(ContainsAnyOfSetMatcher&&) noexcept = default;
    ContainsAnyOfSetMatcher& operator=(const ContainsAnyOfSetMatcher&) = default;
    ContainsAnyOfSetMatcher& operator=(ContainsAnyOfSetMatcher&&) = default;
};


class StringMatcher : public Matcher
{
    public:

    using whitelist_t = std::set<std::string>;

    StringMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);
    StringMatcher() = delete;
    ~StringMatcher() override = default;
    StringMatcher(const StringMatcher&) = default;
    StringMatcher(StringMatcher&&) noexcept = default;
    StringMatcher& operator=(const StringMatcher&) = default;
    StringMatcher& operator=(StringMatcher&&) = default;

    const std::set<std::string>& whitelist() const;

    protected:
    std::set<std::string> whitelist_;
};


class WhitelistMatcher : public StringMatcher
{
    public:
    WhitelistMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);
    WhitelistMatcher() = delete;
    ~WhitelistMatcher() override = default;
    WhitelistMatcher(const WhitelistMatcher&) = default;
    WhitelistMatcher(WhitelistMatcher&&) noexcept = default;
    WhitelistMatcher& operator=(const WhitelistMatcher&) = default;
    WhitelistMatcher& operator=(WhitelistMatcher&&) = default;
};


class StartsWithMatcher : public StringMatcher
{
    public:
    StartsWithMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);
    StartsWithMatcher() = delete;
    ~StartsWithMatcher() override = default;
    StartsWithMatcher(const StartsWithMatcher&) = default;
    StartsWithMatcher(StartsWithMatcher&&) noexcept = default;
    StartsWithMatcher& operator=(const StartsWithMatcher&) = default;
    StartsWithMatcher& operator=(StartsWithMatcher&&) = default;
};


class EndsWithMatcher : public StringMatcher
{
    public:
    EndsWithMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);
    EndsWithMatcher() = delete;
    ~EndsWithMatcher() override = default;
    EndsWithMatcher(const EndsWithMatcher&) = default;
    EndsWithMatcher(EndsWithMatcher&&) noexcept = default;
    EndsWithMatcher& operator=(const EndsWithMatcher&) = default;
    EndsWithMatcher& operator=(EndsWithMatcher&&) = default;
};


class ContainsStringMatcher : public StringMatcher
{
    public:
    ContainsStringMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);
    ContainsStringMatcher() = delete;
    ~ContainsStringMatcher() override = default;
    ContainsStringMatcher(const ContainsStringMatcher&) = default;
    ContainsStringMatcher(ContainsStringMatcher&&) noexcept = default;
    ContainsStringMatcher& operator=(const ContainsStringMatcher&) = default;
    ContainsStringMatcher& operator=(ContainsStringMatcher&&) = default;
};


class DependencyMatcher : public Matcher
{
    public:
    DependencyMatcher(Matcher::Type type, bool negate, std::string attribute, std::string split, std::string treatment);
    DependencyMatcher() = delete;
    ~DependencyMatcher() override = default;
    DependencyMatcher(const DependencyMatcher&) = default;
    DependencyMatcher(DependencyMatcher&&) noexcept = default;
    DependencyMatcher& operator=(const DependencyMatcher&) = default;
    DependencyMatcher& operator=(DependencyMatcher&&) = default;

    const std::string& split() const;
    const std::string& treatment() const;

    private:
    std::string split_;
    std::string treatment_;
};


class BooleanMatcher : public Matcher
{
    public:
    BooleanMatcher(Matcher::Type type, bool negate, std::string attribute, bool value);
    BooleanMatcher() = delete;
    ~BooleanMatcher() override = default;
    BooleanMatcher(const BooleanMatcher&) = default;
    BooleanMatcher(BooleanMatcher&&) noexcept = default;
    BooleanMatcher& operator=(const BooleanMatcher&) = default;
    BooleanMatcher& operator=(BooleanMatcher&&) = default;

    bool value() const;

    private:
    bool value_;
};


class RegexMatcher : public Matcher
{
    public:
    RegexMatcher(Matcher::Type type, bool negate, std::string attribute, std::regex regex);
    RegexMatcher() = delete;
    ~RegexMatcher() override = default;
    RegexMatcher(const RegexMatcher&) = default;
    RegexMatcher(RegexMatcher&&) noexcept = default;
    RegexMatcher& operator=(const RegexMatcher&) = default;
    RegexMatcher& operator=(RegexMatcher&&) = default;

    const std::regex& regex() const;

    private:
    std::regex regex_;
};

} // namespace models
} // namespace components
} // namespace splitio

#endif
