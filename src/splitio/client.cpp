#include "splitio/client.hpp"

#include "splitio/util/result.hpp"
#include "splitio/runtime.hpp"

#include <memory>
#include <utility>

namespace splitio {
namespace detail {

class FactoryImpl
{
    friend Factory;
    public:
    explicit FactoryImpl(const std::shared_ptr<detail::Runtime>& runtime) : client_(runtime), manager_(runtime) {}
    FactoryImpl(const FactoryImpl&) = delete;
    FactoryImpl(FactoryImpl&&) noexcept = default;
    FactoryImpl& operator=(const FactoryImpl&) = delete;
    FactoryImpl& operator=(FactoryImpl&&) noexcept = default;
    ~FactoryImpl() = default;

    Client& client() noexcept
    {
        return client_;
    }

    Manager& manager() noexcept
    {
        return manager_;
    }

    private:
    Client client_;
    Manager manager_;
};

class ClientImpl
{
    friend Client;
    explicit ClientImpl(std::shared_ptr<detail::Runtime> runtime) : runtime_{std::move(runtime)} {}

    private:
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    std::string get_treatment(const std::string& key, const std::string& feature, const Attributes& attributes)
    {
        (void)key;
        (void)feature;
        (void)attributes;
        return "control";
    }

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    std::string get_treatment(const Key& key, const std::string& feature, const Attributes& attributes)
    {
        (void)key;
        (void)feature;
        (void)attributes;
        return "control";
    }

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    TreatmentWithConfig get_treatment_with_config(const std::string& key, const std::string& feature, const Attributes& attributes)
    {
        (void)key;
        (void)feature;
        (void)attributes;
        return {"control", ""};
    }

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    TreatmentWithConfig get_treatment_with_config(const Key& key, const std::string& feature, const Attributes& attributes)
    {
        (void)key;
        (void)feature;
        (void)attributes;
        return {"control", ""};
    }

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    bool track(const std::string& key, const std::string& trafficType, const std::string& eventType, double value = 0, const TrackProperties* props = nullptr)
    {
        (void)key;
        (void)trafficType;
        (void)eventType;
        (void)value;
        (void)props;
        return false;
    }

    std::shared_ptr<detail::Runtime> runtime_;
};

class ManagerImpl
{
    friend Manager;
    explicit ManagerImpl(std::shared_ptr<detail::Runtime> runtime) : runtime_{std::move(runtime)} {}
    public:
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    util::Result<SplitView> split(const std::string& name) const
    {
        (void)name;
        return {};
    }

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    util::Result<std::vector<SplitView>> splits() const
    {
        return {};
    }

    // NOLINTNEXTLINE(readability-convert-member-functions-to-static) -- TODO: Remove this once this methods are implemented
    util::Result<std::vector<std::string>> split_names() const
    {
        return {};
    }

    private:
    std::shared_ptr<detail::Runtime> runtime_;
};

class ConfigImpl
{
    public:
    ConfigImpl() = default;
    ConfigImpl(const ConfigImpl&) = delete;
    ConfigImpl(ConfigImpl&&) noexcept = default;
    ConfigImpl& operator=(const ConfigImpl&) = delete;
    ConfigImpl& operator=(ConfigImpl&&) noexcept = default;
    ~ConfigImpl() = default;

    void httpTimeout(int64_t timeout) { http_rimeout_ = timeout; }
    private:
    int64_t http_rimeout_;
};

class SplitViewImpl
{
    public:
    const std::string& name() const
    {
        return name_;
    }

    int64_t change_number() const 
    {
        return change_number_;
    }

    const std::string& traffic_type() const
    {
        return traffic_type_;
    }

    bool killed() const
    {
        return killed_;
    }

    const std::vector<std::string>& treatments() const
    {
        return treatments_;
    }

    const std::unordered_map<std::string, std::string>& configs() const
    {
        return configs_;
    }

