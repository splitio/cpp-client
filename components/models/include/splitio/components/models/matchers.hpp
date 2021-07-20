#ifndef SPLITIO_COMPONENTS_MODELS_MATCHERS_HPP
#define SPLITIO_COMPONENTS_MODELS_MATCHERS_HPP

#include <string>
#include <set>
#include <regex>

namespace splitio {
namespace components {
namespace models {

enum class NumericDataType
{
    Number,
    Datetime
};

/// \brief  Matcher Base class
///
/// This class hierarchy is designed to live in the heap, and used with virtual inheritance.
/// The (not-yet-implemented) evaluate() method is defined by every concrete matcher to perform
/// a specific logic.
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

    /// \brief   Class constructor
    ///
    /// \param   type       Matcher type
    /// \param   negate     whether to negate the evaluation result
    /// \param   attribute  user attribute to use for evaluation purposes
    Matcher(Type type, bool negate, std::string attribute);

    /// @name Special Member functions
    /// @{
    Matcher() = delete;
    virtual ~Matcher() = default;
    Matcher(const Matcher&) = default;
    Matcher(Matcher&&) = default;
    Matcher& operator=(const Matcher&) = default;
    Matcher& operator=(Matcher&&) noexcept = default;
    /// @}

    /// \brief   Return the type of the matcher
    ///
    /// \return  enum calss associated to the matcher's type
    Type type() const;

    /// \brief   Return whether the matcher is negated or not
    ///
    /// \return  true if the matcher is negated. false otherwise 
    bool negate() const;

    /// \brief  Attribute used for targeting
    ///
    /// \return const reference to the attribute string
    const std::string& attribute() const;

    private:
    bool negate_;
    Type type_;
    std::string attribute_;
};


/// \brief  Matcher that always matches
class AllKeysMatcher : public Matcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param   type       Type of matcher
    /// \param   negate     Whether the matcher is negated
    /// \param   attribute  Attribute used for targeting
    AllKeysMatcher(Matcher::Type type, bool negate, std::string attribute);

    /// @name Defaulted/Deleted special member functions
    /// @{
    AllKeysMatcher() = delete;
    ~AllKeysMatcher() override = default;
    AllKeysMatcher(const AllKeysMatcher&) = default;
    AllKeysMatcher(AllKeysMatcher&&) noexcept = default;
    AllKeysMatcher& operator=(const AllKeysMatcher&) = default;
    AllKeysMatcher& operator=(AllKeysMatcher&&) noexcept = default;
    /// @}
};


class InSegmentMatcher : public Matcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param  type            Type of matcher
    /// \param  negate          Whether the matcher is negated
    /// \param  attribute       Attribute used for targeting
    /// \param  segment_name    Name of the segment to query
    InSegmentMatcher(Matcher::Type type, bool negate, std::string attribute, std::string segment_name);

    /// @name Defaulted/Deleted special member functions
    /// @{
    InSegmentMatcher() = delete;
    ~InSegmentMatcher() override = default;
    InSegmentMatcher(const InSegmentMatcher&) = default;
    InSegmentMatcher(InSegmentMatcher&&) noexcept = default;
    InSegmentMatcher& operator=(const InSegmentMatcher&) = default;
    InSegmentMatcher& operator=(InSegmentMatcher&&) = default;
    /// @}

    /// \brief  Name of the segment used for evaluations
    ///
    /// \return const reference to the segment name string
    const std::string& segment_name() const;

    private:
    std::string segment_name_;
};


class UnaryNumericMatcher : public Matcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  value       Value used for comparisons
    /// \param  data_type   Type of the value
    UnaryNumericMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);

    /// @name Defaulted/Deleted special member functions
    /// @{
    UnaryNumericMatcher() = delete;
    ~UnaryNumericMatcher() override = default;
    UnaryNumericMatcher(const UnaryNumericMatcher&) = default;
    UnaryNumericMatcher(UnaryNumericMatcher&&) noexcept = default;
    UnaryNumericMatcher& operator=(const UnaryNumericMatcher&) = default;
    UnaryNumericMatcher& operator=(UnaryNumericMatcher&&) = default;
    /// @}

    /// \brief  Value to compare
    ///
    /// \return Value used for comparisons
    int64_t value() const;

    /// \brief  Data type held by the matcher
    ///
    /// \return Data type
    NumericDataType data_type() const;

    protected:
    int64_t value_;
    NumericDataType data_type_;
};

