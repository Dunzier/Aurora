#include "vulkan_engine.hpp"

#include <aurora/version.hpp>

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "asset/loader.hpp"
#include "bloom.hpp"
#include "frame_graph.hpp"
#include "ibl.hpp"
#include "skybox.hpp"
#include "vulkan_common.hpp"
#include "vulkan_scene.hpp"
#include "vulkan_surface.hpp"
#include "vulkan_swapchain.hpp"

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

#if !defined(NDEBUG)
constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";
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
    if (!ensure_vulkan_loader(error)) {
        return false;
    }
    // vkEnumerateInstanceVersion was added in Vulkan 1.1. Resolve it through
    // vkGetInstanceProcAddr, which every loader exports, so a 1.0 loader is
    // reported as too old instead of failing a delay-load or load-time symbol
    // lookup.
    const auto enumerate_version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
    if (enumerate_version == nullptr) {
        error = loader_version_error(VK_MAKE_API_VERSION(0, 1, 0, 0));
        return false;
    }
    std::uint32_t loader_version = 0;
    VkResult result = enumerate_version(&loader_version);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEnumerateInstanceVersion", result);
        return false;
    }
    error = loader_version_error(loader_version);
    if (!error.empty()) {
        return false;
    }

    std::vector<const char*> extensions{VK_KHR_SURFACE_EXTENSION_NAME};
#if defined(_WIN32) || defined(__linux__)
    extensions.push_back(platform_surface_extension());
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

// Dynamic rendering and synchronization2 are the Vulkan 1.3 features the
// frame graph and scene path rely on.
bool supports_render_features(VkPhysicalDevice device) {
    VkPhysicalDeviceVulkan13Features features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceFeatures2 query{};
    query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    query.pNext = &features;
    vkGetPhysicalDeviceFeatures2(device, &query);
    return features.dynamicRendering == VK_TRUE && features.synchronization2 == VK_TRUE;
}

