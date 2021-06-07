#include <catch2/catch.hpp>

#include <splitio/foundation/serialization/json.hpp>
#include <splitio/foundation/serialization/basic.hpp>

using JsonSerializer = splitio::foundation::serialization::json::Serializer;

TEST_CASE("bool deserialization", "[serialization/json]")
{
    using BoolMapper = splitio::foundation::serialization::BoolMapper<JsonSerializer>;

    auto res{JsonSerializer::deserialize<BoolMapper>("false")};
    REQUIRE(res.has_result());
    REQUIRE(!res.result());

    res = JsonSerializer::deserialize<BoolMapper>("true");
    REQUIRE(res.has_result());
    REQUIRE(res.result());

    res = JsonSerializer::deserialize<BoolMapper>("sarasa");
    REQUIRE(!res.has_result());
}

TEST_CASE("int deserialization", "[serialization/json]")
{
    using IntMapper = splitio::foundation::serialization::IntMapper<JsonSerializer>;

    auto res{JsonSerializer::deserialize<IntMapper>("123456")};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == 123456);

    res = JsonSerializer::deserialize<IntMapper>("-654321");
    REQUIRE(res.has_result());
    REQUIRE(res.result() == -654321);

    res = JsonSerializer::deserialize<IntMapper>("sarasa");
    REQUIRE(!res.has_result());
}

TEST_CASE("float deserialization", "[serialization/json]")
{
    using FloatMapper = splitio::foundation::serialization::FloatMapper<JsonSerializer>;

    auto res{JsonSerializer::deserialize<FloatMapper>("123456.0")};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == 123456.0);

    res = JsonSerializer::deserialize<FloatMapper>("-654321.01");
    REQUIRE(res.has_result());
    REQUIRE(res.result() == -654321.01);

    res = JsonSerializer::deserialize<FloatMapper>("-654321.43");
    REQUIRE(res.has_result());
    REQUIRE(res.result() == -654321.43);

    res = JsonSerializer::deserialize<FloatMapper>("-654321");
    REQUIRE(!res.has_result());

    res = JsonSerializer::deserialize<FloatMapper>("sarasa");
    REQUIRE(!res.has_result());
}

TEST_CASE("string deserialization", "[serialization/json]")
{
    using StringMapper = splitio::foundation::serialization::StringMapper<JsonSerializer>;

    auto res{JsonSerializer::deserialize<StringMapper>(R"("some string")")};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "some string");

    res = JsonSerializer::deserialize<StringMapper>(R"("")");
    REQUIRE(res.has_result());
    REQUIRE(res.result().empty());

    res = JsonSerializer::deserialize<StringMapper>("-654321.43");
    REQUIRE(!res.has_result());

    res = JsonSerializer::deserialize<StringMapper>("true");
    REQUIRE(!res.has_result());
}

TEST_CASE("array deserialization", "[serialization/json]")
{
    using BoolMapper = splitio::foundation::serialization::BoolMapper<JsonSerializer>;
    using BoolArrayMapper = splitio::foundation::serialization::ArrayMapper<BoolMapper, JsonSerializer>;

    auto bres{JsonSerializer::deserialize<BoolArrayMapper>(R"([true, false, true])")};
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == std::vector<bool>{true, false, true});

    using IntMapper = splitio::foundation::serialization::IntMapper<JsonSerializer>;
    using IntArrayMapper = splitio::foundation::serialization::ArrayMapper<IntMapper, JsonSerializer>;

    auto ires{JsonSerializer::deserialize<IntArrayMapper>(R"([1, 2, 3, -554])")};
    REQUIRE(ires.has_result());
    REQUIRE(ires.result() == std::vector<int64_t>{1, 2, 3, -554});

    using FloatMapper = splitio::foundation::serialization::FloatMapper<JsonSerializer>;
    using FloatArrayMapper = splitio::foundation::serialization::ArrayMapper<FloatMapper, JsonSerializer>;

    auto fres{JsonSerializer::deserialize<FloatArrayMapper>(R"([1.1, 2.2, 3.3, -554.554])")};
    REQUIRE(fres.has_result());
    REQUIRE(fres.result() == std::vector<double>{1.1, 2.2, 3.3, -554.554});

    using StringMapper = splitio::foundation::serialization::StringMapper<JsonSerializer>;
    using StringArrayMapper = splitio::foundation::serialization::ArrayMapper<StringMapper, JsonSerializer>;

    auto sres{JsonSerializer::deserialize<StringArrayMapper>(R"(["s1", "s2", "s3"])")};
    REQUIRE(sres.has_result());
    REQUIRE(sres.result() == std::vector<std::string>{"s1", "s2", "s3"});
}