class BetweenMatcher : public Matcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  start       Lower bound of the range
    /// \param  end         Upper bound of the range
    /// \param  data_type   Data type
    BetweenMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t start, int64_t end, NumericDataType data_type);

    /// @name Defaulted/Deleted special member functions
    /// @{
    BetweenMatcher() = delete;
    ~BetweenMatcher() override = default;
    BetweenMatcher(const BetweenMatcher&) = default;
    BetweenMatcher(BetweenMatcher&&) noexcept = default;
    BetweenMatcher& operator=(const BetweenMatcher&) = default;
    BetweenMatcher& operator=(BetweenMatcher&&) = default;
    /// @}

    /// \brief  Lower bound from the range used for comparisons
    ///
    /// \return Range start 
    int64_t start() const;

    /// \brief  Upper bound from the range used for comparisons
    ///
    /// \return Range end
    int64_t end() const;

    /// \brief  Data type held by the matcher
    ///
    /// \return Data type
    NumericDataType data_type() const;

    protected:
    int64_t start_;
    int64_t end_;
    NumericDataType data_type_;
};


class EqualToMatcher : public UnaryNumericMatcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param   type       Type of matcher
    /// \param   negate     Whether the matcher is negated
    /// \param   attribute  Attribute used for targeting
    /// \param  value       Value used for comparisons
    /// \param  data_type   Type of the value
    EqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);

    /// @name Defaulted/Deleted special member functions
    /// @{
    EqualToMatcher() = delete;
    ~EqualToMatcher() override = default;
    EqualToMatcher(const EqualToMatcher&) = default;
    EqualToMatcher(EqualToMatcher&&) noexcept = default;
    EqualToMatcher& operator=(const EqualToMatcher&) = default;
    EqualToMatcher& operator=(EqualToMatcher&&) = default;
    /// @}
};


class GreaterThanOrEqualToMatcher : public UnaryNumericMatcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param   type       Type of matcher
    /// \param   negate     Whether the matcher is negated
    /// \param   attribute  Attribute used for targeting
    /// \param  value       Value used for comparisons
    /// \param  data_type   Type of the value
    GreaterThanOrEqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);

    /// @name Defaulted/Deleted special member functions
    /// @{
    GreaterThanOrEqualToMatcher() = delete;
    ~GreaterThanOrEqualToMatcher() override = default;
    GreaterThanOrEqualToMatcher(const GreaterThanOrEqualToMatcher&) = default;
    GreaterThanOrEqualToMatcher(GreaterThanOrEqualToMatcher&&) noexcept = default;
    GreaterThanOrEqualToMatcher& operator=(const GreaterThanOrEqualToMatcher&) = default;
    GreaterThanOrEqualToMatcher& operator=(GreaterThanOrEqualToMatcher&&) = default;
    /// @}
};


class LessThanOrEqualToMatcher : public UnaryNumericMatcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param   type       Type of matcher
    /// \param   negate     Whether the matcher is negated
    /// \param   attribute  Attribute used for targeting
    /// \param  value       Value used for comparisons
    /// \param  data_type   Type of the value
    LessThanOrEqualToMatcher(Matcher::Type type, bool negate, std::string attribute, int64_t value, NumericDataType data_type);

    /// @name Defaulted/Deleted special member functions
    /// @{
    LessThanOrEqualToMatcher() = delete;
    ~LessThanOrEqualToMatcher() override = default;
    LessThanOrEqualToMatcher(const LessThanOrEqualToMatcher&) = default;
    LessThanOrEqualToMatcher(LessThanOrEqualToMatcher&&) noexcept = default;
    LessThanOrEqualToMatcher& operator=(const LessThanOrEqualToMatcher&) = default;
    LessThanOrEqualToMatcher& operator=(LessThanOrEqualToMatcher&&) = default;
    /// @}
};


class SetMatcher : public Matcher
{
    public:

    using set_t = std::set<std::string>;

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  set         Set containing the strings used for matching
    SetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);

    /// @name Defaulted/Deleted special member functions
    /// @{
    SetMatcher() = delete;
    ~SetMatcher() override = default;
    SetMatcher(const SetMatcher&) = default;
    SetMatcher(SetMatcher&&) noexcept = default;
    SetMatcher& operator=(const SetMatcher&) = default;
    SetMatcher& operator=(SetMatcher&&) = default;
    /// @}

    /// \brief  Get the set used for matching
    ///
    /// \return const reference to the set being held
    const set_t& set() const;

    protected:
    set_t set_;
};


