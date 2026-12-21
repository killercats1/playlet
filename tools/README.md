# Tools

Various scripts for various purposes. Most of them are not called directly, but from an npm shortcut `npm run COMMAND`

## boot-check.js (`npm run test:boot`)

Boots `dist/playlet-lib.zip` in the [brs-engine](https://github.com/lvcabral/brs-engine) Roku emulator
(the `brs-node` dev dependency) behind a stand-in for playlet-app's BootstrapScene, and fails if the app
crashes while starting or the compiled code uses a namespace function where a variable was meant (bsc
does that swap when a local variable shares a function's name, which froze 4.24.29 on TVs).
`publish-tv-update.sh` runs it and refuses to publish a build that fails. Options: `--lib <zip>`,
`--seconds <n>` (default 40), `--keep` (keep the emulator log), `--emulator-only`.
