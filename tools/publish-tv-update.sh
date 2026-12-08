#!/usr/bin/env bash
# Publishes the current playlet-lib build to the "tv-updates" branch. TVs running this fork download
# https://raw.githubusercontent.com/killercats1/playlet/tv-updates/playlet-lib.zip at startup (see
# playlet-app BootstrapScene), so a publish reaches them on their next launch without reinstalling.
# The branch holds a single commit with the latest zip; each publish replaces it.
#
# Usage: tools/publish-tv-update.sh   (after `npm run build:lib:prod`, which writes dist/playlet-lib.zip)
set -euo pipefail
cd "$(dirname "$0")/.."

zip="dist/playlet-lib.zip"
if [ ! -f "$zip" ]; then
    echo "No $zip: run npm run build:lib:prod first" >&2
    exit 1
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
(
    cd "$work"
    git checkout -q --orphan tv-updates-publish
    git rm -rq --cached . >/dev/null 2>&1 || true
    find . -mindepth 1 -maxdepth 1 ! -name .git ! -name playlet-lib.zip.new ! -name spotify.html.new -exec rm -rf {} +
    mv playlet-lib.zip.new playlet-lib.zip
    mv spotify.html.new spotify.html
    touch .nojekyll
    cat > README.md <<README
# Playlet TV updates

The latest build of this fork's app code (playlet-lib), version ${version}, from commit ${sha}.
TVs with this fork installed download playlet-lib.zip from here every time Playlet starts, and fall
back to the copy inside the installed app when it can't be downloaded. Published by
tools/publish-tv-update.sh; each publish replaces this branch.

spotify.html is the page Spotify sends the phone back to after the Spotify sign-in (Settings > Spotify on
the TV); GitHub Pages serves it from this branch, and it sends the phone on to the TV.
README
    git add playlet-lib.zip README.md spotify.html .nojekyll
    git commit -qm "TV update ${version} (${sha})"
    git push -f origin HEAD:tv-updates
)
echo "Published ${version} to tv-updates"