class EqualToSetMatcher : public SetMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  set         Set containing the strings used for matching
    EqualToSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);

    /// @name Defaulted/Deleted special member functions
    /// @{
    EqualToSetMatcher() = delete;
    ~EqualToSetMatcher() override = default;
    EqualToSetMatcher(const EqualToSetMatcher&) = default;
    EqualToSetMatcher(EqualToSetMatcher&&) noexcept = default;
    EqualToSetMatcher& operator=(const EqualToSetMatcher&) = default;
    EqualToSetMatcher& operator=(EqualToSetMatcher&&) = default;
    /// @}
};


class PartOfSetMatcher : public SetMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  set         Set containing the strings used for matching
    PartOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);

    /// @name Defaulted/Deleted special member functions
    /// @{
    PartOfSetMatcher() = delete;
    ~PartOfSetMatcher() override = default;
    PartOfSetMatcher(const PartOfSetMatcher&) = default;
    PartOfSetMatcher(PartOfSetMatcher&&) noexcept = default;
    PartOfSetMatcher& operator=(const PartOfSetMatcher&) = default;
    PartOfSetMatcher& operator=(PartOfSetMatcher&&) = default;
    /// @}
};


class ContainsAllOfSetMatcher : public SetMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  set         Set containing the strings used for matching
    ContainsAllOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);

    /// @name Defaulted/Deleted special member functions
    /// @{
    ContainsAllOfSetMatcher() = delete;
    ~ContainsAllOfSetMatcher() override = default;
    ContainsAllOfSetMatcher(const ContainsAllOfSetMatcher&) = default;
    ContainsAllOfSetMatcher(ContainsAllOfSetMatcher&&) noexcept = default;
    ContainsAllOfSetMatcher& operator=(const ContainsAllOfSetMatcher&) = default;
    ContainsAllOfSetMatcher& operator=(ContainsAllOfSetMatcher&&) = default;
    /// @}
};


class ContainsAnyOfSetMatcher : public SetMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  set         Set containing the strings used for matching
    ContainsAnyOfSetMatcher(Matcher::Type type, bool negate, std::string attribute, set_t set);

    /// @name Defaulted/Deleted special member functions
    /// @{
    ContainsAnyOfSetMatcher() = delete;
    ~ContainsAnyOfSetMatcher() override = default;
    ContainsAnyOfSetMatcher(const ContainsAnyOfSetMatcher&) = default;
    ContainsAnyOfSetMatcher(ContainsAnyOfSetMatcher&&) noexcept = default;
    ContainsAnyOfSetMatcher& operator=(const ContainsAnyOfSetMatcher&) = default;
    ContainsAnyOfSetMatcher& operator=(ContainsAnyOfSetMatcher&&) = default;
    /// @}
};


class StringMatcher : public Matcher
{
    public:

    using whitelist_t = std::set<std::string>;

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  whitelist   Whitelist containing the strings used for matching
    StringMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);

    /// @name Defaulted/Deleted special member functions
    /// @{
    StringMatcher() = delete;
    ~StringMatcher() override = default;
    StringMatcher(const StringMatcher&) = default;
    StringMatcher(StringMatcher&&) noexcept = default;
    StringMatcher& operator=(const StringMatcher&) = default;
    StringMatcher& operator=(StringMatcher&&) = default;
    /// @}

    /// \brief  Return the whitelist
    ///
    /// \return Const reference to the whitelist set
    const whitelist_t& whitelist() const;

    protected:
    whitelist_t whitelist_;
};


class WhitelistMatcher : public StringMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  whitelist   Whitelist containing the strings used for matching
    WhitelistMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);

    /// @name Defaulted/Deleted special member functions
    /// @{
    WhitelistMatcher() = delete;
    ~WhitelistMatcher() override = default;
    WhitelistMatcher(const WhitelistMatcher&) = default;
    WhitelistMatcher(WhitelistMatcher&&) noexcept = default;
    WhitelistMatcher& operator=(const WhitelistMatcher&) = default;
    WhitelistMatcher& operator=(WhitelistMatcher&&) = default;
    /// @}
};


class StartsWithMatcher : public StringMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  whitelist   Whitelist containing the strings used for matching
    StartsWithMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);

    /// @name Defaulted/Deleted special member functions
    /// @{
    StartsWithMatcher() = delete;
    ~StartsWithMatcher() override = default;
    StartsWithMatcher(const StartsWithMatcher&) = default;
    StartsWithMatcher(StartsWithMatcher&&) noexcept = default;
    StartsWithMatcher& operator=(const StartsWithMatcher&) = default;
    StartsWithMatcher& operator=(StartsWithMatcher&&) = default;
    /// @}
};