    private:
    std::string name_;
    int64_t change_number_;
    std::string traffic_type_;
    bool killed_;
    const std::vector<std::string> treatments_;
    const std::unordered_map<std::string, std::string> configs_;
};



} // namespace detail

inline namespace SPLITIO_NAMESPACE { // NOLINT(readability-identifier-naming)

Factory Factory::create(const std::string& apikey, const SDKConfig* cfg)
{
    (void)apikey;
    (void)cfg;
    std::shared_ptr<detail::Runtime> runtime_ptr = std::make_shared<detail::Runtime>();
    return Factory(runtime_ptr);
}

// Factory forwarding methods
Factory::Factory(const std::shared_ptr<detail::Runtime>& runtime_ptr) : impl_{new detail::FactoryImpl(runtime_ptr)} {}

Client& Factory::client() const
{ 
    return impl_->client();
}

Manager& Factory::manager() const
{ 
    return impl_->manager();
}

Factory::Factory(Factory&&) noexcept = default;
Factory& Factory::operator=(Factory&&) noexcept = default;
Factory::~Factory() = default;

// Client forwarding methods
Client::Client(std::shared_ptr<detail::Runtime> runtime_ptr) : impl_{new detail::ClientImpl(std::move(runtime_ptr))} {}

const Attributes Client::EmptyAttributes{Attributes{}};

std::string Client::get_treatment(const std::string& key, const std::string& feature, const Attributes& attributes)
{
    return impl_->get_treatment(key, feature, attributes);
}

std::string Client::get_treatment(const Key& key, const std::string& feature, const Attributes& attributes)
{
    return impl_->get_treatment(key, feature, attributes);
}

TreatmentWithConfig Client::get_treatment_with_config(const std::string& key, const std::string& feature, const Attributes& attributes)
{
    return impl_->get_treatment_with_config(key, feature, attributes);
}

TreatmentWithConfig Client::get_treatment_with_config(const Key& key, const std::string& feature, const Attributes& attributes)
{
    return impl_->get_treatment_with_config(key, feature, attributes);
}

bool Client::track(const std::string& key, const std::string& trafficType, const std::string& eventType, double value, const TrackProperties* props)
{
    return impl_->track(key, eventType, trafficType, value, props);
}

Client::Client(Client&&) noexcept = default;
Client& Client::operator=(Client&&) noexcept = default;
Client::~Client() = default;

// Manager forwarding methods
Manager::Manager(std::shared_ptr<detail::Runtime> runtime_ptr) : impl_{new detail::ManagerImpl(std::move(runtime_ptr))} {}

util::Result<SplitView> Manager::split(const std::string& name) const
{
    return impl_->split(name);
}

util::Result<std::vector<SplitView>> Manager::splits() const
{
    return impl_->splits();
}

util::Result<std::vector<std::string>> Manager::split_names() const
{
    return impl_->split_names();
}

Manager::Manager(Manager&&) noexcept = default;
Manager& Manager::operator=(Manager&&) noexcept = default;
Manager::~Manager() = default;

// SDKConfig forwarding methods
SDKConfig SDKConfig::create()
{
    // TODO(unknown): Set default values;
    return SDKConfig();
}

SDKConfig::SDKConfig() : impl_{new detail::ConfigImpl()} {}

SDKConfig::SDKConfig(SDKConfig&&) noexcept = default;

SDKConfig& SDKConfig::operator=(SDKConfig&&) noexcept = default;

SDKConfig::~SDKConfig() = default;

SDKConfig& SDKConfig::httpTimeout(int64_t timeout) 
{ 
    impl_->httpTimeout(timeout);
    return *this;
}

// Splitview forwarding methods
const std::string& SplitView::name() const
{
    return impl_->name();
}

int64_t SplitView::change_number() const
{
    return impl_->change_number();
}

const std::string& SplitView::traffic_type() const
{
    return impl_->traffic_type();
}

bool SplitView::killed() const
{
    return impl_->killed();
}

const std::vector<std::string>& SplitView::treatments() const
{
    return impl_->treatments();
}

const std::unordered_map<std::string, std::string>& SplitView::configs() const
{
    return impl_->configs();
}

SplitView::SplitView(SplitView&&) noexcept = default;
SplitView& SplitView::operator=(SplitView&&) noexcept = default;
SplitView::~SplitView() = default;


} // namespace SPLITIO_NAMESPACE
} // namespace splitio
