# rpglite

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
- **Saving**: one save per world seed, autosaved.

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

## Controls

WASD walks and holding Shift runs (Caps Lock toggles always-run), the mouse turns the camera, Space jumps, E interacts, Tab opens the inventory and crafting, K the skills,
left and right click attack, C or Left Alt dodges, F guards. Esc frees the mouse and shows the controls; F10 quits.
