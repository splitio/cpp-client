#include "splitio/util/backports/string_view.hpp"
#include <string>
#include <cstring>

#include <catch2/catch.hpp>

TEST_CASE("string_view::string_view()","[constructors]")
{
    splitio::util::backports::string_view view;
    REQUIRE(view.empty());
    REQUIRE(view.size() == 0); // NOLINT(readability-container-size-empty)
    REQUIRE(view.data() == nullptr);
}

TEST_CASE("string_view::string_view(const std::string&)","[constructors]")
{
    std::string str = "Hello world";
    splitio::util::backports::string_view view = str;
    REQUIRE_FALSE(view.empty());
    REQUIRE(view.size() != 0); // NOLINT(readability-container-size-empty)
    REQUIRE(view.data() == str.data());
}

TEST_CASE("string_view::string_view(const char*)","[constructors]") {
    const char* empty_str = "";
    const char* non_empty_str = "Hello World";

    SECTION("Construction with empty string") {
        splitio::util::backports::string_view view{empty_str};
        REQUIRE(view.empty());
        REQUIRE(view.size() == 0); // NOLINT(readability-container-size-empty)
    }

    SECTION("Is non-empty with non-empty string") {
        splitio::util::backports::string_view view{non_empty_str};
        REQUIRE_FALSE(view.empty());
        REQUIRE(view.size() != 0); // NOLINT(readability-container-size-empty)
        REQUIRE(view.data() == non_empty_str);
    }
}

TEST_CASE("string_view::size", "[capacity]") {
    const char* str = "Hello World";

    splitio::util::backports::string_view view = str;
    REQUIRE(view.size() == std::char_traits<char>::length(str));

    view = "";
    REQUIRE(view.size() == 0); // NOLINT(readability-container-size-empty)
}

TEST_CASE("string_view::length", "[capacity]") {
    const char* str = "Hello World";
    splitio::util::backports::string_view view = str;

    REQUIRE(view.length() == std::char_traits<char>::length(str));
    view = "";
    REQUIRE(view.length() == 0);
}

TEST_CASE("string_view::empty","[capacity]")
{
    const char* str = "Hello World";
    splitio::util::backports::string_view view = str;

    REQUIRE_FALSE(view.empty());

    view = "";
    REQUIRE(view.empty());
}

TEST_CASE("string_view::c_str()","[accessor]")
{
    const char* str = "Hello World";
    splitio::util::backports::string_view view = str;
    REQUIRE(view.c_str() == str);
}

TEST_CASE("string_view::data()","[accessor]")
{
    const char* str = "Hello World";
    splitio::util::backports::string_view view = str;
    REQUIRE(view.data() == str);
}

TEST_CASE("string_view::operator[](size_t n)","[accessor]")
{
    const char* str = "Hello World";
    splitio::util::backports::string_view view = str;
    REQUIRE(&view[0] == str);
}

TEST_CASE("string_view::at(size_t n)","[accessor]")
{
    const char* str = "Hello World";
    splitio::util::backports::string_view view = str;
    REQUIRE(&view.at(0) == str);
    REQUIRE_THROWS_AS(view.at(11), std::out_of_range);
}

TEST_CASE("string_view::front() && string::view::last()","[accessor]")
{
    splitio::util::backports::string_view view = "Hello World";
    REQUIRE(view.front() == 'H');
    REQUIRE(view.back() == 'd');
}

TEST_CASE("string_view::remove_prefix(size_type) && remove_suffix(size_type)","[modifier]")
{
    splitio::util::backports::string_view view = "Hello World";
    SECTION("Removes first n characters") {
        view.remove_prefix(6);
        REQUIRE(view == "World");
    }
    SECTION("Removes last n characters") {
        view.remove_suffix(6);
        REQUIRE(view == "Hello");
    }
}

TEST_CASE("string_view::swap(string_view&)","[modifier]")
{
    const char* str1 = "Hello World";
    const char* str2 = "Goodbye World";
    splitio::util::backports::string_view view1 = str1;
    splitio::util::backports::string_view view2 = str2;

    view1.swap(view2);
    REQUIRE(((view1.data()==str2) && (view2.data()==str1)));
}

TEST_CASE("string_view::to_string()","[conversions]")
{
    splitio::util::backports::string_view view = "Hello World";
    std::string string = view.to_string();
    REQUIRE(view.data()!=string.data());
    REQUIRE(string == "Hello World");
}

TEST_CASE("string_view::operator std::string()","[conversions]")
{
    splitio::util::backports::string_view view = "Hello World";
    std::string string = static_cast<std::string>(view);
    REQUIRE(view.data()!=string.data());
    REQUIRE(string == "Hello World");
}