// Finds a queue family that can both render and present to the surface, so the
// device needs only one queue.
bool find_graphics_present_family(VkPhysicalDevice device, VkSurfaceKHR surface,
                                  std::uint32_t& family) {
    const std::vector<VkQueueFamilyProperties> families = queue_family_properties(device);
    for (std::size_t index = 0; index < families.size(); ++index) {
        if ((families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) {
            continue;
        }
        VkBool32 present_supported = VK_FALSE;
        const VkResult result = vkGetPhysicalDeviceSurfaceSupportKHR(
            device, static_cast<std::uint32_t>(index), surface, &present_supported);
        if (result == VK_SUCCESS && present_supported == VK_TRUE) {
            family = static_cast<std::uint32_t>(index);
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
        // The device features and dynamic rendering path require Vulkan 1.3.
        if (!device_version_supported(candidate.properties.apiVersion)) {
            continue;
        }
        if (!supports_render_features(device) || !surface_supports_swapchain(device, surface)) {
            continue;
        }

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
        error = "no Vulkan 1.3 physical device supports graphics, presentation, "
                "VK_KHR_swapchain, dynamic rendering, and synchronization2";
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

    VkPhysicalDeviceVulkan13Features features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features.dynamicRendering = VK_TRUE;
    features.synchronization2 = VK_TRUE;

    const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.pNext = &features;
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
    EngineStatus set_msaa_samples(std::uint32_t samples, std::string& error) override;
    [[nodiscard]] std::uint32_t msaa_samples() const noexcept override {
        return initialized_ ? static_cast<std::uint32_t>(graph_resources_.samples())
                            : requested_msaa_samples_;
    }
    [[nodiscard]] const DeviceInfo& device() const noexcept override {
        return device_info_;
    }
    [[nodiscard]] const GpuTiming& gpu_timing() const noexcept override {
        return gpu_timing_.snapshot();
    }

private:
    [[nodiscard]] bool is_initialized() const noexcept override {
        return initialized_;
    }
    [[nodiscard]] EngineStatus upload_scene(std::uint64_t scene_id, const asset::LoadedScene& scene,
                                            std::string& error) override;
    [[nodiscard]] EngineStatus upload_environment(std::uint64_t scene_id,
                                                  const asset::FloatImage& image,
                                                  std::string& error) override;
    void release_environment(std::uint64_t scene_id) noexcept override;
    void release_scene(std::uint64_t scene_id) noexcept override;
    [[nodiscard]] EngineStatus render_scene_data(std::uint64_t scene_id,
                                                 const asset::LoadedScene& scene,
                                                 const SceneRenderSettings& settings,
                                                 std::string& error) override;
    void shutdown_impl() noexcept override;

    EngineStatus initialize_vulkan(const EngineDesc& desc, std::string& error);
    EngineStatus fail_initialize();
    // Records the first failure that stops rendering. A failed submit or
    // recording can leave a fence unsignaled and a semaphore signaled, so
    // retrying could hang; later render calls return that error until shutdown.
    // Already-latched failures are left untouched so the message never grows.
    void latch_render_failure(const std::string& error);
    // Latches a failed frame and returns the status unchanged.
    EngineStatus finish_render(EngineStatus status, std::string& error);
    // Makes the device idle before resources are destroyed or recreated.
    // Returns false with a descriptive error when the wait fails.
    [[nodiscard]] bool wait_idle(const char* context, std::string& error);
    [[nodiscard]] bool recreate_swapchain(std::string& error);
    // Recreates the swapchain-sized targets at the requested sample count and
    // rebuilds the pipelines that reference them. The device must be idle and
    // the swapchain drawable.
    [[nodiscard]] bool recreate_msaa_targets(VkExtent2D extent, std::string& error);
    // Makes sure a drawable swapchain exists before a frame. Returns nullopt
    // when the frame may proceed, Ok when the surface has no drawable area
    // (the frame pauses), or VulkanError when recreation failed.
    [[nodiscard]] std::optional<EngineStatus> ensure_swapchain_for_frame(std::string& error);
    [[nodiscard]] EngineStatus render_impl(std::uint64_t scene_id, const asset::LoadedScene* scene,
                                           const SceneRenderSettings& settings, std::string& error);
    [[nodiscard]] bool record_frame_command(std::uint32_t image_index, std::uint64_t scene_id,
                                            const asset::LoadedScene* scene,
                                            const SceneRenderSettings& settings,
                                            std::string& error);
    [[nodiscard]] bool resolve_scene_color(VkCommandBuffer command_buffer, VkExtent2D extent,
                                           std::string& error);

    static constexpr std::uint32_t kFramesInFlight = 2;
    static_assert(kFramesInFlight == GpuTimingRecorder::kFramesInFlight,
                  "GPU timing keeps one query set per frame in flight");
    static_assert(kFramesInFlight == SkyboxRenderer::kFramesInFlight,
                  "the skybox keeps one descriptor set per frame in flight");

    bool initialized_ = false;
    bool render_failed_ = false;
    std::string render_failure_;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkInstance instance_ = VK_NULL_HANDLE;
    VulkanSurface surface_;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;
    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    std::array<VkSemaphore, kFramesInFlight> image_available_{};
    std::array<VkSemaphore, kFramesInFlight> render_finished_{};
    std::array<VkFence, kFramesInFlight> in_flight_fences_{};
    std::array<VkCommandBuffer, kFramesInFlight> command_buffers_{};
    std::uint32_t current_frame_ = 0;
    std::uint32_t requested_msaa_samples_ = 4;
    // The bloom chain is recreated with the swapchain-sized targets; until a
    // frame writes it, its images carry the undefined layout.
    bool bloom_written_ = false;
    Swapchain swapchain_;
    WindowSize window_size_{};
    std::optional<WindowSize> pending_resize_;
    bool minimized_ = false;
    DeviceInfo device_info_{};
    GraphResourcePool graph_resources_;
    SceneRenderer scene_renderer_;
    EnvironmentBaker environment_baker_;
    SkyboxRenderer skybox_renderer_;
    BloomRenderer bloom_renderer_;
    ToneMapper tone_mapper_;
    GpuTimingRecorder gpu_timing_;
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
    if (desc.window.connection == 0) {
        error = "the X11 window handle is missing its display connection";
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
    // Partial failures release whatever was created; an uninitialized engine
    // owns nothing.
    if (!create_instance(instance_, error)) {
        return fail_initialize();
    }
    if (!surface_.create(instance_, desc.window, error)) {
        return fail_initialize();
    }

    DeviceCandidate candidate;
    if (!select_physical_device(instance_, surface_.handle(), candidate, error)) {
        return fail_initialize();
    }
    if (!create_logical_device(candidate, device_, error)) {
        return fail_initialize();
    }
    vkGetDeviceQueue(device_, candidate.queue_family, 0, &queue_);
    queue_family_ = candidate.queue_family;
    physical_device_ = candidate.physical_device;
    window_size_ = desc.size;
    // Timing is optional: a queue without timestamp support still renders and
    // reports an unavailable snapshot.
    static_cast<void>(gpu_timing_.create(physical_device_, device_, queue_family_));

    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = candidate.queue_family;
    VkResult result = vkCreateCommandPool(device_, &pool_info, nullptr, &command_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateCommandPool", result);
        return fail_initialize();
    }

    VkCommandBufferAllocateInfo command_allocation{};
    command_allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command_allocation.commandPool = command_pool_;
    command_allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command_allocation.commandBufferCount = kFramesInFlight;
    result = vkAllocateCommandBuffers(device_, &command_allocation, command_buffers_.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateCommandBuffers", result);
        return fail_initialize();
    }

    VkSemaphoreCreateInfo semaphore_info{};
    semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (std::uint32_t index = 0; index < kFramesInFlight; ++index) {
        result = vkCreateSemaphore(device_, &semaphore_info, nullptr, &image_available_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateSemaphore", result);
            return fail_initialize();
        }
        result = vkCreateSemaphore(device_, &semaphore_info, nullptr, &render_finished_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateSemaphore", result);
            return fail_initialize();
        }
        result = vkCreateFence(device_, &fence_info, nullptr, &in_flight_fences_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateFence", result);
            return fail_initialize();
        }
    }

    if (!swapchain_.create(physical_device_, device_, surface_.handle(), window_size_, error)) {
        return fail_initialize();
    }
    if (!graph_resources_.create(physical_device_, device_, swapchain_.extent(),
                                 requested_msaa_samples_, error)) {
        return fail_initialize();
    }
    ShadowMap shadow_map;
    shadow_map.format = graph_resources_.shadow_format();
    shadow_map.layout = graph_resources_.shadow_layout();
    shadow_map.view = graph_resources_.shadow_view();
    shadow_map.sampler = graph_resources_.shadow_sampler();
    for (std::uint32_t layer = 0; layer < ShadowMap::kLayerCount; ++layer) {
        shadow_map.layer_views[layer] = graph_resources_.shadow_layer_view(layer);
    }
    if (!scene_renderer_.create(physical_device_, device_, queue_, queue_family_,
                                graph_resources_.hdr_format(), graph_resources_.depth_format(),
                                graph_resources_.samples(), shadow_map, error)) {
        return fail_initialize();
    }
    if (!bloom_renderer_.create(physical_device_, device_, swapchain_.extent(),
                                graph_resources_.hdr().view, error)) {
        return fail_initialize();
    }
    if (!tone_mapper_.create(device_, swapchain_.format(), graph_resources_.hdr().view,
                             bloom_renderer_.bloom_view(), error)) {
        return fail_initialize();
    }
    if (!environment_baker_.create(physical_device_, device_, queue_, queue_family_, error)) {
        return fail_initialize();
    }
    if (!skybox_renderer_.create(device_, graph_resources_.hdr_format(),
                                 graph_resources_.depth_format(), graph_resources_.samples(),
                                 error)) {
        return fail_initialize();
    }

    device_info_.name = candidate.properties.deviceName;
    device_info_.type = device_type_from(candidate.properties.deviceType);
    device_info_.vendor_id = candidate.properties.vendorID;
    device_info_.device_id = candidate.properties.deviceID;
    minimized_ = false;
    bloom_written_ = false;
    render_failed_ = false;
    render_failure_.clear();
    initialized_ = true;
    return EngineStatus::Ok;
}

EngineStatus VulkanEngine::fail_initialize() {
    shutdown();
    return EngineStatus::VulkanError;
}

void VulkanEngine::latch_render_failure(const std::string& error) {
    if (render_failed_) {
        return;
    }
    render_failed_ = true;
    render_failure_ = error.empty() ? "a Vulkan failure stopped rendering" : error;
}

EngineStatus VulkanEngine::finish_render(EngineStatus status, std::string& error) {
    if (status == EngineStatus::VulkanError) {
        latch_render_failure(error);
    }
    return status;
}

bool VulkanEngine::wait_idle(const char* context, std::string& error) {
    if (device_ == VK_NULL_HANDLE) {
        return true;
    }
    const VkResult result = vkDeviceWaitIdle(device_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkDeviceWaitIdle", result) + " while " + context;
        return false;
    }
    return true;
}

bool VulkanEngine::recreate_swapchain(std::string& error) {
    // The device must be idle before the old images, views, and command
    // buffers are released.
    if (!wait_idle("recreating the swapchain", error)) {
        return false;
    }
    // A sample-count change requested while the surface had no drawable area
    // is applied here, with the swapchain recreation that follows it.
    const bool samples_change =
        graph_resources_.samples() != graph_resources_.supported_samples(requested_msaa_samples_);

    swapchain_.destroy(device_);
    if (!swapchain_.create(physical_device_, device_, surface_.handle(), window_size_, error)) {
        return false;
    }
    if (samples_change) {
        return recreate_msaa_targets(swapchain_.extent(), error);
    }
    if (!graph_resources_.recreate_swapchain(device_, swapchain_.extent(), error)) {
        return false;
    }
    if (!bloom_renderer_.recreate_swapchain(physical_device_, device_, swapchain_.extent(),
                                            graph_resources_.hdr().view, error)) {
        return false;
    }
    bloom_written_ = false;
    return tone_mapper_.recreate_swapchain(swapchain_.format(), graph_resources_.hdr().view,
                                           bloom_renderer_.bloom_view(), error);
}

bool VulkanEngine::recreate_msaa_targets(VkExtent2D extent, std::string& error) {
    if (!graph_resources_.recreate_targets(device_, extent, requested_msaa_samples_, error)) {
        return false;
    }
    if (!scene_renderer_.recreate_pipelines(graph_resources_.samples(), error)) {
        return false;
    }
    if (!skybox_renderer_.recreate_pipeline(graph_resources_.samples(), error)) {
        return false;
    }
    // The chain's first descriptor points at the recreated HDR view.
    if (!bloom_renderer_.recreate_swapchain(physical_device_, device_, extent,
                                            graph_resources_.hdr().view, error)) {
        return false;
    }
    bloom_written_ = false;
    return tone_mapper_.recreate_swapchain(swapchain_.format(), graph_resources_.hdr().view,
                                           bloom_renderer_.bloom_view(), error);
}

std::optional<EngineStatus> VulkanEngine::ensure_swapchain_for_frame(std::string& error) {
    if (!surface_has_drawable_area(physical_device_, surface_.handle(), window_size_)) {
        return EngineStatus::Ok;
    }
    if (!recreate_swapchain(error)) {
        return EngineStatus::VulkanError;
    }
    return std::nullopt;
}

bool VulkanEngine::record_frame_command(std::uint32_t image_index, std::uint64_t scene_id,
                                        const asset::LoadedScene* scene,
                                        const SceneRenderSettings& settings, std::string& error) {
    constexpr float kClearRed = 0.05F;
    constexpr float kClearGreen = 0.07F;
    constexpr float kClearBlue = 0.13F;
    constexpr float kClearAlpha = 1.0F;

    VkCommandBuffer command_buffer = command_buffers_[current_frame_];
    VkResult result = vkResetCommandBuffer(command_buffer, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkResetCommandBuffer", result);
        return false;
    }

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(command_buffer, &begin);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBeginCommandBuffer", result);
        return false;
    }

    const VkExtent2D extent = swapchain_.extent();
    constexpr VkPipelineStageFlags2 kColorStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr VkAccessFlags2 kColorAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    constexpr VkPipelineStageFlags2 kDepthStage =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags2 kDepthAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    constexpr VkPipelineStageFlags2 kFragmentStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    constexpr VkAccessFlags2 kSampledAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    constexpr std::uint32_t kSwapchainImage = 0;
    // Declared image order: swapchain, HDR, the multisampled scene colour
    // (only while multisampling), bloom, depth, and the optional shadow map.
    const bool multisampled = graph_resources_.multisampled();
    std::uint32_t next_image = 1;
    const std::uint32_t kHdrImage = next_image++;
    const std::uint32_t kSceneColorImage = multisampled ? next_image++ : kHdrImage;
    const std::uint32_t kBloomImage = next_image++;
    const std::uint32_t kDepthImage = next_image++;
    const std::uint32_t kShadowImage = next_image++;

    GraphImage swapchain_image;
    swapchain_image.image = swapchain_.images()[image_index];
    swapchain_image.view = swapchain_.image_views()[image_index];
    swapchain_image.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    swapchain_image.layout = VK_IMAGE_LAYOUT_UNDEFINED;

    std::vector<GraphImage> images{swapchain_image};
    std::vector<ImageDesc> image_descs;
    ImageDesc swapchain_desc;
    swapchain_desc.name = "swapchain";
    swapchain_desc.format = swapchain_.format();
    swapchain_desc.extent = extent;
    swapchain_desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swapchain_desc.initial_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    image_descs.push_back(swapchain_desc);

    const bool draws_scene = scene != nullptr;
    const EnvironmentMaps environment_maps =
        draws_scene ? environment_baker_.maps(scene_id) : EnvironmentMaps{};
    if (draws_scene) {
        IblLighting lighting;
        lighting.maps = environment_maps;
        lighting.intensity = settings.environment_intensity;
        lighting.rotation = settings.environment_rotation;
        if (!scene_renderer_.prepare_frame(scene_id, *scene, current_frame_, extent, lighting,
                                           error)) {
            return false;
        }
    }
    const bool shadows = draws_scene && scene_renderer_.shadows_enabled(current_frame_);
    const VkImageView environment_view = environment_maps.skybox;
    const SkyboxCamera* frame_camera =
        draws_scene ? scene_renderer_.skybox_camera(current_frame_) : nullptr;
    const bool skybox = environment_view != VK_NULL_HANDLE && frame_camera != nullptr;
    const SkyboxCamera skybox_camera = skybox ? *frame_camera : SkyboxCamera{};

    if (draws_scene) {
        images.push_back(graph_resources_.hdr());
        ImageDesc hdr_desc;
        hdr_desc.name = "hdr_color";
        hdr_desc.format = graph_resources_.hdr_format();
        hdr_desc.extent = extent;
        hdr_desc.usage = GraphResourcePool::hdr_usage(graph_resources_.samples());
        hdr_desc.initial_layout = graph_resources_.hdr().layout;
        if (graph_resources_.hdr_written()) {
            // The previous frame's tone-mapping pass left the target readable.
            hdr_desc.initial_stage = kFragmentStage;
            hdr_desc.initial_access = kSampledAccess;
        }
        image_descs.push_back(hdr_desc);

        if (multisampled) {
            images.push_back(graph_resources_.scene_color());
            ImageDesc scene_color_desc;
            scene_color_desc.name = "scene_color";
            scene_color_desc.format = graph_resources_.hdr_format();
            scene_color_desc.extent = extent;
            scene_color_desc.usage =
                GraphResourcePool::scene_color_usage(graph_resources_.samples());
            scene_color_desc.initial_layout = graph_resources_.scene_color().layout;
            if (graph_resources_.scene_color_written()) {
                // The previous frame's resolve pass read the image last.
                scene_color_desc.initial_stage = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
                scene_color_desc.initial_access = VK_ACCESS_2_TRANSFER_READ_BIT;
            }
            image_descs.push_back(scene_color_desc);
        }

        GraphImage bloom_image;
        bloom_image.image = bloom_renderer_.bloom_image();
        bloom_image.view = bloom_renderer_.bloom_view();
        bloom_image.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        bloom_image.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        images.push_back(bloom_image);
        ImageDesc bloom_desc;
        bloom_desc.name = "bloom";
        bloom_desc.format = graph_resources_.hdr_format();
        bloom_desc.extent = bloom_renderer_.bloom_extent();
        bloom_desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        bloom_desc.initial_layout =
            bloom_written_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
        if (bloom_written_) {
            // The previous frame's tone-mapping pass sampled the chain last.
            bloom_desc.initial_stage = kFragmentStage;
            bloom_desc.initial_access = kSampledAccess;
        }
        image_descs.push_back(bloom_desc);

        images.push_back(graph_resources_.depth());
        ImageDesc depth_desc;
        depth_desc.name = "depth";
        depth_desc.format = graph_resources_.depth_format();
        depth_desc.extent = extent;
        depth_desc.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        depth_desc.initial_layout = graph_resources_.depth().layout;
        if (graph_resources_.depth_written()) {
            depth_desc.initial_stage = kDepthStage;
            depth_desc.initial_access = kDepthAccess;
        }
        image_descs.push_back(depth_desc);

        if (shadows) {
            images.push_back(graph_resources_.shadow());
            ImageDesc shadow_desc;
            shadow_desc.name = "shadow";
            shadow_desc.format = graph_resources_.shadow_format();
            shadow_desc.extent = {GraphResourcePool::kShadowMapSize,
                                  GraphResourcePool::kShadowMapSize};
            shadow_desc.usage =
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            shadow_desc.initial_layout = graph_resources_.shadow().layout;
            if (graph_resources_.shadow_written()) {
                shadow_desc.initial_stage = kFragmentStage;
                shadow_desc.initial_access = kSampledAccess;
            }
            image_descs.push_back(shadow_desc);
        }
    }

    VkClearValue clear{};
    clear.color.float32[0] = kClearRed;
    clear.color.float32[1] = kClearGreen;
    clear.color.float32[2] = kClearBlue;
    clear.color.float32[3] = kClearAlpha;

    GraphAttachment clear_attachment;
    clear_attachment.image_index = kSwapchainImage;
    clear_attachment.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    clear_attachment.load = VK_ATTACHMENT_LOAD_OP_CLEAR;
    clear_attachment.store = VK_ATTACHMENT_STORE_OP_STORE;
    clear_attachment.clear_value = clear;

    // The scene colour target is cleared to the scene background colour; the
    // scene draws over it and tone mapping resolves the frame to the swapchain.
    GraphAttachment hdr_attachment = clear_attachment;
    hdr_attachment.image_index = kSceneColorImage;
    // A skybox pass clears and paints the Skybox first, so the opaque pass
    // loads it instead of clearing it away.
    GraphAttachment opaque_hdr_attachment = hdr_attachment;
    if (skybox) {
        opaque_hdr_attachment.load = VK_ATTACHMENT_LOAD_OP_LOAD;
    }

    // Tone mapping covers every swapchain pixel, so its contents are
    // discarded rather than cleared.
    GraphAttachment swapchain_attachment;
    swapchain_attachment.image_index = kSwapchainImage;
    swapchain_attachment.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    swapchain_attachment.load = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    swapchain_attachment.store = VK_ATTACHMENT_STORE_OP_STORE;

    std::vector<PassDesc> pass_descs;
    std::vector<GraphPass> graph_passes;

    if (shadows) {
        PassDesc shadow_desc;
        shadow_desc.name = "shadow";
        shadow_desc.writes.push_back(
            {kShadowImage, graph_resources_.shadow_layout(), kDepthStage, kDepthAccess});
        GraphPass shadow_pass;
        shadow_pass.record = [this, scene_id, scene](VkCommandBuffer command_buffer,
                                                     std::string& record_error) {
            return scene_renderer_.render_shadow(command_buffer, scene_id, *scene, current_frame_,
                                                 record_error);
        };
        pass_descs.push_back(std::move(shadow_desc));
        graph_passes.push_back(std::move(shadow_pass));
    }

    if (skybox) {
        PassDesc skybox_desc;
        skybox_desc.name = "skybox";
        skybox_desc.writes.push_back({kSceneColorImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                      kColorStage, kColorAccess});
        // The depth clear and depth test are internal to the skybox pass; the
        // opaque pass clears depth again for its own draws.
        skybox_desc.writes.push_back(
            {kDepthImage, graph_resources_.depth_layout(), kDepthStage, kDepthAccess});
        GraphAttachment skybox_depth;
        skybox_depth.image_index = kDepthImage;
        skybox_depth.layout = graph_resources_.depth_layout();
        skybox_depth.load = VK_ATTACHMENT_LOAD_OP_CLEAR;
        skybox_depth.store = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        skybox_depth.clear_value.depthStencil = {1.0F, 0};

        GraphPass skybox_pass;
        skybox_pass.color = hdr_attachment;
        skybox_pass.depth = skybox_depth;
        const float environment_intensity = settings.environment_intensity;
        const float environment_rotation = settings.environment_rotation;
        skybox_pass.record = [this, environment_view, skybox_camera, environment_intensity,
                              environment_rotation,
                              extent](VkCommandBuffer command_buffer, std::string& record_error) {
            return skybox_renderer_.render(command_buffer, current_frame_, environment_view,
                                           skybox_camera, environment_intensity,
                                           environment_rotation, extent, record_error);
        };
        pass_descs.push_back(std::move(skybox_desc));
        graph_passes.push_back(std::move(skybox_pass));
    }

    PassDesc pass_desc;
    GraphPass pass;
    if (draws_scene) {
        pass_desc.name = "opaque";
        if (shadows) {
            pass_desc.reads.push_back({kShadowImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                       kFragmentStage, kSampledAccess});
        }
        pass_desc.writes.push_back({kSceneColorImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                    kColorStage, kColorAccess});
        pass_desc.writes.push_back(
            {kDepthImage, graph_resources_.depth_layout(), kDepthStage, kDepthAccess});

        GraphAttachment depth_attachment;
        depth_attachment.image_index = kDepthImage;
        depth_attachment.layout = graph_resources_.depth_layout();
        depth_attachment.load = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth_attachment.store = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.clear_value.depthStencil = {1.0F, 0};
        pass.color = opaque_hdr_attachment;
        pass.depth = depth_attachment;
        pass.record = [this, scene_id, scene, extent](VkCommandBuffer command_buffer,
                                                      std::string& record_error) {
            return scene_renderer_.render(command_buffer, scene_id, *scene, current_frame_, extent,
                                          record_error);
        };
    } else {
        pass_desc.name = "clear";
        pass_desc.writes.push_back(
            {kSwapchainImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kColorStage, kColorAccess});
        pass.color = clear_attachment;
    }
    pass_descs.push_back(std::move(pass_desc));
    graph_passes.push_back(std::move(pass));

    if (draws_scene && multisampled) {
        // The resolve produces the single-sample image that tone mapping reads.
        PassDesc resolve_desc;
        resolve_desc.name = "resolve";
        resolve_desc.reads.push_back({kSceneColorImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                      VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                      VK_ACCESS_2_TRANSFER_READ_BIT});
        resolve_desc.writes.push_back({kHdrImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                       VK_ACCESS_2_TRANSFER_WRITE_BIT});
        GraphPass resolve_pass;
        resolve_pass.record = [this, extent](VkCommandBuffer command_buffer,
                                             std::string& record_error) {
            return resolve_scene_color(command_buffer, extent, record_error);
        };
        pass_descs.push_back(std::move(resolve_desc));
        graph_passes.push_back(std::move(resolve_pass));
    }

    if (draws_scene) {
        // The bloom chain thresholds and filters the resolved image; tone
        // mapping adds the half-resolution result scaled by the Scene setting.
        PassDesc bloom_desc;
        bloom_desc.name = "bloom";
        bloom_desc.reads.push_back(
            {kHdrImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kFragmentStage, kSampledAccess});
        bloom_desc.writes.push_back(
            {kBloomImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kColorStage, kColorAccess});
        GraphPass bloom_pass;
        bloom_pass.record = [this, extent](VkCommandBuffer command_buffer,
                                           std::string& record_error) {
            return bloom_renderer_.render(command_buffer, extent, record_error);
        };
        pass_descs.push_back(std::move(bloom_desc));
        graph_passes.push_back(std::move(bloom_pass));

        PassDesc tonemap_desc;
        tonemap_desc.name = "tonemap";
        tonemap_desc.reads.push_back(
            {kHdrImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kFragmentStage, kSampledAccess});
        tonemap_desc.reads.push_back({kBloomImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                      kFragmentStage, kSampledAccess});
        tonemap_desc.writes.push_back(
            {kSwapchainImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kColorStage, kColorAccess});
        GraphPass tonemap_pass;
        tonemap_pass.color = swapchain_attachment;
        tonemap_pass.record = [this, exposure = settings.exposure,
                               bloom_intensity = settings.bloom_intensity,
                               extent](VkCommandBuffer command_buffer, std::string& record_error) {
            return tone_mapper_.render(command_buffer, exposure, bloom_intensity, extent,
                                       record_error);
        };
        pass_descs.push_back(std::move(tonemap_desc));
        graph_passes.push_back(std::move(tonemap_pass));
    }

    FramePlan plan;
    if (!build_frame_plan(image_descs, pass_descs, plan, error)) {
        return false;
    }
    const PassQueryRange pass_queries =
        gpu_timing_.begin_frame(command_buffer, current_frame_, plan.passes);
    if (!execute_frame_graph(command_buffer, plan, graph_passes, images, extent, error,
                             &pass_queries)) {
        gpu_timing_.discard_frame(current_frame_);
        return false;
    }
    if (draws_scene) {
        graph_resources_.record_hdr_use(images[kHdrImage].layout);
        if (multisampled) {
            graph_resources_.record_scene_color_use(images[kSceneColorImage].layout);
        }
        bloom_written_ = true;
        graph_resources_.record_depth_use(images[kDepthImage].layout);
        if (shadows) {
            graph_resources_.record_shadow_use(images[kShadowImage].layout);
        }
    }

    // Presentation is outside the frame graph: the swapchain image leaves the
    // graph in the last layout the plan gave it.
    const PlannedBarrier present{
        .image_index = kSwapchainImage,
        .old_layout = images[kSwapchainImage].layout,
        .new_layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .src_stage = kColorStage,
        .src_access = kColorAccess,
        .dst_stage = VK_PIPELINE_STAGE_2_NONE,
        .dst_access = VK_ACCESS_2_NONE,
    };
    const std::array<PlannedBarrier, 1> present_barrier{present};
    record_barriers(command_buffer, present_barrier, std::span<const GraphImage>(images).first(1));

    gpu_timing_.end_frame(command_buffer, current_frame_);
    result = vkEndCommandBuffer(command_buffer);
    if (result != VK_SUCCESS) {
        // The frame will not be submitted, so its queries never complete.
        gpu_timing_.discard_frame(current_frame_);
        error = vk_failure("vkEndCommandBuffer", result);
        return false;
    }
    return true;
}

bool VulkanEngine::resolve_scene_color(VkCommandBuffer command_buffer, VkExtent2D extent,
                                       std::string& error) {
    const GraphImage& source = graph_resources_.scene_color();
    const GraphImage& target = graph_resources_.hdr();
    if (command_buffer == VK_NULL_HANDLE || source.image == VK_NULL_HANDLE ||
        target.image == VK_NULL_HANDLE) {
        error = "the multisample resolve requires a command buffer and both colour images";
        return false;
    }
    VkImageResolve region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {extent.width, extent.height, 1};
    vkCmdResolveImage(command_buffer, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      target.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    return true;
}

EngineStatus VulkanEngine::render_frame(std::string& error) {
    error.clear();
    if (!initialized_) {
        error = "render_frame requires initialize";
        return EngineStatus::NotInitialized;
    }
    return finish_render(render_impl(0, nullptr, SceneRenderSettings{}, error), error);
}

EngineStatus VulkanEngine::set_msaa_samples(std::uint32_t samples, std::string& error) {
    error.clear();
    if (samples != 1 && samples != 2 && samples != 4 && samples != 8) {
        error = "the sample count must be 1, 2, 4, or 8";
        return EngineStatus::InvalidArgument;
    }
    requested_msaa_samples_ = samples;
    if (!initialized_) {
        return EngineStatus::Ok;
    }
    // The clamp happens after the device is known, so a request already at the
    // active count needs no recreation.
    if (graph_resources_.supported_samples(samples) == graph_resources_.samples()) {
        return EngineStatus::Ok;
    }
    // Without a drawable surface there is no frame to prepare; the change is
    // applied with the next swapchain recreation.
    if (minimized_ || swapchain_.handle() == VK_NULL_HANDLE ||
        !surface_has_drawable_area(physical_device_, surface_.handle(), window_size_)) {
        return EngineStatus::Ok;
    }
    if (!wait_idle("recreating the scene targets", error)) {
        latch_render_failure(error);
        return EngineStatus::VulkanError;
    }
    if (!recreate_msaa_targets(swapchain_.extent(), error)) {
        latch_render_failure(error);
        return EngineStatus::VulkanError;
    }
    return EngineStatus::Ok;
}

EngineStatus VulkanEngine::render_impl(std::uint64_t scene_id, const asset::LoadedScene* scene,
                                       const SceneRenderSettings& settings, std::string& error) {
    if (render_failed_) {
        // A failed frame can leave fences and semaphores in a state that would
        // hang the next submit. Return the original failure until the host
        // shuts down and initializes the engine again.
        error = render_failure_;
        return EngineStatus::VulkanError;
    }
    if (minimized_) {
        return EngineStatus::Ok;
    }

    if (pending_resize_.has_value()) {
        window_size_ = *pending_resize_;
        if (const std::optional<EngineStatus> status = ensure_swapchain_for_frame(error)) {
            // Without a drawable area the resize stays pending for a later frame.
            return *status;
        }
        pending_resize_.reset();
    }

    // A failed out-of-date or suboptimal recovery leaves no swapchain behind.
    // Rebuild it before acquiring instead of passing VK_NULL_HANDLE to Vulkan,
    // and stay paused while the surface has no drawable area.
    if (swapchain_.handle() == VK_NULL_HANDLE) {
        if (const std::optional<EngineStatus> status = ensure_swapchain_for_frame(error)) {
            return *status;
        }
    }

    VkFence fence = in_flight_fences_[current_frame_];
    VkResult result = vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkWaitForFences", result);
        return EngineStatus::VulkanError;
    }
    // The fence proves this slot's timestamps are written; reading them now
    // never blocks on query availability.
    gpu_timing_.collect(device_, current_frame_);

    std::uint32_t image_index = 0;
    result = vkAcquireNextImageKHR(device_, swapchain_.handle(), UINT64_MAX,
                                   image_available_[current_frame_], VK_NULL_HANDLE, &image_index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        // The surface changed underneath the swapchain; rebuild it and let the
        // caller try again next frame. Without a drawable area there is nothing
        // to rebuild until the window is restored.
        if (const std::optional<EngineStatus> status = ensure_swapchain_for_frame(error)) {
            return *status;
        }
        return EngineStatus::Ok;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        error = vk_failure("vkAcquireNextImageKHR", result);
        return EngineStatus::VulkanError;
    }
    const bool acquire_suboptimal = result == VK_SUBOPTIMAL_KHR;

    result = vkResetFences(device_, 1, &fence);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkResetFences", result);
        return EngineStatus::VulkanError;
    }

    if (!record_frame_command(image_index, scene_id, scene, settings, error)) {
        return EngineStatus::VulkanError;
    }
    const VkCommandBuffer command_buffer = command_buffers_[current_frame_];
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphore image_available = image_available_[current_frame_];
    VkSemaphore render_finished = render_finished_[current_frame_];

    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &image_available;
    submit.pWaitDstStageMask = &wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command_buffer;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &render_finished;

    result = vkQueueSubmit(queue_, 1, &submit, fence);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkQueueSubmit", result);
        return EngineStatus::VulkanError;
    }

    const VkSwapchainKHR swapchain = swapchain_.handle();
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &render_finished;
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &image_index;
    const VkResult present_result = vkQueuePresentKHR(queue_, &present);

    const bool present_needs_recreate =
        present_result == VK_SUBOPTIMAL_KHR || present_result == VK_ERROR_OUT_OF_DATE_KHR;
    const bool present_failed = present_result != VK_SUCCESS && !present_needs_recreate;

    current_frame_ = (current_frame_ + 1) % kFramesInFlight;

    if (present_failed) {
        error = vk_failure("vkQueuePresentKHR", present_result);
        return EngineStatus::VulkanError;
    }
    if (acquire_suboptimal || present_needs_recreate) {
        if (const std::optional<EngineStatus> status = ensure_swapchain_for_frame(error)) {
            return *status;
        }
    }
    return EngineStatus::Ok;
}

EngineStatus VulkanEngine::render_scene_data(std::uint64_t scene_id,
                                             const asset::LoadedScene& scene,
                                             const SceneRenderSettings& settings,
                                             std::string& error) {
    return finish_render(render_impl(scene_id, &scene, settings, error), error);
}

EngineStatus VulkanEngine::upload_scene(std::uint64_t scene_id, const asset::LoadedScene& scene,
                                        std::string& error) {
    // Uploads create and, if a scene ID were ever reused, replace GPU objects;
    // make sure no in-flight frame still references them.
    if (!wait_idle("uploading the scene", error)) {
        return EngineStatus::VulkanError;
    }
    if (!scene_renderer_.upload_scene(scene, scene_id, error)) {
        return EngineStatus::VulkanError;
    }
    return EngineStatus::Ok;
}

EngineStatus VulkanEngine::upload_environment(std::uint64_t scene_id,
                                              const asset::FloatImage& image, std::string& error) {
    if (!wait_idle("uploading the environment", error)) {
        return EngineStatus::VulkanError;
    }
    if (!environment_baker_.bake(scene_id, image, error)) {
        return EngineStatus::VulkanError;
    }
    return EngineStatus::Ok;
}

void VulkanEngine::release_environment(std::uint64_t scene_id) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    environment_baker_.release(scene_id);
}

