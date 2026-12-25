#!/usr/bin/env bash
# Publishes the current playlet-lib build to the "tv-updates" branch. TVs running this fork download
# https://raw.githubusercontent.com/killercats1/playlet/tv-updates/playlet-lib.zip at startup (see
# playlet-app BootstrapScene), so a publish reaches them on their next launch without reinstalling.
# The branch holds a single commit with the latest zip; each publish replaces it.
#
# Usage: tools/publish-tv-update.sh   (after `npm run build:lib:prod`, which writes dist/playlet-lib.zip)
# It runs tools/boot-check.js --walk first and refuses to publish a build that crashes in the emulator.
set -euo pipefail
cd "$(dirname "$0")/.."

zip="dist/playlet-lib.zip"
if [ ! -f "$zip" ]; then
    echo "No $zip: run npm run build:lib:prod first" >&2
    exit 1
fi
# Run the build in the Roku emulator first (startup, every screen, random presses): a crash freezes
# every TV that downloads it. SKIP_BOOT_CHECK=1 skips this (only when the emulator itself is broken).
if [ "${SKIP_BOOT_CHECK:-}" != "1" ]; then
    if ! node tools/boot-check.js --walk --lib "$zip"; then
        echo "Not published: $zip failed the boot check (tools/boot-check.js)" >&2
        exit 1
    fi
    # and with Kid lock on: a video must not open without the PIN, and must open with it
    if ! node tools/boot-check.js --kid-lock --seconds 30 --lib "$zip"; then
        echo "Not published: $zip failed the Kid lock check (tools/boot-check.js --kid-lock)" >&2
        exit 1
    fi
    # and guest mode: on sets the owner's account aside, off brings it back
    if ! node tools/boot-check.js --guest --walk --presses 0 --lib "$zip"; then
        echo "Not published: $zip failed the guest mode check (tools/boot-check.js --guest)" >&2
        exit 1
    fi
fi
version=$(node -p "require('./package.json').version")
sha=$(git rev-parse --short HEAD)

work=$(mktemp -d)
cleanup() {
    git worktree remove --force "$work" >/dev/null 2>&1 || true
    rm -rf "$work"
    git branch -D tv-updates-publish >/dev/null 2>&1 || true
}
trap cleanup EXIT
git branch -D tv-updates-publish >/dev/null 2>&1 || true
git worktree add --detach "$work" >/dev/null
cp "$zip" "$work/playlet-lib.zip.new"
# the Spotify sign-in relay page (GitHub Pages serves this branch: https://killercats1.github.io/playlet/spotify.html)
cp tools/tv-updates-pages/spotify.html "$work/spotify.html.new"
# the whole app (when built with npm run build:app:prod), for installing by hand or making a signed .pkg
# the PS4 app (playlet-ps4, built with ./build.sh): ps4/Playlet-PS4.pkg and ps4/version.json, which the
# console checks at start-up to offer the update. Without a local build, the published copy is kept.
ps4_pkg="playlet-ps4/build/ps4/IV0000-PLET00001_00-PLAYLETPS4000000.pkg"
mkdir -p "$work/ps4.new"
if [ -f "$ps4_pkg" ]; then
    ps4_version=$(sed -n 's/^#define PLAYLET_PS4_VERSION "\(.*\)"/\1/p' playlet-ps4/src/app/app.h)
    cp "$ps4_pkg" "$work/ps4.new/Playlet-PS4.pkg"
    # the app code alone, which 0.3.1 and later download and run without a reinstall
    cp playlet-ps4/build/ps4/playlet.prx "$work/ps4.new/playlet.prx"
    node -e 'const fs=require("fs");const crypto=require("crypto");const [,out,notesFile,version,prx]=process.argv;const notes=fs.existsSync(notesFile)?fs.readFileSync(notesFile,"utf8").trim():"";const moduleSha256=crypto.createHash("sha256").update(fs.readFileSync(prx)).digest("hex");fs.writeFileSync(out,JSON.stringify({version,pkg:"Playlet-PS4.pkg",module:"playlet.prx",moduleSha256,notes},null,2)+"\n")' \
        "$work/ps4.new/version.json" playlet-ps4/WHATS_NEW.txt "$ps4_version" "$work/ps4.new/playlet.prx"
    echo "Including the PS4 app ${ps4_version}"
elif git fetch -q origin tv-updates 2>/dev/null && git cat-file -e FETCH_HEAD:ps4/version.json 2>/dev/null; then
    git show FETCH_HEAD:ps4/version.json > "$work/ps4.new/version.json"
    git show FETCH_HEAD:ps4/Playlet-PS4.pkg > "$work/ps4.new/Playlet-PS4.pkg"
    if git cat-file -e FETCH_HEAD:ps4/playlet.prx 2>/dev/null; then
        git show FETCH_HEAD:ps4/playlet.prx > "$work/ps4.new/playlet.prx"
    fi
    echo "Keeping the published PS4 app"
else
    rmdir "$work/ps4.new"
fi
has_app=false
if [ -f dist/playlet-app.zip ]; then
    cp dist/playlet-app.zip "$work/playlet-app.zip.new"
    has_app=true
fi
(
    cd "$work"
    git checkout -q --orphan tv-updates-publish
    git rm -rq --cached . >/dev/null 2>&1 || true
    find . -mindepth 1 -maxdepth 1 ! -name .git ! -name playlet-lib.zip.new ! -name spotify.html.new ! -name playlet-app.zip.new ! -name ps4.new -exec rm -rf {} +
    mv playlet-lib.zip.new playlet-lib.zip
    mv spotify.html.new spotify.html
    if [ "$has_app" = true ]; then
        mv playlet-app.zip.new playlet-app.zip
    fi
    if [ -d ps4.new ]; then
        mv ps4.new ps4
    fi
    touch .nojekyll
    cat > README.md <<README
# Playlet TV updates

The latest build of this fork's app code (playlet-lib), version ${version}, from commit ${sha}.
TVs with this fork installed download playlet-lib.zip from here every time Playlet starts, and fall
back to the copy inside the installed app when it can't be downloaded. Published by
tools/publish-tv-update.sh; each publish replaces this branch.

spotify.html is the page Spotify sends the phone back to after the Spotify sign-in (Settings > Spotify on
the TV); GitHub Pages serves it from this branch, and it sends the phone on to the TV.

playlet-app.zip (when present) is the whole app, to install on a TV in developer mode or to make a
signed .pkg with the TV's Packager.

ps4/ (when present) is the PS4 app from playlet-ps4: Playlet-PS4.pkg, playlet.prx (the app code
alone, which the console downloads and runs without reinstalling) and version.json, which the
console reads at start-up to offer the newer version.
README
    git add playlet-lib.zip README.md spotify.html .nojekyll
    if [ "$has_app" = true ]; then
        git add playlet-app.zip
    fi
    if [ -d ps4 ]; then
        git add ps4
    fi
    git commit -qm "TV update ${version} (${sha})"
    git push -f origin HEAD:tv-updates
)
echo "Published ${version} to tv-updates"
