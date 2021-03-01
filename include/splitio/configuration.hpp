#ifndef SPLITIO_CONFIGURATION_H
#define SPLITIO_CONFIGURATION_H

#include<string>

namespace splitio {

struct Configuration
{
    Configuration() = default;
    Configuration(const Configuration&) = default;
    Configuration(Configuration&&) = default;
    ~Configuration() = default;
};

} // namespace splitio

#endif // SPLITIO_CONFIGURATION_H
