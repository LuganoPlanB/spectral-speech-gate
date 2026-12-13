#!/usr/bin/env bash
# Copyright (C) 2026-2027 Plan-B.foundation
# Designed and maintained by Denis Roio
# SPDX-License-Identifier: AGPL-3.0-only
#
# This file is free software. You can redistribute it and/or modify it
# under the terms of the GNU Affero General Public License, version 3,
# as published by the Free Software Foundation.
#
# This file is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY, without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public
# License for more details.
#
# See the LICENSE file for the full license text.

set -euo pipefail

target=${SSG_TARGET:?Set SSG_TARGET to a release target}
version=${SSG_VERSION:?Set SSG_VERSION to the release version}
work=${SSG_RELEASE_WORK_DIR:-"$PWD/build-release"}
jobs=${SSG_BUILD_JOBS:-4}
fftw_version=3.3.10
fftw_archive="fftw-$fftw_version.tar.gz"
fftw_sha=56c932549852cddcfafdab3820b0200c7742675be92179e59e6215b340e26467
name="spectral-speech-gate-$version-$target"
dependency_prefix="$work/dependencies"
stage="$work/stage/$name"

verify_sha256() {
    local actual
    actual=$(cmake -E sha256sum "$1")
    if [[ ${actual%% *} != "$2" ]]; then
        echo "Checksum mismatch for $1" >&2
        exit 1
    fi
}

mkdir -p "$stage" "$work/dist"
curl --fail --silent --show-error --location --retry 3 \
    "https://www.fftw.org/$fftw_archive" -o "$work/$fftw_archive"
verify_sha256 "$work/$fftw_archive" "$fftw_sha"
tar -xf "$work/$fftw_archive" -C "$work"

generator=(-G Ninja)
toolchain=()
library_options=()
shared=OFF
case "$target" in
    linux-*-musl)
        case "$target" in
            linux-x86_64-musl) processor=x86_64 ;;
            linux-arm_64-musl) processor=aarch64; emulator=qemu-aarch64 ;;
            linux-arm_hf-musl) processor=arm; emulator=qemu-arm ;;
            linux-riscv_64-musl) processor=riscv64; emulator=qemu-riscv64 ;;
            *) echo "Unsupported musl target $target" >&2; exit 2 ;;
        esac
        toolchain+=("-DCMAKE_C_COMPILER=${CC:?}" "-DCMAKE_CXX_COMPILER=${CXX:?}"
            -DCMAKE_SYSTEM_NAME=Linux "-DCMAKE_SYSTEM_PROCESSOR=$processor"
            -DCMAKE_C_FLAGS=-static -DCMAKE_CXX_FLAGS=-static)
        # QEMU can run the static test executable without a target sysroot.
        if [[ -n ${emulator:-} ]]; then
            library_options+=("-DCMAKE_CROSSCOMPILING_EMULATOR=$(command -v "$emulator")")
        fi
        ;;
    wasi-wasm32)
        sdk=${WASI_SDK_PATH:-"$work/wasi-sdk"}
        if [[ -z ${WASI_SDK_PATH:-} ]]; then
            sdk_archive=wasi-sdk-35.0-x86_64-linux.tar.gz
            sdk_sha=92848e3c1e3ba924d88489232ab916af7e7ff143ae9dd5f0e437ee0ba4e88d72
            curl --fail --silent --show-error --location --retry 3 \
                "https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-35/$sdk_archive" \
                -o "$work/$sdk_archive"
            verify_sha256 "$work/$sdk_archive" "$sdk_sha"
            mkdir -p "$sdk"
            tar -xf "$work/$sdk_archive" --strip-components=1 -C "$sdk"
        fi
        toolchain+=("-DCMAKE_TOOLCHAIN_FILE=$sdk/share/cmake/wasi-sdk-p1.cmake"
            -DCMAKE_C_FLAGS=-fwasm-exceptions -DCMAKE_CXX_FLAGS=-fwasm-exceptions)
        ;;
    windows-x64|windows-arm64)
        arch=x64
        if [[ $target == windows-arm64 ]]; then arch=ARM64; fi
        generator=(-A "$arch")
        shared=ON
        ;;
    macos-arm64)
        toolchain+=(-DCMAKE_OSX_ARCHITECTURES=arm64)
        shared=ON
        ;;
    *) echo "Unknown release target $target" >&2; exit 2 ;;
esac

cmake -S "$work/fftw-$fftw_version" -B "$work/fftw-build" \
    "${generator[@]}" "${toolchain[@]}" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DCMAKE_INSTALL_LIBDIR=lib "-DCMAKE_INSTALL_PREFIX=$dependency_prefix" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTS=OFF -DDISABLE_FORTRAN=ON
cmake --build "$work/fftw-build" --config Release --parallel "$jobs"
cmake --install "$work/fftw-build" --config Release

cmake -S . -B "$work/ssg-build" "${generator[@]}" "${toolchain[@]}" \
    "${library_options[@]}" -DCMAKE_BUILD_TYPE=Release "-DSSG_VERSION=$version" \
    "-DBUILD_SHARED_LIBS=$shared" -DBUILD_TESTING=ON -DCMAKE_INSTALL_LIBDIR=lib \
    "-DFFTW3_DIR=$dependency_prefix/lib/cmake/fftw3"
cmake --build "$work/ssg-build" --config Release --parallel "$jobs"
ctest --test-dir "$work/ssg-build" -C Release --no-tests=error --verbose
cmake --install "$work/ssg-build" --config Release --prefix "$stage"

cp "$work/fftw-$fftw_version/COPYING" "$stage/share/doc/spectral_speech_gate/LICENSE.fftw"
case "$target" in
    linux-*-musl)
        readelf -h "$work/ssg-build/audio_parity"
        if readelf -l "$work/ssg-build/audio_parity" | grep -q INTERP; then
            echo "Expected a static musl test executable" >&2
            exit 1
        fi
        test -f "$stage/lib/libspectral_speech_gate.a"
        cp "$dependency_prefix/lib/libfftw3.a" "$stage/lib/"
        ;;
    wasi-wasm32)
        test -f "$stage/lib/libspectral_speech_gate.a"
        cp "$dependency_prefix/lib/libfftw3.a" "$stage/lib/"
        mkdir -p "$stage/share/spectral_speech_gate"
        cp "$work/ssg-build/audio_parity.wasm" tests/run-wasi.mjs "$stage/share/spectral_speech_gate/"
        cp -R tests/fixtures "$stage/share/spectral_speech_gate/"
        ;;
    windows-*)
        test -f "$stage/bin/spectral_speech_gate.dll"
        test -f "$stage/lib/spectral_speech_gate.lib"
        ;;
    macos-arm64)
        lipo -verify_arch arm64 "$stage/lib/libspectral_speech_gate.dylib"
        ;;
esac

tar -czf "$work/dist/$name.tar.gz" -C "$work/stage" "$name"
