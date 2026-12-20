# Playlet for PS4 (homebrew)

A YouTube client for jailbroken PS4 consoles, written from scratch in C++. It is built
on the same ideas as the Roku app: no sign-in, our own SponsorBlock handling, and
dislike counts. It is an independent project and is not affiliated with YouTube or Google.

## Features

- Home rows (history, music, gaming, live, news, sports, tech, podcasts, comedy), search
  with the system keyboard, channel uploads, related videos, and autoplay of the next video.
- SponsorBlock built in. For each category you choose *Skip automatically*, *Ask me* or
  *Don't skip* in Settings. Segments are coloured on the progress bar, a skip can be undone
  with □, and the highlight can be jumped to.
- Dislike counts from Return YouTube Dislike.
- History and resume points are saved to `/data/playlet-ps4/`.
- Quality: 360p (most reliable), or 720p/1080p (experimental, uses separate video and
  audio streams).

## Controls

| Button | Browsing | Watching |
|---|---|---|
| D-pad / left stick | move | ←/→ seek 10 s, ↑ show the controls, ↓ up next |
| × | open | pause/play |
| ○ | back | back |
| □ | options for the video | undo the last skip, otherwise a menu |
| △ | search | skip the segment you were asked about, otherwise up next |
| L1 / R1 | | seek 60 s |
| OPTIONS | settings | |

## Install

1. Copy `IV0000-PLET00001_00-PLAYLETPS4000000.pkg` to a USB stick (exFAT or FAT32), or
   send it with a remote package installer.
2. On the console: **Settings → Debug Settings → Game → Package Installer**, then pick the
   file.
3. Start **Playlet** from the home screen.

## When something goes wrong

The app writes a log to `/data/playlet-ps4/log.txt`. Fetch it with the FTP payload (for
example `ftp://<console-ip>:2121/data/playlet-ps4/log.txt`) and send it back. It records the
console's answers for the network, the video decoder and the first decoded frame.

If videos play but the picture is garbled, create an empty file named
`/data/playlet-ps4/use-garlic` and restart the app. That switches the decoder to a
different kind of memory.

## Notes

- HTTPS certificate checks are turned off, because the console's certificate list is old.
  The app sends no passwords or account tokens.
- There is no sign-in, so there are no subscriptions or personal recommendations yet.

## Building

```
tools/setup-toolchain.sh   # OpenOrbis toolchain, clang, lld
./build.sh                 # -> build/ps4/IV0000-PLET00001_00-PLAYLETPS4000000.pkg
```

`make -f Makefile.linux` builds a Linux test harness that runs the same app code
headlessly and saves screenshots. `build/linux/core_test` checks the YouTube, SponsorBlock
and dislike code against the live services.
