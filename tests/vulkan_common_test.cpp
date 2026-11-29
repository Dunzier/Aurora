#include "vulkan_common.hpp"

#include <string>

#include "harness.hpp"

AURORA_TEST(vk_failure_names_the_failed_call_and_result) {
    CHECK_STR_EQ(aurora::detail::vk_failure("vkQueueSubmit", VK_ERROR_DEVICE_LOST),
                 "vkQueueSubmit failed: VK_ERROR_DEVICE_LOST");
    CHECK_STR_EQ(aurora::detail::vk_failure("vkAllocateMemory", VK_ERROR_OUT_OF_DEVICE_MEMORY),
                 "vkAllocateMemory failed: VK_ERROR_OUT_OF_DEVICE_MEMORY");
    CHECK_STR_EQ(aurora::detail::vk_failure("vkAllocateMemory", VK_ERROR_OUT_OF_HOST_MEMORY),
                 "vkAllocateMemory failed: VK_ERROR_OUT_OF_HOST_MEMORY");
    CHECK_STR_EQ(aurora::detail::vk_failure("vkAcquireNextImageKHR", VK_ERROR_SURFACE_LOST_KHR),
                 "vkAcquireNextImageKHR failed: VK_ERROR_SURFACE_LOST_KHR");
    CHECK_STR_EQ(aurora::detail::vk_failure("vkCreateSwapchainKHR", VK_ERROR_OUT_OF_DATE_KHR),
                 "vkCreateSwapchainKHR failed: VK_ERROR_OUT_OF_DATE_KHR");
}

AURORA_TEST(vk_result_names_cover_device_and_memory_loss) {
    CHECK_STR_EQ(aurora::detail::vk_result_name(VK_ERROR_DEVICE_LOST), "VK_ERROR_DEVICE_LOST");
    CHECK_STR_EQ(aurora::detail::vk_result_name(VK_ERROR_OUT_OF_DEVICE_MEMORY),
                 "VK_ERROR_OUT_OF_DEVICE_MEMORY");
    // Results outside the named set keep their numeric value for diagnostics.
    CHECK_STR_EQ(aurora::detail::vk_result_name(static_cast<VkResult>(-42)), "VkResult -42");
}

AURORA_TEST(vulkan_loader_version_error_rejects_pre_1_3_loaders) {
    CHECK_STR_EQ(aurora::detail::loader_version_error(VK_MAKE_API_VERSION(0, 1, 2, 275)),
                 "Vulkan 1.3 is required but the installed loader supports 1.2.275");
    CHECK_STR_EQ(aurora::detail::loader_version_error(VK_MAKE_API_VERSION(0, 1, 0, 0)),
                 "Vulkan 1.3 is required but the installed loader supports 1.0.0");

    CHECK_STR_EQ(aurora::detail::loader_version_error(VK_MAKE_API_VERSION(0, 1, 3, 0)), "");
    CHECK_STR_EQ(aurora::detail::loader_version_error(VK_MAKE_API_VERSION(0, 1, 4, 312)), "");
}

AURORA_TEST(device_version_gate_requires_vulkan_1_3) {
    CHECK(!aurora::detail::device_version_supported(VK_MAKE_API_VERSION(0, 1, 0, 0)));
    CHECK(!aurora::detail::device_version_supported(VK_MAKE_API_VERSION(0, 1, 2, 275)));
    CHECK(aurora::detail::device_version_supported(VK_MAKE_API_VERSION(0, 1, 3, 0)));
    CHECK(aurora::detail::device_version_supported(VK_MAKE_API_VERSION(0, 1, 4, 312)));
}

AURORA_TEST(api_version_string_formats_major_minor_patch) {
    CHECK_STR_EQ(aurora::detail::api_version_string(VK_MAKE_API_VERSION(0, 1, 3, 275)), "1.3.275");
    CHECK_STR_EQ(aurora::detail::api_version_string(VK_MAKE_API_VERSION(0, 1, 4, 309)), "1.4.309");
}
