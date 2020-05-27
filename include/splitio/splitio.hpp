#ifndef __SPLITIO_H
#define __SPLITIO_H

#include "splitio/attributes.hpp"
#include <string>

namespace splitio {

class Factory 
{
    public:
        Factory(const Configuration& config);
        std::string get_treatment(const std::string& key, const std::string feature) noexcept;
        std::string get_treatment(const std::string& key, const std::string feature, const Attributes& attributes) noexcept;
};

}

#endif // __SPLITIO_H
