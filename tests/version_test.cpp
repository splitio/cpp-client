#include "split/version.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

int failures = 0;

void expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok  " << name << "\n";
        return;
    }
    std::cerr << "FAIL " << name << "\n";
    ++failures;
}

}  // namespace

int main() {
    const char* reported = split::version();
    expect(reported != nullptr, "version is not null");
    expect(reported != nullptr && std::string(reported) == "0.0.0", "version is 0.0.0");

    if (failures != 0) {
        std::cerr << failures << " test(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "all tests passed\n";
    return EXIT_SUCCESS;
}
