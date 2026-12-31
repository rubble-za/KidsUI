#!/bin/bash
# Installs what KidsUI needs to build and test on Ubuntu 24.04: a PC, a virtual machine, WSL or the container in Dockerfile.
# usage: tools/setup-ubuntu.sh [build|all]    build: handheld package and Windows app. all: also the tests (default)
set -euo pipefail
. "$(cd "$(dirname "$0")/.." && pwd)/upstream.env"
SUDO=; [ "$(id -u)" = 0 ] || SUDO=sudo
export DEBIAN_FRONTEND=noninteractive
BUILD="ca-certificates git curl zip unzip file binutils openssl python3 python3-pip python3-pil python3-numpy
  libsdl2-dev libsdl2-image-dev libsdl2-ttf-dev libgles-dev libzip-dev liblz4-dev libsamplerate0-dev libasound2-dev zlib1g-dev libglib2.0-dev
  mono-mcs mono-runtime libmono-system-management4.0-cil libmono-system-windows-forms4.0-cil libmono-system-io-compression4.0-cil"
TEST="debootstrap qemu-user-static xvfb x11-utils imagemagick procps psmisc util-linux dosfstools mtools fdisk gdisk libarchive-tools p7zip-full gcc"
$SUDO apt-get update -qq
$SUDO apt-get install -y -qq --no-install-recommends $BUILD
[ "${1:-all}" = build ] || $SUDO apt-get install -y -qq --no-install-recommends $TEST
$SUDO pip install -q --break-system-packages --root-user-action=ignore "ziglang==$ZIG_VERSION"
echo "Ready. Next: ./build.sh, then app/build-app.sh"
