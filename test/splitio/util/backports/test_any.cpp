#include "splitio/util/backports/any.hpp"
#include "catch2/catch.hpp"

#include <string>
#include <vector>
#include <cstdint>
#include <cstring>

TEST_CASE("basic usage", "[any]") {

    // Simple int
    splitio::util::backports::any any_int(3);
    const auto* i = splitio::util::backports::any_cast<int>(&any_int); 
    REQUIRE(i != nullptr);
    REQUIRE(*i == 3);
    REQUIRE(splitio::util::backports::any_cast<long>(&any_int) == nullptr);

    // String as const char *
    splitio::util::backports::any any_const_char("lalala");
    const auto* scc = splitio::util::backports::any_cast<const char*>(&any_const_char);
    REQUIRE(scc != nullptr);
    REQUIRE(std::strcmp(*scc, "lalala") == 0);

    // String as std::string
    splitio::util::backports::any any_string(std::string("sarasa"));
    const auto *ss = splitio::util::backports::any_cast<std::string>(&any_string);
    REQUIRE(ss != nullptr);
    REQUIRE(*ss == "sarasa");

    // Vector of ints
    splitio::util::backports::any any_int_vector(std::vector<int>{1, 2, 3});
    const auto *iv = splitio::util::backports::any_cast<std::vector<int>>(&any_int_vector);
    REQUIRE(iv != nullptr);
    REQUIRE(*iv == std::vector<int>{1, 2, 3});

    // Vector of ints
    splitio::util::backports::any any_string_vector(std::vector<std::string>{"abc", "def", "hgi"});
    const auto *sv = splitio::util::backports::any_cast<std::vector<std::string>>(&any_string_vector);
    REQUIRE(sv != nullptr);
    REQUIRE(*sv == std::vector<std::string>{"abc", "def", "hgi"});
}

template<std::size_t Size>
struct CustomSizeTestStruct
{
    uint8_t bytes[Size]; //NOLINT(modernize-avoid-c-arrays) 
};

template<typename T>
bool is_stored_locally(const splitio::util::backports::any& a, const T* val)
{
    const auto* any_address = reinterpret_cast<const std::uintptr_t *>(&a);
    const auto* val_address = reinterpret_cast<const std::uintptr_t *>(val);
    return any_address <= val_address && val_address < (any_address + sizeof(splitio::util::backports::any));
}

TEST_CASE("allocation strategies", "[any]") {
    // Using std string as a baseline, prove that native types are smaller than that.
    // (so anything smaller than a string gets allocated locally)
    static_assert(sizeof(int)         <= sizeof(std::string), "int shold take less or equal space than a std::string");
    static_assert(sizeof(bool)        <= sizeof(std::string), "bool shold take less or equal space than a std::string");
    static_assert(sizeof(int64_t)     <= sizeof(std::string), "int64_t shold take less or equal space than a std::string");
    static_assert(sizeof(float)       <= sizeof(std::string), "float shold take less or equal space than a std::string");
    static_assert(sizeof(double)      <= sizeof(std::string), "double shold take less or equal space than a std::string");

    // A string should be allocated locally
    static_assert(splitio::util::backports::AnyLocalStorageSize >= sizeof(std::string),
            "std::vector<std::string>> must fit in local storage");
    static_assert(splitio::util::backports::AnyLocalStorageAlignment>= alignof(std::string),
            "std::vector<std::string>> must fit in local storage in terms of address alignment");
    splitio::util::backports::any str_any{std::string{"item1"}};
    REQUIRE(is_stored_locally(str_any, splitio::util::backports::any_cast<std::string>(&str_any)));

    // A vector of strings shold be allocated locally
    static_assert(splitio::util::backports::AnyLocalStorageSize >= sizeof(std::vector<std::string>),
            "std::vector<std::string>> must fit in local storage");
    static_assert(splitio::util::backports::AnyLocalStorageAlignment>= alignof(std::vector<std::string>),
            "std::vector<std::string>> must fit in local storage in terms of address alignment");
    splitio::util::backports::any str_vector_any{std::vector<std::string>{"item1", "item2"}};
    REQUIRE(is_stored_locally(str_vector_any, splitio::util::backports::any_cast<std::vector<std::string>>(&str_vector_any)));

    // Anything bigger than that should require allocation
    using larger_than_local_should_support_t = CustomSizeTestStruct<splitio::util::backports::AnyLocalStorageSize+ 1>;
    static_assert(splitio::util::backports::AnyLocalStorageSize< sizeof(larger_than_local_should_support_t),
            "std::vector<std::string>> must fit in local storage");
    larger_than_local_should_support_t larger_than_local_should_support;
    splitio::util::backports::any large_any(larger_than_local_should_support);
    REQUIRE(!is_stored_locally(large_any, splitio::util::backports::any_cast<larger_than_local_should_support_t>(&large_any)));
}

TEST_CASE("copy/move constructors & assignment operators", "[any]") {
    splitio::util::backports::any str_any{std::string{"some large string that won't fint in the SSO"}};
    auto* str_ptr = splitio::util::backports::any_cast<std::string>(&str_any);
    REQUIRE(str_ptr != nullptr);

    auto any_copy = splitio::util::backports::any(str_any);
    auto* any_copy_ptr = splitio::util::backports::any_cast<std::string>(&any_copy);
    REQUIRE(*any_copy_ptr == *str_ptr);
    REQUIRE(str_ptr->c_str() != any_copy_ptr->c_str()); // assert that the buffer addresses are different -> different strings

    auto any_copy_by_assignment = any_copy;
    auto* any_copy_by_assignment_ptr = splitio::util::backports::any_cast<std::string>(&any_copy_by_assignment);
    REQUIRE(*any_copy_ptr == *any_copy_by_assignment_ptr);
    REQUIRE(any_copy_ptr->c_str() != any_copy_by_assignment_ptr->c_str()); // same assertion as before

    const auto* str_const_char_address = str_ptr->c_str();
    splitio::util::backports::any moved_into(std::move(str_any));
    auto* moved_into_ptr = splitio::util::backports::any_cast<std::string>(&moved_into);
    REQUIRE(moved_into_ptr != nullptr);
    REQUIRE(moved_into_ptr->c_str() == str_const_char_address); // assert that the address of the buffer remains the same (successfully moved)
    REQUIRE(str_any.empty()); // NOLINT(bugprone-use-after-move)

    const auto* copy_const_char_address = any_copy_ptr->c_str();
    splitio::util::backports::any moved_into2(std::move(any_copy));
    auto* moved_into2_ptr = splitio::util::backports::any_cast<std::string>(&moved_into2);
    REQUIRE(moved_into2_ptr != nullptr);
    REQUIRE(moved_into2_ptr->c_str() == copy_const_char_address); // assert that the address of the buffer remains the same (successfully moved)
    REQUIRE(any_copy.empty());  // NOLINT(bugprone-use-after-move)
}
