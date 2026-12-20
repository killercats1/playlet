#!/usr/bin/env bash
# Installs what build.sh needs on Ubuntu/Debian x86-64 (no Docker required):
#  - the OpenOrbis PS4 toolchain v0.5.4 into /opt/oo054
#  - a private copy of OpenSSL 1.1 for PkgTool (newer distros only ship OpenSSL 3)
#  - clang and lld (version 18 to match the toolchain build)
set -euo pipefail

if ! command -v clang++ >/dev/null || ! command -v ld.lld >/dev/null; then
    sudo apt-get install -y clang-18 lld-18
    sudo ln -sf /usr/bin/clang++-18 /usr/local/bin/clang++
    sudo ln -sf /usr/bin/ld.lld-18 /usr/local/bin/ld.lld
fi

# OpenOrbis v0.5.4 built for LLVM 18. (The "latest" Docker image is the old v0.5.1, whose
# eboot tool produces programs the console refuses to start.)
TC=/opt/oo054/OpenOrbis/PS4Toolchain
if [ ! -d "$TC/include" ]; then
    work=$(mktemp -d)
    curl -fL -o "$work/tc.tar.gz" https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
    sudo mkdir -p /opt/oo054
    sudo tar -xzf "$work/tc.tar.gz" -C /opt/oo054
    rm -rf "$work"
fi

if [ ! -f /opt/oo/ssl11/libssl.so.1.1 ]; then
    work=$(mktemp -d)
    curl -fsSL -o "$work/ssl.deb" http://archive.ubuntu.com/ubuntu/pool/main/o/openssl/libssl1.1_1.1.1f-1ubuntu2.24_amd64.deb
    (cd "$work" && ar x ssl.deb && mkdir x && tar -xf data.tar.* -C x)
    sudo mkdir -p /opt/oo/ssl11
    sudo cp "$work"/x/usr/lib/x86_64-linux-gnu/libssl.so.1.1 "$work"/x/usr/lib/x86_64-linux-gnu/libcrypto.so.1.1 /opt/oo/ssl11/
    rm -rf "$work"
fi

echo "toolchain ready: ./build.sh"
