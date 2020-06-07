#ifndef __SPLITIO_CLIENT_H
#define __SPLITIO_CLIENT_H

#include <string>
#include <vector>
#include <map>
#include <utility>
#include <cstdint>
#include <memory>

namespace splitio {

class Attributes;
class TrackProperties;
class Factory;
class Client;
class Manager;
class SDKConfig;
class SplitView;
class Key;

using TreatmentWithConfig = std::pair<std::string, std::string>;

class Factory
{
    public:
        static Factory create(const std::string& apikey, const SDKConfig* cfg);
        Client& client() const;
        Manager& manager() const;

    private:
        class Impl;
        std::unique_ptr<Impl> impl_;
};

class Client
{
    public:
    std::string get_treatment(const std::string& key, const std::string& feature, const Attributes* = nullptr);
    std::string get_treatment(const Key& key, const std::string& feature, const Attributes* attrs = nullptr);
    TreatmentWithConfig get_treatment_with_config(const std::string& key, const std::string& feature, const Attributes* = nullptr);
    TreatmentWithConfig get_treatment_with_config(const Key& key, const std::string& feature, const Attributes* attrs = nullptr);
    bool track(const std::string& key, const std::string& eventType, double value = 0, const TrackProperties* props = nullptr);
};

class Manager
{
    public:
    SplitView split(const std::string& name) const;
    std::vector<SplitView> splits() const;
    std::vector<std::string> split_names() const;
};

class SDKConfig
{
    public:
        SDKConfig& httpTimeout(int64_t timeout);
    private:
        class Impl;
        std::unique_ptr<Impl> impl_;
};

struct SplitView
{
    const std::string name;
    const int64_t change_number;
    const std::string trafficType;
    const bool killed;
    const std::vector<std::string> treatments;
    const std::map<std::string, std::string> configs;
};

struct Key 
{
    const std::string& key;
    const std::string& bucketing_key;
};    

} // namespace splitio
#endif // __SPLITIO_CLIENT_H
