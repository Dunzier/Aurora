#!/usr/bin/env bash
# Launches the real Viewer on X11, resizes its window, closes it, and checks
# that it logged the resize and exited 0. Requires a display (WSLg or X11).

set -u

viewer=$1
driver=$2
expected_version=$3
scene=$4
scene_kind=${5:-solid}

# The Viewer must exit promptly after the close request, as on Windows.
exit_timeout_seconds=10

tmp_dir=$(mktemp -d)
stdout_path=$tmp_dir/stdout.txt
stderr_path=$tmp_dir/stderr.txt
geometry_path=$tmp_dir/geometry.txt
timed_out_path=$tmp_dir/timed-out
viewer_pid=

cleanup() {
    if [ -n "$viewer_pid" ]; then
        kill "$viewer_pid" 2>/dev/null || true
        wait "$viewer_pid" 2>/dev/null || true
    fi
    rm -rf "$tmp_dir"
}
trap cleanup EXIT

excerpt() {
    echo "--- Viewer stdout ---" >&2
    cat "$stdout_path" >&2 || true
    echo "--- Viewer stderr ---" >&2
    cat "$stderr_path" >&2 || true
}

# The acceptance fixtures are direct-light scenes, so `--environment none`
# keeps the sampled pixels free of image-based light and the Skybox.
"$viewer" "$scene" --environment none >"$stdout_path" 2>"$stderr_path" &
viewer_pid=$!

title="Aurora $expected_version"
if ! "$driver" "$title" "$geometry_path" "$scene_kind" >"$tmp_dir/driver.txt" 2>&1; then
    echo "window driver failed:" >&2
    cat "$tmp_dir/driver.txt" >&2
    excerpt
    exit 1
fi

# The watchdog holds no test descriptors, so an orphaned sleep cannot keep
# CTest waiting after the script itself has finished.
(
    sleep "$exit_timeout_seconds"
    : >"$timed_out_path"
    kill "$viewer_pid" 2>/dev/null
) >/dev/null 2>&1 &
watchdog_pid=$!

status=0
wait "$viewer_pid" || status=$?
kill "$watchdog_pid" 2>/dev/null
wait "$watchdog_pid" 2>/dev/null
viewer_pid=

if [ -f "$timed_out_path" ]; then
    echo "Viewer did not exit within $exit_timeout_seconds seconds of the close request" >&2
    excerpt
    exit 1
fi
if [ "$status" -ne 0 ]; then
    echo "Viewer exited with code $status" >&2
    excerpt
    exit 1
fi
# The validation layer prints to stdout by default, so check both streams.
if grep -qE "Validation Error|VUID-" "$stdout_path" "$stderr_path"; then
    echo "Viewer produced validation errors:" >&2
    excerpt
    exit 1
fi

geometry=$(cat "$geometry_path")
if ! grep -qF "Aurora $expected_version" "$stdout_path"; then
    echo "Viewer did not log 'Aurora $expected_version'" >&2
    excerpt
    exit 1
fi
if ! grep -qF "Vulkan device: " "$stdout_path"; then
    echo "Viewer did not log the selected device" >&2
    excerpt
    exit 1
fi
if ! grep -qF "window resized to $geometry" "$stdout_path"; then
    echo "Viewer did not log 'window resized to $geometry'" >&2
    excerpt
    exit 1
fi

echo "Viewer opened '$title', loaded the $scene_kind scene, resized to $geometry, closed, and exited 0"