class EndsWithMatcher : public StringMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  whitelist   Whitelist containing the strings used for matching
    EndsWithMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);

    /// @name Defaulted/Deleted special member functions
    /// @{
    EndsWithMatcher() = delete;
    ~EndsWithMatcher() override = default;
    EndsWithMatcher(const EndsWithMatcher&) = default;
    EndsWithMatcher(EndsWithMatcher&&) noexcept = default;
    EndsWithMatcher& operator=(const EndsWithMatcher&) = default;
    EndsWithMatcher& operator=(EndsWithMatcher&&) = default;
    /// @}
};


class ContainsStringMatcher : public StringMatcher
{
    public:

    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  whitelist   Whitelist containing the strings used for matching
    ContainsStringMatcher(Matcher::Type type, bool negate, std::string attribute, whitelist_t whitelist);

    /// @name Defaulted/Deleted special member functions
    /// @{
    ContainsStringMatcher() = delete;
    ~ContainsStringMatcher() override = default;
    ContainsStringMatcher(const ContainsStringMatcher&) = default;
    ContainsStringMatcher(ContainsStringMatcher&&) noexcept = default;
    ContainsStringMatcher& operator=(const ContainsStringMatcher&) = default;
    ContainsStringMatcher& operator=(ContainsStringMatcher&&) = default;
    /// @}
};


class DependencyMatcher : public Matcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  split       Split name
    /// \param  treatment   Treatments that match
    DependencyMatcher(Matcher::Type type, bool negate, std::string attribute, std::string split, std::string treatment);

    /// @name Defaulted/Deleted special member functions
    /// @{
    DependencyMatcher() = delete;
    ~DependencyMatcher() override = default;
    DependencyMatcher(const DependencyMatcher&) = default;
    DependencyMatcher(DependencyMatcher&&) noexcept = default;
    DependencyMatcher& operator=(const DependencyMatcher&) = default;
    DependencyMatcher& operator=(DependencyMatcher&&) = default;
    /// @}

    /// \brief  Return the name of the split that will be evaluated
    ///
    /// \return The split name held by the matcher
    const std::string& split() const;

    /// \brief  Return the treatment that shoud be returned when evaluatin gthe split
    ///
    /// \return const reference to the treatment string
    const std::string& treatment() const;

    private:
    std::string split_;
    std::string treatment_;
};


class BooleanMatcher : public Matcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  value       Boolean value used for matching
    BooleanMatcher(Matcher::Type type, bool negate, std::string attribute, bool value);

    /// @name Defaulted/Deleted special member functions
    /// @{
    BooleanMatcher() = delete;
    ~BooleanMatcher() override = default;
    BooleanMatcher(const BooleanMatcher&) = default;
    BooleanMatcher(BooleanMatcher&&) noexcept = default;
    BooleanMatcher& operator=(const BooleanMatcher&) = default;
    BooleanMatcher& operator=(BooleanMatcher&&) = default;
    /// @}

    /// \brief  Return the bool used for evaluation purposes
    ///
    /// \return Return the value stored by the matcher
    bool value() const;

    private:
    bool value_;
};


class RegexMatcher : public Matcher
{
    public:
    /// \brief   Constructor
    ///
    /// \param  type        Type of matcher
    /// \param  negate      Whether the matcher is negated
    /// \param  attribute   Attribute used for targeting
    /// \param  regex       Regex used for matching the key or attribute value
    RegexMatcher(Matcher::Type type, bool negate, std::string attribute, std::regex regex);

    /// @name Defaulted/Deleted special member functions
    /// @{
    RegexMatcher() = delete;
    ~RegexMatcher() override = default;
    RegexMatcher(const RegexMatcher&) = default;
    RegexMatcher(RegexMatcher&&) noexcept = default;
    RegexMatcher& operator=(const RegexMatcher&) = default;
    RegexMatcher& operator=(RegexMatcher&&) = default;
    /// @}

    /// \brief  Return the regex used for evaluation purposes
    ///
    /// \return const reference to the regex stored in the matcher
    const std::regex& regex() const;

    private:
    std::regex regex_;
};

} // namespace models
} // namespace components
} // namespace splitio

#endif