TEST_CASE("map deserialization", "[serialization/json]")
{
    using BoolMapper = splitio::foundation::serialization::BoolMapper<JsonSerializer>;
    using BoolAssociateiveArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<BoolMapper, JsonSerializer>;

    auto bres{JsonSerializer::deserialize<BoolAssociateiveArrayMapper>(R"({"a":true,"b":false})")};
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == std::map<std::string, bool>{{"a", true}, {"b", false}});

    bres = JsonSerializer::deserialize<BoolAssociateiveArrayMapper>("{}");
    REQUIRE(bres.has_result());
    REQUIRE(bres.result().empty());

    using IntMapper = splitio::foundation::serialization::IntMapper<JsonSerializer>;
    using IntAssociativeArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<IntMapper, JsonSerializer>;

    auto ires{JsonSerializer::deserialize<IntAssociativeArrayMapper>(R"({"a":1,"b":2,"c":3})")};
    REQUIRE(ires.has_result());
    REQUIRE(ires.result() == std::map<std::string, int64_t>{{"a", 1}, {"b", 2}, {"c", 3}});

    ires = JsonSerializer::deserialize<IntAssociativeArrayMapper>("{}");
    REQUIRE(ires.has_result());
    REQUIRE(ires.result().empty());

    using FloatMapper = splitio::foundation::serialization::FloatMapper<JsonSerializer>;
    using FloatAssociativeArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<FloatMapper, JsonSerializer>;

    auto fres{JsonSerializer::deserialize<FloatAssociativeArrayMapper>(R"({"a":1.1,"b":2.2,"c":3.3})")};
    REQUIRE(fres.has_result());
    REQUIRE(fres.result() == std::map<std::string, double>{{"a", 1.1}, {"b", 2.2}, {"c", 3.3}});

    fres = JsonSerializer::deserialize<FloatAssociativeArrayMapper>("{}");
    REQUIRE(fres.has_result());
    REQUIRE(fres.result().empty());

    using StringMapper = splitio::foundation::serialization::StringMapper<JsonSerializer>;
    using StringAssociativeArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<StringMapper, JsonSerializer>;

    auto sres{JsonSerializer::deserialize<StringAssociativeArrayMapper>(R"({"a":"some1","b":"some larger string"})")};
    REQUIRE(sres.has_result());
    REQUIRE(sres.result() == std::map<std::string, std::string>{{"a", "some1"}, {"b", "some larger string"}});

    sres = JsonSerializer::deserialize<StringAssociativeArrayMapper>("{}");
    REQUIRE(sres.has_result());
    REQUIRE(sres.result().empty());
}

TEST_CASE("bool serialization", "[serialization/json]")
{
    using BoolMapper = splitio::foundation::serialization::BoolMapper<JsonSerializer>;
    auto res{JsonSerializer::serialize<BoolMapper>(true)};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "true");

    res = JsonSerializer::serialize<BoolMapper>(false);
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "false");
}

TEST_CASE("int serialization", "[serialization/json]")
{
    using IntMapper = splitio::foundation::serialization::IntMapper<JsonSerializer>;
    auto res{JsonSerializer::serialize<IntMapper>(123456)};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "123456");

    res = JsonSerializer::serialize<IntMapper>(-54389);
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "-54389");
}

TEST_CASE("float serialization", "[serialization/json]")
{
    using FloatMapper = splitio::foundation::serialization::FloatMapper<JsonSerializer>;
    auto res{JsonSerializer::serialize<FloatMapper>(123.321)};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "123.321");

    res = JsonSerializer::serialize<FloatMapper>(-321.123);
    REQUIRE(res.has_result());
    REQUIRE(res.result() == "-321.123");
}

TEST_CASE("string serialization", "[serialization/json]")
{
    using StringMapper = splitio::foundation::serialization::StringMapper<JsonSerializer>;
    auto res{JsonSerializer::serialize<StringMapper>("some string")};
    REQUIRE(res.has_result());
    REQUIRE(res.result() == R"("some string")");

    res = JsonSerializer::serialize<StringMapper>("");
    REQUIRE(res.has_result());
    REQUIRE(res.result() == R"("")");
}

