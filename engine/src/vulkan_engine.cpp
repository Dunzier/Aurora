#include "vulkan_engine.hpp"

#include <aurora/version.hpp>

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "vulkan_common.hpp"
#include "vulkan_surface.hpp"

namespace aurora::detail {
namespace {

constexpr const char* window_kind_name(NativeWindowKind kind) noexcept {
    switch (kind) {
        case NativeWindowKind::Win32:
            return "Win32";
        case NativeWindowKind::X11:
            return "X11";
    }
    return "unknown";
}

// The full bring-up compiles everywhere but is only reachable on platforms
// with a surface path; Linux gains one with the X11 Vulkan ticket.
#if !defined(__linux__)

#if !defined(NDEBUG)
constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";
#endif

#if defined(_WIN32)
// Matches VK_KHR_WIN32_SURFACE_EXTENSION_NAME; Vulkan only declares that macro
// alongside windows.h, which the engine source deliberately avoids.
constexpr const char* kWin32SurfaceExtension = "VK_KHR_win32_surface";
#endif

bool has_name(const std::vector<VkExtensionProperties>& extensions, const char* name) {
    return std::any_of(extensions.begin(), extensions.end(), [name](const auto& extension) {
        return std::strcmp(extension.extensionName, name) == 0;
    });
}

bool check_instance_extensions(const std::vector<const char*>& required, std::string& error) {
    std::uint32_t count = 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEnumerateInstanceExtensionProperties", result);
        return false;
    }
    std::vector<VkExtensionProperties> available(count);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEnumerateInstanceExtensionProperties", result);
        return false;
    }

    std::string missing;
    for (const char* name : required) {
        if (!has_name(available, name)) {
            if (!missing.empty()) {
                missing += ", ";
            }
            missing += name;
        }
    }
    if (!missing.empty()) {
        error = "the Vulkan loader is missing required instance extensions: " + missing;
        return false;
    }
    return true;
}

#if !defined(NDEBUG)
bool validation_layer_available() {
    std::uint32_t count = 0;
    if (vkEnumerateInstanceLayerProperties(&count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkLayerProperties> layers(count);
    if (vkEnumerateInstanceLayerProperties(&count, layers.data()) != VK_SUCCESS) {
        return false;
    }
    return std::any_of(layers.begin(), layers.end(), [](const VkLayerProperties& layer) {
        return std::strcmp(layer.layerName, kValidationLayer) == 0;
    });
}
#endif

bool create_instance(VkInstance& instance, std::string& error) {
    std::uint32_t loader_version = 0;
    VkResult result = vkEnumerateInstanceVersion(&loader_version);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEnumerateInstanceVersion", result);
        return false;
    }
    if (loader_version < VK_API_VERSION_1_3) {
        error = "Vulkan 1.3 is required but the installed loader supports " +
                api_version_string(loader_version);
        return false;
    }

    std::vector<const char*> extensions{VK_KHR_SURFACE_EXTENSION_NAME};
#if defined(_WIN32)
    extensions.push_back(kWin32SurfaceExtension);
#endif
    if (!check_instance_extensions(extensions, error)) {
        return false;
    }

    std::vector<const char*> layers;
#if !defined(NDEBUG)
    if (validation_layer_available()) {
        layers.push_back(kValidationLayer);
    }
#endif

    VkApplicationInfo application{};
    application.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    application.pApplicationName = "Aurora";
    application.applicationVersion =
        VK_MAKE_API_VERSION(0, AURORA_VERSION_MAJOR, AURORA_VERSION_MINOR, AURORA_VERSION_PATCH);
    application.pEngineName = "Aurora";
    application.engineVersion = application.applicationVersion;
    application.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &application;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    info.ppEnabledLayerNames = layers.data();

    result = vkCreateInstance(&info, nullptr, &instance);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateInstance", result);
        if (result == VK_ERROR_INCOMPATIBLE_DRIVER) {
            error += " (the installed Vulkan driver does not support Vulkan 1.3)";
        }
        return false;
    }
    return true;
}

