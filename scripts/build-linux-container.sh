#!/bin/bash
#
# Runs inside a manylinux container: manylinux_2_28 (AlmaLinux 8, glibc 2.28) for x64, x86 and arm64,
# manylinux_2_31 (Ubuntu 20.04, glibc 2.31) for arm32, which has no AlmaLinux image. Builds with
# build-native.sh, then prints the newest glibc symbol version the library needs.
#
# JAVA_HOME names a JDK for jni.h: CI mounts the JDK of the runner, read only. jni.h is the same for every
# architecture of Linux and nothing links to the JDK, so a JDK of another architecture than the container is fine.
#
# Usage (from the repository root, CI): docker run --rm -v "$PWD:/w" -v "$JAVA_HOME:/jdk:ro" -e JAVA_HOME=/jdk
#                                        -w /w <manylinux image> scripts/build-linux-container.sh <output folder>

set -euo pipefail

if [ ! -f "${JAVA_HOME:-}/include/jni.h" ]; then
  echo "JAVA_HOME must name a JDK (include/jni.h)" >&2
  exit 2
fi

"$(dirname "$0")/build-native.sh" "$1"
# The newest glibc symbol version the library needs.
objdump -T "$1/libadplug.so" | grep -o 'GLIBC_[0-9.]*' | sort -V | tail -1
