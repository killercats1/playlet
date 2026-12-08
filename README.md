# Playlet TV updates

The latest build of this fork's app code (playlet-lib), version 3.17.25, from commit c21f354.
TVs with this fork installed download playlet-lib.zip from here every time Playlet starts, and fall
back to the copy inside the installed app when it can't be downloaded. Published by
tools/publish-tv-update.sh; each publish replaces this branch.

spotify.html is the page Spotify sends the phone back to after the Spotify sign-in (Settings > Spotify on
the TV); GitHub Pages serves it from this branch, and it sends the phone on to the TV.
