#ifndef __SPLITIO_ATTRIBUTES_H
#define __SPLITIO_ATTRIBUTES_H

#include <string>
#include <map>
#include <vector>
#include "splitio/util/wrappers/variant.hpp"
#include "splitio/util/wrappers/optional.hpp"

namespace splitio {

/**
 * @brief Attributes to be passed when performing an evaluation
 */
class Attributes
{
    public:
        /**
         * @brief Default constructor
         */
        Attributes() = default;

        /**
         * @brief Copy constructor
         *
         * @param Attributes original attributes to copy
         */
        Attributes(const Attributes&) = default;

        /**
         * @brief Move constructor
         *
         * @param Attributes R-Value reference
         */
        Attributes(Attributes&&) = default;

        /**
         * @brief Destructor
         */
        ~Attributes() = default;


        /**
         * @brief Copy assignment
         */
        Attributes& operator=(const Attributes& a) = default;

        /**
         * @brief Move assignment
         */
        Attributes& operator=(Attributes&& a) = default;

        /**
         * @brief Add a new attribute to the attribute container
         *
         * @tparam T    Type of the attribute to add
         * @param name  Name of the attribute to add
         * @param value Value of the attribute to add
         */
        template<typename T> void put(const std::string& name, T value);

        /**
         * @brief Get the value of an added attribute
         *
         * @tparam T    Type of the attribute
         * @param name  Name of the attribute
         *
         * @return      An optional that may or not contain the requested attribute
         */
        template<typename T> util::wrappers::optional<T> get(const std::string& name) const;

        /**
         * @brief Remove an attribute
         *
         * @param name  name of the attribute to remove.
         */
        void remove(const std::string& name);

    private:
        using attr_t = util::wrappers::variant<std::string, double, std::vector<std::string>, std::vector<double>>; 
        using attr_map_t = std::map<const std::string, attr_t>;
        attr_map_t attributes_;
};

} // namespace splitio

#endif // __SPLITIO_ATTRIBUTES_H
