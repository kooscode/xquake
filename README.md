# xquake

<p align="center">
  <img src="docs/images/action_hero.jpg" width="720" alt="A rocket bursting by a teleporter in a skirmish on Five Steps Ahead">
  <br><sub>A skirmish on Five Steps Ahead at 720p, captured from a real Xbox.</sub>
</p>

The Quake III Arena engine on the original Xbox: [ioquake3](https://github.com/ioquake/ioq3) with
[OpenArena](https://openarena.ws)'s game and data, at 1280 x 720 and up to 60 frames a second, drawn with the NV2A's
own hardware and played with a controller. Ported from the ground up on **[XODK](https://github.com/kooscode/xodk)**,
the Xbox Open Development Kit.

> **Pre-release.** This beta is for testing the game: the campaign and skirmishes against bots, the controller, the
> menus and games on the local network, between consoles and with OpenArena 0.8.8 on a PC. Games over the internet
> have not been tried.

## Try it now

Download `xquake_v0.0.1-BETA2.zip` from [Releases](https://github.com/kooscode/xquake/releases). It holds an `xquake`
folder with the game as a disc image (`xquake.iso`, its data included), the ISO launcher (`default.xbe`, which is not
the game itself) and a `README.txt`.

- **xemu:** load `xquake.iso` with Machine > Load Disc; the launcher is not needed. For 720p, set the AV pack to HDTV
  and turn the HD modes on in the dashboard.
- **Xbox:** copy the whole folder to the hard disk (e.g. `F:\Games\xquake\`) and start `default.xbe` from your
  dashboard: the launcher mounts the ISO beside it as the DVD drive, through the BIOS's virtual disc device as
  [OXOS](https://github.com/kooscode/oxos) has, and starts the game. 720p needs the HDTV AV pack and the dashboard's HD
  settings.

Settings and the campaign's progress are saved to the dashboard's saves folder (`E:\UDATA\51330001\`).

### The controller

| | |
|---|---|
| Left stick | move (press it in: walk) |
| Right stick | look and aim (press it in: gauntlet) |
| Right trigger | fire |
| Left trigger | zoom |
| A / B | jump / crouch |
| X | use the item you carry |
| Y, right shoulder / left shoulder | next / previous weapon |
| D-pad | up: gesture, left and right: previous and next weapon, down: use the item |
| START | the pause menu |
| BACK | the scores |

Aim assist slows the look over an enemy and follows them while you move or aim; it never snaps. It is on in games on
the console itself and only on another server that allows it (`sv_aimAssist`). Options > Controls sets it, the look's
speeds and curve, the dead zone and a classic button layout.

The controller rumbles with each weapon's kick as it fires (a light tick for the machine gun, a heavy thump for the
rocket launcher, a sharp kick for the railgun, a steady buzz while the lightning gun fires), when you are hit (harder
the more it took), on hard landings and when you die; never in the menus. Options > Controls sets its strength.

### Playing on the local network

- **Host:** start a skirmish. It is open to the local network: up to eight players, your bots counted, so leave room
  for the people who join. Your game shows up as "*name*'S XQUAKE".
- **Join:** MULTIPLAYER lists the games on the local network, with their arena, players and ping. Pick one, or enter
  a host's address under JOIN A GAME AT AN ADDRESS.
- **With PCs:** xquake speaks OpenArena 0.8.8's protocol (71). A console joins an OpenArena 0.8.8 server on a PC when
  the server runs with `sv_pure 0`, since xquake's data is converted for the Xbox and fails a pure server's file check.
  OpenArena 0.8.8 on a PC can join a console's game, which is never pure.

Tested on real hardware: an Xbox 1.6 joined an Xbox 1.4's skirmish, and the 1.6 joined OpenArena 0.8.8's dedicated
server on a Linux PC, at 60 frames a second. A PC joining a console's game has not been tried yet.

## The menus

The game opens with a short intro, once at each start: sparks forge MADE WITH XODK in hot metal, which overheats and
bursts in a flash, its embers sinking over the main menu (any button skips it).

<table>
<tr>
<td width="50%"><img src="docs/images/menu_main.jpg" alt="The main menu: the xquake logo over two riveted iron frames, the menu at the left, the player and the arena at the right" width="450"><br><sub>The main menu</sub></td>
<td width="50%"><img src="docs/images/menu_campaign.jpg" alt="The campaign: tiers of four arenas with their levelshots, opponents and best finish" width="450"><br><sub>The campaign: tiers of arenas against OpenArena's bots</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/images/menu_skirmish.jpg" alt="The skirmish screen: game type, arena, bots, skill and limits beside the arena's levelshot" width="450"><br><sub>A skirmish of your own: up to seven bots</sub></td>
<td width="50%"><img src="docs/images/menu_options.jpg" alt="The options: controls, game, video and sound in tabs" width="450"><br><sub>Options made for a controller</sub></td>
</tr>
</table>

OpenArena's mouse menus are replaced with console menus built on XODK UI, XODK's widgets, in a theme of riveted iron
and fire: the selected item burns with OpenArena's own lava, embers and smoke rise over the arenas' levelshots, and the
lettering is OpenArena's. The menus draw in 32-bit colour and the game in 16-bit; the screen switches between them as a
game starts and ends. Text is typed on XODK's on-screen keyboard.

## In the game

<table>
<tr>
<td width="50%"><img src="docs/images/action_1.jpg" alt="The lightning gun's beam on a bot, and a frag" width="450"><br><sub>A frag with the lightning gun</sub></td>
<td width="50%"><img src="docs/images/action_2.jpg" alt="Sarge in the air over a dark floor" width="450"><br><sub>Sarge, in the air</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/images/action_3.jpg" alt="Andriy charging in a red hall" width="450"><br><sub>Andriy charging in</sub></td>
<td width="50%"><img src="docs/images/action_4.jpg" alt="A hit on Ghost by a blue wall" width="450"><br><sub>A hit on Ghost</sub></td>
</tr>
</table>

- **The campaign:** OpenArena's tiers of arenas, unlocked one after another, at five skills, with the awards and the
  place after each arena.
- **Skirmish:** any of OpenArena's game types on the arenas made for it, with up to seven bots, picked so that each
  shows in its own model.
- **Music:** each arena's own track, a random one, or one of your choosing for every game.

<sub>The screenshots were captured from a real Xbox (a 1.6) through its debugger, in a skirmish with four bots on
Five Steps Ahead. With three or four bots on OpenArena's smaller maps the game runs at 50 to 60 frames a second; seven
bots on its larger maps take it to 25 to 40.</sub>

## Made on XODK

<a href="https://github.com/kooscode/xodk"><img src="docs/images/made_with_xodk.svg" width="240" align="right" alt="Made with XODK"></a>

ioquake3 is a PC engine written for OpenGL drivers that do whatever is asked of them. The port runs it on the NV2A
through [XODK](https://github.com/kooscode/xodk)'s OpenGL 1.5, and uses what the NV2A has on top of it:

- **720p:** 1280 x 720 in 16-bit colour with the GPU's dithering, the scene drawn straight into the window's back
  buffer and read back from there for the bloom, triple buffered.
- **The NV2A's own pixel pipeline:** every lightmapped wall bump-mapped in one register combiner pass (normal maps made
  from the textures at load time, lit by the map's light grid), a shader's stages merged into one pass where the
  combiners can do them, dynamic lights per pixel through a normalization cube map and scissored to their reach,
  models lit with specular and rim light by ARB vertex programs, bloom and a vignette.
- **Fewer draws:** lightmaps packed onto wide pages, the world from a static vertex buffer with 16-bit indices, the
  status bar's digits from one texture. The CPU, not the GPU, is what a frame waits for, so draws were what mattered.
- **The APU:** sound effects on its hardware voices; the music in Ogg Vorbis.
- **Memory:** 64 MB for the game, its data and the screen: textures compressed to DXT at build time, models read
  straight into place, player models at their full level of detail only, so seven bots fit in their own models.
- **XODK UI:** the menus, the on-screen keyboard and the controller's hints.

## Building

```sh
git clone https://github.com/kooscode/xquake
cd xquake
make assets disc
```

Plain GNU make against the [XODK](https://github.com/kooscode/xodk) SDK. It needs:

- **The SDK:** XODK v0.1.15-BETA3, which the first build downloads into `third_party/xodk_sdk` and checks against its
  SHA-256 (`make XODK_ZIP=FILE` uses a copy you have; `XODK_SDK` points at another SDK).
- **The game data:** OpenArena 0.8.8's `baseoa` folder (from [openarena.ws](https://openarena.ws)), in
  `third_party/openarena/baseoa` or wherever `OA_DATA` says. It is not part of this repository.
- python3 with Pillow, for the data's conversion.

Set `OA_DATA` (and `XODK_SDK`, if you need it) in a `local.mk` beside the Makefile (not in git) to keep them out of the command line.

| Command | What it does |
|---|---|
| `make` | `build/xbox/default.xbe` |
| `make assets` | the game data made ready for the console in `build/assets/` (every picture compressed to DXT, the menus' extra pictures) |
| `make disc` | the XBE and that data in `build/xbox/` |
| `make iso` | `build/xquake/xquake.iso`: the disc image, data included, beside the SDK's ISO launcher |
| `make bench` | `build/bench.iso`: an unattended benchmark that prints frame rates and timings to the debug output |

## Source layout

| Folder | What |
|---|---|
| `code/qcommon`, `code/server`, `code/botlib` | ioquake3's engine, server and bots |
| `code/client` | the client; `cl_pad.c` the controller's look and aim assist, `snd_apu.c` sound on the APU |
| `code/renderergl1` | ioquake3's OpenGL 1 renderer; `tr_nv2a.c` the NV2A's combiners, vertex programs, bloom and draws |
| `code/sdl`, `code/sys` | the window, the controller and the console's system layer (`sys_xodk.c`, `con_xodk.c`, `net_xodk.c`) |
| `code/xui` | the console's menus on XODK UI (C++) |
| `code/openarena` | OpenArena 0.8.8's game and cgame, compiled into the XBE as native code |
| `misc/xodk` | the data's conversion (`make_assets.py`), the benchmark, the logo |

## How it was made

xquake was ported by [Claude Code](https://claude.com/claude-code), working with a person who played every build on a
TV. Every change that mattered ran on a real Xbox: a runner put each build on the console, started it, read its debug
output and took screenshots through its debugger, while XODK's profiler showed where each frame's time went. Frame
rates on the console started near 30 at 720p and reached 50 to 60 with four bots; what the console showed that an
emulator would not (dithering, depth culling, memory) was found the same way.

**It made XODK better.** The port asked for and got XODK features every title now has: OpenGL's per-draw costs cut,
the window's back buffer as a texture, XODK UI's surface drawer, bitmap fonts and compressed textures for the canvas,
the APU's output level, and a performance guide with the port's measurements in it.

<a href="https://github.com/kooscode/oxos"><img src="docs/images/oxos_boot.jpg" width="240" align="right"
    alt="The OXOS boot screen"></a>

$\color{#39FF14}\textbf{Made possible by OXOS.}$ None of the console testing would exist without
[OXOS](https://github.com/kooscode/oxos), the open-source Xbox kernel: its serial output carried every frame rate and
every error to the PC, its debugger the screenshots and the profiler's samples, its dashboard's FTP server each build.
Thank you, OXOS!

## Credits and license

xquake is GPL-2.0 ([`COPYING.txt`](COPYING.txt)), as the code it is made from.

- **Quake III Arena**'s engine: id Software (released under the GPL-2.0; [`docs/id-readme.txt`](docs/id-readme.txt)).
- **[ioquake3](https://ioquake3.org)**: the ioquake3 project and its contributors, whose engine this is
  ([github.com/ioquake/ioq3](https://github.com/ioquake/ioq3)).
- **[OpenArena](https://openarena.ws)**: the OpenArena team, for the game code (0.8.8, GPL-2.0,
  [github.com/OpenArena/gamecode](https://github.com/OpenArena/gamecode)) and the game's data, maps, models, sounds,
  music and fonts (GPL-2.0 and others; not in this repository).
- Built with **[XODK](https://github.com/kooscode/xodk)** (its OpenGL, SDL3, APU, UI and runtime); tested on the
  **[OXOS](https://github.com/kooscode/oxos)** kernel.
- The xquake logo: the project's own.

xquake is not affiliated with id Software, ZeniMax or the ioquake3 or OpenArena projects.
