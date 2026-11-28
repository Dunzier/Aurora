#!/usr/bin/env bash
# Runs a command inside WSL with the repo's staged toolchain environment.
# Invoke from Windows Git Bash as:
#   wsl -e bash /mnt/e/dsh/01-engines/Aurora/scripts/with-wsl.sh <command...>
# Export WSL_UTF8=1 in the Windows shell to keep wsl.exe output readable.

set -euo pipefail

if [ "$#" -eq 0 ]; then
    echo "usage: scripts/with-wsl.sh <command> [args...]" >&2
    exit 2
fi

repo_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)

export PATH="$HOME/tools/glslc/bin:$HOME/tools/cmake-3.31.6-linux-x86_64/bin:$HOME/tools/ninja-bin:$PATH"
export CMAKE_PREFIX_PATH="$HOME/tools/x11-sysroot/usr${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
export VULKAN_SDK="$HOME/tools/VulkanSDK"
export VK_LAYER_PATH="$HOME/tools/vulkan-sysroot/usr/share/vulkan/explicit_layer.d"
export LD_LIBRARY_PATH="$HOME/tools/glslc/lib:$HOME/tools/vulkan-sysroot/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export DISPLAY="${DISPLAY:-:0}"

cd "$repo_root"
exec "$@"
