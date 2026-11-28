#pragma once

#include <aurora/window.hpp>

#include <memory>
#include <string>

namespace aurora::detail {

// Implemented by the platform backends (platform/win32/window.cpp and
// platform/x11/window.cpp). Only called after `create_window` has validated
// the descriptor.
[[nodiscard]] std::unique_ptr<Window> create_win32_window(const WindowDesc& desc,
                                                          std::string& error);
[[nodiscard]] std::unique_ptr<Window> create_x11_window(const WindowDesc& desc, std::string& error);

}  // namespace aurora::detail