void VulkanEngine::release_scene(std::uint64_t scene_id) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    scene_renderer_.release_scene(scene_id);
    environment_baker_.release(scene_id);
}

EngineStatus VulkanEngine::resize(WindowSize size, std::string& error) {
    error.clear();
    if (!initialized_) {
        error = "resize requires initialize";
        return EngineStatus::NotInitialized;
    }
    // Zero in either dimension means the window has no drawable area, but a
    // negative dimension is not a size the platform can report.
    if (size.width < 0 || size.height < 0) {
        error = "window size must not be negative";
        return EngineStatus::InvalidArgument;
    }
    if (is_minimized(size)) {
        minimized_ = true;
        pending_resize_.reset();
        return EngineStatus::Ok;
    }
    minimized_ = false;
    pending_resize_ = size;
    return EngineStatus::Ok;
}

void VulkanEngine::shutdown_impl() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    gpu_timing_.destroy(device_);
    scene_renderer_.destroy(device_);
    environment_baker_.destroy(device_);
    skybox_renderer_.destroy(device_);
    bloom_renderer_.destroy(device_);
    tone_mapper_.destroy(device_);
    graph_resources_.destroy(device_);
    if (device_ != VK_NULL_HANDLE) {
        swapchain_.destroy(device_);
        for (std::size_t index = 0; index < kFramesInFlight; ++index) {
            if (image_available_[index] != VK_NULL_HANDLE) {
                vkDestroySemaphore(device_, image_available_[index], nullptr);
                image_available_[index] = VK_NULL_HANDLE;
            }
            if (render_finished_[index] != VK_NULL_HANDLE) {
                vkDestroySemaphore(device_, render_finished_[index], nullptr);
                render_finished_[index] = VK_NULL_HANDLE;
            }
            if (in_flight_fences_[index] != VK_NULL_HANDLE) {
                vkDestroyFence(device_, in_flight_fences_[index], nullptr);
                in_flight_fences_[index] = VK_NULL_HANDLE;
            }
        }
        if (command_pool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, command_pool_, nullptr);
            command_pool_ = VK_NULL_HANDLE;
        }
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    queue_ = VK_NULL_HANDLE;
    queue_family_ = 0;
    physical_device_ = VK_NULL_HANDLE;
    current_frame_ = 0;
    pending_resize_.reset();
    minimized_ = false;
    bloom_written_ = false;
    window_size_ = {};
    surface_.destroy(instance_);
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    device_info_ = DeviceInfo{};
    render_failed_ = false;
    render_failure_.clear();
    initialized_ = false;
}

}  // namespace

std::unique_ptr<Engine> create_vulkan_engine() {
    return std::make_unique<VulkanEngine>();
}

}  // namespace aurora::detail
