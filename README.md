## AU Comms (`ramiss_au_comms`)

A [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) mod for the DJI Goggles 3 by RichardFPV.

AU Comms connects the goggles to a DJI O4 Air Unit (Pro or standard / lite) that runs [free04](https://github.com/ramiss/free04). Mods on the goggles can then talk to mods on the air unit, over the radio link that already carries the video.

![The live card and the list of mods in order of priority, drawn with made-up values](screenshots/cover.png)

You get:

*   the air unit's CPU, memory, storage, temperature, radio delay and recording file name, live on a card,
*   which air unit it is: model, type of its gyro chip, and whether it is in low power mode,
*   the orientation of the air unit's camera, 1000 times a second, for any mod on the goggles,
*   messages both ways between your own mods on the goggles and on the air unit,
*   control over how much of the video's bandwidth all of them may use together, and which goes first.

## What you need

1.  Goggles 3 with firmware 01.00.1600 and tinkerglass.
2.  An O4 Air Unit with the free04 Core Mod. Install it over USB from the browser at [www.tinkairunit.org](https://www.tinkairunit.org/).

Without free04 on the air unit this mod waits and does nothing.

If you have an older test build called `au_communication`, remove it first. Both answer the same command, so tinkerglass refuses to install them together. Its settings do not carry over.

## Settings

More → tinkerglass → Mods → AU Comms, or the mod's page in the web app. All but **Link** apply at once.

| Setting | What it does | Default |
| --- | --- | --- |
| Link | Off: the mod does not answer the air unit. Takes effect at the next start | on |
| Live card | **Full**: all readings. **Small**: only what is sent of what is allowed, for example "116 / 288 kbps", at the bottom of the screen | Off |
| Small card position | 0 is far left, 100 far right. **Place the small card** in the menu shows it while you move it | 50 % |
| Side | left or right, for the full card | Left |
| Allowable bandwidth (%) | how much of the video's bandwidth the air unit's mods may use together, and so the most the picture can lose. 0 turns their messages off | 3 % |
| AU Stats debug | readings four times a second instead of once | off |
| Expose Camera Gyro | lets mods on the goggles read the camera's orientation. It is only sent while one of them listens, and then takes about 115 kbps | on |
| Keep Camera Gyro running | sends it all the time, so a mod gets it at once instead of within about a second | off |
| Enable during Race Mode | off: the air unit sends nothing at all in Race Mode | off |
| Speed test | one test of about 75 seconds after the air unit connects. The picture may stutter: only on the bench, never in flight. The air unit must allow it | off |

What a percentage is in kbps depends on the radio: 3 % is about 290 kbps in low power mode and up to 3200 kbps at full power.

**Low power mode is not low latency.** The gyro and all messages are fastest once the air unit transmits at full power. While it is in low power mode, the full card says that the bandwidth will increase.

### The mod's pages

*   **Mod Priority**: every mod on both ends in your order, with what it sends and needs, and a switch. Left and right move a mod. The allowable bandwidth is shared out from the top, and a line shows where it is used up.
*   **Cam Gyro Diag**: the camera's orientation, up to 20 times a second, and how old it is when a mod gets it. It can save the orientations to a file.
*   **Place the small card**: moves the small card while you see it.

### Good to know

*   **The video goes first.** When the radio gets weak, the air unit sends less, then only urgent messages.
*   **One card at a time.** tinkerglass has room for one overlay card. While the live card shows, another mod's card waits, such as the message of [Bookmark Recording](https://github.com/ramiss/tinkerglass-mod-bookmark-recording). The bookmark is still saved.
*   **The card is in the goggles' own recording**, because that records the screen.

## For mod authors

Copy [`f4/f4link.h`](f4/f4link.h) into your mod, and [`f4/au_gyro.h`](f4/au_gyro.h) if you want the gyro. In your `mod.json`:

```plaintext
"requires": { "ramiss_au_comms": ">=0.15.0 <1.0.0" }
```

```c
int fd = f4link_open("my_mod");                    /* your mod's id, the same at both ends */
f4link_send(fd, 0, 1, "hello", 5);
```

The [guide in free04](https://github.com/ramiss/free04/blob/main/docs/au-communication.md) explains messages, priorities, live data, the gyro and its missing readings, and Race Mode. [`gyro_test.c`](gyro_test.c) and [`test/api.c`](test/api.c) are complete examples.

## How it works

The mod is a preload library in `dji_glasses`. It answers one extra command (7e/04) on DJI's message bus. A command that DJI's own software already handles is left alone. The air unit asks and the goggles answer: what the goggles have to say travels in the answers.

| File | What |
| --- | --- |
| [link.c](link.c) | the library: the command, the settings, the card, the status line |
| [serve.h](serve.h), [list.h](list.h) | the local socket for other mods, and their order |
| [hud.h](hud.h), [kbps.h](kbps.h) | drawing the cards |
| [mods_ui.c](mods_ui.c), [gyro_test.c](gyro_test.c), [place.c](place.c) | the three pages |
| [f4/](f4) | the protocol, copied from free04's `device/sdk`. Change it there, then run `node tools/sync.mjs` |

## Hardware validation

| Goggles | Air unit | Status |
| --- | --- | --- |
| Goggles 3 (`zv902`), 01.00.1600 | O4 Air Unit Pro, 01.00.0800 | **Tried**, as `au_communication`: live readings, the full card, camera gyro, Race Mode, the priority list, the speed test |
| Goggles 3 (`zv902`), 01.00.1600 | O4 Air Unit (standard / lite), 01.00.0500 | **Tried**: messages both ways and live readings, also while recording, and camera gyro |

Messages between two mods of your own have run on a PC with a made-up radio only. This is alpha software. See tinkerglass' [safety notes](https://github.com/tinkerglass-org/tinkerglass/blob/main/docs/safety.md): tap Back during power-on to start without mods.

## Development

The mod builds and tests from a tinkerglass checkout, with this repository under `mods-external/`:

```plaintext
git clone https://github.com/tinkerglass-org/tinkerglass && cd tinkerglass && pnpm install
git clone https://github.com/ramiss/tinkerglass-mod-au-comms mods-external/ramiss_au_comms
pnpm tg dev build --only=ramiss_au_comms                  # needs the Android NDK (tg doctor)
pnpm exec tsx --test --import=./host/leftovers.ts "mods-external/ramiss_au_comms/test/*.test.ts"
pnpm tg dev check --dir=mods-external/ramiss_au_comms --target g3 --strict
pnpm tg dev push ramiss_au_comms --dry-run                # the review only, then
pnpm tg dev push ramiss_au_comms                          # the review again and a [y/N]: a permanent install
pnpm tg rollback                                          # back to the version installed before
pnpm tg logs -f --mod=ramiss_au_comms
pnpm tg dev pack --dir=mods-external/ramiss_au_comms
```

**With the air unit's programs.** `bash test/whole.sh <free04 checkout> <tinkerglass checkout> <work folder>` runs this mod against free04's real programs on Linux, with memory checking, over a made-up radio that loses 5 % of the messages. CI does not run this one: run it before a release, and `node tools/sync.mjs --check` too.

**Tasks (VS Code, Windows).** Terminal → Run Task:

*   **Goggles: Upload (dev push)**: this checkout's build of the mod with the working tree's platform,
*   **Goggles: Upload (Install)**: the mod's release ZIP with the platform alone,
*   **Goggles: Roll back**: back to the version installed before,
*   **Goggles: Logs**: end it with Ctrl+C, not the bin icon,
*   **Goggles: Stop adb**: for when a task was ended with the bin icon,
*   **GitHub: Publish release**: [tools/release.ps1](tools/release.ps1) checks everything, asks before it pushes `main`, waits for CI, asks before it pushes the tag, and follows the release run,
*   **TinkerGlass: Pin CI to stable**: moves CI to the latest stable tinkerglass.

The goggles tasks run [tools/goggles.ps1](tools/goggles.ps1). It checks this PC, the goggles and GitHub first, and asks Yes/No before anything changes on the goggles. Every install is permanent; Roll back is the way back.

## License

AGPL-3.0-or-later ([LICENSE](LICENSE)), like tinkerglass and free04. The cards' font is Atkinson Hyperlegible, under the SIL Open Font License 1.1 ([assets/OFL.txt](assets/OFL.txt)).
