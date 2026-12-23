# Playlet for PS4 (homebrew)

A YouTube client for jailbroken PS4 consoles, written from scratch in C++. It is built
on the same ideas as the Roku app: optional sign-in, our own SponsorBlock handling,
and dislike counts. It is an independent project and is not affiliated with YouTube or Google.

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
- Captions in any language the video has, or translated by YouTube into another one
  (□ menu > Captions). The choice is remembered. Size in Settings.
- Signed in: Watch later, Liked videos and your playlists on Home; Like, Dislike,
  Subscribe and Save to Watch later in the player's □ menu. R2 in a playlist plays it
  from that video on.
- Description, comments and chapters (□ menu > Description and comments). Chapters are
  marked on the progress bar; L2 / R2 jump between them.
- The "most replayed" graph above the progress bar, and an offer to jump to the most
  replayed part near the start of a video.
- Playback speed from 0.5x to 2x (□ menu > Speed, and a starting speed in Settings).
- DeArrow community titles in place of clickbait ones (Settings, off by default).
- Play queue: □ > Add to the queue on any video. Queued videos play before Up next.
- Phone remote: press the touch pad on Home (or Settings > Phone remote) and scan the
  code. The page searches, plays and queues videos, takes pasted YouTube links, and has
  the controller's buttons.
- Updates without reinstalling (from 0.3.1): at start-up the app checks for a newer
  version. "Update now" downloads the new app code to `/data/playlet-ps4/app/`, and it
  runs the next time you open Playlet, like the Roku app's updates. If a downloaded
  version doesn't reach the Home screen, the next start goes back to the installed one
  and offers the full .pkg (saved to `/data/pkg`) for that version instead.

## Controls

| Button | Browsing | Watching |
|---|---|---|
| D-pad / left stick | move | ←/→ seek 10 s, ↑ show the controls, ↓ up next |
| × | open | pause/play |
| ○ | back | back |
| □ | options for the video | undo the last skip, otherwise a menu |
| △ | search | skip the segment you were asked about, otherwise up next |
| L1 / R1 | | seek 60 s |
| L2 / R2 | | previous / next chapter |
| touch pad | phone remote | |
| OPTIONS | settings | |

## Install

1. Copy `IV0000-PLET00001_00-PLAYLETPS4000000.pkg` to a USB stick (exFAT or FAT32), or
   send it with a remote package installer.
2. On the console: **Settings → Debug Settings → Game → Package Installer**, then pick the
   file.
3. Start **Playlet** from the home screen.

## Signing in

Some videos only play for a signed-in account, and signing in also adds *Subscriptions*
and *Recommended for you* rows to the home screen.

1. Press **OPTIONS** on the home screen and choose **Sign in** under *YouTube account*.
2. On a phone or computer, open `google.com/device`, sign in to Google there and type the
   code the console shows. You never type a password on the console.
3. The console notices within a few seconds and goes back to the home screen.

To sign out, choose the same item again. The sign-in is kept in
`/data/playlet-ps4/auth.json`; deleting that file also signs you out. You can remove the
console's access at any time from your Google account's security page.

## When something goes wrong

The app writes a log to `/data/playlet-ps4/log.txt`. Fetch it with the FTP payload (for
example `ftp://<console-ip>:2121/data/playlet-ps4/log.txt`) and send it back. It records the
console's answers for the network, the video decoder and the first decoded frame.

If videos play but the picture is garbled, create an empty file named
`/data/playlet-ps4/use-garlic` and restart the app. That switches the decoder to a
different kind of memory.

## Notes

- HTTPS certificate checks are turned off, because the console's certificate list is old.
  Without sign-in the app sends nothing private. When you are signed in, the account
  token is sent to YouTube on every request, so someone who controls your network could
  in principle read it. Only sign in on a network you trust.
- Stream links carry a proof-of-origin token, which YouTube uses as a second bot check.
  Like the Roku app, the console sends its TV session ID to Playlet's support server,
  which makes the token and adds it to the links. The log says how many links got one.
  If YouTube asks for a bot check anyway, the app gets a new session and tries once more.
- Playback speed uses the console player's trick play. The sound is sped up with the
  picture, so it gets higher at faster speeds. It hasn't been tried on a console yet; if
  the player refuses, the app says so and stays at normal speed.
- The phone remote is a small web server on port 8090 of the console, on your home
  network only. Its address has a random key in it, so it only answers phones that
  scanned the code. Turn it off in Settings if you don't use it.
- DeArrow's community thumbnails are WebP images, which this app can't show, so only the
  titles change.
- YouTube sometimes limits translated captions ("Try again in a minute").
- Right-to-left captions (Arabic, Hebrew) are drawn left to right.

## Building

```
tools/setup-toolchain.sh   # OpenOrbis toolchain, clang, lld
./build.sh                 # -> build/ps4/IV0000-PLET00001_00-PLAYLETPS4000000.pkg
```

`make -f Makefile.linux` builds a Linux test harness that runs the same app code
headlessly and saves screenshots. `build/linux/core_test` checks the YouTube, SponsorBlock
and dislike code against the live services.
