#!/usr/bin/env bash
# Builds the PS4 package (fake-signed .pkg for consoles running homebrew).
#
# Needs the OpenOrbis toolchain (see tools/setup-toolchain.sh), clang and ld.lld.
#   ./build.sh   (or OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain ./build.sh)
# Output: build/ps4/IV0000-PLET00001_00-PLAYLETPS4000000.pkg
set -euo pipefail
cd "$(dirname "$0")"

TC="${OO_PS4_TOOLCHAIN:-/opt/oo054/OpenOrbis/PS4Toolchain}"
TITLE="Playlet"
TITLE_ID="PLET00001"
CONTENT_ID="IV0000-${TITLE_ID}_00-PLAYLETPS4000000"
SFO_VERSION="01.04"
JOBS="${JOBS:-3}"
OUT=build/ps4
OBJ=$OUT/obj
STAGE=$OUT/stage
PKGTOOL="$TC/bin/linux/PkgTool.Core"
export OO_PS4_TOOLCHAIN="$TC"
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
# PkgTool needs OpenSSL 1.1; tools/setup-toolchain.sh puts a private copy here
if [ -d /opt/oo/ssl11 ]; then export LD_LIBRARY_PATH="/opt/oo/ssl11${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; fi

[ -d "$TC/include" ] || { echo "OpenOrbis toolchain not found at $TC (run tools/setup-toolchain.sh)"; exit 1; }
mkdir -p "$OBJ" "$STAGE"

CXXFLAGS=(--target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -std=gnu++17
    -isysroot "$TC" -isystem "$TC/include" -isystem "$TC/include/c++/v1"
    -DPLAYLET_PS4 -Wno-unused-parameter -Wno-unused-command-line-argument)

SOURCES=(src/core/*.cpp src/ui/*.cpp src/app/*.cpp src/platform/ps4/*.cpp)

echo "== compiling ${#SOURCES[@]} files"
compile() {
    local src="$1"
    local obj="$OBJ/$(echo "$src" | tr '/' '_' | sed 's/\.cpp$/.o/')"
    if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ] || [ -n "$(find src -name '*.h' -newer "$obj" -print -quit)" ]; then
        echo "   $src"
        clang++ "${CXXFLAGS[@]}" -c "$src" -o "$obj"
    fi
}
fail=0
pids=()
for src in "${SOURCES[@]}"; do
    compile "$src" &
    pids+=($!)
    if [ ${#pids[@]} -ge "$JOBS" ]; then
        wait "${pids[0]}" || fail=1
        pids=("${pids[@]:1}")
    fi
done
for p in "${pids[@]}"; do wait "$p" || fail=1; done
[ $fail -eq 0 ] || { echo "compile failed"; exit 1; }

echo "== linking"
OBJS=()
for src in "${SOURCES[@]}"; do OBJS+=("$OBJ/$(echo "$src" | tr '/' '_' | sed 's/\.cpp$/.o/')"); done
ld.lld "${OBJS[@]}" -o "$OUT/playlet.elf" -m elf_x86_64 -pie --script "$TC/link.x" --eh-frame-hdr -L"$TC/lib" \
    -lc -lkernel -lc++ -lSceSysmodule -lSceSystemService -lSceUserService -lSceVideoOut -lScePad -lSceAudioOut \
    -lSceNet -lSceNetCtl -lSceSsl -lSceHttp -lSceAvPlayer -lSceImeDialog -lSceCommonDialog \
    "$TC/lib/crt1.o"

echo "== module (the same app as a downloadable update, see src/core/selfupdate.h)"
ld.lld "${OBJS[@]}" -o "$OUT/playlet-module.elf" -m elf_x86_64 -pie --script "$TC/link.x" --eh-frame-hdr -L"$TC/lib" \
    --export-dynamic-symbol=playlet_module_main \
    -lc -lkernel -lc++ -lSceSysmodule -lSceSystemService -lSceUserService -lSceVideoOut -lScePad -lSceAudioOut \
    -lSceNet -lSceNetCtl -lSceSsl -lSceHttp -lSceAvPlayer -lSceImeDialog -lSceCommonDialog \
    "$TC/lib/crtlib.o"
(cd "$OUT" && "$TC/bin/linux/create-fself" -in=playlet-module.elf -out=playlet-module.oelf --lib=playlet.prx --paid 0x3800000000000011 >/dev/null)

echo "== eboot"
rm -rf "$STAGE"
mkdir -p "$STAGE/sce_sys/about" "$STAGE/sce_module" "$STAGE/assets/fonts"
"$TC/bin/linux/create-fself" -in="$OUT/playlet.elf" -out="$OUT/playlet.oelf" --eboot "$STAGE/eboot.bin" --paid 0x3800000000000011 >/dev/null

echo "== staging"
cp "$TC/src/modules/right.sprx" "$STAGE/sce_sys/about/"
cp "$TC/src/modules/libc.prx" "$TC/src/modules/libSceFios2.prx" "$STAGE/sce_module/"
cp assets/fonts/*.ttf "$STAGE/assets/fonts/"
cp assets/icon0.png "$STAGE/sce_sys/icon0.png"
[ -f assets/pic1.png ] && cp assets/pic1.png "$STAGE/sce_sys/pic1.png"

SFO="$STAGE/sce_sys/param.sfo"
"$PKGTOOL" sfo_new "$SFO"
set_sfo() { "$PKGTOOL" sfo_setentry "$SFO" "$1" --type "$2" --maxsize "$3" --value "$4"; }
set_sfo APP_TYPE Integer 4 1
set_sfo APP_VER Utf8 8 "$SFO_VERSION"
set_sfo ATTRIBUTE Integer 4 0
set_sfo CATEGORY Utf8 4 gd
set_sfo CONTENT_ID Utf8 48 "$CONTENT_ID"
set_sfo DOWNLOAD_DATA_SIZE Integer 4 0
set_sfo SYSTEM_VER Integer 4 0
set_sfo TITLE Utf8 128 "$TITLE"
set_sfo TITLE_ID Utf8 12 "$TITLE_ID"
set_sfo VERSION Utf8 8 "$SFO_VERSION"

echo "== package"
python3 tools/make_gp4.py "$STAGE" "$CONTENT_ID" "$STAGE/pkg.gp4"
rm -f "$OUT/$CONTENT_ID.pkg"
(cd "$STAGE" && "$PKGTOOL" pkg_build pkg.gp4 "$(cd .. && pwd)" >/dev/null)
ls -la "$OUT/$CONTENT_ID.pkg"
echo "done: $OUT/$CONTENT_ID.pkg"
