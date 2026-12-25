# Playlet TV updates

The latest build of this fork's app code (playlet-lib), version 4.27.31, from commit 4c3cbc3.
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
