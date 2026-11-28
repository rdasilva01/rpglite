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
./build/rpglite.exe --screenshot out.png                  # render 60 frames, save the last as PNG, exit
ctest --test-dir build --output-on-failure                # run all tests
./build/rpglite_tests.exe -tc="FixedTimestep*"            # run tests whose name matches (doctest filter)
```

- Run CMake from PowerShell, not Git Bash. Under Git Bash, MSYS2's `cc.exe` fails CMake's compiler check.
- Check visual changes with `--screenshot` (save to the scratchpad) and read the PNG back. Debug builds also log GL driver errors through the debug callback.
- Game keys:
  - Tab cycles the views: Scene / Materials / Patterns.
  - F5 reloads `shaders/` and `data/materials.txt` without a rebuild.
  - F2 toggles linear vs gamma lighting.
  - Space pauses the scene orbit.
  - Esc quits.
- Command-line options: `--view scene|materials|patterns` picks the starting view, and `--gamma-lighting` starts in gamma mode.
- In the gallery views, the window title shows the recipe of the tile under the mouse.
- Add `--no-vsync` to measure raw frame times. The window title shows the average and worst frame time.
- For performance checks, use a separate `build-release` dir configured with `-DCMAKE_BUILD_TYPE=Release`. Debug-build frame times are not meaningful.
- Executables are linked fully static (`-static`) and need only Windows system DLLs.

## Architecture

### Engine / game split
- `engine/` is a static library and knows nothing about the RPG. Modules:
  - `app`: the main loop
  - `core`: logging, file reading and the fixed timestep
  - `platform`: SDL3 window, input, time and screenshots
  - `gfx`: GL loader, shaders, meshes, texture arrays and colors
  - `math`: vec/mat (header-only), hashing and tileable noise. Add quaternions only when needed.
  - `proc`: patterns, texture recipes and baking, and the materials-file parser
- `game/` holds the RPG: world generation, the player, the camera controller and later all gameplay systems.
- Dependencies point one way only: `game` → `engine`. If game code needs something generic, add it to the engine in a generic form.
- Only `engine/platform` and `engine/app` include SDL headers. Engine headers forward-declare SDL types, and game code never sees SDL. Keys use `engine::Key`, whose values are USB HID codes and therefore equal SDL scancodes.
- The game implements `engine::App` (`init` / `tick` / `render` / `shutdown`). `engine::run` owns the window, input and main loop.

### OpenGL access
- `engine/gfx/gl.h` is a hand-written loader. Only functions in its `RPGLITE_GL_FUNCTIONS` X-macro list exist. To use a new GL function, add a line there.
- Functions and constants have no prefix and live in namespace `gl`: `gl::Clear(gl::COLOR_BUFFER_BIT)`. Never include `<GL/gl.h>` or `SDL_opengl.h`.
- `RPGLITE_GL_OPTIONAL_FUNCTIONS` holds functions that may be null (currently the debug callback).

### Math conventions
- `Mat4` is column-major and default-constructs to identity.
- Right-handed coordinates, Y up. The camera looks down -Z, and clip-space z runs from -1 to 1 (GL default).
- `A * B` applies `B` first.
- Never name variables `near` or `far`; windows.h defines them as macros.

### Meshes and shaders
- Geometry is built on the CPU in `MeshData` (no GL calls, so it's unit-testable) and uploaded with `Mesh::upload`.
- `LitVertex` attribute locations are 0 = position, 1 = normal, 2 = color, and shaders must use those `layout(location)`s.
- Faces don't share vertices, which gives the flat-shaded look. Counter-clockwise faces are fronts, and back faces are culled.
- Combine static objects into one `MeshData` so they draw in one call.
- Shaders live in `shaders/` and are read at runtime from the source tree (`RPGLITE_ASSET_DIR`). GLSL 330 has no includes, so shared helpers are duplicated.
- `Shader::build` / `loadFiles` keep the old program if the new one fails, so hot reload can't break the game. Look up uniform locations again after a reload.

### Color pipeline
- Every color input (vertex colors, light colors, clear color) is an sRGB palette value.
- `lit.frag` converts inputs to linear, lights in linear space, and writes sRGB itself into a plain (non-sRGB) framebuffer. Don't enable `GL_FRAMEBUFFER_SRGB`.
- Linear is the default because it keeps shaded faces pastel. Gamma mode (F2) exists for comparison.
- Ambient light is a light, cool sky/lavender blend. Warm or saturated ambient multiplied by pastel albedo turns shadows muddy brown.

### Procedural textures (no image assets)
- The repo contains no texture image files.
- Every material lives in `data/materials.txt`, whose header documents the format. To add a material or palette, edit that file, not C++ code.
- A material is:
  - a named palette: 1–8 slots referring to `game/palette.h` colors by name. Convention: 0 base, 1 shade, 2 highlight, 3 ink.
  - layers, each a pattern plus paint rules: `all`, `ink`, `gap`, `v<X`, `v>X`.
- A pattern (`engine/proc/pattern.cpp`) returns `{ink, value}` per integer pixel:
  - `ink` is the pattern's marks.
  - `value` is random per region (brick, cell, plank...) or the noise value.
- Patterns must tile: x and y wrap, and the noise lattice wraps. `pattern_test.cpp` checks every kind.
- To add a pattern kind:
  - add the enum value
  - add a `kPatternInfo` row (name, params, defaults)
  - add a case in `samplePattern`
  - document it in the header of materials.txt
- `game/Materials` bakes everything on the CPU into two texture arrays:
  - `textures()` has one layer per material.
  - `previews()` has every pattern on every palette, for the Patterns view.
- Materials are found by name (`layerOf`), so layer numbers can change on reload. Meshes that use them are rebuilt after F5.
- A material's seed is `hashString(name)`, so renaming a material changes its look. Previews share one fixed seed.
- `Gallery` draws 2D pages at the largest whole-pixel scale that fits, using `unlit.*` shaders and an orthographic, y-down pixel projection.

### Determinism
- All procedural generation is a pure function of `(world seed, coordinates/ids)`. This covers terrain, textures, villages, loot and pets.
- Use the stateless hashes in `engine/math/hash.h` (`hash2(x, y, seed)`, `hashCombine`, `unitFloat`), seeded per chunk or entity. Never use `rand()`, `std::random_device` or a shared global RNG stream in generation code.
- `noise_test.cpp` pins exact hash outputs. If a test fails there, every generated world and texture has changed.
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
