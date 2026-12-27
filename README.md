# IJ2 Frame Lab

Live frame data, hitboxes and hurtboxes for **Injustice 2** (PC, Steam) Practice mode, and replay takeover, rewind and fast forward for match replays.

> **Practice mode and match replays only.** The overlay and every input feature turn themselves off in any other game mode. Never use mods online.

Download the ready-to-use build from the [latest release](https://github.com/Pluralmite/IJ2FrameLab/releases/latest) on this page or from [Nexus Mods](https://www.nexusmods.com/injustice2/mods/13). Both have the same file. This repository is the source code.

## Install (step by step)

You do not need a Nexus Mods account. Everything below comes from GitHub.

1. **Download the mod.** Open the [latest release](https://github.com/Pluralmite/IJ2FrameLab/releases/latest). Under **Assets**, click `IJ2FrameLab_v1.3.zip`. Do not take "Source code"; that is not the mod.
2. **Unzip it.** Right-click the zip and choose **Extract All**. You get a folder named `IJ2FrameLab`.
3. **Open the game folder.** In Steam, right-click **Injustice 2**, then **Manage** > **Browse local files**. Open `Binaries`, then `Retail`. You are in the right place if you see `Injustice2.exe`.
4. **Add Ultimate ASI Loader.** Look for `dinput8.dll` in that folder. If it is there (for example because you use I2Hook), skip this step. If not, open the [Ultimate ASI Loader releases](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases), download `dinput8-x64.zip`, and copy the `dinput8.dll` inside it into the `Retail` folder.
5. **Copy the mod in.** From the `IJ2FrameLab` folder, copy these three files into the same `Retail` folder:
   - `IJ2FrameLab.asi`
   - `IJ2FrameLab_core.dll`
   - `IJ2FrameLab.ini`
6. **Start the game** and go into Practice mode.
7. **Open the options.** Pause, then pick **FRAME LAB**, right under PRACTICE OPTIONS. Do one attack and the frame data panel shows its numbers.

**Updating from an older version:** replace the three files from step 5.

**Uninstalling:** delete the three files from step 5 and the other `IJ2FrameLab_*` files the mod created in that folder. Leave `dinput8.dll` if other mods use it.

### If it does not show up

- **No overlay and no FRAME LAB row.** Check that `dinput8.dll` is in `Binaries\Retail` and that it is the 64-bit one (`dinput8-x64.zip`). Check that the three mod files are in that same folder, not in a subfolder.
- **The files disappeared after copying.** Some antivirus programs remove `.asi` and `.dll` files from game folders. Restore them and add an exception for the folder.
- **Windows blocked the download.** Right-click the zip, choose **Properties**, tick **Unblock**, then unzip it again.
- **The overlay works but there is no FRAME LAB row.** Your game version has a different pause menu file. Press **F2** in Practice mode; it opens the same options screen.
- **Still stuck.** The mod writes `IJ2FrameLab.log` next to the game. If that file does not exist, the mod was never loaded, which points to step 4 or 5. If it does exist, open an issue here and attach it.

## Features

- A frame data panel styled after the game's own move list: start-up, active, recovery, hit/block advantage, cancel and total, all measured live. It can show player 1, player 2 or both.
- The same frame data built into the game's fight HUD (PANEL STYLE: HUD): frame bars under the health bars, both players' numbers and the advantage in the middle.
- An advanced panel: a frame-by-frame timeline for both players with the length of every segment, gaps, move names, the frame an attack connected on, and measured numbers next to the move list's.
- The game's official move-list data for every normal, string, special and super of every loaded character, read from memory and shown in pad notation.
- Knockdown advantage, meaty and lingering projectile handling, and gaps in strings.
- Hitboxes and hurtboxes, including projectiles, with separate opacity controls.
- Basic attacks (1, 2, 3 alone and with a direction, and meter-burn B3 / F3) as choices in the game's own AI OPTIONS rows REVERSAL ATTACK and WAKEUP ATTACK.
- Dummy recordings: six slots per character, recorded and played at random with one button each, also as wake-up, after a block or after a hit.
- Change characters and stage from the pause menu, without the select screen.
- Match replays: take over either fighter at any moment and retry it, rewind, fast forward.
- RESET shortcuts: hold a direction with RESET to move the fight to a corner, to the middle, or to swap sides.
- Freeze and frame-step, HDR-safe screenshots, and an optional extended input buffer.
- A FRAME LAB entry in the practice pause menu, under PRACTICE OPTIONS, that opens a game-styled options screen. It works with pad, keyboard and mouse, and its options are remembered between game starts.
- MOVE / RESIZE PANEL in that screen: drag the frame data panel to move it and drag its corner to resize it (pad: D-pad and LB / RB).

## What's new in 1.3

Everything new is in the game's own match replays: main menu > EXTRAS > MATCH REPLAYS.

- **Replay takeover.** Step into a replay as either fighter and try a moment again yourself.
  - Click **LS** to take over player 1 or **RS** for player 2 (keyboard: F9 and F10), or pick TAKE OVER P1 / TAKE OVER P2 in the pause menu. After a short countdown the fighter is yours for ten seconds. The other fighter keeps doing what was recorded.
  - **RETRY** (BACK) puts the fight back to the moment you took over, as often as you like. It also works after the ten seconds are over and after a knockout.
  - The same stick click gives control back, and the replay goes on from that moment as it was recorded.
- **Rewind and fast forward.** Hold **LT** and the fight runs backwards; hold **RT** to fast forward. The speed goes from 2x to 4x to 8x the longer you hold. Let go and the replay plays on from there. You can take over at any point, also while rewinding.
  - On a keyboard these are the keys you have on LT and RT in a fight (U and O unless you changed them).
  - A small box shows the direction, the speed and the time in the fight.
- **Frame data, hitboxes and FRAME LAB in replays.** They work there as in Practice mode, and FRAME LAB is a row in the replay's pause menu.
- **The prompts are in the game's own line** at the bottom of the replay, with the buttons of the device you use.

### Known limits

- Rewind goes back to the last stage transition at most, not past it.
- A super is one step for the rewind: it goes from its end to its start. Pressing LT during a super takes effect when the super is over. Taking over during a super waits the same way.
- Fast forward runs at normal speed during supers and stage transitions.
- Stage transitions are off while you have taken over.
- The other fighter does not react to you. It repeats its recorded inputs, wherever you stand.
- Rewinding needs memory: up to about 2 GB more while a replay runs. It is given back when the replay ends.
- Tested with replays of private online matches, on one PC.
- PlayStation prompts have not been tested with a real PlayStation controller.

## What's new in 1.2

- **Dummy recordings with random playback.** Record up to six things the practice dummy should do and let it play them at random, to practise your defence.
  - **L3** records into the next empty slot: your controller moves the dummy, recording starts with your first input, L3 again stops. **R3** starts and stops random playback. Both work during the fight. Keyboard: F9 and F10.
  - **It lives in the game's own AI OPTIONS.** Three new rows under AIR ESCAPE: RANDOM RECORDINGS (OFF, ANY TIME, WAKE-UP, AFTER BLOCK, AFTER HIT; R3 in the fight switches the same setting), PAUSE BETWEEN RECORDINGS, and EDIT RECORDINGS.
  - **EDIT RECORDINGS** turns the panel into the list of the six slots, with what each one does ("1,1 > HEAT VISION") and how often it comes up (OFF, RARE, NORMAL, OFTEN). Record, delete or try a slot from there, and change the two buttons (L3, R3, right stick).
  - **RESET BETWEEN RECORDINGS** (top of EDIT RECORDINGS) puts both fighters back 30 frames after each recording, with the game's own position reset: RESET POSITION and RESET DISTANCE in PRACTICE OPTIONS decide where, a corner or your saved position included. A punish or combo on the dummy is never cut off; the 30 frames start when it is free again.
  - **While you record, your own fighter follows AI OPTIONS**: BLOCK MODE (AUTO, STANCE, ALWAYS, ...), MOVEMENT MODE (stand, duck, jump), escapes, clash and delayed getup, so you can record what works against a blocking or ducking opponent. REVERSAL and WAKEUP ATTACK stay off for it.
  - A box under the health bars shows which slot played, after the move is over, right away, or never.
  - Every character has its own six slots. They are kept in `IJ2FrameLab_recordings.txt`.
- **Change characters and stage without the select screen.** PLAYER SELECT in the practice pause menu opens three rows:
  - **CHARACTER SELECT** goes to the select screen, as before.
  - **CHANGE CHARACTERS** shows all names in one grid. Pick player 1, then player 2, and the fight loads again; the cursor starts on the current fighter, so A keeps him. X on the second pick goes on to the stage list, for everything in one load.
  - **CHANGE STAGE** has the 12 stages and RANDOM.
  - PRACTICE OPTIONS, AI OPTIONS and random playback stay as they were. Only REVERSAL and WAKEUP ATTACK go back to RANDOM for a new dummy, since they are moves of the old one. A new fighter wears your default loadout.
  - Leonardo, Michelangelo, Donatello and Raphael are four entries. Each one wears your own loadout with his weapon, or the standard one if you have none. Frame data and recordings are kept for each of them.
- **RESET SHORTCUTS** (FRAME LAB, off at first): hold a direction and press RESET to choose where both fighters go.
  - **Left** or **right**: that end of the stage. **Down**: the middle. **Up**: player 1 and player 2 swap sides. RESET alone goes to the last place.
  - It takes the place of RESET POSITION and P1 POSITION in PRACTICE OPTIONS, so those two are grey while it is on. RESET DISTANCE works as before.
- **Button prompts follow what you play with.** FRAME LAB, the layout editor and the recordings show Xbox, PlayStation or keyboard buttons and change the moment you use the other device, with your own key bindings, as the game's menus do.
- **PANEL STYLE: HUD.** The whole advanced frame data display built into the game's fight HUD: frame bars under the health bars, the numbers of both players below them, the advantage in the middle. Pick it in FRAME LAB; the other styles are still there.
- **HIT TEXT ADVANTAGE** (FRAME LAB, off at first). Adds the measured advantage to the game's own damage text.
- **Gaps show only their size**, for example 3F. The BACKDASH and ARMOR labels are gone.
- **Fixed: wrong names for special moves**, for example Wonder Woman's shield bash shown as "Air Shield Toss". The mod could not read four out of five special moves in the game's move list, and then showed the one with the most similar start-up. Now:
  - The move comes from the game itself: the mod sees which special, normal or string hit the game starts, also in a combo. Nothing is matched by start-up or by buttons any more.
  - The name is the text of the game's own move list, in your language. Moves the list does not have (air dashes, leaving a stance) get their internal name.
  - The MOVE LIST numbers belong to exactly that move. If the list has none, only the measured numbers are shown.
- **Fixed: FRAME LAB sometimes did not open** when selected with A.
- **Fixed: player 1 sometimes attacked on his own at the start of a fight** with INPUT BUFFER on: a button from the last fight was pressed again. Buttons used in the pause menu are not repeated either.
- **Fixed: FRAME LAB could stop opening** after a new fight was loaded.
- **Fixed: a new fight started with the last fight's frame data and hitboxes** on the screen.
- **Fixed: advantage** after a move whose opponent walked, dashed or jumped right after the stun, and for moves that were punished. A neutral jump no longer shows as a knockdown.

### Known limits

- ENEMY TYPE has to be CUSTOM, AI or HUMAN; with the game's own RECORD or PLAYBACK selected the dummy is left alone.
- A recording is a series of inputs. From another distance, or against a character of another size, the same inputs can do something else.

## What's new in 1.1.1

- **Fixed: FRAME LAB did not open with some controllers.** The game listens to all four controller slots, and the mod only listened to the first. With a controller in another slot (for example a hit box plugged in next to a pad, a wheel or a virtual controller), the menu played its select sound and nothing opened. The FRAME LAB row and its options screen now take input from a controller in any slot.

The optional extended input buffer still reads the first controller slot only.

## What's new in 1.1

- **FRAME LAB in the pause menu.** A new row under PRACTICE OPTIONS opens the mod's options as a screen laid out like the game's AI OPTIONS, usable with pad, keyboard and mouse. It replaces the F2 menu; the screenshot, advanced settings and reload entries moved into it.
- **Move and resize the panel.** MOVE / RESIZE PANEL puts the frame data panel in an edit mode: drag it, drag its corner, or use the D-pad and LB / RB.
- **Options are saved** when the screen is left with ACCEPT.
- **Advanced panel** (PANEL STYLE: ADVANCED). One cell per frame for both players, with separate colours for hit stun, block stun, knockdown, get-up, movement and super cinematics. The timeline holds the last exchange and starts again with the next action.
- **Both players in the standard panel** (PANEL SHOWS: P1 / P2 / P1 + P2).
- **Dummy normals** (DUMMY NORMALS, on by default). The practice dummy can use basic attacks and meter-burn B3 / F3 as its reversal or wake-up attack. They start on the first frame a button press can: one frame after a special reversal would, and after the part of the get-up that only accepts special moves.
- **Active frames on hit** read "connected on / total", for example 1/3.
- **More accurate start-up and active frames.** Moves are now split with the game's own animation clock. Checked against the move list on 13 characters: start-up matched on 753 of 773 moves before the last round of fixes, and on every move of the two characters re-run after it.
- **Cancel advantage** is measured from the frame the cancel happened.

### Known limits

- String follow-ups are sometimes named as the hit before them, and some jump attacks and stance moves are not identified.
- During a super the attacker's lead-in reads as hit stun on the timeline.
- The dummy only reverses after blocking, not after being hit. That is the game's own behaviour.
- Dummy normals were tested with Superman as the dummy. Other characters use the same path; the meter-burn timing was measured on his F3 and B3.
- Mouse use of the FRAME LAB screen and the layout editor was tested at 2560 x 1440 only; the layout scales with the screen height.
- The pause-menu row needs the game's current `PauseMenu.mko`. With a different game version the row does not appear; only then, F2 opens the same screen.

## Building

Requirements: CMake 3.16+ and a 64-bit C++17 compiler.

- **MinGW-w64** (the toolchain the releases are built with), cross-compiling from Linux:
  ```
  cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j
  ```
- **Visual Studio 2022** (x64) should also work but hasn't been tested yet:
  ```
  cmake -B build -A x64
  cmake --build build --config Release
  ```

The build produces two files:

| File | What it is |
|---|---|
| `IJ2FrameLab.asi` | A small loader picked up by [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader). |
| `IJ2FrameLab_core.dll` | The mod itself. The loader can hot-reload it (Ctrl+F5) without restarting the game. |

Copy both, plus `dist/IJ2FrameLab.ini`, into `Injustice2\Binaries\Retail`.

The logic that needs no game is tested on the host:

```
g++ -std=c++17 -Isrc tests/framecells_test.cpp src/framecells.cpp -o fc_test && ./fc_test
g++ -std=c++17 -Isrc tests/revnorm_test.cpp src/revnorm_names.cpp -o rn_test && ./rn_test
g++ -std=c++17 -Isrc tests/movename_test.cpp src/movename.cpp src/movelist_names.cpp -o mn_test && ./mn_test
g++ -std=c++17 -Isrc tests/pmpatch_test.cpp src/pmpatch.cpp -o pm_test && ./pm_test <your game>/MKScript/PauseMenu.mko
```

The other files in `tests/` have their build command in the first lines.

## Source layout

| File | Purpose |
|---|---|
| `src/loader.cpp` | The `.asi` loader and hot reload |
| `src/dllmain.cpp` | DX11 Present hook, ImGui setup, window/input hooks |
| `src/ij2.cpp` | Game integration: player objects, collision objects, hurt/hit shapes, game mode, freeze/step |
| `src/game.cpp` | Frame meter, move segmentation, advantage, knockdowns, gaps, move identification |
| `src/movelist.cpp`, `src/movelist_names.cpp` | Read the game's move-list frame data tables and turn names into notation |
| `src/movename.cpp` | Which move a fighter is doing, from the game's own ids, and its name |
| `src/ui.cpp` | Frame data panels, FRAME LAB options screen and layout editor, advanced window |
| `src/aioptions.cpp`, `src/aimodel.cpp` | The recordings inside the game's AI OPTIONS (texts and values are host-tested) |
| `src/gameinput.cpp`, `src/glyphs.cpp`, `src/padicons.cpp` | Input of the mod's menus and the button prompts of the device in use |
| `src/resetkeys.cpp`, `src/resetmodel.cpp` | RESET SHORTCUTS: the direction held with RESET sets the game's own reset options (which spot is host-tested) |
| `src/hudframe.cpp`, `src/hudmodel.cpp`, `src/hittext.cpp` | The frame data inside the fight HUD (layout and numbers are host-tested) and the advantage in the hit text |
| `src/dummyrec.cpp`, `src/recmix.cpp`, `src/recui.cpp` | Dummy recordings: recording and playing inputs, choosing what plays next (host-tested), the box under the health bars |
| `src/framecells.cpp` | The advanced panel's per-frame cells and runs (host-tested) |
| `src/playerselect.cpp`, `src/pickmodel.cpp`, `src/quickload.cpp`, `src/script.cpp` | PLAYER SELECT submenu: its rows, the picking (host-tested), loading the fight again, calls into the game's menu scripts |
| `src/replay.cpp` | Match replays: takeover, rewind and fast forward, the rows and prompts in the replay |
| `src/replaymodel.cpp`, `src/scrubmodel.cpp` | The rules of a takeover and of rewind / fast forward (host-tested) |
| `src/savering.cpp`, `src/places.cpp`, `src/spoken.cpp` | Keeping the game's own save states for a whole match (places and spoken lines are host-tested) |
| `src/pausemenu.cpp`, `src/pmpatch.cpp` | The FRAME LAB row in the practice pause menu (the edit table is host-tested) |
| `src/revnorm.cpp`, `src/revnorm_names.cpp` | Basic attacks as reversal / wake-up choices for the practice dummy |
| `src/boxes.cpp` | Hitbox and hurtbox drawing |
| `src/buffer.cpp`, `src/latepress.cpp` | XInput hook: extended input buffer (which presses to repeat is host-tested), menu input capture |
| `src/dinput_block.cpp` | Blocks keyboard input to the game while the menu is open |
| `src/screenshot.cpp` | Back-buffer PNG screenshots |
| `src/bot.cpp` | Scripted test input and diagnostics (command file), practice mode and replays only |

## Third-party code and credits

| Credit | Project | How IJ2 Frame Lab uses it | Licence |
|---|---|---|---|
| [ermaccer](https://github.com/ermaccer) | [I2Hook](https://github.com/ermaccer/I2Hook) | The function signatures for the game's core systems (game tick, GameInfo, player and object lookup, positions, bones, camera, game speed) and the freeze-world hook behind freeze / frame-step, in `src/ij2.cpp`. | - |
| [ThirteenAG](https://github.com/ThirteenAG) | [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) | Loads the mod into the game. Required, but not included. | MIT |
| [Omar Cornut](https://github.com/ocornut) | [Dear ImGui](https://github.com/ocornut/imgui) | The overlay UI: frame data panel, menus, drawing. Included in `external/imgui`. | MIT |
| [Tsuda Kageyu](https://github.com/TsudaKageyu) | [MinHook](https://github.com/TsudaKageyu/minhook) | Hooks the game's rendering and input. Included in `external/minhook`. | BSD 2-clause |

The licences of the included libraries are in their folders.

## Contributions

How much of IJ2 Frame Lab is original work, and how much comes from the projects it builds on. The IJ2 Frame Lab share was built by Pluralmite with Claude, as described in [AI usage](#ai-usage). The pie chart is an **estimate** of engineering work by area, not a measurement. The [line counts](#lines-of-code) further down are measured.

```mermaid
pie showData title Share of engineering work (estimate)
    "IJ2 Frame Lab" : 80
    "I2Hook (ermaccer)" : 7.5
    "Dear ImGui (Omar Cornut)" : 7
    "MinHook (Tsuda Kageyu)" : 4.5
    "Ultimate ASI Loader (ThirteenAG)" : 1.5
```

### How the estimate was made

The mod was split into four areas, each weighted by how much of the work it represents. Each area was then divided between this project and the projects it uses.

| Area | Weight | From other projects | IJ2 Frame Lab |
|---|---|---|---|
| Frame data engine: move segmentation, start-up / active / recovery, hit and block advantage, knockdowns, meaty and lingering moves, gaps, move identification, reading the game's move list, notation | 40% | None | 40% |
| Game integration: finding the game's functions and data in memory | 25% | I2Hook 7.5% | 17.5% |
| Overlay UI: frame data panel, FRAME LAB options screen, hitbox / hurtbox drawing, screenshots | 20% | Dear ImGui 7% | 13% |
| Hooking, input and loading: hooks, input buffer, menu input capture, hot reload | 15% | MinHook 4.5%, Ultimate ASI Loader 1.5% | 9% |
| **Total** | **100%** | **20.5%** | **79.5%** |

### Each project

**IJ2 Frame Lab (about 80%)**
- All frame data logic in `src/game.cpp`, and the move-list reader and notation in `src/movelist.cpp`, `src/movelist_names.cpp` and `src/movename.cpp`.
- Most of the game integration in `src/ij2.cpp`:
  - The 8 collision signatures (hitboxes, hurtboxes, projectiles, strike tests).
  - Every data offset the mod reads, for example character identity, move IDs and frame state, special move names, game mode, pause state, the projectile armed flag and the move-list tables.
  - The lock to practice mode and match replays.
- The UI built with ImGui: the frame data panel, FRAME LAB options screen, advanced window, hitbox drawing with opacity control, and HDR-safe screenshots.
- The input buffer and menu capture (XInput), the DirectInput keyboard block, and the hot-reloading loader.

**I2Hook by ermaccer (about 7.5%)**
- 11 of the mod's about 60 function signatures are taken from I2Hook's `plugin/PatternSolver.cpp`. They cover:
  - The game tick (`MKProcDispatch`).
  - GameInfo and player info / object lookup.
  - Object positions, bones and names.
  - Camera position and game speed.
- The freeze-world hook behind F5 / F6 is ported from I2Hook's `Dispatch_Hook`.
- These are only about 20 lines, but the rest of the mod depends on them to find the players and run every frame. That is why they are weighted far above their line count: about 30% of the game integration area.

**Dear ImGui by Omar Cornut (about 7%)**
- The toolkit every window, menu, slider and box outline is drawn with, including its DirectX 11 and Win32 backends.
- Counted as about 35% of the overlay UI area. The panel's layout, styling, game-style menu and box drawing are this project's own code built on top of it.

**MinHook by Tsuda Kageyu (about 4.5%)**
- The library that installs every hook: the game's functions, DirectX Present, XInput and the window procedure.
- Counted as about 30% of the hooking and input area. What each hook does is this project's code.

**Ultimate ASI Loader by ThirteenAG (about 1.5%)**
- Loads `IJ2FrameLab.asi` into the game.
- It is not included in the mod, but the mod needs it to run.

### Lines of code

Non-blank source lines compiled into the mod:

| Project | Lines | Share |
|---|---|---|
| Dear ImGui | 47,635 | 73.6% |
| IJ2 Frame Lab | 14,160 | 21.9% |
| MinHook | 2,949 | 4.6% |
| I2Hook (signatures and hook, inside `src/ij2.cpp`) | 20 | 0.03% |
| Ultimate ASI Loader | Ships separately | n/a |

Line count favours large general-purpose libraries and undercounts small but essential pieces like the I2Hook signatures. That is why the chart above uses the weighted estimate instead.

## AI usage

IJ2 Frame Lab was built with heavy use of AI. Pluralmite came up with the project, directed it and tested it. Claude, Anthropic's AI model, did most of the hands-on work, running as an agent with access to the game folder.

### What Claude did

- **Wrote the code:** all the source in `src/`, the build setup and the hot-reloading loader.
- **Found the game data the mod reads:** probed the running game's memory with diagnostic builds and the scripted test harness in `src/bot.cpp`. This covers:
  - Data offsets: character identity, move IDs and frame state, special move names, game mode, pause state and the projectile armed flag.
  - The collision objects behind the hitboxes.
  - The move-list tables.

  The core function signatures came from I2Hook, as described in [Contributions](#contributions).
- **Tested and fixed:** built test versions, hot-reloaded them into the game, read the mod's logs and fixed the bugs found.
- **Wrote and published the documentation and release:** this README, the release README and the Nexus description. Claude also packaged the release and set up this repository and the Nexus page draft.
- **Produced the contributions estimate** above.

### What Pluralmite did

- Came up with the idea and decided what the mod should do.
- Played and tested every build in-game. Compared the results with the game's own move list and reported what was wrong, such as move names, knockdown advantage and lingering-move timing.
- Made the design decisions: pad notation, the FRAME LAB menu and its sliders, practice mode and replays only, and making it open source.
- Reviewed and published the releases.

### Accuracy

The numbers the mod shows are not generated by AI. They are measured live from the running game, or read from the game's own move-list data. AI wrote the code that reads them, and it was checked against real gameplay.

## Licence

[MIT](LICENSE). Copyright (c) 2026 Pluralmite.
