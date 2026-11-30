#!/bin/sh
# Builds the Linux release for the machine it runs on, on Linux; only the
# x86_64 build is released. Leaves the stripped plugins and app in
# build-release/linux-<arch>-stage/, where scripts/make_release_zips.sh picks
# them up.
#
#   scripts/package_release_linux.sh
#
# Build on the oldest Linux the release should run on: the binaries need that
# glibc or newer. The release is built on Ubuntu 22.04 (glibc 2.35). Needs
# clang, ninja, CMake 3.31 and YUP's Linux packages.
#
# Building with PROCRUSTES_INSTALL_PLUGINS off leaves ~/.vst3 and ~/.clap
# alone.

set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
arch=$(uname -m)
build="$root/build-release/linux-$arch"
stage="$root/build-release/linux-$arch-stage"

cmake -S "$root" -B "$build" -G Ninja \
    -DYUP_DIR="$root/yup" \
    -DCMAKE_BUILD_TYPE=Release \
    -DPROCRUSTES_INSTALL_PLUGINS=OFF \
    -DPROCRUSTES_BUILD_TESTS=ON
cmake --build "$build"

# The release passes the unit tests before it is staged
"$build/procrustes_tests"

rm -rf "$stage"
mkdir -p "$stage"
cp -R "$build/VST3/Release/ProcrustesTimbre.vst3" "$stage/ProcrustesTimbre.vst3"
cp "$build/CLAP/ProcrustesTimbre.clap" "$stage/ProcrustesTimbre.clap"
cp "$build/ProcrustesTimbre" "$stage/ProcrustesTimbre"

# Release builds keep their symbols; the release doesn't need them
strip --strip-unneeded \
    "$stage"/ProcrustesTimbre.vst3/Contents/*-linux/*.so \
    "$stage/ProcrustesTimbre.clap" \
    "$stage/ProcrustesTimbre"

echo "Staged in $stage"
