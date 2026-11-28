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

// Dynamically rendered clears need the Vulkan 1.3 dynamicRendering feature.
bool supports_dynamic_rendering(VkPhysicalDevice device) {
    VkPhysicalDeviceVulkan13Features features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceFeatures2 query{};
    query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    query.pNext = &features;
    vkGetPhysicalDeviceFeatures2(device, &query);
    return features.dynamicRendering == VK_TRUE;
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
        // The device features and dynamic rendering path require Vulkan 1.3.
        if (candidate.properties.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        if (!supports_dynamic_rendering(device) || !surface_supports_swapchain(device, surface)) {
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
                "VK_KHR_swapchain, and dynamic rendering";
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
    [[nodiscard]] const DeviceInfo& device() const noexcept override {
        return device_info_;
    }

private:
    [[nodiscard]] bool is_initialized() const noexcept override {
        return initialized_;
    }
    [[nodiscard]] EngineStatus upload_scene(std::uint64_t scene_id, const asset::LoadedScene& scene,
                                            std::string& error) override;
    void release_scene(std::uint64_t scene_id) noexcept override;
    [[nodiscard]] EngineStatus render_scene_data(std::uint64_t scene_id,
                                                 const asset::LoadedScene& scene,
                                                 std::string& error) override;
    void shutdown_impl() noexcept override;

    EngineStatus initialize_vulkan(const EngineDesc& desc, std::string& error);
    EngineStatus fail_initialize();
    [[nodiscard]] bool recreate_swapchain(std::string& error);
    // Makes sure a drawable swapchain exists before a frame. Returns nullopt
    // when the frame may proceed, Ok when the surface has no drawable area
    // (the frame pauses), or VulkanError when recreation failed.
    [[nodiscard]] std::optional<EngineStatus> ensure_swapchain_for_frame(std::string& error);
    [[nodiscard]] EngineStatus render_impl(std::uint64_t scene_id, const asset::LoadedScene* scene,
                                           std::string& error);
    [[nodiscard]] bool record_frame_command(std::uint32_t image_index, std::uint64_t scene_id,
                                            const asset::LoadedScene* scene, std::string& error);

    static constexpr std::uint32_t kFramesInFlight = 2;

    bool initialized_ = false;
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
    Swapchain swapchain_;
    WindowSize window_size_{};
    std::optional<WindowSize> pending_resize_;
    bool minimized_ = false;
    DeviceInfo device_info_{};
    SceneRenderer scene_renderer_;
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
    if (!scene_renderer_.create(physical_device_, device_, queue_, queue_family_,
                                swapchain_.format(), swapchain_.extent(), error)) {
        return fail_initialize();
    }

    device_info_.name = candidate.properties.deviceName;
    device_info_.type = device_type_from(candidate.properties.deviceType);
    device_info_.vendor_id = candidate.properties.vendorID;
    device_info_.device_id = candidate.properties.deviceID;
    minimized_ = false;
    initialized_ = true;
    return EngineStatus::Ok;
}

EngineStatus VulkanEngine::fail_initialize() {
    shutdown();
    return EngineStatus::VulkanError;
}

bool VulkanEngine::recreate_swapchain(std::string& error) {
    // The device must be idle before the old images, views, and command
    // buffers are released.
    const VkResult result = vkDeviceWaitIdle(device_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkDeviceWaitIdle", result);
        return false;
    }
    swapchain_.destroy(device_);
    if (!swapchain_.create(physical_device_, device_, surface_.handle(), window_size_, error)) {
        return false;
    }
    return scene_renderer_.recreate_swapchain(physical_device_, device_, swapchain_.format(),
                                              swapchain_.extent(), error);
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
                                        const asset::LoadedScene* scene, std::string& error) {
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

    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = swapchain_.images()[image_index];
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
    scene_renderer_.prepare_depth(command_buffer);

    VkClearValue clear{};
    clear.color.float32[0] = kClearRed;
    clear.color.float32[1] = kClearGreen;
    clear.color.float32[2] = kClearBlue;
    clear.color.float32[3] = kClearAlpha;

    VkRenderingAttachmentInfo color_attachment{};
    color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color_attachment.imageView = swapchain_.image_views()[image_index];
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.clearValue = clear;

    VkRenderingAttachmentInfo depth_attachment{};
    depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth_attachment.imageView = scene_renderer_.depth_view();
    depth_attachment.imageLayout = scene_renderer_.depth_layout();
    depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_attachment.clearValue.depthStencil = {1.0F, 0};

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;
    rendering.pDepthAttachment = &depth_attachment;
    vkCmdBeginRendering(command_buffer, &rendering);

    bool draw_failed = false;
    if (scene != nullptr) {
        draw_failed = !scene_renderer_.render(command_buffer, scene_id, *scene, current_frame_,
                                              extent, error);
    }
    vkCmdEndRendering(command_buffer);

    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = 0;
    vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);

    result = vkEndCommandBuffer(command_buffer);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEndCommandBuffer", result);
        return false;
    }
    return !draw_failed;
}

EngineStatus VulkanEngine::render_frame(std::string& error) {
    error.clear();
    if (!initialized_) {
        error = "render_frame requires initialize";
        return EngineStatus::NotInitialized;
    }
    return render_impl(0, nullptr, error);
}

EngineStatus VulkanEngine::render_impl(std::uint64_t scene_id, const asset::LoadedScene* scene,
                                       std::string& error) {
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

    if (!record_frame_command(image_index, scene_id, scene, error)) {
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
                                             const asset::LoadedScene& scene, std::string& error) {
    return render_impl(scene_id, &scene, error);
}

EngineStatus VulkanEngine::upload_scene(std::uint64_t scene_id, const asset::LoadedScene& scene,
                                        std::string& error) {
    // Uploads create and, if a scene ID were ever reused, replace GPU objects;
    // make sure no in-flight frame still references them.
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    if (!scene_renderer_.upload_scene(scene, scene_id, error)) {
        return EngineStatus::VulkanError;
    }
    return EngineStatus::Ok;
}

void VulkanEngine::release_scene(std::uint64_t scene_id) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    scene_renderer_.release_scene(scene_id);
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
    scene_renderer_.destroy(device_);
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
    window_size_ = {};
    surface_.destroy(instance_);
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
