#!/bin/bash
#
# Imports the sources of AdPlug and libbinio that decoding needs from their git repositories into
# third_party/adplug and third_party/libbinio.
#
# Usage: scripts/import-adplug.sh <adplug tag> <libbinio tag>
#        (for example: scripts/import-adplug.sh adplug-2.4 libbinio-1.5)
#
# The sources are copied unchanged. Kept from AdPlug: the players of every format, the file provider,
# the depackers and two OPL emulators, without their Copl wrappers, Nuked OPL3 (nukedopl) and DOSBox Woody OPL (woodyopl). Left
# out: the other emulators (fmopl, adlibemu and their wrappers), the outputs to real hardware, to
# disk, to an analyzer and the surround wrapper, the song database file, the tests, the tools and
# the build files of AdPlug. Kept from libbinio: the stream classes on memory and on files, without
# the iostream wrapper. version.h.in and binio.h.in are templates: CMakeLists.txt fills them.
#
# Needs: git.

set -euo pipefail

if [ $# -ne 2 ]; then
  echo "usage: $0 <adplug tag> <libbinio tag>" >&2
  exit 2
fi

ADPLUG_TAG="$1"
BINIO_TAG="$2"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

fetch() {
  # $1: repository URL, $2: tag, $3: folder
  git -c advice.detachedHead=false clone -q --depth 1 --branch "$2" "$1" "$3"
  git -C "$3" rev-parse HEAD
}

echo "Fetching AdPlug ${ADPLUG_TAG} and libbinio ${BINIO_TAG}"
ADPLUG_COMMIT="$(fetch https://github.com/adplug/adplug.git "${ADPLUG_TAG}" "${WORK}/adplug")"
BINIO_COMMIT="$(fetch https://github.com/adplug/libbinio.git "${BINIO_TAG}" "${WORK}/libbinio")"

# --- AdPlug ---------------------------------------------------------------------------------------

SRC="${WORK}/adplug"
DST="${ROOT}/third_party/adplug"
rm -rf "${DST}"
mkdir -p "${DST}/src"
cp "${SRC}/COPYING" "${SRC}/AUTHORS" "${SRC}/README" "${SRC}/NEWS" "${DST}/"
cp "${SRC}"/src/*.c "${SRC}"/src/*.cpp "${SRC}"/src/*.h "${SRC}/src/version.h.in" "${DST}/src/"
# Emulators not used by the decoder, the wrappers of the two kept (the decoder has its own, see
# native/src/adplug_decoder.cpp), outputs to devices or files, the precompiled header.
for f in adlibemu emuopl fmopl kemuopl temuopl analopl diskopl realopl surroundopl nemuopl wemuopl; do
  rm -f "${DST}/src/${f}.c" "${DST}/src/${f}.cpp" "${DST}/src/${f}.h"
done
rm -f "${DST}/src/pch.h"
printf '%s %s\n' "${ADPLUG_TAG}" "${ADPLUG_COMMIT}" > "${DST}/REVISION"

# --- libbinio -------------------------------------------------------------------------------------

SRC="${WORK}/libbinio"
DST="${ROOT}/third_party/libbinio"
rm -rf "${DST}"
mkdir -p "${DST}/src"
cp "${SRC}/COPYING" "${SRC}/AUTHORS" "${SRC}/README" "${DST}/"
for f in binio.h.in binio.cpp binfile.h binfile.cpp binstr.h binstr.cpp; do
  cp "${SRC}/src/${f}" "${DST}/src/"
done
printf '%s %s\n' "${BINIO_TAG}" "${BINIO_COMMIT}" > "${DST}/REVISION"

echo "Imported AdPlug ${ADPLUG_TAG} (${ADPLUG_COMMIT}) and libbinio ${BINIO_TAG} (${BINIO_COMMIT})"
