#ifndef __SPLITIO_CONFIGURATION_H
#define __SPLITIO_CONFIGURATION_H

#include<string>

namespace splitio {

struct Configuration
{
    Configuration() = default;
    Configuration(const Configuration&) = default;
    Configuration(Configuration&&) = default;
    ~Configuration() = default;
};

}

#endif // __SPLITIO_CONFIGURATION_H
