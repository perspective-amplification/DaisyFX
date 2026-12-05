# webdfu (vendored)

`dfu.js` and `dfuse.js` from [devanlai/webdfu](https://github.com/devanlai/webdfu), commit `56d5d1d961587aca381a1ce97acbc8ff5d807acd` (gh-pages, 26 June 2021). ISC licence: see `LICENSE`.

One change from upstream, in `dfuse.js`: the error thrown when a DfuSe command reports a failure status used an undefined variable (`commandName`); it now uses `commandNames[command]`.

Do not change these files otherwise. Firmware-update logic for DaisyFX lives in `../../dfu-update.js`.