bool supports_device_extension(VkPhysicalDevice device, const char* name) {
    std::uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data()) !=
        VK_SUCCESS) {
        return false;
    }
    return has_name(extensions, name);
}

// Finds a queue family that can both render and present to the surface, so the
// device needs only one queue.
bool find_graphics_present_family(VkPhysicalDevice device, VkSurfaceKHR surface,
                                  std::uint32_t& family) {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

    for (std::uint32_t index = 0; index < count; ++index) {
        if ((families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) {
            continue;
        }
        VkBool32 present_supported = VK_FALSE;
        const VkResult result =
            vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface, &present_supported);
        if (result == VK_SUCCESS && present_supported == VK_TRUE) {
            family = index;
            return true;
        }
    }
    return false;
}

struct DeviceCandidate {
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    std::uint32_t queue_family = 0;
};

// Prefers a discrete GPU; falls back to any suitable device so the engine also
// runs on integrated GPUs and software implementations such as lavapipe.
bool select_physical_device(VkInstance instance, VkSurfaceKHR surface, DeviceCandidate& selected,
                            std::string& error) {
    std::uint32_t count = 0;
    VkResult result = vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEnumeratePhysicalDevices", result);
        return false;
    }
    if (count == 0) {
        error = "no Vulkan physical devices are available";
        return false;
    }
    std::vector<VkPhysicalDevice> devices(count);
    result = vkEnumeratePhysicalDevices(instance, &count, devices.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEnumeratePhysicalDevices", result);
        return false;
    }

    bool have_fallback = false;
    DeviceCandidate fallback;
    for (VkPhysicalDevice device : devices) {
        if (!supports_device_extension(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
            continue;
        }
        std::uint32_t family = 0;
        if (!find_graphics_present_family(device, surface, family)) {
            continue;
        }

        DeviceCandidate candidate{};
        candidate.physical_device = device;
        candidate.queue_family = family;
        vkGetPhysicalDeviceProperties(device, &candidate.properties);

        if (candidate.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            selected = candidate;
            return true;
        }
        if (!have_fallback) {
            fallback = candidate;
            have_fallback = true;
        }
    }

    if (!have_fallback) {
        error = "no Vulkan physical device supports graphics, presentation, and "
                "VK_KHR_swapchain";
        return false;
    }
    selected = fallback;
    return true;
}

DeviceType device_type_from(VkPhysicalDeviceType type) {
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
            return DeviceType::IntegratedGpu;
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
            return DeviceType::DiscreteGpu;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
            return DeviceType::VirtualGpu;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:
            return DeviceType::Cpu;
        default:
            return DeviceType::Other;
    }
}

bool create_logical_device(const DeviceCandidate& candidate, VkDevice& device, std::string& error) {
    const float priority = 1.0F;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = candidate.queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;

    const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue_info;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = extensions;

    const VkResult result = vkCreateDevice(candidate.physical_device, &info, nullptr, &device);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDevice", result);
        return false;
    }
    return true;
}

#endif  // !defined(__linux__)

class VulkanEngine final : public Engine {
public:
    VulkanEngine() = default;
    VulkanEngine(const VulkanEngine&) = delete;
    VulkanEngine& operator=(const VulkanEngine&) = delete;
    ~VulkanEngine() override {
        shutdown();
    }

    EngineStatus initialize(const EngineDesc& desc, std::string& error) override;
    EngineStatus render_frame(std::string& error) override;
    EngineStatus resize(WindowSize size, std::string& error) override;
    void shutdown() noexcept override;
    [[nodiscard]] const DeviceInfo& device() const noexcept override {
        return device_info_;
    }

private:
    EngineStatus initialize_vulkan(const EngineDesc& desc, std::string& error);
    EngineStatus fail_initialize();

