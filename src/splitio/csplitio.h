#ifndef C_SPLITIO_CLIENT_H
#define C_SPLITIO_CLIENT_H

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

    typedef void Splitio_Handle;        // NOLINT(modernize-use-using) -- C does not support using
    typedef void Splitio_Config;        // NOLINT(modernize-use-using) -- C does not support using
    typedef void Splitio_Attributes;    // NOLINT(modernize-use-using) -- C does not support using
    typedef void Splitio_Properties;    // NOLINT(modernize-use-using) -- C does not support using

    typedef enum {
        SPLITIO_OPTION_HTTP_TIMEOUT     // NOLINT(readability-identifier-naming) -- Enum constants in C are uppercase
    } Splitio_Option;

    Splitio_Config* Splitio_NewConfig();
    void Splitio_ConfigSetOption(Splitio_Option option, const void* value);
    void Splitio_DeleteConfig(Splitio_Config* config);

    Splitio_Handle* Splitio_NewHandle(const char* apikey, const Splitio_Config* config);
    void Splitio_DeleteHandle(Splitio_Handle* handle);

    Splitio_Attributes* Splitio_NewAttributes();
    bool Splitio_Attributes_PutString(Splitio_Attributes* attributes, const char* name, const char* value);
    bool Splitio_Attributes_PutInt(Splitio_Attributes* attributes, const char* name, int64_t value);
    bool Splitio_Attributes_PutBool(Splitio_Attributes* attributes, const char* name, int64_t value);
    bool Splitio_Attributes_PutStringArray(Splitio_Attributes* attributes, const char* name, const char**, int64_t count);
    bool Splitio_DeleteAttributeSet(Splitio_Attributes* attributes);

    Splitio_Properties* Splitio_NewPropertySet();
    void Splitio_DeletePropertySet(Splitio_Properties* attributes);
    
    void SplitIO_getTreatment(Splitio_Handle* handle,
            const char* key, 
            const char* feature, 
            const Splitio_Attributes* attributes, 
            char* treatmentBuffer);

    void SplitIO_getTreatmentWithConfig(Splitio_Handle* handle, 
            const char* key, 
            const char* feature, 
            const Splitio_Attributes* attributes, 
            char* treatmentBuffer, 
            char* configBuffer);

    bool SplitIO_track(Splitio_Handle* handle,
            const char* key, 
            const char* trafficType, 
            const char* eventType, 
            double value, 
            Splitio_Properties* properties);

#ifdef __cplusplus
}
#endif

#endif // C_SPLITIO_CLIENT_H
