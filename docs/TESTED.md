# What was tested

Release 1.1, on one PC with Windows 11. What was measured about the game itself is in FEASIBILITY.md of sm64-doom-n64-emuonly4controller.

- The player asks for the ROM, then for an episode. All four input files play the same start, so one saved state from 13 controller reads before the loader serves all of them. From an empty folder it played the start from power-on, kept that state and reached the title. After that each episode reached the title from it, in 6 to 26 seconds on a PC that was busy with other work. A play that begins with this state is a shortcut and proves nothing about the start from power-on; `--from-power-on` plays the start again.
- The three byte orders of a ROM file (.z64, .v64, .n64) are accepted, a missing episode file gives a message.
- The keys of the menu, F2, and quitting were tried on the running program. No gamepad was tried in the menu.
- The unpacked download was started from an empty folder, from power-on.
- Not tested: Windows 10, other graphics cards, a real console.
