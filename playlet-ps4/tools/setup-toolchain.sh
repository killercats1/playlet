#!/usr/bin/env bash
# Installs what build.sh needs on Ubuntu/Debian x86-64 (no Docker required):
#  - the OpenOrbis PS4 toolchain, unpacked from its official Docker image layers into /opt/oo
#  - a private copy of OpenSSL 1.1 for PkgTool (newer distros only ship OpenSSL 3)
#  - clang and lld
set -euo pipefail

if ! command -v clang++ >/dev/null || ! command -v ld.lld >/dev/null; then
    sudo apt-get install -y clang lld
fi

if [ ! -d /opt/oo/usr/lib/OpenOrbisSDK/include ]; then
    work=$(mktemp -d)
    python3 -I - "$work" <<'EOF'
import json, sys, urllib.request
out = sys.argv[1]
repo, tag = "openorbisofficial/toolchain", "latest"
def get(url, token=None, accept=None):
    req = urllib.request.Request(url)
    if token: req.add_header("Authorization", "Bearer " + token)
    if accept: req.add_header("Accept", accept)
    return urllib.request.urlopen(req)
tok = json.load(get(f"https://auth.docker.io/token?service=registry.docker.io&scope=repository:{repo}:pull"))["token"]
acc = ",".join(["application/vnd.docker.distribution.manifest.list.v2+json", "application/vnd.oci.image.index.v1+json",
                "application/vnd.docker.distribution.manifest.v2+json", "application/vnd.oci.image.manifest.v1+json"])
m = json.load(get(f"https://registry-1.docker.io/v2/{repo}/manifests/{tag}", tok, acc))
if "manifests" in m:
    d = [x for x in m["manifests"] if x.get("platform", {}).get("architecture") == "amd64"][0]["digest"]
    m = json.load(get(f"https://registry-1.docker.io/v2/{repo}/manifests/{d}", tok, acc))
for i, layer in enumerate(m["layers"]):
    print("layer", i, layer["size"], "bytes")
    with get(f"https://registry-1.docker.io/v2/{repo}/blobs/{layer['digest']}", tok) as r, open(f"{out}/layer{i}.tgz", "wb") as f:
        while True:
            b = r.read(1 << 20)
            if not b: break
            f.write(b)
EOF
    sudo mkdir -p /opt/oo
    for l in "$work"/layer*.tgz; do sudo tar -xzf "$l" -C /opt/oo --wildcards 'usr/lib/OpenOrbisSDK/*' 2>/dev/null || true; done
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

echo "toolchain ready: OO_PS4_TOOLCHAIN=/opt/oo/usr/lib/OpenOrbisSDK ./build.sh"
