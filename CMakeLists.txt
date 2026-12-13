# Builds the AdPlug decoder library: the players and the two OPL emulators of AdPlug
# (third_party/adplug), the streams of libbinio (third_party/libbinio), the decoder API
# (native/include/adplug_decoder.h) and, unless ADPLUG_JNI is OFF, its JNI binding for
# com.b3dgs.adplug.AdPlug.
#
# Outputs one shared library: libadplug.so (Linux, Android), libadplug.dylib (macOS), adplug.dll
# (Windows). Its only dependencies are the C library and the math library: the C++ runtime is linked
# statically on Linux, Windows and Android (macOS uses its system libc++).

cmake_minimum_required(VERSION 3.16)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/adplug/REVISION" ADPLUG_REVISION)
string(STRIP "${ADPLUG_REVISION}" ADPLUG_REVISION)
string(REGEX REPLACE " .*" "" ADPLUG_TAG "${ADPLUG_REVISION}")
string(REGEX REPLACE "^adplug-" "" ADPLUG_UPSTREAM_VERSION "${ADPLUG_TAG}")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libbinio/REVISION" BINIO_REVISION)
string(STRIP "${BINIO_REVISION}" BINIO_REVISION)
string(REGEX REPLACE " .*" "" BINIO_TAG "${BINIO_REVISION}")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" ADPLUG_DECODER_VERSION)
string(STRIP "${ADPLUG_DECODER_VERSION}" ADPLUG_DECODER_VERSION)

project(adplug VERSION ${ADPLUG_DECODER_VERSION} LANGUAGES C CXX)

option(ADPLUG_JNI "Build the JNI binding of com.b3dgs.adplug.AdPlug" ON)
option(ADPLUG_TESTS "Build the native tests" ON)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------------------------------
# Generated headers: version.h of AdPlug and binio.h of libbinio, from their templates
# ---------------------------------------------------------------------------------------------------

set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

set(VERSION "${ADPLUG_UPSTREAM_VERSION}")
configure_file(third_party/adplug/src/version.h.in "${GENERATED_DIR}/version.h" @ONLY)

# The values the configure script of libbinio chooses on a system with the ISO C++ library.
set(ENABLE_STRING 1)
set(ENABLE_IOSTREAM 0)
set(ISO_STDLIB 1)
set(WITH_MATH 1)
set(TYPE_INT "long long")
set(TYPE_FLOAT "long double")
configure_file(third_party/libbinio/src/binio.h.in "${GENERATED_DIR}/binio.h" @ONLY)

# ---------------------------------------------------------------------------------------------------
# Sources of AdPlug and libbinio (copied unchanged by scripts/import-adplug.sh)
# ---------------------------------------------------------------------------------------------------

