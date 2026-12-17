# KrKr2 Emulator

<p align="center">
  <img src="branding/krkr.png" width="224" alt="KrKr2"><br>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/linux.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/linux.yml?branch=main&label=linux&logo=linux&logoColor=white" alt="Linux CI"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/windows.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/windows.yml?branch=main&label=windows" alt="Windows CI"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/macos.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/macos.yml?branch=main&label=macos&logo=apple&logoColor=white" alt="macOS CI"></a>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/android.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/android.yml?branch=main&label=android&logo=android&logoColor=white" alt="Android CI"></a>
</p>

A cross-platform runtime for games made with the **KiriKiri** engine (T Visual Presenter).
Current builds use SDL3 with software presentation.

**语言 / Language**: [中文](README_CN.md) | English

## Platforms

| Platform | Architecture | Host |
|---|---|---|
| Windows | x86_64 | SDL3 |
| Linux | x86_64 | SDL3 |
| macOS | arm64 | SDL3 |
| Android | arm64-v8a, x86_64 | SDL3 with a Material 3 launcher |

## Run a game

```sh
krkr2 --game /path/to/game
krkr2 --help
krkr2 --list-settings
```

## Development

- Build, test and style: [CONTRIBUTING.md](CONTRIBUTING.md)
- Architecture and subsystem guides (Chinese): [docs/README.md](docs/README.md)

## License

KrKr2's own code is released under the MIT License; see [LICENSE](LICENSE).

KrKr2 is an independent runtime derived from the KiriKiri / KiriKiri Z (krkrz)
ecosystem. Files originating from or adapted from those upstream projects remain
under their original BSD-style license and copyright notices, preserved in
[licenses/krkrz.txt](licenses/krkrz.txt). Ported plugins and third-party
components keep their own licenses, listed in [licenses/](licenses/) and in the
corresponding source-file headers (for example OpenCV-derived image operations,
PVRTCDecoder and xxHash).

Build and runtime dependencies such as SDL3, FreeType and FFmpeg are not covered
by the MIT License; their notices are distributed under
`third-party-licenses/` in release packages. Release packages contain
[LICENSE](LICENSE), the [licenses](licenses/) directory and those dependency
notices. Game content is not included and must be obtained legally by the user.
