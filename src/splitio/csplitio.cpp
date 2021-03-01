#include "splitio/csplitio.h"
#include "splitio/attributes.hpp"
#include "splitio/client.hpp"
#include <cstring>

extern "C" {
    Splitio_Config* Splitio_NewConfig()
    {
        return reinterpret_cast<Splitio_Config*>(new splitio::SDKConfig(splitio::SDKConfig::create()));
    }
    
    void Splitio_ConfigSetOption(Splitio_Option option, const void* value)
    {
        (void)value;
        switch (option) {
            case SPLITIO_OPTION_HTTP_TIMEOUT:
            default: ;
        }
    }
    
    void Splitio_DeleteConfig(Splitio_Config* config)
    {
        delete reinterpret_cast<splitio::SDKConfig*>(config);
    }
    
    Splitio_Handle* Splitio_NewHandle(const char* apikey, const Splitio_Config* config)
    {
        // Construct a factory and move it to heap
        auto* factory = new splitio::Factory(splitio::Factory::create(apikey, reinterpret_cast<const splitio::SDKConfig*>(config)));
        return reinterpret_cast<Splitio_Handle*>(factory);
    }
    
    void Splitio_DeleteHandle(Splitio_Handle* handle)
    {
        // TODO(unknown): factory.destroy();
        delete reinterpret_cast<splitio::Factory*>(handle);
    }
    
    Splitio_Attributes* Splitio_NewAttributes()
    {
        return reinterpret_cast<Splitio_Attributes*>(new splitio::Attributes());
    }

    bool Splitio_Attributes_PutString(Splitio_Attributes* attributes, const char* name, const char* value)
    {
        auto* attrs = reinterpret_cast<splitio::Attributes*>(attributes);
        attrs->put(name, value);
        return true;
    }

    bool Splitio_Attributes_PutInt(Splitio_Attributes* attributes, const char* name, int64_t value)
    {
        auto* attrs = reinterpret_cast<splitio::Attributes*>(attributes);
        attrs->put(name, value);
        return true;
    }

    bool Splitio_Attributes_PutBool(Splitio_Attributes* attributes, const char* name, int64_t value)
    {
        auto* attrs = reinterpret_cast<splitio::Attributes*>(attributes);
        attrs->put(name, value != 0);
        return true;
    }

    bool Splitio_Attributes_PutStringArray(Splitio_Attributes* attributes, const char* name, const char** strings, int64_t count)
    {
        if (count < 0) {
            return false;
        }

        std::vector<std::string> val;
        val.reserve(count);
        for (std::size_t index{0}; index < count; ++index) {
            val.emplace_back(strings[index]);
        }

        auto* attrs = reinterpret_cast<splitio::Attributes*>(attributes);
        attrs->put(name, val);
        return true;
    }
    
    void Splitio_DeleteAttributes(Splitio_Attributes* attributes)
    {
        delete reinterpret_cast<splitio::Attributes*>(attributes);
    }
    
    Splitio_Properties* Splitio_NewPropertySet()
    {
        // TODO(unknown): 
        return nullptr;
    }
    
    void Splitio_DeleteProperties(Splitio_Properties* properties)
    {
        (void)properties;
        // TODO(unknown): 
    }
    
    void SplitIO_getTreatment(Splitio_Handle* handle,
            const char* key,
            const char* feature,
            const Splitio_Attributes* attributes,
            char* treatmentBuffer)
    {
        auto* factory = reinterpret_cast<splitio::Factory*>(handle);
        std::string treatment;
        if (nullptr == attributes) {
            treatment = factory->client().get_treatment(key, feature);
        } else {
            const auto* attrs = reinterpret_cast<const splitio::Attributes*>(attributes);
            treatment = factory->client().get_treatment(key, feature, *attrs);
        }
        std::strcpy(treatmentBuffer, treatment.c_str());
    }
    
    void SplitIO_getTreatmentWithConfig(Splitio_Handle* handle, 
            const char* key, 
            const char* feature, 
            const Splitio_Attributes* attributes, 
            char* treatmentBuffer, 
            char* configBuffer)
    {
        auto* factory = reinterpret_cast<splitio::Factory*>(handle);
        std::string treatment;
        std::string config;
        if (nullptr == attributes) {
            std::tie(treatment, config) = factory->client().get_treatment_with_config(key, feature);
        } else {
            const auto* attrs = reinterpret_cast<const splitio::Attributes*>(attributes);
            std::tie(treatment, config) = factory->client().get_treatment_with_config(key, feature, *attrs);
        }
        std::strcpy(treatmentBuffer,treatment.c_str());
        std::strcpy(configBuffer, config.c_str());
    }
    
    bool SplitIO_track(Splitio_Handle* handle,
            const char* key,
            const char* trafficType, 
            const char* eventType, 
            double value, 
            Splitio_Properties* properties)
    {
        (void)properties; // TODO(unknown): 
        auto* factory = reinterpret_cast<splitio::Factory*>(handle);
        return factory->client().track(key, trafficType, eventType, value, nullptr);
    }
}