TEST_CASE("string_view::copy(char_type*, size_type, size_type)","[copy]")
{
    splitio::util::backports::string_view view = "Hello World";
    char result[11]; //NOLINT(modernize-avoid-c-arrays)
    SECTION("Throws std::out_of_range if pos >= view.size()") {
        char result[11]; //NOLINT(modernize-avoid-c-arrays)
        REQUIRE_THROWS_AS(view.copy(result,11,11), std::out_of_range);
    }

    SECTION("Copies entire string") {
        view.copy(result,11);
        REQUIRE(std::strncmp(result, "Hello World", 11) == 0);
    }

    SECTION("Copies remaining characters if count > size") {
        view.copy(result,20);
        REQUIRE(std::strncmp(result, "Hello World", 11) == 0);
    }

    SECTION("Copies part of the string") {
        view.copy(result,5);
        REQUIRE(std::strncmp(result,"Hello",5)==0);
    }

    SECTION("Copies part of the string, offset from the beginning") {
        view.copy(result,10,6);
        REQUIRE(std::strncmp(result,"World",5)==0);
    }

    SECTION("Returns number of characters copied") {
        REQUIRE(view.copy(result,20)==11);
    }
}

TEST_CASE("string_view::substr(size_t, size_t)","[susbtring]")
{
    splitio::util::backports::string_view view = "Hello World";
    REQUIRE(view.substr() == "Hello World");
    REQUIRE(view.substr(6) == "World");
    REQUIRE(view.substr(6,1) == "W");
    REQUIRE(view.substr(6,10) == "World");
    REQUIRE_THROWS_AS(view.substr(15), std::out_of_range);
}

