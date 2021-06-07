#ifndef SPLITIO_COMPONENTS_API_DTOS_MATCHERS_HPP
#define SPLITIO_COMPONENTS_API_DTOS_MATCHERS_HPP

#include <iterator>
#include <regex>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/serialization/common.hpp>
#include <splitio/foundation/serialization/basic.hpp>

#include <splitio/components/models/matchers.hpp>

namespace splitio {
namespace components {
namespace api {
namespace dtos {

template<
    typename Serializer,
    template<typename> class CreationPolicy = foundation::serialization::policies::PolimorphicUniquePointer
>
class MatcherMapper
{
    using Matcher = splitio::components::models::Matcher;

    public:
    using mapped_t      = Matcher;
    using creator_t     = CreationPolicy<mapped_t>;
    using return_t      = typename creator_t::return_t;
    using reference_t   = typename Serializer::reference_t;
    using iterator_t    = typename Serializer::iterator_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using Error         = typename Serializer::Error;

    static result_t from_reference(reference_t ref)
    {
        auto stype{ref.template get_key_as<std::string>("matcherType")};
        if (!stype.has_result()) return no_result_t{Error::DeserializationError};

        auto ptype{get_type(stype.result())};
        if (!ptype.has_result()) return no_result_t{Error::DeserializationError};
        auto type{ptype.result()};

        // get base properties
        auto e_negate{ref.template get_key_as<bool>("negate")};
        if (!e_negate.has_result()) return no_result_t{Error::DeserializationError};
        auto negate{e_negate.result()};

        // std::string attribute;
        auto attribute{ref.get_key("keySelector")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("attribute"); })
            .result_or("")};