set(ADPLUG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/adplug/src")
set(BINIO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libbinio/src")

set(BINIO_SOURCES
  ${BINIO_DIR}/binio.cpp
  ${BINIO_DIR}/binfile.cpp
  ${BINIO_DIR}/binstr.cpp)

# The players, as adplug.cpp lists them, and what they need.
set(ADPLUG_PLAYER_SOURCES
  a2m-v2.cpp a2m.cpp adl.cpp adtrack.cpp amd.cpp bam.cpp bmf.cpp cff.cpp cmf.cpp cmfmcsop.cpp coktel.cpp
  composer.cpp d00.cpp dfm.cpp dmo.cpp dro.cpp dro2.cpp dtm.cpp flash.cpp fmc.cpp got.cpp herad.cpp hsc.cpp
  hsp.cpp hybrid.cpp hyp.cpp imf.cpp jbm.cpp ksm.cpp lds.cpp mad.cpp mdi.cpp mid.cpp mkj.cpp msc.cpp mtk.cpp
  mtr.cpp mus.cpp pis.cpp plx.cpp protrack.cpp psi.cpp rad2.cpp rat.cpp raw.cpp rix.cpp rol.cpp s3m.cpp sa2.cpp
  sng.cpp sop.cpp u6m.cpp vgm.cpp xad.cpp xsm.cpp)
set(ADPLUG_CORE_SOURCES
  adplug.cpp database.cpp debug.c depack.c fprovide.cpp player.cpp players.cpp sixdepack.cpp unlzh.c unlzss.c
  unlzw.c nukedopl.c woodyopl.cpp)
set(ADPLUG_SOURCES)
foreach(f ${ADPLUG_PLAYER_SOURCES} ${ADPLUG_CORE_SOURCES})
  list(APPEND ADPLUG_SOURCES "${ADPLUG_DIR}/${f}")
endforeach()

# One object library for the sources of AdPlug and libbinio, compiled as their own builds do. Their
# warnings are theirs: the sources stay unchanged, so they are not compiled with the warnings of the
# decoder.
add_library(adplug_core OBJECT ${BINIO_SOURCES} ${ADPLUG_SOURCES})
target_include_directories(adplug_core PRIVATE "${GENERATED_DIR}" ${BINIO_DIR} ${ADPLUG_DIR})
if(WIN32)
  target_compile_definitions(adplug_core PRIVATE stricmp=_stricmp)
else()
  target_compile_definitions(adplug_core PRIVATE stricmp=strcasecmp)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(adplug_core PRIVATE -w)
endif()

# ---------------------------------------------------------------------------------------------------
# Decoder
# ---------------------------------------------------------------------------------------------------

set(DECODER_SOURCES native/src/adplug_decoder.cpp)

function(adplug_decoder_options target)
  target_compile_definitions(${target} PRIVATE
    ADPLUG_DECODER_VERSION="${ADPLUG_DECODER_VERSION}"
    ADPLUG_REVISION_TEXT="${ADPLUG_TAG}, ${BINIO_TAG}")
  target_include_directories(${target} PUBLIC native/include)
  # The headers of AdPlug and libbinio are theirs: no warning of the decoder for them.
  target_include_directories(${target} SYSTEM PRIVATE "${GENERATED_DIR}" ${BINIO_DIR} ${ADPLUG_DIR})
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
endfunction()

find_package(Threads REQUIRED)
set(ADPLUG_SYSTEM_LIBS Threads::Threads)
if(NOT WIN32 AND NOT APPLE)
  list(APPEND ADPLUG_SYSTEM_LIBS m)
endif()

# Static library for the native tests and for C users.
add_library(adplug_decoder_static STATIC ${DECODER_SOURCES} $<TARGET_OBJECTS:adplug_core>)
adplug_decoder_options(adplug_decoder_static)
target_link_libraries(adplug_decoder_static PUBLIC ${ADPLUG_SYSTEM_LIBS})

# Shared library: the decoder and, with ADPLUG_JNI, its JNI binding.
set(SHARED_SOURCES ${DECODER_SOURCES})
if(ADPLUG_JNI)
  list(APPEND SHARED_SOURCES native/src/adplug_jni.c)
endif()
add_library(adplug SHARED ${SHARED_SOURCES} $<TARGET_OBJECTS:adplug_core>)
adplug_decoder_options(adplug)
target_link_libraries(adplug PRIVATE ${ADPLUG_SYSTEM_LIBS})
if(WIN32)
  # adplug.dll, without the lib prefix of MinGW, and without a dependency on the MinGW runtime DLLs.
  set_target_properties(adplug PROPERTIES PREFIX "")
  target_link_options(adplug PRIVATE -static-libgcc -static-libstdc++ -static)
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    # 32-bit x86: the JNI functions are __stdcall; export them as Java_..., without the @<size> suffix MinGW adds.
    target_link_options(adplug PRIVATE "-Wl,--kill-at")
  endif()
elseif(ANDROID)
  # The C++ runtime is linked statically by ANDROID_STL=c++_static (the default of the NDK toolchain).
  # 16 KB pages, required by Android 15 and later on 64-bit devices.
  target_link_options(adplug PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--exclude-libs,ALL")
elseif(NOT APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU")
  # No dependency on the libstdc++ of the system: the library runs on any glibc 2.28 or later.
  # The symbols of the static runtime stay hidden.
  target_link_options(adplug PRIVATE -static-libstdc++ -static-libgcc "-Wl,--exclude-libs,ALL")
endif()
if(NOT WIN32 AND NOT APPLE)
  # Only the decoder API and the JNI functions are exported.
  target_link_options(adplug PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/native/exports.map")
  set_target_properties(adplug PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/native/exports.map")
endif()
if(NOT APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # No symbol table in release builds: only the exported functions stay visible.
  target_link_options(adplug PRIVATE $<$<CONFIG:Release>:-s>)
endif()

if(ADPLUG_JNI)
  if(ANDROID)
    # jni.h is part of the NDK sysroot.
  else()
    find_package(JNI REQUIRED COMPONENTS JVM)
    target_include_directories(adplug PRIVATE ${JNI_INCLUDE_DIRS})
  endif()
endif()

# ---------------------------------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------------------------------

# A cross build runs its test through CMAKE_CROSSCOMPILING_EMULATOR when one is given (qemu-arm, wine, ...).
if(ADPLUG_TESTS AND (NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR))
  enable_testing()
  add_executable(adplug_decoder_test native/test/adplug_decoder_test.c)
  target_link_libraries(adplug_decoder_test PRIVATE adplug_decoder_static)
  set_target_properties(adplug_decoder_test PROPERTIES LINKER_LANGUAGE CXX)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(adplug_decoder_test PRIVATE -Wall -Wextra)
  endif()
  add_test(NAME adplug_decoder_test
           COMMAND adplug_decoder_test "${CMAKE_CURRENT_SOURCE_DIR}/src/test/resources/com/b3dgs/adplug")
endif()
