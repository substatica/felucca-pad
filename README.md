# felucca-pad

A fork of [Felucca](https://github.com/hugelton/Felucca) 1.8.5 by Leo Kuroshita, Hügelton Instruments, in which an M-VAVE SMC-PAD Pocket is the
FM-1's pads. The Pocket needs the [Pocket Pad FM-1](https://github.com/substatica/pocket-pad-fm1) firmware (it is the USB host) and a USB-C cable to the FM-1. GPL-3.0-only, as Felucca.
It is not made or supported by the authors of Felucca. Everything else is Felucca's, and so is the rest of this page.

- **The DRUM grid open** (SEQ > STEP or DETAIL on a DRUM track): a pad plays its drum and selects that drum's lane, as the
  lane keys (black keys) do; the FM-1's white keys set the steps. The selected lane's pads are brighter.
- **Everywhere** the pads play the selected track, with velocity and pressure (the track's aftertouch). On a DRUM track they are the kit,
  with the notes set on the Pocket (as made: 36..51). On other tracks they are the notes of the track's scale (SCL) from its ROOT up, at C3 with
  the octave at 0; the roots are brighter. Notes that sound, from the pads, the keys or the pattern, are white. Live recording (REC)
  takes the pads as it takes the keys.
- The Pocket's own preset menu is off while it is attached to the FM-1.

**Install:** the **[felucca-pad install page](https://substatica.github.io/felucca-pad/)**, in Chrome or Edge. Felucca's web installer
below installs Felucca itself, not this fork. Or download the `.fwsc` file (such as `felucca-1.8.5-pad1.fwsc`)
from the [latest release](https://github.com/substatica/felucca-pad/releases/latest) and install it with `python3 tools/fm1_install.py felucca-1.8.5-pad1.fwsc` (needs
`pip3 install mido python-rtmidi`), or build it yourself ([BUILDING.md](BUILDING.md)). Installing firmware is at your own
risk; back up your projects and presets first. To go back, install Felucca or the official firmware as usual.

The code is meant as an example for other FM-1 firmwares, and is commented throughout. Start with `firmware/src/pocket.c`:
its head explains the protocol and lists every place it hooks into Felucca. Each hook is marked `felucca-pad` in the
upstream files. `pocket_pads.c` is the audio-interrupt half, which plays the pads, and `pocket_in.c` is what the two
halves share. The test is `tests/pocket_test.c`.

The install page is Felucca's, renamed (`web/index_pkg.html`, marked `felucca-pad`), on the `gh-pages` branch. After a release build
(`tools/build.py --release X.Y.Z-padN`): `python3 web/make_site.py build/felucca-X.Y.Z-padN.fwsc X.Y.Z-padN <dir>`, then commit
`<dir>` (with an empty `.nojekyll`) as the whole of `gh-pages`.

---

# Felucca

[![License: GPL-3.0-only](https://img.shields.io/badge/license-GPL--3.0--only-blue.svg)](LICENSE)

> Felucca is not actively maintained. I'm now developing [Fune](https://github.com/hugelton/Fune).

Felucca is open-source custom synthesizer firmware for the **M-VAVE FM-1**.

The FM-1 is the only supported hardware target. This project does not provide, maintain, or accept requests for ports to other devices or software platforms.

## Install

**Stable release: 1.8.5.** Connect your FM-1 by USB and use the [web installer](https://hugelton.github.io/Felucca/) in Chrome or Edge. The installer offers a way back to the official V15 or V16 firmware. Back up your projects and presets before changing firmware.

**Newer FM-1 flash.** Some newer FM-1 units use UC25HQ80 flash (JEDEC ID `0xB36014`). 1.8.2 and later recognise it. On such a unit, 1.8.1 and earlier cannot start an update; see the [1.8.2 release notes](https://github.com/hugelton/Felucca/releases/tag/v1.8.2) for the way back through the official V15.

## Project resources

- [Web installer](https://hugelton.github.io/Felucca/)
- [Web editor](https://hugelton.github.io/Felucca/webapp/editor/) ([source](https://github.com/hugelton/Felucca-WebApp))
- [Try it in your browser](https://hugelton.github.io/Felucca/webapp/try/): a demo of the firmware, no FM-1 needed
- [Manual and release notes](https://github.com/hugelton/Felucca/wiki/Home)
- [Building from source](BUILDING.md)
- [Issue tracker](https://github.com/hugelton/Felucca/issues)

The firmware uses [Felucca-Engines](https://github.com/hugelton/Felucca-Engines) (MIT) for its built-in sound engines and [felucca-bsp](https://github.com/hugelton/felucca-bsp) (MPL-2.0) for the FM-1 hardware layer. Neither repository implies support for Felucca on other hardware.

## Development and support

Felucca focuses on the FM-1. Third-party modifications and ports are independent projects and are not tested or supported here. Contributions are considered at the maintainer's discretion; no development schedule or ongoing support is promised.

Earlier ports to other platforms (a desktop with SDL2, a libretro core, PortMaster, the M5Stack CoreS3) are kept for research on the [research/platforms](https://github.com/hugelton/Felucca/tree/research/platforms) branch. They come with no guarantee or support; fork the repository to use them.

Felucca is developed with the assistance of AI coding agents (code, tests, documentation, translation, maintenance). Design, features, sounds and direction are the maintainer's or the community's; no generative AI is used for music, icons or artwork. See [On AI-Assisted Development and Responsibility](https://github.com/hugelton/Felucca/discussions/166).

## Credits and licence

Felucca is free software under [GPL-3.0-only](LICENSE); the Hügelton Sample Pack is CC0 1.0. The engines and hardware layer retain their own licences. See [CREDITS.md](CREDITS.md) and [LICENSING.md](LICENSING.md).

M-VAVE and FM-1 are trademarks of their respective owners. Felucca is not affiliated with, endorsed by or supported by M-VAVE.

Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
