# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

**rpglite**: a 3D third-person RPG running on a small custom engine. The world is generated procedurally. The project grows in small, playable steps, so each milestone should run on its own before the next one starts.

Planned game systems, roughly in order: exploration of a procedural world, combat, magic, a player skill tree, gathering and crafting, procedural villages with shops for selling crafted goods, and pets. Pets evolve, and each has its own skill tree that depends on its type and tier. Crafting is tiered: higher-tier materials need higher skill/attribute levels, and those materials make higher-tier weapons and tools. Design details get settled as the project goes. Don't build systems ahead of the current milestone.

Settled design decisions:
- **Heightmap terrain.** No digging, caves or overhangs for now. This will be revisited later, so don't design anything that rules it out. Gathering uses objects placed on the terrain (trees, rocks, ore deposits), not terrain editing.
- **Endless world.** Chunks stream in and out around the player. There is no map edge.
- **Pixelated look.** Small textures with nearest filtering and flat-shaded low-poly geometry.
- **Pastel + black palette.** Every color comes from one shared palette of pastel tones plus black, defined in `game/palette.h` and referred to by `Pal` entry. Black is used for linework, outlines, mortar and accents.

## Stack

- C++20, built with the MSYS2 MinGW-w64 toolchain (`C:\msys64\mingw64\bin`: g++, CMake, Ninja), which is already on PATH.
- OpenGL 3.3 core profile.
- SDL3 handles the window, GL context, input and timing. CMake `FetchContent` pulls it in and builds it as a static library, so there is no DLL to ship.
- doctest for unit tests, also pulled in with `FetchContent`.
- No other third-party dependencies. Math, the GL function loader, noise and the renderer are written in-house and kept small. Ask before adding a library.

## Commands

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug     # configure (first run downloads and configures SDL3, ~1.5 min)
cmake --build build                                       # build
./build/rpglite.exe                                       # run the game (Esc quits)
./build/rpglite.exe --quit-after 180                      # smoke run: exits by itself after 180 frames
ctest --test-dir build --output-on-failure                # run all tests
./build/rpglite_tests.exe -tc="FixedTimestep*"            # run tests whose name matches (doctest filter)
```

- Run CMake from PowerShell, not Git Bash. Under Git Bash, MSYS2's `cc.exe` fails CMake's compiler check.
- Add `--no-vsync` to measure raw frame times. The window title shows the average and worst frame time.
- For performance checks, use a separate `build-release` dir configured with `-DCMAKE_BUILD_TYPE=Release`. Debug-build frame times are not meaningful.
- Executables are linked fully static (`-static`) and need only Windows system DLLs.

## Architecture

### Engine / game split
- `engine/` is a static library and knows nothing about the RPG. Modules:
  - `app`: the main loop
  - `core`: logging and the fixed timestep
  - `platform`: SDL3 window, input and time
  - `gfx`: GL loader, plus shaders, meshes, texture arrays and the renderer as they arrive
  - `math` (planned): vec/mat/quat, hashing, noise
  - `proc` (planned): procedural textures
- `game/` holds the RPG: world generation, the player, the camera controller and later all gameplay systems.
- Dependencies point one way only: `game` → `engine`. If game code needs something generic, add it to the engine in a generic form.
- Only `engine/platform` and `engine/app` include SDL headers. Engine headers forward-declare SDL types, and game code never sees SDL. Keys use `engine::Key`, whose values are USB HID codes and therefore equal SDL scancodes.
- The game implements `engine::App` (`init` / `tick` / `render` / `shutdown`). `engine::run` owns the window, input and main loop.

### OpenGL access
- `engine/gfx/gl.h` is a hand-written loader. Only functions in its `RPGLITE_GL_FUNCTIONS` X-macro list exist. To use a new GL function, add a line there.
- Functions and constants have no prefix and live in namespace `gl`: `gl::Clear(gl::COLOR_BUFFER_BIT)`. Never include `<GL/gl.h>` or `SDL_opengl.h`.

### Procedural textures (no image assets)
- The repo contains no texture image files.
- Each material is a small data recipe: colors chosen from the shared pastel+black palette by entry (never raw RGB values), plus a stack of simple pattern layers (stripes, checker, bricks, dots, shapes, value noise, cell/voronoi), combined with blend ops.
- At startup the recipes are baked on the CPU into one `GL_TEXTURE_2D_ARRAY` of small tiles (low-res, nearest filtering). Shaders sample it by layer index.
- To add a material, add a recipe, not a file and not a new shader.

### Determinism
- All procedural generation is a pure function of `(world seed, coordinates/ids)`. This covers terrain, textures, villages, loot and pets.
- Use the engine's hash-based RNG, seeded per chunk or entity. Never use `rand()`, `std::random_device` or a shared global RNG stream in generation code.
- Meeting this rule is what lets chunks regenerate the same way after being unloaded, and lets tests check exact outputs.

### World
- The world is split into fixed-size chunks around the player, loaded and unloaded as the player moves.
- Generation stays separate from GPU upload. Chunks are generated as CPU-side mesh data first, then uploaded. This keeps the option of moving generation onto worker threads later.

### Main loop
- Simulation runs on a fixed timestep (60 Hz, `engine/core/fixed_timestep`, integer nanoseconds). A frame may run zero or several ticks. `render(alpha)` blends between the last two simulation states.
- Gameplay code lives in `tick()`, uses `ctx.tickSeconds` and never reads real frame time.
- `Input::pressed/released`, the mouse deltas and the wheel are tick-scoped. `engine::run` clears them after each tick, so every press reaches exactly one tick. Read them in `tick()`, not in `render()`.

### Rendering
- Single forward pass with one directional light, ambient light and distance fog. The look is low-poly / flat-shaded.
- Keep draw calls few: batch by shader and texture array, and avoid per-object GL state changes.
