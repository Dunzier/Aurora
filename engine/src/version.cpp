#include <aurora/version.hpp>

namespace aurora {

std::string_view version_string() noexcept {
    return AURORA_VERSION_STRING;
}

}  // namespace aurora