TEST_CASE("array serialization", "[serialization/array]")
{
    using BoolMapper = splitio::foundation::serialization::BoolMapper<JsonSerializer>;
    using BoolArrayMapper = splitio::foundation::serialization::ArrayMapper<BoolMapper, JsonSerializer>;

    auto bres{JsonSerializer::serialize<BoolArrayMapper>(std::vector<bool>{true, true, false})};
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == "[true,true,false]");

    bres = JsonSerializer::serialize<BoolArrayMapper>(std::vector<bool>{});
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == "[]");

    using IntMapper = splitio::foundation::serialization::IntMapper<JsonSerializer>;
    using IntArrayMapper = splitio::foundation::serialization::ArrayMapper<IntMapper, JsonSerializer>;

    auto ires{JsonSerializer::serialize<IntArrayMapper>(std::vector<int64_t>{1, 2, 3, 4})};
    REQUIRE(ires.has_result());
    REQUIRE(ires.result() == "[1,2,3,4]");

    ires = JsonSerializer::serialize<IntArrayMapper>(std::vector<int64_t>{});
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == "[]");

    using FloatMapper = splitio::foundation::serialization::FloatMapper<JsonSerializer>;
    using FloatArrayMapper = splitio::foundation::serialization::ArrayMapper<FloatMapper, JsonSerializer>;

    auto fres{JsonSerializer::serialize<FloatArrayMapper>(std::vector<double>{1.1, 2.2, 3.3, 4.4})};
    REQUIRE(fres.has_result());
    REQUIRE(fres.result() == "[1.1,2.2,3.3,4.4]");

    fres = JsonSerializer::serialize<FloatArrayMapper>(std::vector<double>{});
    REQUIRE(fres.has_result());
    REQUIRE(fres.result() == "[]");

    using StringMapper = splitio::foundation::serialization::StringMapper<JsonSerializer>;
    using StringArrayMapper = splitio::foundation::serialization::ArrayMapper<StringMapper, JsonSerializer>;

    auto sres{JsonSerializer::serialize<StringArrayMapper>(std::vector<std::string>{"some1", "some larger string"})};
    REQUIRE(sres.has_result());
    REQUIRE(sres.result() == R"(["some1","some larger string"])");

    sres = JsonSerializer::serialize<StringArrayMapper>(std::vector<std::string>{});
    REQUIRE(sres.has_result());
    REQUIRE(sres.result() == "[]");
}

TEST_CASE("map serialization", "[serialization/map]")
{
    using BoolMapper = splitio::foundation::serialization::BoolMapper<JsonSerializer>;
    using BoolAssociateiveArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<BoolMapper, JsonSerializer>;

    auto bres{JsonSerializer::serialize<BoolAssociateiveArrayMapper>(std::map<std::string, bool>{{"a", true}, {"b", false}})};
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == R"({"a":true,"b":false})");

    bres = JsonSerializer::serialize<BoolAssociateiveArrayMapper>(std::map<std::string,bool>{});
    REQUIRE(bres.has_result());
    REQUIRE(bres.result() == "{}");

    using IntMapper = splitio::foundation::serialization::IntMapper<JsonSerializer>;
    using IntAssociativeArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<IntMapper, JsonSerializer>;

    auto ires{JsonSerializer::serialize<IntAssociativeArrayMapper>(std::map<std::string, int64_t>{{"a", 1}, {"b", 2}, {"c", 3}})};
    REQUIRE(ires.has_result());
    REQUIRE(ires.result() == R"({"a":1,"b":2,"c":3})");

    ires = JsonSerializer::serialize<IntAssociativeArrayMapper>(std::map<std::string, int64_t>{});
    REQUIRE(ires.has_result());
    REQUIRE(ires.result() == "{}");

    using FloatMapper = splitio::foundation::serialization::FloatMapper<JsonSerializer>;
    using FloatAssociativeArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<FloatMapper, JsonSerializer>;

    auto fres{JsonSerializer::serialize<FloatAssociativeArrayMapper>(std::map<std::string, double>{{"a", 1.1}, {"b", 2.2}, {"c", 3.3}})};
    REQUIRE(fres.has_result());
    REQUIRE(fres.result() == R"({"a":1.1,"b":2.2,"c":3.3})");

    fres = JsonSerializer::serialize<FloatAssociativeArrayMapper>(std::map<std::string, double>{});
    REQUIRE(fres.has_result());
    REQUIRE(fres.result() == "{}");

    using StringMapper = splitio::foundation::serialization::StringMapper<JsonSerializer>;
    using StringAssociativeArrayMapper = splitio::foundation::serialization::AssociativeArrayMapper<StringMapper, JsonSerializer>;

    auto sres{JsonSerializer::serialize<StringAssociativeArrayMapper>(std::map<std::string, std::string>{{"a", "some1"}, {"b", "some larger string"}})};
    REQUIRE(sres.has_result());
    REQUIRE(sres.result() == R"({"a":"some1","b":"some larger string"})");

    sres = JsonSerializer::serialize<StringAssociativeArrayMapper>(std::map<std::string, std::string>{});
    REQUIRE(sres.has_result());
    REQUIRE(sres.result() == "{}");
}
