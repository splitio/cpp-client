#include <cstdio>
#include <split/version.hpp>

int main() {
    std::printf("split-commons %s\n", split::CommonsVersion());
    return 0;
}
