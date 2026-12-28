# adplug

[![Build](https://img.shields.io/github/actions/workflow/status/b3dgs/adplug/build.yml?branch=main&label=build&logo=github)](https://github.com/b3dgs/adplug/actions/workflows/build.yml?query=branch%3Amain)
[![Version](https://img.shields.io/badge/dynamic/xml?url=https%3A%2F%2Fraw.githubusercontent.com%2Fb3dgs%2Fadplug%2Fmain%2Fpom.xml&query=%2F*%5Blocal-name%28%29%3D%27project%27%5D%2F*%5Blocal-name%28%29%3D%27version%27%5D&label=version&color=yellow)](https://github.com/b3dgs/adplug/releases)
[![Java](https://img.shields.io/badge/Java-21%2B-orange?logo=openjdk&logoColor=white)](#use)
[![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20macOS%20%7C%20Android-blue)](#use)
[![License](https://img.shields.io/github/license/b3dgs/adplug)](LICENSE)

[![Quality gate](https://img.shields.io/sonar/quality_gate/b3dgs_adplug?server=https%3A%2F%2Fsonarcloud.io&logo=sonarqubecloud)](https://sonarcloud.io/summary/overall?id=b3dgs_adplug)
[![Coverage](https://img.shields.io/sonar/coverage/b3dgs_adplug?server=https%3A%2F%2Fsonarcloud.io&logo=sonarqubecloud)](https://sonarcloud.io/component_measures?id=b3dgs_adplug&metric=coverage)
[![Tests](https://img.shields.io/sonar/tests/b3dgs_adplug?server=https%3A%2F%2Fsonarcloud.io&logo=sonarqubecloud)](https://sonarcloud.io/component_measures?id=b3dgs_adplug&metric=tests)

A small decoder of AdLib music to 16-bit stereo PCM, built on [AdPlug](https://github.com/adplug/adplug), for Java
on desktop and Android. It holds:

- the sources of AdPlug a decoder needs (the players of every format, two OPL emulators) and of
  [libbinio](https://github.com/adplug/libbinio), pinned at one release each;
- a C decoder API without any audio output and without file access
  ([`native/include/adplug_decoder.h`](native/include/adplug_decoder.h));
- its JNI binding, the Java class `com.b3dgs.adplug.AdPlug`;
- the build of the native library for Linux (x64, x86, arm64, arm32), macOS (universal), Windows (x64, x86, arm64)
  and Android (arm64-v8a, armeabi-v7a, x86_64), published to Maven Central.

It reads every format of AdPlug 2.4: LDS (LOUDNESS Sound System), D00 (EdLib), RAD, A2M, DRO, IMF, KSM, ROL, MUS,
CMF, HSC, S3M, VGM and the others listed by `src/adplug.cpp` of AdPlug. It plays nothing itself: the caller sends
the PCM to its own audio output. [LionEngine](https://github.com/b3dgs/lionengine) uses it through its
`lionengine-audio-codec-adplug` module.

## Use

Maven coordinates: `com.b3dgs:adplug` (Java 21 or later), plus the native library of each target platform:

| Platform | Classifier | Folder of the library in the JAR |
|---|---|---|
| Linux x64 (glibc 2.28 or later) | `natives-linux` | `linux-x64` |
| Linux x86, 32-bit (glibc 2.28 or later) | `natives-linux-x86` | `linux-x86` |
| Linux arm64 (glibc 2.28 or later) | `natives-linux-arm64` | `linux-arm64` |
| Linux arm32, ARMv7 hard-float (glibc 2.31 or later) | `natives-linux-arm32` | `linux-arm32` |
| macOS 11 or later (x64 and arm64) | `natives-macos` | `macos` |
| Windows x64 | `natives-windows` | `windows-x64` |
| Windows x86, 32-bit | `natives-windows-x86` | `windows-x86` |
| Windows arm64 (links to the UCRT, part of Windows 10 and later) | `natives-windows-arm64` | `windows-arm64` |
| Android (API 26 or later) | `android`, type `aar` (holds the Java classes too) | `jni/<abi>` of the AAR |

The folder is chosen from `os.name` and `os.arch`: `amd64` and `x86_64` are x64; `x86`, `i386`, `i486`, `i586` and
`i686` are x86; `aarch64` and `arm64` are arm64; `arm`, `arm32`, `armv7l` and `armhf` are arm32. The folders are
under `com/b3dgs/adplug/natives/`.

```xml
<dependency>
    <groupId>com.b3dgs</groupId>
    <artifactId>adplug</artifactId>
    <version>2.0.0</version>
</dependency>
<dependency>
    <groupId>com.b3dgs</groupId>
    <artifactId>adplug</artifactId>
    <version>2.0.0</version>
    <classifier>natives-linux</classifier>
    <scope>runtime</scope>
</dependency>
```

```groovy
// Android (Gradle)
implementation 'com.b3dgs:adplug:2.0.0:android@aar'
```

On desktop the library comes from the natives JAR. On Linux and macOS it is written to a new folder of
`${java.io.tmpdir}` that only the user can read, loaded, then deleted: that folder may be shared between users, and a
folder of a known name could be prepared by another one. On Windows, where the temporary folder is the one of the user
and a loaded library cannot be deleted, it is written once to `${java.io.tmpdir}/b3dgs-adplug-<version>-<platform>/` and
kept. The system property `com.b3dgs.adplug.library` gives the path of a library to load instead. On Android the AAR
puts it in the APK and `System.loadLibrary` loads it.

```java
byte[] data = Files.readAllBytes(Path.of("music.lds"));
try (AdPlug music = AdPlug.open("music.lds", data, 44100))   // the name gives the format
{
    music.play(1);                                           // subsongs are 1 to getSubsongs()
    short[] pcm = new short[1024 * AdPlug.CHANNELS];
    int frames;
    while ((frames = music.read(pcm, 0, 1024)) > 0)
    {
        // pcm holds frames * 2 samples, interleaved left and right
    }
}
```

- `open(name, data, rate)` reads the music from memory; the rate is 8000 to 96000 Hz. AdPlug detects some formats
  by the extension of the name only (LDS, KSM, D00 version 0 and 1, ...): give the real file name.
  The players of the extension are tried first, then all the others. A music whose player reads past the end of
  its file (or of a companion file) is refused as truncated, where AdPlug alone would read zeros: pad such a file
  with zeros to play it.
- `open(name, data, companions, rate, emulator)` gives the files some formats read besides the music, by name, case
  ignored: `insts.dat` for KSM, `standard.bnk` (or the bank the song names) for ROL, the `.snd` or `.bnk` of MUS
  and IMS, `patch.003` for Sierra MIDI. It also chooses the emulator: `EMULATOR_NUKED` (Nuked OPL3, the default:
  the most accurate, about 2 % of a desktop core at 44,100 Hz) or `EMULATOR_WOODY` (DOSBox Woody OPL, about three
  times lighter).
- The first subsong is playing after opening. `play(subsong)` starts a subsong from its beginning.
- `read` returns fewer frames than asked only at the end of the subsong, then 0: when its player reports the end of
  the song (most songs would then loop to their start, which is not played), or after `MAX_LENGTH`, 10 minutes.
  It throws `IOException` on a player failure, or when the music asks for a replay rate out of 0.01 to 49,716 Hz
  (the rate of the chip; the fastest format, VGM, needs 44,100 Hz).
- `getExtensions()` lists the extensions of the formats AdPlug plays (lowercase, without dot), for example to
  register one decoder per extension. A `.vgz` file is read only if it is not compressed: the library has no zlib.
- `getFrames(subsong)` gives the length of one play in frames, by running the player without sound.
- An instance is not thread safe; distinct instances can decode in parallel.

The C API is the same (`adplug_decoder_open`, `_play`, `_read`, `_frames`, `_close`, `_extensions`, ...) for use without Java.

## Build

Needs CMake 3.16, a C99 and C++11 compiler and a JDK (for `jni.h`); Maven 3.9 and JDK 21 or later for the Java part.

```sh
scripts/build-native.sh natives/linux-x64                      # build/libadplug.so, runs the C test
mvn -B verify                                                   # Java tests on build/libadplug.so
```

- Options: `-DADPLUG_JNI=OFF` (C library only), `-DADPLUG_TESTS=OFF`. A cross build runs the C test only when
  `-DCMAKE_CROSSCOMPILING_EMULATOR` gives a way to run its programs, for example
  `"-DCMAKE_CROSSCOMPILING_EMULATOR=qemu-arm;-L;/usr/arm-linux-gnueabihf"` with the `arm-linux-gnueabihf-gcc` and
  `-g++` compilers, `-DCMAKE_SYSTEM_NAME=Linux` and `-DCMAKE_SYSTEM_PROCESSOR=armv7l`.
- Android: add `-DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=<abi>
  -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static`.
- On macOS use `mvn -B verify -Pmacos`, on Windows `-Pwindows`, or give `-Dadplug.library=<path>`.
- `mvn -B package -Pnatives -Dnatives.dir=<folder>` packages the natives JARs, the AAR and the native sources
  from `<folder>/linux-x64/`, `linux-x86/`, `linux-arm64/`, `linux-arm32/`, `macos/`, `windows-x64/`,
  `windows-x86/`, `windows-arm64/` and `android/<abi>/`, as CI lays them out.
- The C++ runtime is linked statically everywhere but macOS: the library needs only the C and math libraries.

CI ([`.github/workflows/build.yml`](.github/workflows/build.yml)) builds each library with
`scripts/build-native.sh`, which runs the C test in a process of the library's architecture:

| Job | Platforms | Toolchain |
|---|---|---|
| `linux` | `linux-x64`, `linux-x86`, `linux-arm64` | manylinux_2_28 containers (AlmaLinux 8, glibc 2.28) on x64 and Arm64 runners |
| `linux` | `linux-arm32` | manylinux_2_31 container (Ubuntu 20.04, glibc 2.31; no AlmaLinux image for 32-bit Arm) on an x64 runner under QEMU |
| `macos` | `macos` | Xcode clang, universal x86_64 and arm64 |
| `windows` | `windows-x64`, `windows-x86` | MSYS2 `MINGW64` and `MINGW32` (GCC), linked to `msvcrt.dll`, present on every Windows; MSYS2 has no CMake for `MINGW32`, so the CMake of the runner drives its GCC |
| `windows` | `windows-arm64` | MSYS2 `CLANGARM64` (clang) on a Windows 11 Arm64 runner, linked to the UCRT: no MSYS2 environment links Arm64 code to `msvcrt.dll` |
| `android` | `android/<abi>` | Android NDK, API 26 |

The `windows` job also runs the Java tests on each Windows library with a JDK 21 of the same architecture (Liberica
for x86, the one JDK 21 built for 32-bit Windows); `package` runs them on the Linux x64 library. The 32-bit Windows
library exports its JNI functions without the `@<size>` suffix of `__stdcall` (`-Wl,--kill-at`).

The test music (`src/test/resources/com/b3dgs/adplug`) is written by `tools/make-test-tunes.py` from OPL register
values of this project: no third-party music file is part of the repository.

## Update AdPlug

The sources under [`third_party/adplug`](third_party/adplug) and [`third_party/libbinio`](third_party/libbinio) are
the files of one release of each, unchanged, listed by [`scripts/import-adplug.sh`](scripts/import-adplug.sh); each
`REVISION` file holds the tag and its commit. To move to other releases (needs git):

```sh
scripts/import-adplug.sh adplug-<version> libbinio-<version>
```

Then build, run both test suites, and add a new player source to `CMakeLists.txt` if AdPlug added one.

## Quality

[`.github/workflows/sonar.yml`](.github/workflows/sonar.yml) builds the library, runs both test suites and sends the
Java binding, the C API and the decoder to [SonarCloud](https://sonarcloud.io/project/overview?id=b3dgs_adplug)
(settings in [`sonar-project.properties`](sonar-project.properties)). The imported code under `third_party/` is
excluded. Coverage comes from JaCoCo (`mvn -B verify -Pcoverage`, Java) and gcov through gcovr (C and C++, from the
C test and the Java tests running on a library built with `--coverage`). It needs the `SONAR_TOKEN` secret of the
b3dgs organization; without it the analysis is skipped. The SonarCloud project must not use "Automatic Analysis",
which does not read C and C++.

## Release

CI builds every platform on each push and pull request. A push to `main` publishes a snapshot, a tag `vX.Y.Z`
publishes that release, both to Maven Central and signed. The secrets, shared by the b3dgs organization, are
`MAVEN_USERNAME` and `MAVEN_PASSWORD` (a Central Portal token), `GPG_B64` (the signing key) and `GPG_PASSPHRASE`.
Without them CI only builds.

## License

GPL-3.0-or-later. AdPlug (Simon Peter and its other authors, see
[`third_party/adplug/AUTHORS`](third_party/adplug/AUTHORS)) and libbinio are LGPL-2.1-or-later, which this
combined work takes under the GPL-3.0. Two files AdPlug ships carry other notices: `depack.c`, the aPLib depacker
of Joergen Ibsen (used for packed A2M songs), and `unlzh.c`, derived from the public domain `ar002` of Haruhiko
Okumura.
