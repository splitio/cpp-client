#ifndef SPLITIO_CLIENT_HPP
#define SPLITIO_CLIENT_HPP

#include "splitio/util/result.hpp"

#include "splitio/attributes.hpp"

#include <string>
#include <vector>
#include <map>
#include <utility>
#include <cstdint>
#include <memory>

namespace splitio {

namespace detail {
class Runtime;
class FactoryImpl;
class ClientImpl;
class ManagerImpl;
class ConfigImpl;
class SplitViewImpl;
}

inline namespace SPLITIO_NAMESPACE { // NOLINT(readability-identifier-naming)

class TrackProperties;
class Factory;
class Client;
class Manager;
class SDKConfig;
class SplitView;
class Key;

using TreatmentWithConfig = std::pair<std::string, std::string>;

/// \brief  Split.IO context container.
///
/// This class is responsible for setting up & maintaining an instance of a Client & a Manager, 
/// pointing to a shared context/runtime.
class Factory
{
    public:

    /// \brief  Special functions (move allowed, copy disabled)
    /// \{
    Factory() = delete;
    Factory(const Factory&) = delete;
    Factory(Factory&&) noexcept;
    Factory& operator=(const Factory&) = delete;
    Factory& operator=(Factory&&) noexcept;
    ~Factory();
    /// \}

    /// \brief  Entry-point to instantiate a factory
    ///
    /// This is the main entry point of the Split SDK.
    /// This method is caled with an apikey and a configuration which are used to setup the whole
    /// split runtime and instantiate a client & manager with it.
    ///
    /// \param  apikey  Split.IO SDK-type apikey
    /// \param  cfg     optional configuration for extra fine-tuning
    ///
    /// \return A Factory object
    static Factory create(const std::string& apikey, const SDKConfig* cfg);

    /// \brief  Return a non-const reference to the client. 
    ///
    /// Reference is valid as long as the factory instance remains valid.
    ///
    /// \return non-const reference to Client instance
    Client& client() const;

    /// \brief  Return a non-const reference to the manager. 
    ///
    /// Reference is valid as long as the factory instance remains valid.
    ///
    /// \return non-const reference to Manager instance
    Manager& manager() const;

    private:
    explicit Factory(const std::shared_ptr<detail::Runtime>&);
    std::unique_ptr<detail::FactoryImpl> impl_;
};

class Client
{
    friend detail::FactoryImpl;
    public:
    /// \brief  Special functions (move allowed, copy disabled)
    /// \{
    Client() = delete;
    Client(const Client&) = delete;
    Client(Client&&) noexcept;
    Client& operator=(const Client&) = delete;
    Client& operator=(Client&&) noexcept;
    ~Client();
    /// \}

    /// \brief  Performs a single evaluation of a certain user-key (and optionally a set of attributes) for a particular feature.
    ///
    /// \param  key         user-key to use for the evaluation
    /// \param  feature     feature to evaluate
    /// \param  attributes  extra-attributes to consider during evaluation
    ///
    /// \return treatment in the form of a string
    std::string get_treatment(const std::string& key, const std::string& feature, const Attributes& attributes = EmptyAttributes);

    /// \brief  Performs a single evaluation of a certain user-key (and optionally a set of attributes) for a particular feature.
    ///
    /// This overloads enables the dev to use a separate key for matching and bucketing (random treatment assignment) functions
    ///
    /// \param  key         matching + bucketing key
    /// \param  feature     feature to evaluate
    /// \param  attributes  extra-attributes to consider during evaluation
    ///
    /// \return treatment in the form of a string
    std::string get_treatment(const Key& key, const std::string& feature, const Attributes& attributes = EmptyAttributes);

    /// \brief  Performs a single evaluation of a certain user-key (and optionally a set of attributes) for a particular feature.
    ///
    /// This method returns a JSON encoded string with associated configurations as well.
    ///
    /// \param  key         user-key to use for the evaluation
    /// \param  feature     feature to evaluate
    /// \param  attributes  extra-attributes to consider during evaluation
    ///
    /// \return treatment in the form of a string
    TreatmentWithConfig get_treatment_with_config(const std::string& key, const std::string& feature, const Attributes& attributes = EmptyAttributes);

    /// \brief  Performs a single evaluation of a certain user-key (and optionally a set of attributes) for a particular feature.
    ///
    /// This ovefloads accepts a composite key (matching + bucketing) and returns a JSON encoded string with associated configurations as well.
    ///
    /// \param  key         matching + bucketing key
    /// \param  feature     feature to evaluate
    /// \param  attributes  extra-attributes to consider during evaluation
    ///
    /// \return treatment in the form of a string
    TreatmentWithConfig get_treatment_with_config(const Key& key, const std::string& feature, const Attributes& attributes = EmptyAttributes);

    /// \brief  Registers the occurence of an event associated to a user-key
    ///
    /// \param  key         User key associated to the event
    /// \param  trafficType Traffic type (type of user). Must exist in the Split account
    /// \param  eventType   Type of event being tracked
    /// \param  value       Optional value associated to the event.
    /// \param  props       Optional properties associated to the event.
    ///
    /// \return true if the event was successfully queued for submitting to the split servers
    bool track(const std::string& key, const std::string& trafficType, const std::string& eventType, double value = 0, const TrackProperties* props = nullptr);

    private:
    explicit Client(std::shared_ptr<detail::Runtime> runtime);
    static const Attributes EmptyAttributes;

    std::unique_ptr<detail::ClientImpl> impl_;
};

/// \brief  Split Manager class enables the developer to perform some introspection on splits cached locally
class Manager
{
    friend detail::FactoryImpl;
    public:

    /// \brief  Special functions (move allowed, copy disabled)
    /// \{
    Manager() = delete;
    Manager(const Manager&) = delete;
    Manager(Manager&&) noexcept;
    Manager& operator=(const Manager&) = delete;
    Manager& operator=(Manager&&) noexcept;
    ~Manager();
    /// \}

    /// \brief  Returns a SplitView object which exposes some information on a cached split
    ///
    /// \param  name    Name of the split to fetch
    ///
    /// \return A Result object that may or may not contain a SplitView object.
    util::Result<SplitView> split(const std::string& name) const;

    /// \brief  Fetches View objects for each split cached
    ///
    /// \return A result object which may or may not contain a vector of split views
    util::Result<std::vector<SplitView>> splits() const;

    /// \brief  Returns the names of all splits cached
    ///
    /// \return A result object which may or may not contain a vector of split names
    util::Result<std::vector<std::string>> split_names() const;

    private:
    explicit Manager(std::shared_ptr<detail::Runtime> runtime);
    std::unique_ptr<detail::ManagerImpl> impl_;
};

class SDKConfig
{
    public:
    /// \brief  Special functions (move allowed, copy disabled)
    /// \{
    SDKConfig(const SDKConfig&) = delete;
    SDKConfig(SDKConfig&&) noexcept;
    SDKConfig& operator=(const SDKConfig&) = delete;
    SDKConfig& operator=(SDKConfig&&) noexcept;
    ~SDKConfig();
    /// \}

    /// \brief  Instantiates and returns a new SDKConfig object with default values
    ///
    /// \return SDKConfig object with defualt values 
    static SDKConfig create();

    /// \brief  Sets the HTTP timeout to be used when interacting with the split servers.
    ///
    /// \param  timeout HTTP timeout in milliseconds
    ///
    /// \return Non-const reference to this SDKConfig object
    SDKConfig& httpTimeout(int64_t timeout);

    private:
    SDKConfig();
    std::unique_ptr<detail::ConfigImpl> impl_;
};

class SplitView
{
    public:
    /// \brief  Special functions (move allowed, copy disabled)
    /// \{
    SplitView() = default; // only for result to work
    SplitView(const SplitView&) = delete;
    SplitView& operator=(const SplitView&) = delete;
    SplitView(SplitView&&) noexcept;
    SplitView& operator=(SplitView&&) noexcept;
    ~SplitView();
    /// \}

    /// \brief  Returns the name of the split referenced
    ///
    /// \return const reference to the string holding the name
    const std::string& name() const;

    /// \brief  Returns the change number of the split referenced
    ///
    /// \return a 64 bit integer with the change number
    int64_t change_number() const;

    /// \brief  Returns the traffic type of the split referenced
    ///
    /// \return const reference to the string holding the traffic type
    const std::string& traffic_type() const;

    /// \brief  Returns whether the referenced split is killed or not
    ///
    /// \return a boolean with the killed status of a split
    bool killed() const;

    /// \brief  Returns a the possibe treatments that a split can return
    ///
    /// \return a const reference to a vector of strings containing the treatments
    const std::vector<std::string>& treatments() const;

    /// \brief  Returns a mapping of treatments to configs
    ///
    /// \return a reference to an unordered_map that has all the possible treatments mapped to is associated configs
    const std::unordered_map<std::string, std::string>& configs() const;

    private:
    std::unique_ptr<detail::SplitViewImpl> impl_;
};

/// \brief  Composite key consisting of a matching key + a bucketing key (used for percentage-based treatment association)
class Key 
{
    public:
    /// \brief  Constructor
    ///
    /// \param  matchingKey     Key used to match a certain split's conditions.
    /// \param  bucketingKey    Bucketing key used to determine if percent-based tageting applies or not after a succesful match.
    Key(std::string matchingKey, std::string bucketingKey) : 
        matchingKey_(std::move(matchingKey)), 
        bucketingKey_(std::move(bucketingKey)) 
    {}

    /// \brief  Get the matching key
    ///
    /// \return a reference to the matching key
    const std::string& matching_key() const { return matchingKey_; }

    /// \brief  Get the bucketing key
    ///
    /// \return a reference to the bucketing key
    const std::string& bucketing_key() const { return bucketingKey_; }

    private:
    const std::string matchingKey_;
    const std::string bucketingKey_;
};

} // namespace SPLITIO_NAMESPACE
} // namespace splitio

#endif // SPLITIO_CLIENT_HPP
