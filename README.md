# Chaos Theory for Mac

An unofficial native port of [Conspiracy](https://github.com/ConspiracyHu)'s 2006 64K intro to Apple silicon. One file of 50,528 bytes holds the whole show: 4 minutes 9 seconds of Metal graphics, the original soundtrack played by its own synthesizer, and a launcher.

![Nine scenes from the show](docs/show.jpg)

## Download

You need a Mac with Apple silicon. It is built for macOS 13 or later, but has only been tested on macOS 27.

| Download | What it is |
| --- | --- |
| [chaos-theory-1.0.zip](https://github.com/kanin-design/chaos-theory-64k/releases/download/v1.0/chaos-theory-1.0.zip) | The 64K program with a readme and the licenses |
| [Chaos-Theory-1.0-app.zip](https://github.com/kanin-design/chaos-theory-64k/releases/download/v1.0/Chaos-Theory-1.0-app.zip) | The same show as a Mac app, not packed to 64K |

macOS blocks both the first time, because they are not notarized. Click Done, then open System Settings, Privacy & Security, and click Open Anyway.

Or fetch and run the program in Terminal, which macOS does not block:

```sh
curl -LO https://github.com/kanin-design/chaos-theory-64k/releases/latest/download/chaos-theory
chmod +x chaos-theory
./chaos-theory
```

The program unpacks its player into a private folder in `/tmp`, runs it from there and removes it when you quit. The app runs the player directly. Neither uses the network.

## Launcher

![The launcher](docs/launcher.jpg)

Click a scene to start from it.

| Key | Launcher | Show |
| --- | --- | --- |
| Return | Start | |
| Space | Start | Pause |
| ← → | Choose a scene | Skip 5 seconds |
| F | Full screen or window | Full screen or window |
| M | Sound | Sound |
| C | FPS counter | FPS counter |
| R | | Restart |
| Esc | Quit | Back to the launcher |
| Q | Quit | Quit |

The program also takes options:

| Option | Effect |
| --- | --- |
| `--play` | Skip the launcher |
| `--start 45` | Skip the launcher and start at 45 seconds |
| `--lines 1440` | Resolution: 720, 1080, 1440 or 2160 |
| `--window` | Play in a window |
| `--mute` | No sound |
| `--no-fps` | No FPS counter |
| `--license` | Print the license |

The FPS counter shows frames that reached the display, mean GPU time per frame and the resolution. macOS lowers the GPU clock when there is time to spare, so GPU time reads higher at 60 fps than at full load.

## Build

You need Xcode and Python 3. There is nothing else to install.

```sh
python3 build.py
```

This writes `chaos-theory`. The build converts the original project and music files to compact data, compiles the player, and packs it with a bit predictor and an arithmetic coder. It then signs the file and checks that it unpacks to the exact same player.

| Folder | Contents |
| --- | --- |
| `app/` | Window, launcher, audio output, Metal renderer, text |
| `scene/` | Textures, models, worlds and timeline |
| `shaders/` | The Metal shaders |
| `sound/` | The synthesizer and its GSM sample decoder |
| `original/` | Conspiracy's project (`ct.min`) and music (`music.mvm`), unchanged |
| `tools/` | Data converters and the packer |
| `tests/` | Checks against recorded results |

`python3 tools/release.py 1.0` then packs the downloads into `build/release-1.0`.

## Test

```sh
python3 tests/check_sources.py              # data, textures, models, scenes and sound
python3 tests/verify.py --gpu               # the finished file: signature, size, sound and 261 frames
python3 tests/probe.py Launcher shots       # every control, without a window; writes stills to shots/
python3 tests/probe.py Profile 1920 200     # GPU time per frame at 1080p
```

The expected frames and sound were recorded on one Mac. Another GPU or macOS version may round differently and fail the comparison with no visible or audible difference.

## Differences from the original

- A launcher, and the show returns to it at the end.
- 1080p by default, up to 4K.
- Motion is computed for the exact time of each frame, not in steps of 10 ms.
- The code is lightly optimized for size and speed.

It could be packed smaller. I left it at 50,528 bytes to avoid more unpacking at start, which now takes about 0.2 seconds.

## Credits and license

Chaos Theory was made by Conspiracy, who are not involved in this port. The original files come from their [2012 source pack](https://github.com/ConspiracyHu/2012SourcePack/tree/e878e3a2ecece26931ad23416d4f856fd5d33540/ChaosTheory).

The port is under the same [license](license.txt) as the source pack: keep the copyright notice, and keep it free of charge. The exception is the [GSM decoder](sound/GSM.cpp), adapted from FFmpeg code by Reimar Döffinger, which is under the [LGPL 2.1 or later](sound/COPYING.LGPLv2.1).
