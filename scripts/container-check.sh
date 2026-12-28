#!/bin/sh
set -eu

cd "$(dirname "$0")/.."

clang-format --dry-run --Werror include/*.h src/*.c tests/*.c

cmake --preset container-release
cmake --build --preset container-release
ctest --preset container-release
clang-tidy -quiet -p build/container-release src/*.c tests/*.c

cmake --preset container-fallback
cmake --build --preset container-fallback
ctest --preset container-fallback

cmake --preset container-sanitizers
cmake --build --preset container-sanitizers
ctest --preset container-sanitizers

cmake --preset container-clang
cmake --build --preset container-clang
ctest --preset container-clang

cmake --preset container-no-eds
cmake --build --preset container-no-eds
ctest --preset container-no-eds

cmake --preset container-minimal
cmake --build --preset container-minimal
ctest --preset container-minimal

# Keep the minimal build with GIO and separately test the fallback argv parser.
cmake -S . -B build/no-gio -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON -DSLIVERBAR_EDS=OFF
cmake --build build/no-gio --parallel
ctest --test-dir build/no-gio --output-on-failure

expected="sliverbar $(cat VERSION)"
actual="$(build/container-release/sliverbar --version)"
test "$actual" = "$expected"
printf '%s\n' "$actual"