TEST_CASE("string_view::find", "[find]")
{
    SECTION("Empty string view") {
        const auto sut = splitio::util::backports::string_view{""};
        REQUIRE(sut.find("") == 0U);
        REQUIRE(sut.find("hello", 100) == splitio::util::backports::string_view::npos);
    }

    SECTION("Non-empty string view") {
        const auto sut = splitio::util::backports::string_view{"hello hello world"};
        REQUIRE(sut.find("", 5) == 5U);
        REQUIRE(sut.find("", 100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find("hello") == 0U);
        REQUIRE(sut.find("world") == 12U);
        REQUIRE(sut.find(" ") == 5U);
        REQUIRE(sut.find("hello", 5) == 6U);
        REQUIRE(sut.find(sut) == 0U);
    }
}

TEST_CASE("string_view::rfind", "[find]")
{
    SECTION("Empty string view") {
        const auto sut = splitio::util::backports::string_view{""};
        REQUIRE(sut.rfind("") == 0U);
        REQUIRE(sut.rfind("hello", 100) == splitio::util::backports::string_view::npos);
    }
    SECTION("Non-empty string view") {
        const auto sut = splitio::util::backports::string_view{"hello world world"};
        REQUIRE(sut.rfind("", 5) == 5U);
        REQUIRE(sut.rfind("", 100) == sut.size() - 1);
        REQUIRE(sut.rfind("hello") == 0U);
        REQUIRE(sut.rfind("world") == 12U);
        REQUIRE(sut.rfind(" ") == 11U);
        REQUIRE(sut.rfind("world", 10U) == 6U);
        REQUIRE(sut.rfind(sut) == 0U);
    }
}

TEST_CASE("string_view::find_first_of", "[find]")
{
    SECTION("Empty string view") {
        const auto sut = splitio::util::backports::string_view{""};
        REQUIRE(sut.find_first_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_first_of("",0) == splitio::util::backports::string_view::npos);
    }

    SECTION("Non-empty string view")
    {
        const auto sut = splitio::util::backports::string_view{"Hello world"};
        REQUIRE(sut.find_first_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_first_of("",5) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_first_of("l",5) == 9U);
        REQUIRE(sut.find_first_of("zH!") == 0U);
        REQUIRE(sut.find_first_of("zd~") == sut.size() - 1);
        REQUIRE(sut.find_first_of("5 2_") == 5U);
        REQUIRE(sut.find_first_of("l15") == 2U);
        REQUIRE(sut.find_first_of("12-09'") == splitio::util::backports::string_view::npos);
    }
}

TEST_CASE("string_view::find_first_not_of", "[find]")
{
    SECTION("Empty string view") {
        const auto sut = splitio::util::backports::string_view{""};
        REQUIRE(sut.find_first_not_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_first_not_of("",0) == splitio::util::backports::string_view::npos);
    }

    SECTION("Non-empty string view")
    {
        const auto sut = splitio::util::backports::string_view{"Hello world"};
        REQUIRE(sut.find_first_of("l",5) == 9U);
        REQUIRE(sut.find_first_not_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_first_not_of("",5) == 5U);
        REQUIRE(sut.find_first_not_of("elo") == 0U);
        REQUIRE(sut.find_first_not_of("Helo wr") == sut.size() - 1);
        REQUIRE(sut.find_first_not_of("Helowrd") == 5U);
        REQUIRE(sut.find_first_not_of("Heo") == 2U);
        REQUIRE(sut.find_first_not_of("123") == 0U);
    }
}

TEST_CASE("string_view::find_last_of", "[find]")
{
    SECTION("Empty string view") {
        const auto sut = splitio::util::backports::string_view{""};
        REQUIRE(sut.find_last_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_last_of("",0) == splitio::util::backports::string_view::npos);
    }

    SECTION("Non-empty string view")
    {
        const auto sut = splitio::util::backports::string_view{"Hello world"};
        REQUIRE(sut.find_last_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_last_of("",5) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_last_of("l",5) == 3U);
        REQUIRE(sut.find_last_of("zH!") == 0U);
        REQUIRE(sut.find_last_of("zd~") == sut.size() - 1);
        REQUIRE(sut.find_last_of("5 2_") == 5U);
        REQUIRE(sut.find_last_of("l15") == 9U);
        REQUIRE(sut.find_last_of("12-09'") == splitio::util::backports::string_view::npos);
    }
}

TEST_CASE("string_view::find_last_not_of", "[find]")
{
    SECTION("Empty string view") {
        const auto sut = splitio::util::backports::string_view{""};
        REQUIRE(sut.find_last_not_of("",100) == splitio::util::backports::string_view::npos);
        REQUIRE(sut.find_last_not_of("",0) == splitio::util::backports::string_view::npos);
    }

    SECTION("Non-empty string view") {
        const auto sut = splitio::util::backports::string_view{"Hello world"};
        REQUIRE(sut.find_last_not_of("l",5) == (sut.size() - 5U - 1U));
        REQUIRE(sut.find_last_not_of("",100) == (sut.size() - 1));
        REQUIRE(sut.find_last_not_of("",5) == (sut.size() - 5U - 1U));
        REQUIRE(sut.find_last_not_of("elo wrd") == 0U);
        REQUIRE(sut.find_last_not_of("Helo wr") == (sut.size() - 1));
        REQUIRE(sut.find_last_not_of("Helowrd") == 5U);
        REQUIRE(sut.find_last_not_of("Heowrd ") == 9U);
        REQUIRE(sut.find_last_not_of("123") == (sut.size() - 1));
    }
}

TEST_CASE("string_view::compare(string_view)","[compare]")
{
    REQUIRE(splitio::util::backports::string_view{"Hello World"}.compare("Hello World") == 0);
    REQUIRE(splitio::util::backports::string_view{"Hello World"}.compare("Goodbye World") != 0);
    REQUIRE(splitio::util::backports::string_view{"Hello World"}.compare("Hello") > 0);
    REQUIRE(splitio::util::backports::string_view{"Hello"}.compare("Hello World") < 0);
    REQUIRE(splitio::util::backports::string_view{"1234567"}.compare("1234667") < 0);
    REQUIRE(splitio::util::backports::string_view{"1234567"}.compare("1234467") > 0);
}

TEST_CASE("string_view::operator==(...)","[compare]")
{
    splitio::util::backports::string_view view = "Hello World";

    SECTION("Is equal") {
        REQUIRE(splitio::util::backports::string_view{"Hello World"} == view);
        REQUIRE("Hello World" == view);
        REQUIRE(view == "Hello World");
        const char* str = "Hello World";
        REQUIRE(str == view);
        REQUIRE(view == str);
        std::string str2 = "Hello World";
        REQUIRE(str2 == view);
        REQUIRE(view == str2);
    }

    SECTION("Is not equal") {
        REQUIRE_FALSE(splitio::util::backports::string_view{"Goodbye World"} == view);
        REQUIRE_FALSE("Goodbye World" == view);
        REQUIRE_FALSE(view == "Goodbye World");
        const char* str = "Goodbye World";
        REQUIRE_FALSE(str == view);
        REQUIRE_FALSE(view == str);
        std::string str2 = "Goodbye World";
        REQUIRE_FALSE(str2 == view);
        REQUIRE_FALSE(view == str2);
    }
}

TEST_CASE("string_view::operator!=(...)","[compare]")
{
    splitio::util::backports::string_view view = "Hello World";
    SECTION("Is equal") {
        REQUIRE_FALSE(splitio::util::backports::string_view{"Hello World"} != view);
        REQUIRE_FALSE("Hello World" != view);
        REQUIRE_FALSE(view != "Hello World");
        const char* str = "Hello World";
        REQUIRE_FALSE(str != view);
        REQUIRE_FALSE(view != str);
        std::string str2{"Hello World"};
        REQUIRE_FALSE(str2 != view);
        REQUIRE_FALSE(view != str2);
    }

    SECTION("Is not equal")
    {
        REQUIRE(splitio::util::backports::string_view{"Goodbye World"} != view);
        REQUIRE("Goodbye World" != view);
        REQUIRE(view != "Goodbye World");
        const char* str = "Goodbye World";
        REQUIRE(str != view);
        REQUIRE(view != str);
        std::string str2 = "Goodbye World";
        REQUIRE(str2 != view);
        REQUIRE(view != str2);
    }
}