    bool initialized_ = false;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;
    DeviceInfo device_info_{};
};

EngineStatus VulkanEngine::initialize(const EngineDesc& desc, std::string& error) {
    error.clear();
    if (initialized_) {
        error = "the engine is already initialized";
        return EngineStatus::AlreadyInitialized;
    }
    if (desc.window.value == 0) {
        error = "initialize requires a non-zero native window handle";
        return EngineStatus::InvalidArgument;
    }
    if (desc.size.width <= 0 || desc.size.height <= 0) {
        error = "window size must be positive";
        return EngineStatus::InvalidArgument;
    }

#if defined(_WIN32)
    if (desc.window.kind != NativeWindowKind::Win32) {
        error = std::string("this platform only accepts Win32 window handles, got ") +
                window_kind_name(desc.window.kind);
        return EngineStatus::InvalidArgument;
    }
#elif defined(__linux__)
    if (desc.window.kind != NativeWindowKind::X11) {
        error = std::string("this platform only accepts X11 window handles, got ") +
                window_kind_name(desc.window.kind);
        return EngineStatus::InvalidArgument;
    }
#else
    static_cast<void>(desc);
    error = "Vulkan initialization is not implemented on this platform";
    return EngineStatus::UnsupportedPlatform;
#endif

    return initialize_vulkan(desc, error);
}

EngineStatus VulkanEngine::initialize_vulkan(const EngineDesc& desc, std::string& error) {
#if defined(__linux__)
    // The X11 surface path arrives with the Linux Vulkan ticket; until then
    // the engine builds and reports the gap instead of failing obscurely.
    static_cast<void>(desc);
    error = "the X11 Vulkan surface is not implemented yet";
    return EngineStatus::UnsupportedPlatform;
#else
    // Partial failures release whatever was created; an uninitialized engine
    // owns nothing.
    if (!create_instance(instance_, error)) {
        return fail_initialize();
    }
    if (!create_vulkan_surface(instance_, desc.window, surface_, error)) {
        return fail_initialize();
    }

    DeviceCandidate candidate;
    if (!select_physical_device(instance_, surface_, candidate, error)) {
        return fail_initialize();
    }
    if (!create_logical_device(candidate, device_, error)) {
        return fail_initialize();
    }
    vkGetDeviceQueue(device_, candidate.queue_family, 0, &queue_);
    queue_family_ = candidate.queue_family;

    device_info_.name = candidate.properties.deviceName;
    device_info_.type = device_type_from(candidate.properties.deviceType);
    device_info_.vendor_id = candidate.properties.vendorID;
    device_info_.device_id = candidate.properties.deviceID;
    initialized_ = true;
    return EngineStatus::Ok;
#endif
}

#if !defined(__linux__)
EngineStatus VulkanEngine::fail_initialize() {
    shutdown();
    return EngineStatus::VulkanError;
}
#endif

EngineStatus VulkanEngine::render_frame(std::string& error) {
    error.clear();
    if (!initialized_) {
        error = "render_frame requires initialize";
        return EngineStatus::NotInitialized;
    }
    return EngineStatus::Ok;
}

EngineStatus VulkanEngine::resize(WindowSize size, std::string& error) {
    error.clear();
    if (!initialized_) {
        error = "resize requires initialize";
        return EngineStatus::NotInitialized;
    }
    if (size.width <= 0 || size.height <= 0) {
        error = "window size must be positive";
        return EngineStatus::InvalidArgument;
    }
    return EngineStatus::Ok;
}

void VulkanEngine::shutdown() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    queue_ = VK_NULL_HANDLE;
    queue_family_ = 0;
    if (surface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    device_info_ = DeviceInfo{};
    initialized_ = false;
}

}  // namespace

std::unique_ptr<Engine> create_vulkan_engine() {
    return std::make_unique<VulkanEngine>();
}

}  // namespace aurora::detail
