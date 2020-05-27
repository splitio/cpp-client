#include "splitio/attributes.hpp"
#include "splitio/util/wrappers/optional.hpp"

namespace splitio {

template<typename T>
void Attributes::put(const std::string& name, T value)
{
    static_assert(std::is_same<T, std::string>::value
            || std::is_same<T, const char*>::value
            || std::is_same<T, double>::value
            || std::is_same<T, std::vector<std::string>>::value
            || std::is_same<T, std::vector<double>>::value,
            "Attribute must be string || double || vector<string> || vector<double>");

    attributes_[name] = value;
}

template<typename T>
util::wrappers::optional<T> Attributes::get(const std::string& name) const
{
    const auto it = attributes_.find(name);
    if (it == attributes_.end()) {
        return util::wrappers::nullopt;
    }

    if (util::wrappers::holds_alternative<T>(it->second)) {
        return util::wrappers::optional<T>{util::wrappers::get<T>(it->second)};
    }

    return util::wrappers::nullopt;
}

void Attributes::remove(const std::string& name)
{
    const auto it = attributes_.find(name);
    if (it != attributes_.end()) {
        attributes_.erase(it);
    }
}

template util::wrappers::optional<std::string> Attributes::get<std::string>(const std::string&) const;
template util::wrappers::optional<double> Attributes::get<double>(const std::string&) const;
template util::wrappers::optional<std::vector<std::string>> Attributes::get<std::vector<std::string>>(const std::string&) const;
template util::wrappers::optional<std::vector<double>> Attributes::get<std::vector<double>>(const std::string&) const;
template void Attributes::put<std::string>(const std::string&, std::string);
template void Attributes::put<const char*>(const std::string&, const char*);
template void Attributes::put<double>(const std::string&, double);
template void Attributes::put<std::vector<std::string>>(const std::string&, std::vector<std::string>);
template void Attributes::put<std::vector<double>>(const std::string&, std::vector<double>);

} // namespace splitio
