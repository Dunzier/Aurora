#pragma once

#include <aurora/engine.hpp>

#include <memory>

#include "gpu_timing.hpp"
#include "tonemap.hpp"

namespace aurora::detail {

// Creates the Vulkan-backed engine facade. Vulkan work happens in initialize,
// not here.
[[nodiscard]] std::unique_ptr<Engine> create_vulkan_engine();

}  // namespace aurora::detail
