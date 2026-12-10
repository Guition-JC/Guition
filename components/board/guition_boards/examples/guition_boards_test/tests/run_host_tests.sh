#!/usr/bin/env bash
set -euo pipefail

test_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_dir="$(cd -- "$test_dir/.." && pwd)"
build_dir="$project_dir/build-host-tests"
mkdir -p "$build_dir"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic \
    -I"$project_dir/main" "$test_dir/test_model.c" "$project_dir/main/test_model.c" \
    -o "$build_dir/test_model"
"$build_dir/test_model"
