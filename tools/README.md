# Tools

Various scripts for various purposes. Most of them are not called directly, but from an npm shortcut `npm run COMMAND`

## boot-check.js (`npm run test:boot`, `npm run test:walk`)

Runs `dist/playlet-lib.zip` in the [brs-engine](https://github.com/lvcabral/brs-engine) Roku emulator
(the `brs-node` dev dependency) behind a stand-in for playlet-app's BootstrapScene, and fails if the app
crashes or the compiled code uses a namespace function where a variable was meant (bsc does that swap
when a local variable shares a function's name, which froze 4.24.29 on TVs).

- `test:boot`: startup only, 40 s.
- `test:walk` (`--walk`): then drives the app through the emulator's ECP server like a person with a
  remote. It steers by the screen and focus the test scene prints, opens every nav bar screen, goes in,
  opens an item and backs out, then sends seeded random presses (`--presses`, `--seed` to replay one).
  A crash prints the last screens and keys before it. About 4 minutes.

`publish-tv-update.sh` runs `--walk` and refuses to publish a build that fails.

Limits: feeds and playback don't run in the emulator (Playlet's job queue starts its worker tasks
from inside a task, which brs-engine 2.7 doesn't run), so screens show without videos and nothing is
played. Where the emulator differs from a Roku in a way that would fake a crash, the test copy is
patched to act like the TV (`emulatorShims`: unset vector2d fields read as [0, 0]).

Other options: `--lib <zip>`, `--seconds <n>`, `--keep` (keep the emulator log),
`--emulator-only`, `--fake-crash` (start as if the last run crashed, to test the crash report), `--kid-lock` (Kid lock on with PIN 1234: a video started as from a phone must ask for the PIN and not open, then open once the PIN is given; the publish script runs this too), `--guest` (a fake signed-in owner; guest mode on must set the account aside and show "Leave guest mode", off must bring it back, guests must be on the guest account and not see the owner's bookmarks, New guest must clear the last guest's videos and bookmarks, and Home must switch to the guest rows (For you first) and back; run with `--walk --presses 0` so Home is built; also run by the publish script),
and `BOOT_CHECK_LOG_LEVEL=debug` for the emulator's own trace.
