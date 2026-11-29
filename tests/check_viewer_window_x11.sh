#!/usr/bin/env bash
# Launches the real Viewer on X11, resizes its window, samples the presented
# scene, closes it, and checks that it logged the resize and exited 0. Requires
# a display (WSLg or X11).
#
# Usage:
#   check_viewer_window_x11.sh <viewer> <driver> <version> <scene> <kind> [<environment>]
#
# `<kind>` is `solid`, `lit-shadow`, `ibl`, or `showcase`. The ibl kind runs the
# Viewer twice on the same scene: once with `--environment none` and once with
# `<environment>`. The showcase kind launches the Viewer with no arguments from
# the repository root, so it loads the bundled Showcase and Environment.

set -u

viewer=$1
driver=$2
expected_version=$3
scene=${4:-}
scene_kind=${5:-solid}
environment=${6:-}

# The Viewer must exit promptly after the close request, as on Windows.
exit_timeout_seconds=10

tmp_dir=$(mktemp -d)
geometry_path=$tmp_dir/geometry.txt
direct_samples_path=$tmp_dir/samples-ibl-none.txt
environment_samples_path=$tmp_dir/samples-ibl-sky.txt
viewer_pid=

cleanup() {
    if [ -n "$viewer_pid" ]; then
        kill "$viewer_pid" 2>/dev/null || true
        wait "$viewer_pid" 2>/dev/null || true
    fi
    rm -rf "$tmp_dir"
}
trap cleanup EXIT

repo_root=$(cd "$(dirname "$0")/.." && pwd)
title="Aurora $expected_version"

excerpt() {
    local stdout_path=$1
    local stderr_path=$2
    echo "--- Viewer stdout ---" >&2
    cat "$stdout_path" >&2 || true
    echo "--- Viewer stderr ---" >&2
    cat "$stderr_path" >&2 || true
}

# Runs one Viewer with the given arguments and the driver kind, then checks the
# exit status, both output streams, and the logged resize and device.
run_case() {
    local kind=$1
    shift
    local stdout_path=$tmp_dir/stdout-$kind.txt
    local stderr_path=$tmp_dir/stderr-$kind.txt
    local driver_output=$tmp_dir/driver-$kind.txt
    local timed_out_path=$tmp_dir/timed-out-$kind

    # The IBL kinds record their samples; the sky run reads the direct-light
    # run's file as its floor reference.
    local driver_arguments=("$title" "$geometry_path" "$kind")
    case "$kind" in
        ibl-none) driver_arguments+=("$direct_samples_path") ;;
        ibl-sky) driver_arguments+=("$environment_samples_path" "$direct_samples_path") ;;
    esac

    # The showcase resolves its bundled assets relative to the working
    # directory, so every case runs from the repository root.
    ( cd "$repo_root" && exec "$viewer" "$@" ) >"$stdout_path" 2>"$stderr_path" &
    viewer_pid=$!

    if ! "$driver" "${driver_arguments[@]}" >"$driver_output" 2>&1; then
        echo "window driver failed for '$kind':" >&2
        cat "$driver_output" >&2
        excerpt "$stdout_path" "$stderr_path"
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
        echo "Viewer did not exit within $exit_timeout_seconds seconds of the close request ($kind)" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi
    if [ "$status" -ne 0 ]; then
        echo "Viewer exited with code $status ($kind)" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi
    # The validation layer prints to stdout by default, so check both streams.
    if grep -qE "Validation Error|VUID-" "$stdout_path" "$stderr_path"; then
        echo "Viewer produced validation errors ($kind):" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi

    local geometry
    geometry=$(head -n 1 "$geometry_path")
    if ! grep -qF "Aurora $expected_version" "$stdout_path"; then
        echo "Viewer did not log 'Aurora $expected_version' ($kind)" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi
    if ! grep -qF "window resized to $geometry" "$stdout_path"; then
        echo "Viewer did not log 'window resized to $geometry' ($kind)" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi

    # The window title must name the device the Viewer logged. The device name
    # may itself contain parentheses (for example lavapipe's LLVM version), so
    # the trailing parenthesised block is the device type, not part of the name.
    local device observed_title expected_title
    device=$(sed -n 's/^\[info\] Vulkan device: \(.*\) ([^()]*)$/\1/p' "$stdout_path" | head -n 1)
    if [ -z "$device" ]; then
        echo "Viewer did not log the selected device ($kind)" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi
    observed_title=$(sed -n 's/^title //p' "$geometry_path" | head -n 1)
    expected_title="$title - $device"
    if [ "$observed_title" != "$expected_title" ]; then
        echo "Window title was '$observed_title', expected '$expected_title' ($kind)" >&2
        excerpt "$stdout_path" "$stderr_path"
        exit 1
    fi

    echo "Viewer opened '$title', loaded the $kind scene, resized to $geometry, closed, and exited 0"
}

case "$scene_kind" in
    solid | lit-shadow)
        if [ -z "$scene" ]; then
            echo "the $scene_kind check needs a scene path" >&2
            exit 2
        fi
        # The solid acceptance runs at one sample, the pre-MSAA path; the other
        # modes run the default 4x, so both counts are validated end to end.
        # Orbit is disabled so the sampled pixels are deterministic.
        if [ "$scene_kind" = "solid" ]; then
            run_case "$scene_kind" "$scene" --environment none --msaa 1 --no-orbit
        else
            run_case "$scene_kind" "$scene" --environment none --no-orbit
        fi
        ;;
    ibl)
        if [ -z "$scene" ] || [ -z "$environment" ]; then
            echo "the ibl check needs a scene path and an environment path" >&2
            exit 2
        fi
        # The direct-light run establishes the floor reference the Environment
        # run must brighten. Both disable orbit so the sampled pixels are
        # deterministic.
        run_case ibl-none "$scene" --environment none --no-orbit
        run_case ibl-sky "$scene" --environment "$environment" --no-orbit
        ;;
    showcase)
        # No arguments: the Viewer loads the bundled Showcase and Environment,
        # keeping its auto-orbit enabled.
        run_case showcase
        ;;
    *)
        echo "unknown scene kind '$scene_kind'" >&2
        exit 2
        ;;
esac
