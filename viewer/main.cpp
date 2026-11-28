#include <aurora/version.hpp>

#include <iostream>

int main() {
    std::cout << "Aurora " << aurora::version_string() << '\n';
    return 0;
}
