# VocalRoll

A vocal editor for FL Studio on Windows. It opens instead of FL's piano roll on
its own channels, and writes its notes into the FL pattern so they show in the
playlist. FL Studio itself is not modified.

- `plugin/` – the VST3 plugin (C++, [DPF](https://github.com/DISTRHO/DPF))
- `fl/` – the FL MIDI script that opens and closes windows for it
- `installer/` – NSIS installer
- `tests/` – tests that run without FL Studio

## Building (Linux, for Windows)

Needs `g++-mingw-w64-x86-64`, `nsis`, and DPF with its submodule cloned to `DPF/`
(tested with commit `b2db699be0a10fb06690313ac5e097bfb4fe5d66`). Then: `./build.sh`

DPF is under the ISC license, see `DPF-LICENSE.txt`.
