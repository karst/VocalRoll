# VocalRoll

A vocal editor for FL Studio on Windows. It opens instead of FL's piano roll on
its own channels, and writes its notes into the FL pattern so they show in the
playlist. FL Studio itself is not modified.

- `plugin/` – the VST3 plugin (C++, [DPF](https://github.com/DISTRHO/DPF))
- `fl/` – the FL MIDI script that opens and closes windows for it
- `installer/` – NSIS installer
- `loader/` – the small file FL loads; it starts the newest installed version, so
  updates don't need FL to close
- `tests/` – tests that run without FL Studio

It sings with UTAU voicebanks (Japanese CV and VCV, as a folder or ZIP), opens `.ust`, `.vsqx` and
`.vpr` songs, and saves patterns as `.ust` or Vocaloid 3 `.vsqx`. Vocaloid's own
voices only work in Yamaha's software.

## Building (Linux, for Windows)

Needs `g++-mingw-w64-x86-64`, `nsis`, and DPF with its submodule cloned to `DPF/`
(tested with commit `b2db699be0a10fb06690313ac5e097bfb4fe5d66`). Then: `./build.sh`

To release: raise the version in `plugin/Version.h`, push, then choose **Actions >
Release > Run workflow** on GitHub. Every VocalRoll then offers the update.

## License

VocalRoll is under the MIT license, see `LICENSE`. DPF, which it is built with, is
under the ISC license, see `third-party/DPF.txt`.
