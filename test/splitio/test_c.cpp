#include "splitio/attributes.hpp"
#include "splitio/csplitio.h"

#include "catch2/catch.hpp"
#include "cstring"

TEST_CASE("C API client tests", "[capi]")
{
    Splitio_Handle* handle = Splitio_NewHandle("someApikey", NULL); // NOLINT(modernize-use-nullptr) -- testing C API. No nullptr here
    char treatment_buffer[100];  // NOLINT(modernize-avoid-c-arrays) -- testing C API. No std::aray<> here.
    SplitIO_getTreatment(handle, "someKey", "someFeature", NULL, &treatment_buffer[0]); // NOLINT(modernize-use-nullptr) -- testing C API. No nullptr here
    REQUIRE(std::strcmp(treatment_buffer, "control") == 0);
    Splitio_DeleteHandle(handle);
}

TEST_CASE("C API Attributes tests", "[capi]")
{
    Splitio_Attributes* attributes = Splitio_NewAttributes();
    Splitio_Attributes_PutInt(attributes, "number", 123);
    Splitio_Attributes_PutBool(attributes, "bool", true);
    Splitio_Attributes_PutString(attributes, "string", "someString");
    const char * array[] = {"First", "Second", "Third"}; // NOLINT(modernize-avoid-c-arrays) -- testing C API. No std::aray<> here.
    Splitio_Attributes_PutStringArray(attributes, "strings", array, 3);

    const auto* attrs = reinterpret_cast<splitio::Attributes*>(attributes);
    REQUIRE(attrs != nullptr);

    const auto* int_attr = attrs->get<int64_t>("number");
    REQUIRE(int_attr != nullptr);
    REQUIRE(*int_attr == 123);

    const auto* bool_attr = attrs->get<bool>("bool");
    REQUIRE(bool_attr != nullptr);
    REQUIRE(*bool_attr);

    const auto* string_attr = attrs->get<std::string>("string");
    REQUIRE(string_attr != nullptr);
    REQUIRE(*string_attr == "someString");

    const auto* string_array = attrs->get<std::vector<std::string>>("strings");
    REQUIRE(string_array != nullptr);
    REQUIRE(*string_array == std::vector<std::string>{"First", "Second", "Third"});
}
