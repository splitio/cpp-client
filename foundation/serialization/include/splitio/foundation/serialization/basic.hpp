#ifndef SPLITIO_FOUNDATION_SERIALIZATION_BASIC_HPP
#define SPLITIO_FOUNDATION_SERIALIZATION_BASIC_HPP

#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <splitio/foundation/serialization/common.hpp>

namespace splitio {
namespace foundation {
namespace serialization {

namespace detail {
    template<class Value>
    using DefaultLinearContainer = std::vector<Value>;

    template<class Key, class Value>
    using DefaultAssociativeContainer = std::map<Key, Value>;
}

template<typename Serializer, template<typename> class CreationPolicy = policies::Value>
class StringMapper 
{
    ENABLE_SERIALIZATION_TRAITS(std::string, Serializer, CreationPolicy)
    public:
    static result_t from_reference(reference_t ref)
    {
        auto as_str{ref.as_string()};
        return as_str.has_result() 
            ? result_t{creator_t::create(std::move(as_str.result()))}
            : no_result_t{error_t::DeserializationError};
    }

    static sresult_t to_document(mapped_t data)
    {
        document_t doc;
        (doc.root()).set(std::move(data));
        return sresult_t{std::move(doc)};
    }
};


template<typename Serializer, template<typename> class CreationPolicy = policies::Value>
class IntMapper
{
    ENABLE_SERIALIZATION_TRAITS(int64_t, Serializer, CreationPolicy)
    public:
    static result_t from_reference(reference_t document)
    {
        auto as_int{document.as_int()};
        return as_int.has_result() 
            ? result_t{creator_t::create(as_int.result())}
            : no_result_t{error_t::DeserializationError};
    }

    static sresult_t to_document(mapped_t data)
    {
        document_t doc;
        (doc.root()).set(std::move(data));
        return sresult_t{std::move(doc)};
    }
};

template<typename Serializer, template<typename> class CreationPolicy = policies::Value>
class FloatMapper
{
    ENABLE_SERIALIZATION_TRAITS(double, Serializer, CreationPolicy)
    public:
    static result_t from_reference(reference_t ref)
    {
        auto as_float{ref.as_float()};
        return as_float.has_result() 
            ? result_t{creator_t::create(as_float.result())}
            : no_result_t{error_t::DeserializationError};
    }

    static sresult_t to_document(mapped_t data)
    {
        document_t doc;
        (doc.root()).set(std::move(data));
        return sresult_t{std::move(doc)};
    }
};

template<typename Serializer, template<typename> class CreationPolicy = policies::Value>
class BoolMapper
{
    ENABLE_SERIALIZATION_TRAITS(bool, Serializer, CreationPolicy)
    public:
    static result_t from_reference(reference_t ref)
    {
        auto as_bool{ref.as_bool()};
        return as_bool.has_result() 
            ? result_t{creator_t::create(as_bool.result())}
            : no_result_t{error_t::DeserializationError};
    }

    static sresult_t to_document(mapped_t data)
    {
        document_t doc;
        (doc.root()).set(std::move(data));
        return sresult_t{std::move(doc)};
    }
};

template<
    typename InnerMapper, 
    typename Serializer,
    template<typename> class Container = detail::DefaultLinearContainer,
    template<typename> class CreationPolicy = policies::Value>
class ArrayMapper
{
    using pcont_ = Container<typename InnerMapper::creator_t::return_t>;
    ENABLE_SERIALIZATION_TRAITS(pcont_, Serializer, CreationPolicy)
    public:
    static result_t from_reference(reference_t ref)
    {
        auto as_array{ref.array_its()};
        if (!as_array.has_result()) return no_result_t{error_t::DeserializationError};

        auto& begin{as_array.result().first};
        auto& end{as_array.result().second};
        return_t to_ret;
        for (; begin != end; ++begin) {
            auto parsed{InnerMapper::from_reference(*begin)};
            if (!parsed.has_result()) return no_result_t{error_t::DeserializationError};
            to_ret.push_back(std::move(parsed.result()));
        }
        return result_t{creator_t::create(std::move(to_ret))};
    }

    static sresult_t to_document(mapped_t data)
    {
        auto doc{document_t::empty_array()};
        auto src_begin{data.begin()};
        auto src_end{data.end()};

        for(; src_begin != src_end; ++src_begin) {
            auto dumped{InnerMapper::to_document(*src_begin)};
            if (!dumped.has_result()) return no_result_t{dumped.error()};
            doc.root().push_back(std::move(dumped.result().root()));
        }
        return sresult_t{std::move(doc)};
    }
};

template<
    typename InnerMapper, 
    typename Serializer, 
    template<typename, typename> class Container = detail::DefaultAssociativeContainer,
    template<typename> class CreationPolicy = policies::Value>
class AssociativeArrayMapper
{
    using pcont_ = Container<std::string, typename InnerMapper::creator_t::return_t>;
    ENABLE_SERIALIZATION_TRAITS(pcont_, Serializer, CreationPolicy)
    public:
    static result_t from_reference(reference_t ref)
    {
        auto as_obj{ref.object_its()};
        if (!as_obj.has_result()) return no_result_t{error_t::DeserializationError};

        auto& begin{as_obj.result().first};
        auto& end{as_obj.result().second};
        return_t to_ret;
        for (; begin != end; ++begin) {
            auto key{(*begin).key()};
            auto val{InnerMapper::from_reference(*begin)};
            if (!key.has_result() || !val.has_result()) return no_result_t{error_t::DeserializationError};
            to_ret.emplace(std::move(key.result()), std::move(val.result()));
        }
        return result_t{creator_t::create(std::move(to_ret))};
    }

    static sresult_t to_document(mapped_t data)
    {
        auto doc{document_t::empty_map()};
        auto src_begin{data.begin()};
        auto src_end{data.end()};

        for(; src_begin != src_end; ++src_begin) {
            auto dumped{InnerMapper::to_document(src_begin->second)};
            if (!dumped.has_result()) return no_result_t{dumped.error()};
            auto key_it{doc.root().add_key(src_begin->first)};
            (*key_it).set(std::move(dumped.result().root()));
        }
        return sresult_t{std::move(doc)};
    }
};

} // namespace serialization
} // namespace foundation
} // namespace splitio

#undef ENABLE_SERIALIZATION_TRAITS // do not propagate this macro outside of mapper classes
#endif
