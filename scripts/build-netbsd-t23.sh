#!/bin/sh
set -eu

BUILD_DIR="${1:-build-netbsd-t23}"
JOBS="${JOBS:-2}"

cmake -S . -B "${BUILD_DIR}" \
	-DCMAKE_BUILD_TYPE=Release \
	-DSURREAL_TARGET_PENTIUM3=ON \
	-DSURREAL_ENABLE_VULKAN=OFF \
	-DSURREAL_BUILD_TOOLS=OFF

cmake --build "${BUILD_DIR}" -j "${JOBS}"

echo "Build complete: ${BUILD_DIR}/SurrealEngine"