        // construct the final matcher based on type.
        switch (type) {
            case Matcher::Type::AllKeys:
                return handle_all_keys(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::InSegment:
                return handle_in_segment(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::Whitelist:
            case Matcher::Type::StartsWith:
            case Matcher::Type::EndsWith:
            case Matcher::Type::ContainsString:
            case Matcher::Type::EqualToSet:
            case Matcher::Type::PartOfSet:
            case Matcher::Type::ContainsAllOfSet:
            case Matcher::Type::ContainsAnyOfSet:
                return handle_string_or_set(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::EqualTo:
            case Matcher::Type::GreaterThanOrEqualTo:
            case Matcher::Type::LessThanOrEqualTo:
                return handle_unary_numeric(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::Between:
                return handle_between(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::InSplitTreatment:
                return handle_dependency(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::EqualToBoolean:
                return handle_boolean(type, negate, std::move(attribute), std::move(ref));
            case Matcher::Type::MatchesString:
                return handle_regex(type, negate, std::move(attribute), std::move(ref));
            default:
                return no_result_t{Error::DeserializationError};
        }
    }

    private:
    
    static result_t handle_all_keys(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using splitio::components::models::AllKeysMatcher;
        (void) ref;
        return result_t{creator_t::template create<AllKeysMatcher>(type, negate, std::move(attribute))};
    }

    static result_t handle_in_segment(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using splitio::components::models::InSegmentMatcher;
        auto segment_name{ref.get_key("userDefinedSegmentMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("segmentName"); })
            .result_or("")};
        if (segment_name.empty()) return no_result_t{Error::DeserializationError};
        return result_t{creator_t::template create<InSegmentMatcher>(type, negate, std::move(attribute), std::move(segment_name))};
    }

    static result_t handle_string_or_set(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using models::WhitelistMatcher;
        using models::StartsWithMatcher;
        using models::EndsWithMatcher;
        using models::ContainsStringMatcher;
        using models::ContainsAllOfSetMatcher;
        using models::ContainsAnyOfSetMatcher;
        using models::PartOfSetMatcher;
        using models::EqualToSetMatcher;

        using StringMapper = foundation::serialization::StringMapper<Serializer>;
        using StringArrayMapper = foundation::serialization::ArrayMapper<StringMapper, Serializer>;
        auto whitelist_e{ref.get_key("whitelistMatcherData")
            .map([](iterator_t&& it) { return (*it).get_key("whitelist"); })
            .map([](iterator_t&& it) { return StringArrayMapper::from_reference(*it); })};
        if (!whitelist_e.has_result()) return no_result_t{Error::DeserializationError};

        std::set<std::string> whitelist{
            std::make_move_iterator(whitelist_e.result().begin()),
            std::make_move_iterator(whitelist_e.result().end())};

        switch (type) {
            case Matcher::Type::Whitelist:
                return result_t{creator_t::template create<WhitelistMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::StartsWith:
                return result_t{creator_t::template create<StartsWithMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::EndsWith:
                return result_t{creator_t::template create<EndsWithMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::ContainsString:
                return result_t{creator_t::template create<ContainsStringMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::EqualToSet:
                return result_t{creator_t::template create<EqualToSetMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::PartOfSet:
                return result_t{creator_t::template create<PartOfSetMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::ContainsAllOfSet:
                return result_t{creator_t::template create<ContainsAllOfSetMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            case Matcher::Type::ContainsAnyOfSet:
                return result_t{creator_t::template create<ContainsAnyOfSetMatcher>(type, negate, std::move(attribute), std::move(whitelist))};
            default:
                return no_result_t{Error::DeserializationError};
        }
    }

    static result_t handle_unary_numeric(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using models::EqualToMatcher;
        using models::GreaterThanOrEqualToMatcher;
        using models::LessThanOrEqualToMatcher;

        auto data_type_e{ref.get_key("unaryNumericMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("dataType"); })
            .map([](std::string&& s) { return numeric_datatype(s); })};
        if (!data_type_e.has_result()) return no_result_t{Error::DeserializationError};

        auto value_e{ref.get_key("unaryNumericMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<int64_t>("value"); })};
        if (!value_e.has_result()) return no_result_t{Error::DeserializationError};

        auto data_type{data_type_e.result()};
        auto value{value_e.result()};

        switch(type) {
            case Matcher::Type::EqualTo:
                return result_t{creator_t::template create<EqualToMatcher>(type, negate, std::move(attribute), value, data_type)};
            case Matcher::Type::GreaterThanOrEqualTo:
                return result_t{creator_t::template create<GreaterThanOrEqualToMatcher>(type, negate, std::move(attribute), value, data_type)};
            case Matcher::Type::LessThanOrEqualTo:
                return result_t{creator_t::template create<LessThanOrEqualToMatcher>(type, negate, std::move(attribute), value, data_type)};
            default:
                return no_result_t{Error::DeserializationError};
        }
    }

    static result_t handle_between(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using models::BetweenMatcher;

        auto data_type_e{ref.get_key("betweenMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("dataType"); })
            .map([](std::string&& s) { return numeric_datatype(s); })};
        if (!data_type_e.has_result()) return no_result_t{Error::DeserializationError};

        auto start_e{ref.get_key("betweenMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<int64_t>("start"); })};
        if (!start_e.has_result()) return no_result_t{Error::DeserializationError};

        auto end_e{ref.get_key("betweenMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<int64_t>("end"); })};
        if (!end_e.has_result()) return no_result_t{Error::DeserializationError};

        auto data_type{data_type_e.result()};
        auto start{start_e.result()};
        auto end{end_e.result()};

        return result_t{creator_t::template create<BetweenMatcher>(type, negate, std::move(attribute), start, end, data_type)};
    }

    static result_t handle_dependency(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using splitio::components::models::DependencyMatcher;
        std::string split{ref.get_key("dependencyMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("split"); }).result_or("")};

        std::string treatment{ref.get_key("dependencyMatcherData")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("treatment"); }).result_or("")};

        if (split.empty() || treatment.empty()) return no_result_t{Error::DeserializationError};
        return result_t{creator_t::template create<DependencyMatcher>(type, negate, std::move(attribute), std::move(split), std::move(treatment))};
    }

    static result_t handle_boolean(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using splitio::components::models::BooleanMatcher;
        auto value_e{ref.template get_key_as<bool>("booleanMatcherData")};
        if (!value_e.has_result()) return no_result_t{Error::DeserializationError};
        return result_t{creator_t::template create<BooleanMatcher>(type, negate, std::move(attribute), value_e.result())};
    }

#ifndef SPLITIO_CONFIG_DISABLE_EXCEPTIONS
    static result_t handle_regex(Matcher::Type type, bool negate, std::string&& attribute, reference_t&& ref)
    {
        using splitio::components::models::RegexMatcher;
        auto value_e{ref.template get_key_as<std::string>("stringMatcherData")};
        if (!value_e.has_result()) return no_result_t{Error::DeserializationError};
        try {
            std::regex regex{value_e.result()};
            return result_t{creator_t::template create<RegexMatcher>(type, negate, std::move(attribute), regex)};
        } catch(std::regex_error& e) {
            return no_result_t{Error::DeserializationError};
        }
    }
#endif
    
    using data_type_res_t = foundation::coreutil::Expected<models::NumericDataType, bool>;
    static data_type_res_t numeric_datatype(const std::string& str)
    {
        if (str == "NUMBER") return data_type_res_t{models::NumericDataType::Number};
        if (str == "DATETIME") return data_type_res_t{models::NumericDataType::Datetime};
        return foundation::coreutil::Unexpected<bool>{false};
    }

    using matcher_type_res = foundation::coreutil::Expected<Matcher::Type, bool>;
    static matcher_type_res get_type(const std::string& str_type)
    {
        if (str_type == "ALL_KEYS")                 return Matcher::Type::AllKeys;
        if (str_type == "IN_SEGMENT")               return Matcher::Type::InSegment;
        if (str_type == "WHITELIST")                return Matcher::Type::Whitelist;
        if (str_type == "EQUAL_TO")                 return Matcher::Type::EqualTo;
        if (str_type == "GREATER_THAN_OR_EQUAL_TO") return Matcher::Type::GreaterThanOrEqualTo;
        if (str_type == "LESS_THAN_OR_EQUAL_TO")    return Matcher::Type::LessThanOrEqualTo;
        if (str_type == "BETWEEN")                  return Matcher::Type::Between;
        if (str_type == "EQUAL_TO_SET")             return Matcher::Type::EqualToSet;
        if (str_type == "PART_OF_SET")              return Matcher::Type::PartOfSet;
        if (str_type == "CONTAINS_ALL_OF_SET")      return Matcher::Type::ContainsAllOfSet;
        if (str_type == "CONTAINS_ANY_OF_SET")      return Matcher::Type::ContainsAnyOfSet;
        if (str_type == "STARTS_WITH")              return Matcher::Type::StartsWith;
        if (str_type == "ENDS_WITH")                return Matcher::Type::EndsWith;
        if (str_type == "CONTAINS_STRING")          return Matcher::Type::ContainsString;
        if (str_type == "IN_SPLIT_TREATMENT")       return Matcher::Type::InSplitTreatment;
        if (str_type == "EQUAL_TO_BOOLEAN")         return Matcher::Type::EqualToBoolean;
        if (str_type == "MATCHES_STRING")           return Matcher::Type::MatchesString;
        return foundation::coreutil::Unexpected<bool>{false};
    }
};


} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
