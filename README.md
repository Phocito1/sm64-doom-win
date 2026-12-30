# Coin Operated for Windows

A first-person shooter that runs inside **Super Mario 64**, on an unmodified US game. Nothing is patched: the whole game comes in through the controller ports, with a bug that lets controller input run as a program. This is the version for Windows, one program to start and play.

**All you need is your own copy of Super Mario 64, the US version, as a ROM file.** It is not included, here or in the download.

> This repository has the Windows program and the emulator in it. The game itself, the code that runs on the N64 and the controller input files are in [sm64-doom-n64-emuonly4controller](https://github.com/Phocito1/sm64-doom-n64-emuonly4controller).

## Play it
1. Download `Coin-Operated-1.1-windows.zip` from the releases and unpack the whole folder.
2. Start `Coin Operated.exe`. It asks for your Super Mario 64 (US) ROM.
3. Choose one of the four episodes. The first time you see Super Mario 64 being played from power-on up to the bug, which takes five to seven minutes. After that every episode starts in seconds.

Windows 10 or 11 (64 bit) and a graphics card with a Vulkan driver are needed, nothing has to be installed. The program is not signed, so Windows may ask before it starts it. `SHA256SUMS.txt` in the release has the checksums, `virus-scan.txt` says what Windows Defender found (nothing). The release also has a trailer.

| Keyboard and mouse | Gamepad | N64 controller | |
|---|---|---|---|
| W, S and mouse | left stick | stick | walk and turn |
| A, D | right stick left, right | C left, right | sidestep |
| left mouse button, Ctrl | right trigger | Z | shoot |
| Space | A | A | jump |
| E | X | B | open doors, press switches |
| Q, R | right stick up, down | C up, down | change weapon |
| Tab | left bumper | L | map |
| Enter | Start | Start | pause |

F2 goes to another episode. P pauses the window, M switches the mouse off and on, F5 and F7 save and load until you quit, F11 is full screen, Esc quits.

## What is in it
- 36 worlds in four episodes, with doors, lifts, switches, keys, secrets, teleporters, crushers, slime and lava, a tally after each one, an ending for each episode and three levels of difficulty
- **Coins are the ammunition**, and picking them up heals a little
- Ten weapons, among them a coin gatling, a Bob-omb cannon, a **red shell** that bounces off walls and can be caught again, and **gloves** that lift a small foe and throw it at the others
- Mario 64's cast as the enemies: Goombas, Koopas, Boos, Chain Chomps, Mr. I, Whomps, Lakitus and more, with King Bob-omb and Bowser as bosses
- You can jump, and landing on a foe hurts it. World 3-7 has a pit that only a jump gets you over
- Wing, metal and vanish caps, hearts, mushrooms and shields
- Passwords of eight letters bring you back another day. Our game writes nothing to the cartridge
- A map, and songs played by Mario 64's own instruments

## What the program does
It runs a changed ares v148. It plays the recorded start on four controllers, then hands controller 1 to you while the rest of the game comes in through port 2. The state just before the game comes in is kept in the folder `data`, so the start is played only once. This has never run on a real Nintendo 64. What was tested: [docs/TESTED.md](docs/TESTED.md).

## Build it
You need MSYS2 (UCRT64) with git, patch, clang and cmake, and Python 3.12. Copy `config.example.json` to `config.json` and write your paths into it.

| Step | Makes |
|---|---|
| `bash emulator/build.sh` (MSYS2) | the emulator, `build/n64.dll`. It downloads ares v148 and applies our patch |
| `python play/build.py` | `build/Coin Operated.exe`, and `build/play.exe` for the command line |
| `python tools/release.py` | the download, with checksums and a virus scan. The episodes come from the download of sm64-doom-n64-emuonly4controller |

| Folder | |
|---|---|
| `emulator/` | our changes to ares and its interface |
| `play/` | the player |
| `tools/` | puts the download together |

`play.exe --help` lists the options. It plays any input file of sm64-doom-n64-emuonly4controller.

## Licence and rights
- Our own code and texts are under the [MIT licence](LICENSE). The ares code quoted in `emulator/ares-v148.patch` keeps [its own](emulator/LICENSE-ares.txt). The programs inside the download have their licences in the folder `licenses`.
- The worlds and their songs come from [Freedoom](https://freedoom.github.io/), a free game by many people, and are rebuilt with Mario's tiles and instruments. They are only in the download, with Freedoom's BSD licence and credits. The project has nothing to do with this one.
- Super Mario 64 belongs to Nintendo and DOOM to id Software. Neither has anything to do with this project, and nothing of theirs is in this repository or in the download, only names, sizes and addresses.
- The start contains **tool-assisted input by others**, from TASVideos publication 3264M. They are named in [CREDITS.md](CREDITS.md). If you show a video of it, please keep that credit.
- Do not pass on the player's folder `data` or saved states. They have parts of Super Mario 64 inside.
