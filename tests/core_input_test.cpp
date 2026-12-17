#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "check.hpp"
#include "core/input.hpp"

// How a value the host passes in is shown the way Python shows it (`repr` and `str`), which the
// string matchers use when the attribute is not a string, and how it converts to and from JSON.

using split::core::Input;
using split::core::Int128;
using split::core::Json;

SPLIT_TEST(input_repr_of_scalars_matches_python) {
    CHECK_EQ(Input::Null().PyRepr(), std::string("None"));
    CHECK_EQ(Input::boolean(true).PyRepr(), std::string("True"));
    CHECK_EQ(Input::boolean(false).PyRepr(), std::string("False"));
    CHECK_EQ(Input::Integer(Int128::FromI64(-42)).PyRepr(), std::string("-42"));
    CHECK_EQ(Input::Floating(1.5).PyRepr(), std::string("1.5"));
    CHECK_EQ(Input::Floating(std::numeric_limits<double>::infinity()).PyRepr(), std::string("inf"));
    CHECK_EQ(Input::Floating(-std::numeric_limits<double>::infinity()).PyRepr(), std::string("-inf"));
    CHECK_EQ(Input::Floating(std::nan("")).PyRepr(), std::string("nan"));
    CHECK_EQ(Input::Object().PyRepr(), std::string("<object object>"));
    // str() of a string is the string itself; repr() quotes it
    CHECK_EQ(Input::string("a'b").PyStr(), std::string("a'b"));
    CHECK_EQ(Input::string("a'b").PyRepr(), std::string("\"a'b\""));
    CHECK_EQ(Input::boolean(true).PyStr(), std::string("True"));
}

SPLIT_TEST(input_repr_of_strings_escapes_what_python_escapes) {
    CHECK_EQ(Input::string("plain").PyRepr(), std::string("'plain'"));
    CHECK_EQ(Input::string("a\\b").PyRepr(), std::string("'a\\\\b'"));
    CHECK_EQ(Input::string("l1\nl2\r\t").PyRepr(), std::string("'l1\\nl2\\r\\t'"));
    CHECK_EQ(Input::string("it's \"x\"").PyRepr(), std::string("'it\\'s \"x\"'"));
    // control characters and the DEL .. NBSP range are hex escapes; a space and the next code point are not
    CHECK_EQ(Input::string(std::string("\x01", 1)).PyRepr(), std::string("'\\x01'"));
    CHECK_EQ(Input::string(std::string("\x1f", 1)).PyRepr(), std::string("'\\x1f'"));
    CHECK_EQ(Input::string(std::string("\0", 1)).PyRepr(), std::string("'\\x00'"));
    CHECK_EQ(Input::string(" ").PyRepr(), std::string("' '"));
    CHECK_EQ(Input::string("~").PyRepr(), std::string("'~'"));
    CHECK_EQ(Input::string("\x7f").PyRepr(), std::string("'\\x7f'"));
    CHECK_EQ(Input::string("\xc2\x80").PyRepr(), std::string("'\\x80'"));
    CHECK_EQ(Input::string("\xc2\xa0").PyRepr(), std::string("'\\xa0'"));
    CHECK_EQ(Input::string("\xc2\xa1").PyRepr(), std::string("'\xc2\xa1'"));
    CHECK_EQ(Input::string("caf\xc3\xa9").PyRepr(), std::string("'caf\xc3\xa9'"));
}

SPLIT_TEST(input_repr_of_lists_and_maps_matches_python) {
    CHECK_EQ(Input::List({}).PyRepr(), std::string("[]"));
    CHECK_EQ(Input::List({Input::Integer(Int128::FromI64(1))}).PyRepr(), std::string("[1]"));
    CHECK_EQ(Input::List({Input::Integer(Int128::FromI64(1)), Input::string("b"), Input::Null()}).PyRepr(),
             std::string("[1, 'b', None]"));
    CHECK_EQ(Input::Map({}, {}).PyRepr(), std::string("{}"));
    CHECK_EQ(Input::Map({"a"}, {Input::boolean(true)}).PyRepr(), std::string("{'a': True}"));
    CHECK_EQ(Input::Map({"a", "b"}, {Input::Integer(Int128::FromI64(1)), Input::List({Input::string("x")})}).PyRepr(),
             std::string("{'a': 1, 'b': ['x']}"));
}

// The form an evaluation reads. A float that is not finite stays a number (only at the top level of the
// attributes), so a rule can tell it from a missing attribute; everywhere else it is as ToJson gives it.
SPLIT_TEST(input_evaluation_json_keeps_a_non_finite_attribute_as_a_number) {
    const double inf = std::numeric_limits<double>::infinity();
    const Input attributes = Input::Map({"nan", "inf", "ok", "none", "list"},
                                        {Input::Floating(std::nan("")), Input::Floating(-inf), Input::Floating(1.5),
                                         Input::Null(), Input::List({Input::Floating(std::nan(""))})});
    const Json json = attributes.ToEvaluationJson();
    CHECK(json["nan"].is_number_float() && std::isnan(json["nan"].get<double>()));
    CHECK(json["inf"].is_number_float() && json["inf"].get<double>() == -inf);
    CHECK_EQ(json["ok"].get<double>(), 1.5);
    CHECK(json["none"].is_null());
    CHECK(json["list"].at(0).is_null());
    // ToJson is unchanged
    CHECK(attributes.ToJson()["nan"].is_null());
    // Anything that is not a map is as ToJson gives it
    CHECK(Input::Floating(std::nan("")).ToEvaluationJson().is_null());
}

SPLIT_TEST(input_json_conversion_keeps_arrays_objects_and_values) {
    const Json source = Json::parse(R"({"a":[1,2.5,"x",null,true],"b":{"c":{"d":[]}},"e":"é"})");
    const Input input = Input::FromJson(source);
    CHECK(input.ToJson() == source);
    CHECK_EQ(input.PyRepr(), std::string("{'a': [1, 2.5, 'x', None, True], 'b': {'c': {'d': []}}, 'e': '\xc3\xa9'}"));
    // an array keeps its items in order
    const Input list = Input::FromJson(Json::parse("[3,1,2]"));
    CHECK(list.ToJson() == Json::parse("[3,1,2]"));
    CHECK_EQ(list.PyRepr(), std::string("[3, 1, 2]"));
    // a number too large for 64 bits survives as a float, a non-finite float has no JSON form
    CHECK(Input::Floating(std::nan("")).ToJson().is_null());
    CHECK(Input::Integer(Int128::Max()).ToJson().is_number());
    CHECK(Input::Object().ToJson().is_null());
}
