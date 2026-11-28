#!/usr/bin/env bash
# Fails when Aurora's C++ does not match .clang-format. CI uses the same
# clang-format release as docs/agents/environment.md documents.
set -euo pipefail

repo_root=$(git rev-parse --show-toplevel)
cd "$repo_root"

if [ -n "${CLANG_FORMAT:-}" ]; then
    clang_format=$CLANG_FORMAT
elif command -v clang-format >/dev/null 2>&1; then
    clang_format=$(command -v clang-format)
else
    echo "check-format: clang-format not found; set CLANG_FORMAT" >&2
    exit 2
fi

mapfile -t files < <(find engine viewer smoke platform tests -type f \( -name '*.cpp' -o -name '*.hpp' \))
if [ "${#files[@]}" -eq 0 ]; then
    echo "check-format: no C++ files found" >&2
    exit 1
fi

"$clang_format" --style=file --dry-run --Werror "${files[@]}"
echo "clang-format: ${#files[@]} file(s) clean"
