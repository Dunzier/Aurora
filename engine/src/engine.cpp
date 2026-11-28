#include <aurora/engine.hpp>

#include "vulkan_engine.hpp"

namespace aurora {

std::string_view to_string(EngineStatus status) noexcept {
    switch (status) {
        case EngineStatus::Ok:
            return "ok";
        case EngineStatus::InvalidArgument:
            return "invalid argument";
        case EngineStatus::NotInitialized:
            return "not initialized";
        case EngineStatus::AlreadyInitialized:
            return "already initialized";
        case EngineStatus::UnsupportedPlatform:
            return "unsupported platform";
        case EngineStatus::VulkanError:
            return "Vulkan error";
    }
    return "unknown engine status";
}

std::string_view to_string(DeviceType type) noexcept {
    switch (type) {
        case DeviceType::Other:
            return "other GPU";
        case DeviceType::IntegratedGpu:
            return "integrated GPU";
        case DeviceType::DiscreteGpu:
            return "discrete GPU";
        case DeviceType::VirtualGpu:
            return "virtual GPU";
        case DeviceType::Cpu:
            return "CPU device";
    }
    return "unknown device type";
}

std::unique_ptr<Engine> Engine::create(std::string& error) {
    error.clear();
#if defined(_WIN32) || defined(__linux__)
    return detail::create_vulkan_engine();
#else
    error = "no engine backend is available on this platform yet";
    return nullptr;
#endif
}

}  // namespace aurora
