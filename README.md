# xquake

<p align="center">
  <img src="docs/images/action_hero.jpg" width="720" alt="A skirmish on Five Steps Ahead">
  <br><sub>Captured from a real Xbox at 720p.</sub>
</p>

The Quake III Arena engine on the original Xbox: [ioquake3](https://github.com/ioquake/ioq3) with
[OpenArena](https://openarena.ws)'s game and data, at up to 720p/60FPS. Ported from the ground up on
**[XODK](https://github.com/kooscode/xodk)**, the Xbox Open Development Kit.

> **Pre-release.** A beta for testing: campaign, skirmish, controller, menus, LAN play and Xbox Live.

## Try it now

Download `xquake_v0.0.1-BETA4.zip` from [Releases](https://github.com/kooscode/xquake/releases). It contains
`xquake.iso` (the game and its data), `default.xbe` (an ISO launcher) and a `README.txt`.

- **Xbox:** copy the folder to the hard disk (e.g. `F:\Games\xquake\`) and start `default.xbe`. The launcher needs a
  BIOS with a virtual disc device, such as [OXOS](https://github.com/kooscode/oxos).
- **xemu:** load `xquake.iso` with Machine > Load Disc.

720p needs the HDTV AV pack and HD modes enabled in the dashboard. Saves go to `E:\UDATA\58510001\`
(BETA2 used `51330001`: its settings and progress do not carry over).

## Controls

| | |
|---|---|
| Left stick | move (click: walk) |
| Right stick | look (click: gauntlet) |
| Right trigger | fire |
| Left trigger | zoom |
| A / B | jump / crouch |
| X | use item |
| Y, RB / LB | next / previous weapon |
| D-pad | up: gesture, left/right: weapons, down: use item |
| START | pause menu |
| BACK | scores |

- **Aim assist** slows the look over an enemy and follows them; it never snaps. Other servers can turn it off
  (`sv_aimAssist`).
- **Rumble** on firing, taking damage, hard landings and death.
- Options > Controls has look speed, stick response, dead zone, aim assist, rumble strength and a classic layout.

## LAN play

- **Host:** start a skirmish. Up to eight players including bots, so leave room for people to join.
- **Join:** MULTIPLAYER > LOCAL NETWORK lists games on the local network, or enter a host's address.
- **With PCs:** xquake uses OpenArena 0.8.8's protocol (71). To join a PC server, run it with `sv_pure 0`: xquake's
  data is converted for the Xbox and fails the pure check.

Tested: Xbox to Xbox, and Xbox joining an OpenArena 0.8.8 dedicated server on Linux. Not tested: a PC joining a
console's game.

## Xbox Live

MULTIPLAYER > XBOX LIVE signs in with an account stored on the console, on [XODK](https://github.com/kooscode/xodk)'s
Xbox Live. It needs a compatible Xbox Live service; the console's DNS setting selects it, and XODK Dash can switch it.

- **Sign in** lists the console's accounts, each with its service's domain. Accounts of the service the console is set
  to come first; the others are shown but cannot sign in.
- **Quick match** joins the best game found; **Find a game** lists them with map, players and ping.
- **Host a game** starts a skirmish others can find. The game's upload rate follows the connection's measured limit.
- **Friends**, in the Live and pause menus, shows who is online and what they play. Join a friend's game (from inside
  a game too), invite friends (offline ones too), answer invitations and requests, add a friend by gamertag, or
  remove one.
- **Messages:** an inbox, chats, and a message to several friends at once. Messages, invitations and requests show as
  a notice over any game.
- **Automatic sign-in** can be turned on for one account of each service (X in the account list), if it has no pass
  code.
- Your gamertag is your player name while signed in.

Tested: two consoles on one network and two on different networks, hosting, joining, quick match and invitations.
Not tested: pass-codes, friend requests and messages on a real account. No voice or leaderboards.

Capture the Flag's largest map (`ctf_compromise`) is hidden on 64 MB consoles: it does not fit yet.

## Screenshots

<table>
<tr>
<td width="50%"><img src="docs/images/menu_main.jpg" alt="Main menu" width="450"><br><sub>Main menu</sub></td>
<td width="50%"><img src="docs/images/menu_campaign.jpg" alt="Campaign" width="450"><br><sub>Campaign</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/images/menu_skirmish.jpg" alt="Skirmish" width="450"><br><sub>Skirmish</sub></td>
<td width="50%"><img src="docs/images/menu_options.jpg" alt="Options" width="450"><br><sub>Options</sub></td>
</tr>
<tr>
<td width="50%"><img src="docs/images/action_1.jpg" alt="In game" width="450"></td>
<td width="50%"><img src="docs/images/action_2.jpg" alt="In game" width="450"></td>
</tr>
<tr>
<td width="50%"><img src="docs/images/action_3.jpg" alt="In game" width="450"></td>
<td width="50%"><img src="docs/images/action_4.jpg" alt="In game" width="450"></td>
</tr>
</table>

<sub>All captured from an Xbox 1.6: a four-bot skirmish on Five Steps Ahead.</sub>

## Features

<a href="https://github.com/kooscode/xodk"><img src="docs/images/made_with_xodk.svg" width="200" align="right" alt="Made with XODK"></a>

- **Game:** OpenArena's campaign (seven tiers, five skill levels) and skirmish in every game type with up to seven
  bots, tuned for playing with a controller: slightly slower, the upper skill levels a step easier, the lowest two
  weaker (`g_botSpeed`, `g_botSkillDrop`).
- **Menus:** rebuilt for a controller on XODK UI, with an on-screen keyboard.
- **Video:** 1280 x 720. 50 to 60 fps with three or four bots on small maps, 25 to 40 with seven bots on large ones.
- **Renderer:** ioquake3's OpenGL 1 renderer on XODK's OpenGL 1.5, extended for the NV2A: bump-mapped walls in one
  register combiner pass, per-pixel dynamic lights, specular and rim-lit models, bloom.
- **Sound:** ADPCM effects on the APU's hardware voices, Ogg Vorbis music, selectable per game.
- **Memory:** fits in 64 MB. Textures are compressed to DXT at build time.
- **Network:** LAN play over XODK's sockets, compatible with OpenArena 0.8.8, and Xbox Live play over XODK's Live:
  sign-in, matchmaking, friends, invitations and messages.

## Building

```sh
git clone https://github.com/kooscode/xquake
cd xquake
make assets disc
```

Needs:

- **XODK v0.1.16.** The first build downloads it into `third_party/xodk_sdk` and verifies its SHA-256. Use
  `make XODK_ZIP=FILE` for a local copy, or set `XODK_SDK` to another SDK.
- **OpenArena 0.8.8's `baseoa` folder** from [openarena.ws](https://openarena.ws), in `third_party/openarena/baseoa`
  or wherever `OA_DATA` points. Not included in this repository.
- **python3 with Pillow.**

`OA_DATA` and `XODK_SDK` can be set in a `local.mk` beside the Makefile.

| Command | Output |
|---|---|
| `make` | `build/xbox/default.xbe` |
| `make assets` | game data converted for the console, in `build/assets/` |
| `make disc` | the XBE and data in `build/xbox/` |
| `make iso` | `build/xquake/xquake.iso` and the ISO launcher |
| `make bench` | `build/bench.iso`, an unattended benchmark |

## Source layout

| Folder | Contents |
|---|---|
| `code/qcommon`, `code/server`, `code/botlib` | ioquake3's engine, server and bots; `net_ip.c` on XODK's sockets |
| `code/client` | client; `cl_pad.c` controller look and aim assist, `snd_apu.c` APU sound |
| `code/renderergl1` | renderer; `tr_nv2a.c` the NV2A-specific code |
| `code/sdl`, `code/sys` | window, input and system layer (`sys_xodk.c`) |
| `code/xui` | menus (C++, XODK UI); `xui_live.cpp` Xbox Live |
| `code/openarena` | OpenArena 0.8.8's game and cgame, compiled in as native code |
| `misc/xodk` | asset conversion (`make_assets.py`), benchmark, logo |

## How it was made

Ported with [Claude Code](https://claude.com/claude-code) and tested on real consoles throughout: each build was
deployed, run, logged, screenshotted and profiled over the network with XODK's tools.

<a href="https://github.com/kooscode/oxos"><img src="docs/images/oxos_boot.jpg" width="200" align="right" alt="OXOS"></a>

Console testing ran on [OXOS](https://github.com/kooscode/oxos), the open-source Xbox kernel, which provides the
debugger, serial output and FTP that the tooling uses.

## Credits and license

GPL-2.0 ([`COPYING.txt`](COPYING.txt)).

- **Quake III Arena** engine: id Software ([`docs/id-readme.txt`](docs/id-readme.txt)).
- **[ioquake3](https://ioquake3.org)**: the ioquake3 project and contributors.
- **[OpenArena](https://openarena.ws)**: the OpenArena team, for the game code
  ([github.com/OpenArena/gamecode](https://github.com/OpenArena/gamecode)) and data (not in this repository).
- **[XODK](https://github.com/kooscode/xodk)** and **[OXOS](https://github.com/kooscode/oxos)**.

xquake is not affiliated with id Software, ZeniMax, ioquake3 or OpenArena.
