# rpglite

[![build](https://github.com/rdasilva01/rpglite/actions/workflows/build.yml/badge.svg)](https://github.com/rdasilva01/rpglite/actions/workflows/build.yml)

A 3D third-person action RPG on a small engine of its own, written in C++20 with OpenGL 3.3 and SDL3. Everything in
it is generated: an endless world of hills, forests, shores and mountains, lone huts, villages and walled towns full of
villagers, animals and monsters, and every texture, drawn from code in a pixelated pastel-and-black style. There are
no image files.

Screenshots and videos: <https://rdasilva01.github.io/rpglite/>

## What's in it

- **An endless procedural world**: terrain streamed in chunks around the player, trees, rocks, grass, flowers and ore
  deposits, all a pure function of the world seed.
- **Settlements**: woodcutters' huts at the forest edge, villages and walled towns with shops, taverns, market
  stalls, wells and fountains, and villagers who walk their streets, talk, shelter from danger and go home at night.
- **Characters**: round, outlined chibi figures assembled from data (race, class or role, hair, outfit), with bending
  joints, planted feet and a walk, run and combat stance.
- **Creatures**: sheep, rabbits, ducks, deer, foxes, boars, wolves, goats, slimes and more, living alone or in herds,
  flocks and packs, each with its own temper.
- **Real-time combat**: light/heavy three-hit combos with named finishers for swords, axes, spears, daggers, hammers,
  bare hands and staffs, a bow with over-the-shoulder aiming, guards and parries, dodge rolls, stamina and mana.
- **Gathering, skills and crafting**: chop trees and mine five tiers of ore, train skills, smelt ingots and forge
  tools and weapons up a copper-to-moonsteel ladder, place your own workbench, campfire, furnace and anvil, cook food.
- **Forging**: a minigame at the anvil where you shape the hot metal yourself, strike by strike; how well you follow
  the instructions, and the secret techniques you discover or learn from books, decide the piece's quality, from Flawed
  to Legendary, and with it its damage and price.
- **Trading**: every item has a value; shops and market stalls buy and sell, restock each morning and close at night.
- **A living day**: a day/night cycle with a pastel sky, sun, moon, stars and clouds, rain, butterflies, fireflies,
  chimney smoke, lit windows and lamps.
- **Equipment**: head, chest, legs, feet, hands, back, a ring and an amulet; cloth, leather and five metals of armor
  that show on the character and soften every blow.
- **A guide**: a journal that fills in as you play, with hints toward what's still locked.
- **A pause menu**: options in tabs, every key rebindable, a character editor, and saves in six slots plus autosave
  and quicksave, each with a thumbnail.

## Building (Windows)

It builds with the MSYS2 MinGW-w64 toolchain (g++, CMake, Ninja on PATH). SDL3 and doctest are fetched by CMake; there
are no other dependencies.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/rpglite.exe
```

`ctest --test-dir build` runs the tests. `CLAUDE.md` describes the architecture, every system and the command-line
options in detail.

## Building (Linux and Docker)

The same CMake build works on Linux with g++ (C++20), CMake, Ninja and the X11/Wayland/OpenGL headers SDL3 builds
against (the package list is in the `Dockerfile`). The game needs a display and an OpenGL 3.3 driver.

The `Dockerfile` builds everything on Ubuntu, runs the tests and starts the game once on a virtual screen:

```sh
docker build -t rpglite .
docker run --rm rpglite        # the tests again
```

To play from the image on a Linux desktop (X11, or Wayland through XWayland):

```sh
./docker-run.sh                      # Intel and AMD GPUs, through /dev/dri
RPGLITE_NVIDIA=1 ./docker-run.sh     # NVIDIA, with the NVIDIA Container Toolkit
RPGLITE_SOFTWARE=1 ./docker-run.sh   # no GPU: Mesa's software renderer (slow)
```

It lends the container the desktop's display and GPU and keeps saves and settings in the Docker volume
`rpglite-saves`. Game options go after it (`./docker-run.sh --seed 42`).

GitHub Actions (`.github/workflows/build.yml`) builds and tests every push on Linux (that Docker image, with a
screenshot of the game running there kept as an artifact) and on Windows (MSYS2 MinGW-w64).

## Controls

WASD walks and holding Shift runs (Caps Lock toggles always-run), the mouse turns the camera, Space jumps, E interacts,
Tab opens the inventory and crafting, K the skills, J the Guide, L the character editor, left and right click attack,
C or Left Alt dodges (hold it on after the roll to sprint), F guards. Esc pauses: the menu has the Guide, your
character, saves and loads, and the options, where every key can be rebound. F6 quick saves, F9 quick loads.
