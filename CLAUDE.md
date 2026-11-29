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
- **Round chibi characters.** The world is pixel-textured and low-poly, but characters and creatures are smooth, round and outlined (see Characters, Creatures).
- **Character appearance = race + class + equipment.**
  - There will be several classes, each with its own base outfit: what the character wears with nothing equipped.
  - There will be many playable mythical races, differing in body proportions, skin colors and features (ears, horns, tails, wings...).
  - Equipped items will later replace pieces of the outfit.
  - Character code must assemble the figure from these parts. Never hard-code a single look.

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
./build/rpglite.exe                                       # run the game (F10 saves and quits)
./build/rpglite.exe --quit-after 180                      # smoke run: exits by itself after 180 frames
./build/rpglite.exe --screenshot out.png                  # render 60 frames, save the last as PNG, exit
ctest --test-dir build --output-on-failure                # run all tests
./build/rpglite_tests.exe -tc="FixedTimestep*"            # run tests whose name matches (doctest filter)
```

- Run CMake from PowerShell, not Git Bash. Under Git Bash, MSYS2's `cc.exe` fails CMake's compiler check.
- Check visual changes with `--screenshot` (save to the scratchpad) and read the PNG back. Debug builds also log GL driver errors through the debug callback.
- Game keys:
  - F1 cycles the views: World / Showcase / Materials / Patterns / Characters / Creatures.
  - F5 reloads `shaders/` and every `data/` file without a rebuild.
  - F2 toggles linear vs gamma lighting.
  - F4 (held, World view) fast-forwards the time of day 90x: an hour in under a second.
  - F10 quits (saving first, like closing the window). In the World view F6 saves now and F9 goes back to the last save (see Saving).
  - World view (action-game controls):
    - The mouse is captured and always turns the camera; the wheel zooms.
    - Player: WASD moves relative to the camera, Shift sprints, Space jumps.
    - E interacts with what the prompt shows (pick up, open, talk, use a crafting station); holding E on a station the player placed picks it back up. Q drops one item from the hand slot, Ctrl+Q the whole stack. 1-8 pick the hand slot.
    - Tab or I opens the inventory (with the hand-crafting panel), K the Skills window. While a window is open the cursor is free and the camera and player stop; Tab/I or K (or E for a chest or a station) closes it.
    - Esc closes the open window; with none open it releases the mouse, and a click in the game takes it back.
    - Combat (only while the game has the mouse): LMB attacks with the item in hand (clicks during a swing chain the combo; hold to charge or draw), RMB is the weapon's second move (sword guard, axe, hammer and pickaxe charged blows, spear lunge, dagger backstep, staff frost nova; with a bow it aims over the shoulder). C or Left Alt dodge-rolls where WASD points.
    - Gathering: swing an axe at a tree or a pickaxe at rock and ore (see Gathering); E picks berries, sticks, stones, flowers and mushrooms.
    - Crafting: in a crafting window click a recipe, then Craft (shift-click: up to five); the wheel scrolls the list. With a station's item in hand (workbench, campfire, furnace, anvil) a see-through preview shows where it goes (mint: it fits; rose: it doesn't, and why, over the hotbar): LMB places it, RMB turns it. With food in hand, RMB eats it.
    - F3 toggles a free-fly debug camera: the mouse looks, WASD, Space/Ctrl for up/down, Shift for fast.
  - Showcase view: Space pauses the orbit. Characters and Creatures views: Space turns the lineup around.
- Command-line options:
  - `--view world|showcase|materials|patterns|characters|creatures` picks the starting view.
  - `--seed N` sets the world seed (default 1337).
  - `--spawn x,z` starts the player there instead of at `findSpawn`.
  - `--camera yaw,pitch,distance` sets the starting follow camera (radians, radians, meters). The distance isn't clamped, so far overviews work.
  - `--gamma-lighting` starts in gamma mode.
  - Saving (see Saving):
    - `--save-dir <dir>` loads and saves the world's save in that directory instead of the user data directory (`%APPDATA%\rpglite\saves\`).
    - `--new-game` doesn't load the save; the next save replaces it (and the old one becomes the `.bak`).
    - `--save-on-exit` also saves when the run ends by itself (`--quit-after`); F10 and closing the window always save.
    - `--autosave <seconds>` sets the time between autosaves (default 180; 0: none). `--reload-after <seconds>` presses F9 once after that much simulated time.
    - Test runs never touch the real save: a run with `--quit-after`, `--screenshot`, `--freeze-after`, a `--view` other than world, or any option that sets up a scene or drives the player (`--spawn*`, `--give*`, `--drop*`, `--place`, `--ui`, `--camera`, `--time`, the look, combat, gathering and creature options: `kTestOptions` in start_options.cpp) neither loads nor writes it. With `--save-dir` it loads and saves there, and the start options apply over the loaded save (those that move the player also set the camera and the respawn point). Use a scratch `--save-dir` for every check.
    - End to end: `--save-dir <scratch> --save-on-exit --seed 1337 --spawn 154,-305 --hand stone_axe --autoharvest --give apple:5 --ui chest:take --quit-after 1600` fells a tree, takes from the starter chest and saves; then `--save-dir <scratch> --seed 1337 --quit-after 250 --screenshot out.png` shows it all back ("Loaded"). `--autosave 2` shows "Saved".
  - Gathering and skills:
    - `--skills woodcutting=10,mining=5.9` starts with those levels (a fraction: that far into the level, so `=4.95` levels up on the next XP).
    - `--spawn-near-ore <tier 1-5|ore item|deposit>` starts a step from the nearest ore deposit of that tier (searching chunk rings out to 3 km), facing it, the camera to the side; no starter chest then.
    - `--autoharvest` walks to the nearest thing the tool in hand can gather (what's in front first; gated ones are skipped) and swings at it until it's gathered, then stands still (the drops stay in view). Tree falls: `--seed 1337 --spawn 154,-305 --hand stone_axe --autoharvest --camera -1.6,-0.2,7 --freeze-after 3.9 --quit-after 30000` (the fell is about 3 s in; add `--skills woodcutting=1.8` for a level-up). A gate: `--spawn-near-ore 2 --attack pickaxe:1 --freeze-after 1.1 --quit-after 20000`.
  - Crafting:
    - `--ui crafting[:<station>[:<recipe>]]` opens the crafting window of the nearest such station within reach (placing one in front of the player when there's none), that recipe selected; `--ui crafting` alone is the inventory's hand crafting. A locked recipe: `--spawn-at smithy --ui crafting:anvil:iron_sword --skills smithing=6`.
    - `--spawn-at smithy` starts in front of the nearest town's furnace and anvil, facing them (`--camera` turns the view; no starter chest).
    - `--place <station>,...` sets stations down in front of the player (the first ahead, the next fanned out to the sides): `--seed 7 --camera 2.7,-0.3,6.5 --place campfire,workbench --time 22` is a camp at night. `--hand workbench` shows the placement preview, `--place workbench --hand furnace` a blocked one.
    - `--give <item>[:<count>],...` puts items in the inventory; `--drop <item>[:<count>],...` lays them on the ground ahead in rows of eight (no starter chest then): the tier ladder's 40 weapons and tools are five rows (`--seed 42 --spawn 30,10 --camera 0,-1,8.5`).
    - `--eat` starts eating the food in hand half a second in: `--hand cooked_meat --vitals 40,50,100 --eat --freeze-after 1.75 --quit-after 6000` shows the heal number (`--freeze-after 1.15`: the bite).
  - Time and weather: `--time <hours>` starts at that hour of the day (default 10, mid-morning); `--day-minutes <m>` sets the real minutes per game day (default 24); `--weather rain|clear|auto` forces the weather (default auto: the seed's schedule, always dry on the first day).
  - The player's look: `--race <id>`, `--class <id>` (a class, or a villager role), `--hair <style>`, `--hair-color <material>` (ids from data/characters.txt; default human adventurer). `--seed 42 --spawn 30,10 --race elf --class mage --camera 3.14,-0.15,3.2` is a front view of the player.
  - For screenshots of the gameplay UI:
    - `--ui inventory|chest|skills|released` opens a window at start (chest: the starter chest, lid open), or starts with the mouse released, which shows the controls; `--ui crafting...` see Crafting. `--ui chest:take` opens the starter chest, shift-clicks its first stack into the inventory and closes it again.
    - `--give-all` puts a stack of every item in the inventory (and shows pickup toasts).
    - `--drop-all` lays one of every item on the ground in front of the player, already settled.
    - `--spawn-near <item>` starts next to the nearest pickable prop giving that item (stick, stone, flower, mushroom), or a thing picked by hand that gives it (berries: a berry bush), with the camera to the side so it shows.
    - `--seed 42 --spawn 30,10` is an open clearing with the starter chest in view.
  - `--spawn-at hut|village|town|smithy` starts at the nearest one (to the spawn, or to `--spawn`): on its main road a few steps from its heart (a hut: in front of its door), facing the heart. The `--camera` yaw then turns the view from there: `--spawn-at town --camera 0,-0.8,110` is an overview, `--camera 0,-0.4,16` a plaza view.
  - `--talk <role|stall|any>` puts the player in front of the nearest villager of that role (`stall`: a vendor at a market stall), talking, with the camera to a clear side: `--spawn-at town --talk stall`, `--spawn-at hut --talk any`.
  - Creatures:
    - `--spawn-near-creature <species>` starts a few meters from the nearest group of that species (ids in data/creatures.txt), facing it with a clear view, standing still so it doesn't notice yet; the camera looks from a little to the side (`--camera` turns it further). There's no starter chest then.
    - `--hit-nearest N` deals N damage to the creature nearest the player a second in: `--spawn-near-creature sheep --hit-nearest 999` shows a death and its loot, `--spawn-near-creature wolf --hit-nearest 1` a pack fight, `--spawn-near-creature deer --hit-nearest 1` a herd fleeing.
    - `--crowd <species>,<count>` adds that many more around the player, in groups of five (stress tests).
  - Combat:
    - `--hand <item>` puts an item in the hand slot.
    - `--attack <class>:<step>[:<t>]` holds the first item of that weapon class (`unarmed`: bare hands; `dodge`: the roll) and shows its step-th attack (1 = the first): frozen at normalized time t (`--attack sword:1:0.36`), or replayed over and over without t (keeping the player's facing, so a side camera works; replays don't pay stamina or mana).
    - `--aim` aims the bow from the start; `--vitals h,s,m` starts with that health, stamina and mana (held there); `--defeat` knocks the player out half a second in (`--quit-after 7000` shows the defeat screen).
    - `--autofight` walks up to the nearest creature and clicks at it: `--crowd slime,6 --hand wooden_sword --autofight` is a fight.
    - `--freeze-after <seconds>` stops the world after that much simulated time (rendering goes on), for screenshots of an exact moment: `--attack staff:2 --freeze-after 0.45 --quit-after 5000` catches the frost nova. The simulation is deterministic, so a moment always looks the same.
  - Screenshots run in real time, and frames are fast (a Debug frame is well under 1 ms, so 1000 frames is only a second or two of simulation): villagers need a few seconds to spread out, so use `--quit-after 3000` or more with `--screenshot` for town scenes, and 6000-15000 for creatures to settle into grazing or to flee.
  - Ambient life takes simulated seconds to fill in (an open scene runs ~3000 frames a second): `--freeze-after 15 --quit-after 50000`. Good spots: `--seed 7 --camera 1,-0.12,14` (a landscape for the times of day), `--seed 1337 --spawn 154,-305` (a meadow: butterflies), `--spawn-at town --camera 0,-0.4,16 --time 22` (the plaza at night), `--spawn-at village --camera 3.1,-0.2,30 --time 8` (chimney smoke), `--weather rain`. `rpglite_tests -tc="ambient life: meadows" --no-skip` lists more meadows.
- In the gallery views, the window title shows the recipe of the tile under the mouse. In the World view it shows the position and chunk stats.
- Add `--no-vsync` to measure raw frame times. The window title shows the average and worst frame time, and the exit log line shows the average.
- The exit log also prints the average time to generate a world chunk (terrain and props) and to build a detail mesh, the villagers' and creatures' costs (simulation per tick, posing and drawing per frame), combat's (the player's combat and projectiles per tick, particles alive, moving them and building the effects batch), gathering's (per tick, and the props waiting to grow back) and the ambience's (ambient life per tick, the sky's draws, the ambient effects batch, and what's alive at exit).
- In the World view the window title starts with the day and time (` rain` while it rains, ` >>` while F4 fast-forwards).
- For performance checks, use a separate `build-release` dir configured with `-DCMAKE_BUILD_TYPE=Release`. Debug-build frame times are not meaningful.
- Executables are linked fully static (`-static`) and need only Windows system DLLs.

## Architecture

### Engine / game split
- `engine/` is a static library and knows nothing about the RPG. Modules:
  - `anim`: rigs, poses, skinning matrices, sockets and pose layering (`rig.h`)
  - `app`: the main loop
  - `core`: logging, file reading and atomic writes (`file.h`), the fixed timestep and helpers for parsing the data files (`text.h`)
  - `platform`: SDL3 window, input, time, screenshots and the user data directory (`paths.h`)
  - `gfx`: GL loader, shaders, meshes, texture arrays, colors, and effects: `FxBatch`/`FxRenderer` and particles (see Particles)
  - `ui`: the bitmap font, the 2D quad batch (`UiBatch`) and its renderer
  - `math`: vec/mat/frustum (header-only), hashing and noise (tileable or not). Add quaternions only when needed.
  - `proc`: patterns, texture recipes and baking, and the materials-file parser
- `game/` holds the RPG: world generation, the player, the camera controller and later all gameplay systems.
  - It builds as the `game` static library, so tests can link it. `game/main.cpp` is the only file outside the library.
  - Terrain and world code live in `game/world/`.
  - The player's movement, controller (body, animation layers, health, defeat) and follow camera live in `game/player/`; weapons, attacks, projectiles and their drawing in `game/combat/`; characters (data, assembly, animation, drawing) in `game/character/`; villagers and dialogue in `game/npc/`; animals and monsters in `game/creatures/`.
  - `RpgApp` (`game/rpg_app.*`) wires the systems together: loading and reloading data, the tick order, what to draw (the camera, the frame's sky and lighting, the character draw list, the effects batch). The command line (`RpgOptions`, `parseStartOptions`) and the setup and drivers it asks for (`--spawn-at`, `--talk`, `--autofight`...: RpgApp members defined there) live in `game/start_options.*`; `main.cpp` only calls them. Systems' own logic lives in their modules (`PlayerController`, `PlayerCombat`, `Gathering`, `Workshop`, `Eating`, `Villagers`, `Creatures`, `AmbientLife`...), and the drawing in `WorldRenderer`. Keep it that way: new systems get modules of their own, and RpgApp only wires them.
  - Items, inventories and loot tables live in `game/items/`, the HUD and windows in `game/ui/`, and interaction in `game/play/`.
  - Skills (data, XP, levels) live in `game/skills/`; gathering (resources, tools, gates, felling) in `game/gathering/`; crafting (recipes, stations, placing them, the workshop) in `game/crafting/`; eating in `game/play/eating.*`.
  - The time of day, the sky's contents, the weather and ambient life live in `game/env/`; drawing the World view (`WorldRenderer`, `SkyRenderer`, the camera fade) in `game/render/`.
  - Saving and loading lives in `game/save/` (the format, the save file and its thread, and RpgApp's capture and restore in `game_state.cpp`: RpgApp members, like start_options.cpp).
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
- `Mesh` uploads any vertex format described by a `VertexLayout`.
- Objects and props:
  - Built on the CPU in `MeshData` with `LitVertex` (no GL calls, so it's unit-testable).
  - Attribute locations are 0 position, 1 normal, 2 color, 3 uv, 4 layer.
  - Faces don't share vertices, which gives the flat-shaded look. Counter-clockwise faces are fronts, and back faces are culled.
  - Combine static objects into one `MeshData` so they draw in one call.
  - Low-poly shapes: `addTriangle`, `addQuad`, `addBox`, `addCylinder` (N-sided prism, optional taper), `addCone`, `addDisc`, `addIcosphere` (faceted, with optional deterministic jitter for rocks and canopies). They box-map textures like the terrain. `Surface::doubleSided` also emits back faces, for thin cards like grass blades.
  - Smooth shapes (shared vertices, smooth normals, outline-able): `addEllipsoid`, and `addLathe(profile)`, a surface of revolution around +Y from (radius, y) points top to bottom; end it with radius 0 to close it. Lathes make cones, horns, ears, bells and domes; orient and squash them with `append(model, transform)`.
  - `addPolygon` is a convex polygon box-mapped in model space, so faces built with it share one texture grid (buildings: log stripes run on across walls and gables). `addQuad` and `addBox` instead start the texture at each face's corner.
  - Build a model once in local space, then stamp it with `append(model, transform)`: normals use the inverse transpose, and mirrors keep their winding. Reserve the total first when stamping many.
- Skinned meshes: `SkinnedMeshData` (`engine/gfx/skinned_mesh.h`) holds 44-byte `SkinnedVertex`es: the lit attributes plus location 5 = (bone, flags) as two bytes. `append(part, transform, bone, flags)` adds any `MeshData`, every vertex bound rigidly to one bone; `kVertexNoOutline` keeps a part out of the ink outline. `Mesh::upload` takes it.
- Wind sway: the vertex color's alpha is a sway weight (`Surface::sway`, 0..1).
  - Plain surfaces are 0 (the `Surface` color's own alpha is ignored), so only foliage moves. `fadeSwayToBase(height)` keeps a model's roots still.
  - `lit.vert` moves weighted vertices sideways in world space with `uTime`, phased by world position so neighbors differ. A weight of 1 moves about 10 cm.
  - `uTime` wraps every 60 s, and every sway frequency is a whole number of cycles per 60 s, so the wrap doesn't jump. The same holds for everything else animated in shaders (water, candle flicker, twinkling stars); the day/night cycle never goes through `uTime`.
- Foliage bends away from whatever walks through it: `lit.vert`'s `uPushers[8]` (xyz the feet, w the reach) push swaying vertices aside and down, scaled by their sway weight, only between knee and head height (tree crowns stay put). `RpgApp::collectPushers` fills it with the player (0.9 m) and the villagers and creatures nearest it.
- Terrain:
  - Uses its own 16-byte `TerrainVertex` (position + layer), with vertices shared across the grid.
  - `terrain.frag` computes the flat face normal from `dFdx`/`dFdy` of the world position, and uses box mapping for UVs.
  - Each triangle takes its material from its last vertex (`flat` qualifier, GL provoking vertex), so material borders are triangle-shaped.
- Shaders live in `shaders/` and are read at runtime from the source tree (`RPGLITE_ASSET_DIR`).
- `loadShaderSource` supports `#include "file"`, relative to the including file. Shared lighting and fog live in `shaders/common/lighting.glsl`.
- `Shader::build` / `loadFiles` keep the old program if the new one fails, so hot reload can't break the game. Look up uniform locations again after a reload.
- `game/lighting.*` holds the lighting values (`LightingSettings`; `defaultLighting` for the views without a time of day) and sets the shared lighting uniforms on any shader that includes `lighting.glsl`. `lightingFor(sky)` (`game/env/time_of_day.h`) makes them from the time of day.
- `lighting.glsl` is split in `lightSurface` (sun + hemisphere ambient + lamps, in working space) and `finishSurface` (fog, back to sRGB); `shadeSurface` does both. Lamps: up to 12 warm point lights (`LightingSettings::lamps`, `lampCount`, `lampColor`, `lampIntensity`), their falloff capped and stepped on the 16 px/m grid, so pools of light are pixel art.
- `lit.frag` extras: the camera fade (see Rendering) and the night glow: texture layers in `uGlowLayers` (window `glass`, `lantern`, the campfire's and furnace's `embers`) light up in `uGlowColor` (Butter) as `uNightGlow` rises, keeping the texture's detail, with a slow per-pane variation and a candle flicker. Characters share `lit.frag` but never set these, so they're off.
- `lit.frag`'s `uGhost` (0..1) dithers that share of the fragments away (the camera fade's Bayer threshold), so a mesh reads as see-through without blending: `WorldRenderer::drawGhost(frame, tint, draw)` draws the station placement preview that way, tinted toward `tint` with `uFlash`/`uFlashColor`.

### Color pipeline
- Every color input (vertex colors, light colors, clear color) is an sRGB palette value.
- `lit.frag` converts inputs to linear, lights in linear space, and writes sRGB itself into a plain (non-sRGB) framebuffer. Don't enable `GL_FRAMEBUFFER_SRGB`.
- Linear is the default because it keeps shaded faces pastel. Gamma mode (F2) exists for comparison.
- Ambient light is a light, cool sky/lavender blend. Warm or saturated ambient multiplied by pastel albedo turns shadows muddy brown, so even dusk keeps a lavender ambient.
- The light and fog come from the time of day's palette keyframes (`time_of_day.cpp`). By day the sun is fairly low (raking, at most 48 degrees) and stronger than the ambient light (0.8 vs 0.4): this is what makes low-poly facets visible; with a softer sun the terrain looks smooth. At night the key light is a pale moon (0.3) over a stronger cool ambient (Blue/Lavender, 0.57), so night stays pastel and readable.
- Textures are stored mipmapped: nearest when magnified (crisp pixels), trilinear when minified (no shimmer in the distance). UI icons and glyphs use `TextureFilter::Pixel` instead: always nearest, no mipmaps, clamped.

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
- Prop placement follows it too, which keeps prop ids stable and removed props removed.

### World
- `terrainHeight(seed, x, z)` (`game/world/terrain.cpp`) is the single source of the smooth ground height: `rawTerrainHeight` with the settlement grounds flattened in (`shapeTerrain`, see Settlements). The raw height layers:
  - continent noise (seas vs land, where mountains go)
  - hills
  - ridged mountains
  - small bumps
  The drawn mesh interpolates it over 4 m triangles, so anything that must touch the visible ground uses the surface functions below instead.
- Chunks are 16 × 16 quads of 4 m (64 m), and sea level is y = 0.
- `generateChunk` is pure, CPU-only and makes no GL calls. It picks a material per vertex by height and slope (sand, rock, snow, dirt, grass), and adds a flat water quad if the chunk dips below sea level.
- Neighboring chunks must match exactly at their edges. `terrain_test.cpp` checks this, and also that every triangle faces up (a downward one would be culled).
- `World` streams chunks within `viewRadius` (6 chunks, 384 m) of a focus point:
  - It loads the nearest missing chunks first, within a per-frame time budget.
  - It frees chunks past radius + 1.
  - It frustum-culls chunks by their bounding boxes.
  - Fog reaches full strength just before the view edge, which hides chunks popping in. The fog is the sky's horizon color, so far terrain melts into the sky; rain pulls it closer.
- Changing material layers (F5) calls `World::reset`, which regenerates every chunk. Removed props stay removed unless the seed changes.
- `ChunkGround` holds a chunk's grid heights and ground kinds (`Ground`: grass, dirt, sand, rock, snow), exactly as its mesh is built. `sample(x, z)` returns the height, face normal and material of the rendered triangle there. `terrainSurface` / `terrainSurfaceHeight` give the same height and normal anywhere. The mesh differs from the smooth `terrainHeight` by up to a few decimeters between grid points, so anything that must visibly touch the ground uses these.
- `World::surfaceAt(x, z)` (and `surfaceHeight`) answers from the loaded chunk's `ChunkGround`, or `terrainSurface` when it isn't loaded. The player, the follow camera's clamp, dropped items and chests all stand on it. `SurfaceFn` is its callable form; tests pass synthetic shapes.
- `World::addChunkListener(fn)` calls `fn(ground, props)` every time a chunk generates (again after unloading or `reset`), with all the props generated for it, before removed ones are taken out. Per-chunk placement of other things (treasure and settlement chests) hooks in here. It must be a pure function of its arguments and expect repeats.
- `groundAt(seed, x, z)` is the ground kind of the nearest grid vertex, exactly as `ChunkGround` assigns it, without building a chunk (habitats use it).
- `World::groundAt(x, z)` is the material of the rendered triangle there; `World::propsNear(point, radius, kind, out)` copies the loaded props of one kind near a point (trees shedding leaves, lamps, fountains), or of every kind in a `PropKindSet` (a bitset).
- Harvested props (gathering): `World::harvestProp(id, HarvestedProp{regrowAt, standIn, standInVariant, standInScale})` takes a prop away until the clock (`TimeOfDay::totalHours`) reaches `regrowAt`, with a stand-in of the same id in its place meanwhile (a felled tree's stump, a picked bush) or nothing. Like removals it survives streaming (generation applies the map; the chunk keeps the originals in `dormant`) and rebuilds the chunk's colliders and meshes. `regrow(now, focus, keepClear)` (RpgApp calls it every tick) puts back what's due, except loaded props within `keepClear` (24 m) of the player. `harvestedProps()` is the plain map to save; `isHarvested(id)`.
- Placed props (the player's crafting stations): `World::placeProp(prop)` puts one in the chunk under it for good, with an id of a slot of `World::kPlacedLayer` (after every generation layer; the lowest free one); it joins the chunk's props after generation and its listeners, so it's drawn in the chunk's mesh, collides, casts its shadow and is found by `propsNear` like any prop, and comes back with its chunk. `takePlacedProp(id)` takes it away (the slot is free again), `isPlaced(id)`; `placedProps()` is the plain map to save.
- Saves: `World::restore(removed, harvested, placed)` puts a loaded save's maps back and drops every chunk, so they regenerate with them (listeners see them again).
- `World(false)` is CPU-only: chunks, props and colliders without meshes, for tests.
- Terrain textures repeat every 2 m (16 px/m) and should use only pixel-sized detail. Large shapes inside a tile form a visible grid at a distance.

### Props
- `placeProps(ChunkGround)` (`game/world/props.cpp`) is pure: the props of one chunk from `(seed, chunk)`, in a fixed order, each inside its chunk.
  - Each placement pass (trees, bushes, rocks, grass, flowers, reeds, then settlement props, then ore deposits, then the settlements' crafting stations) walks a jittered grid. Every cell rolls its own `Dice`, seeded from the global cell coordinates. Sticks and mushrooms scatter around trees, stones around rocks.
  - New passes go last, in a layer of their own, and only read what earlier passes placed, so existing props keep their ids, positions and looks. New `PropKind`s are appended before `Count` for the same reason.
  - Ore deposits (`PropKind::OreDeposit`, variant = tier - 1: copper, iron, silver, gold, moonstone; `kOreTiers`): 8 m cells on rock, snow and high dirt or grass, out of settlements, 2.4 m clear of other big props. `oreTierAt(height, cold, settlementGap, roll)` (pure) picks the tier: each needs more height and remoteness (gap to the nearest settlement from the chunk's center, `settlementsNear` 520 m), moonstone the cold too, and higher ones come up less. Models: a veined rock (`ore_rock_<ore>`) with faceted crystals (`crystal_<ore>`), more and bigger by tier.
  - Crafting stations (`PropKind::Workbench`, `Campfire`, `Furnace`, `Anvil`; `settlement` in their `PropInfo`): `placeStations` stands each `Settlement::stations` entry inside the chunk upright on the lowest ground under it, in `kStationLayer`, the last layer. Their models are in `station_models.cpp` (`stationModel`, from `BuildingLook`: planks, bark, fieldstone, brick, `metal` (the `metal_iron` material) and glowing `embers`).
  - Low-frequency fields drive the rules: forest density (with clearings), meadows (flower patches), cold (pines, with altitude), blossom groves and shores (reeds). `natureFieldsAt(seed, x, z)` gives them at any point (creature habitats use them); placeProps samples the same noise on a coarse grid.
  - Trees grow only on gentle grass or dirt above the beach. Rocks favor rocky and mountain ground. Nothing stands in water deeper than 0.3 m.
  - Trees and boulders sink in a little, and small props tilt to the slope (`PropInstance::up`).
- `PropKind` lists the kinds. `propInfo(kind)` gives the name, variant count, whether it's a small detail prop, its pickable item id, whether it casts a blob shadow and whether only settlements place it (`settlement`: barrels, crates, wells, fountains, lamp posts, benches, signposts, fences, market stalls, crop rows, woodpiles, haystacks, planters). Their models are in `buildings.cpp`.
- Prop ids are stable: `makePropId(chunk, slot)` packs the chunk and a slot of layer * 4096 + cell (or child) index, so an id doesn't depend on what else got placed. `propIdChunk(id)` finds the chunk back. Changing the placement rules changes ids.
- `PropModels` (`prop_models.cpp`) builds one local-space model per kind and variant, in materials from data/materials.txt (`leaves`, `leaves_light`, `blossom`, `pine`, `bark`, `birch`, `mushroom`, `boulder`, the ore materials), falling back to flat palette colors. It's rebuilt after F5. Foliage textures use only pixel-sized detail, like the terrain.
- Each chunk draws its props in three calls, after the terrain:
  - Blob shadows: black discs laid on the ground mesh, drawn with `unlit` at 16% opacity with polygon offset. `uFade` fades them out with the fog.
  - Big props (trees, rocks, bushes, stumps, logs): one merged mesh, frustum-culled by its bounds.
  - Detail props (grass, flowers, mushrooms, sticks, stones, reeds): a separate mesh, built only for chunks near the focus and drawn within `World::kDetailDistance`. `lit.vert`'s `uSink` sinks them into the ground toward that distance, so they fade out instead of popping.
- Collision (`game/world/collision.h`): a `Collider` is a circle or an oriented box on the ground plane, with a vertical span (`bottom`, `top`) and the `propId` it belongs to.
  - `propCollider` gives trunks, boulders, rocks and stumps a circle and logs a box; settlement props get circles or boxes. Bushes, plants, sticks and stones don't collide. Buildings and town walls are boxes (`appendBuildingColliders`). Buildings should use boxes.
  - `World::collidersNear(x, z, radius, out)` returns the loaded colliders near a point. It fits `ColliderQuery`, which `stepPlayer` takes.
  - `resolveCollisions` pushes a circle out of every collider its height span meets, so low things (logs, rocks) can be jumped over.
- Pickables: `PropInfo::item` is set for sticks (`stick`), stones (`stone`), flowers (`flower`) and mushrooms (`mushroom`). Picking them goes through `Gathering::pick` (they're foraging resources that grow back); a pickable without resource data is removed for good.
  - `World::nearestPickable(point, radius)` returns the nearest one's id, kind, item id and position; `pickablesNear` returns all of them in range.
  - `World::removeProp(id)` removes any prop for good. The id goes into a removed set that survives chunk unloading, generation skips it, and the chunk's colliders and meshes are rebuilt. `removedProps()` is the set saves keep.

### Player
- `stepPlayer` (`game/player/player.cpp`) is pure movement physics. It takes a `PlayerInput`, the camera yaw, a `GroundFn` (ground height at x, z: `World::surfaceHeight` in the game, so the feet sit on the drawn mesh) and an optional `ColliderQuery` (the world's, the chests', the villagers' and the solid creatures' colliders), and makes no GL or input calls. Tests run it on synthetic ground (flat, slope, cliff, shore) and fixed colliders.
- Ground rules:
  - The player follows the ground down walkable slopes instead of hopping off it.
  - Climbs steeper than `maxSlope` (50°) are walls; the player slides along them by trying each axis alone.
  - Walking off a ledge starts a fall.
  - Water deeper than `maxWadeDepth` blocks movement (no swimming yet).
  - After the horizontal move, the player (a circle of `PlayerTuning::radius`, 0.3 m) is pushed out of colliders and keeps only its velocity along them, so it slides around trunks and along walls.
- Tuning values live in `PlayerTuning`: speeds, acceleration, gravity, jump, slope limit, turn speed, stride, collision radius and height.
- `PlayerState` holds the walk-cycle phase and amount. `PlayerInput::keepVelocity` / `keepFacing` let actions drive the body (dashes, lunges, turning toward a target).
- `PlayerController` (`game/player/player_controller.*`, `RpgApp::player()`) is the player character: its model (built from `playerAppearance()`: `--race`, `--class`, `--hair`; `setPlayerAppearance` rebuilds it), body, `CharacterMotion`, vitals and defeat. Each tick: `beginTick`, combat sets a `PlayerDrive` (speed scale, no sprint/jump, a dash velocity, a facing to turn to, hit-stop freeze, i-frames), `move(intent)` runs `stepPlayer` (sprinting drains stamina), `tickStatus` runs the timers. `collect` poses it for a frame: `animateCharacter`, then the combat layers (`PlayerPoseLayers`: the weapon stance, added; the attack or aim layer, overriding the bones it keys the short way round, so spins and rolls fade without unwinding; the grip turning the weapon in the hand), a hit recoil, and the defeat fall. `weaponWorld()` is the held weapon's frame (hand socket times grip); `weaponWorldWith(layer)` evaluates another moment of a swing (weapon trails); `socketWorld(name)` any socket.
- The race's height sets the collision height and the follow camera's target (62% of it).
- Vitals (`PlayerVitals`, `game/player/vitals.h`, pure): 100 health, stamina and mana. Stamina pays for attacks, dodges, blocks and sprinting and regenerates fast after 0.6 s; spending the last of it exhausts the player (no attacks, dodges or sprint, the bar blinks) until it's back to 30%. Mana pays for spells and regenerates slowly after 1.2 s.
- Getting hurt: `RpgApp::hurtPlayer(damage, direction, knockback, attacker)` goes through `PlayerCombat::defend` (i-frames, guards, parries), then `PlayerController::hurt`: health, a Cream flash, knockback with a hop, a 0.35 s stagger (no control; it interrupts the attack in progress unless it's armored) and 0.6 s of i-frames.
- Defeat (`PlayerLife`): at 0 health the player falls onto their back (Falling), the screen darkens with "You were defeated" (Defeated, 3 s), then they're moved to the respawn point (the approach road of the last settlement entered, a hut's door, else where the game started) with everything restored, and the screen fades back in (Returning). Creatures stop hunting a defeated player (`CreaturePlayer::targetable`).
- The blob shadow is an unlit black disc at 28% opacity, tilted to the ground normal (`blobShadow`). It's drawn blended, without writing depth.
- The `FollowCamera` (orbit, zoom) and the player share one yaw convention: 0 looks or faces -Z.
- `FollowCamera::eye` takes an optional `ColliderQuery`: box colliders (walls) between the eye and the player pull it in front of them, so it doesn't end up inside houses. Circles (trunks) and low boxes don't, and neither do distances past the zoom range (18 m, only `--camera` overviews go there).
- The eye is raised above the ground and the sea, so it never ends up inside the terrain.
- World streaming follows the player, or the fly camera while F3 is on.

### Characters
- Every character (the player, villagers, later NPCs) is assembled from data, never a hard-coded look: race + class or role + hair + equipment.
- `data/characters.txt` (format in its header; F5 reloads; errors per line, the old data stays):
  - `race`: height, proportions (head, torso width/height, legs, arms, limb thickness), villager weight, allowed skin, blush, eye and hair colors (hair colors are materials, `hair_<color>` with hatched strands), allowed hair styles, and `feature`s. Feature shapes are a C++ vocabulary parameterized by size, chance and paints: ears (round, pointed, cat, fox, bunny, goat), horns (nubs, swept, curved, antlers), tails (cat, fox, lizard, bunny), wings (dragon, fairy), tusks, beards.
  - `hairstyle`: pieces on the head (cap, tuft, fringe, bob, long, ponytail, bun, spikes, braids, pigtails, mohawk). Hats hide the top pieces; hoods hide all but the fringe.
  - `class` (playable) and `role` (villagers: villager, farmer, vendor, guard, innkeeper, woodcutter, hermit): an outfit, one piece per slot (head, chest, legs, feet, hands, back) from a C++ vocabulary (tunic, robe, vest, padded, dress, apron, shirt; pants, shorts, skirt; shoes, boots; gloves; hood, wizard_hat, cap, bandana, helmet, straw_hat, circlet; cape, cloak, quiver, backpack), painted `main`/`trim`/`accent` with palette colors, materials, `skin` or `hair`. Options `a|b|c` and several lines per slot are alternatives villagers pick from; the player gets the first.
- `Appearance` (`game/character/appearance.h`): race, outfit id, skin, eyes, hair style and color, `variation` (0 = first of everything), feature bits, and `equipment[slot]` overrides that replace the outfit's piece (kind None takes it off). `defaultAppearance(db, race, outfit)` for the player; `randomAppearance(db, seed, role)` is a pure function of the seed (race by weight). `resolveOutfit` decides the worn pieces.
- `buildCharacter(db, appearance, layerOf)` (`character_builder.cpp`, pure CPU) returns a `CharacterBuild`: a `SkinnedMeshData` in the rest pose (feet at the origin, facing -Z), its `Rig` and a `CharacterShape` (bone indices, height, scale, radius, bounds, which ears/tail/wings).
  - The figure is laid out in human units (1.45 m: big head, small body, stubby limbs), shaped by the race's proportions, then scaled to the race's height.
  - Smooth ellipsoids and lathes only, so the outline works. Paired parts are built on the right and mirrored. Eyes, cheeks, tusks, inner ears and buttons are flagged no-outline.
  - Arms turn around a ball centered on the shoulder pivot, on the torso's edge, so they stay attached however they swing (a test checks every race).
  - Missing materials fall back to flat colors; unknown races and styles to the first defined.
- The humanoid rig: root (pelvis) -> body -> head -> ears, hair (ponytail, braids); body -> arms, wings, cape; root -> legs, tail_1 -> tail_2 -> tail_3. Up to `kMaxCharacterBones` (32). Limbs hang straight down at rest.
- Sockets (`Rig::socket(name)`, frames follow the bone; at rest x right, y up, facing -Z): `hand_r` (weapon grip), `hand_l` (shield), `back`, `head_top`. World transform: `characterWorld(pos, yaw) * engine::socketTransform(rig, boneTransforms, socket)`; the player's last rendered bone transforms are `RpgApp::playerBoneTransforms()`.
- Rigs and poses (`engine/anim/rig.h`, generic: quadrupeds just list other bones):
  - `Rig`: bones (name, parent, pivot relative to the parent) in parent-first order, sockets. Vertices are stored in model space at rest, so the skinning matrix is `transform * translation(-restPivot)`.
  - `Pose`: per-bone Euler rotation (`eulerRotation`: X first, then Y, then Z; limbs: x swings, z splays; heads: x nods, y turns), per-bone scale (in the bone's frame around its pivot, after the rotation, carried to its children: squash and stretch) and a root offset. `mirrorRotation` gives the other side's.
  - With scaled bones the skinning matrices aren't rigid, so `character.vert` and `character_outline.vert` move normals by the cofactor of the matrix (det * inverse transpose, renormalized later); `engine::skinNormal` is the CPU twin, for tests.
  - `boneTransforms`, `skinMatrices`, `socketTransform` are pure. Layers: `blendPose(base, layer, weight, mask)` (override; lerps rotations and scales) and `addPose` (additive; adds rotations and each scale's difference from 1) with per-bone masks from `subtreeMask` / `maskUnion`; `rightArmMask` and `upperBodyMask` are the humanoid ones for attacks.
- `animateCharacter(shape, rig, CharacterMotion, pose)` (`character_anim.cpp`, pure) is the base layer: breathing, walk cycle, jump and fall (blended in by `air`), talking gestures, head look, and secondary sways (ears, tail, wings, cape, ponytail). Attack layers go on top with `blendPose`. `poseMatrices` turns a pose into the shader's bone arrays.
- Drawing (`CharacterRenderer`): one draw per body with `character.vert` (a `uBones[32]` array) and `lit.frag`, one per outline with `character_outline.vert` + `outline.frag` (inverted hull; no-outline vertices collapse), then blob shadows. `CharacterInstance` carries the model, world matrix, skinning matrices, `flash` (0..1, `lit.frag`'s `uFlash`: a Cream hit flash) and shadow. `kOutlineWidth` in rpg_app.cpp sets the ink width.
- The Characters view (`CharacterLineup`) shows every race (adventurer), class (human) and role in rows, idling, with labels.

### Villagers
- `residentsOf(seed, settlement, db)` (`game/npc/residents.h`) is pure: huts 1 (woodcutter or hermit; "Mara's Hut" is Mara's), villages 1-2 per house (villagers, farmers), towns about one per building, a vendor per shop, market hall and stall, an innkeeper per tavern and 2-4 guards. Each has a stable id, a syllable name (`villagerName`), a role, an `Appearance` from its id, a home (its Door spot) and a leash.
- `Villagers` (`game/npc/villagers.h`, pure, no GL) spawns a settlement's residents when it comes within 150 m and drops them past 190 m (capped at 200), and runs them in `tick()`:
  - They walk along a `WalkGraph`: the settlement's spots (not vendors') linked where the straight walk is clear of buildings, walls, solid props and the crafting stations (`walkClear`), built once per settlement.
  - Idle (glance around) -> walk to a linked spot (benches and wells: linger longer; others' doors are off limits) -> idle. Stuck for 2.5 s: think again from the nearest spot. Vendors stay behind their stalls; guards walk streets and plazas; innkeepers and hut folk keep near home.
  - Walking is `stepPlayer` with a synthesized input (`walkToward`, `villagerTuning`: slow, no wading), so slopes, water and colliders work as for the player. They steer apart, and collide with each other and the player; the player collides with them (`collidersNear` is in the player's query).
  - Runtime randomness is a hash of (villager id, a counter). Beyond 72 m from the player they freeze.
- Talking: E on a villager calls `talk()`: it stops, turns to the player and says a line in a speech bubble for a few seconds. Lines come from `data/dialogue.txt` (format in its header; per role plus `any`, `first` and later lines, `{name}`, `{settlement}`, `{kind}`, `{role}`, `{goods}`), picked by `DialogueDb::line(role, id, talk count)`, a pure function.
- Danger: `alarm(at, radius)` sends everyone near it (but guards) hurrying home (`Mode::Shelter`, 4.2 m/s) to wait facing their door (vendors: behind their stall) until `kShelterSeconds` pass without another alarm. Player attacks and creatures on the hunt raise alarms (14 m). Player attacks pass through villagers.
- Night: `setHour(hour)` (RpgApp sets it each tick from the clock). At its own bedtime (20:18-22:06, from the id) a villager walks home (`Mode::Home`) to its `door` (its Door spot; vendors: the door nearest their stall) and goes in (`indoors`: not drawn, not solid, no talking, no alarms); it comes out between 5:48 and 7:30 and goes on with its day. Guards and innkeepers (`nightOwl`) stay out. A settlement spawning at night starts with its people in; far (frozen) villagers just go in.
- `VillagerView` builds villager meshes lazily (nearest first, 2 ms per frame), drops them when villagers leave, and draws villagers within 80 m that pass the frustum.
- Release cost (Oakton, 48 villagers, ~38 on screen): 0.04 ms per tick to simulate, 0.08 ms per frame to pose and draw.

### Creatures
- Animals and monsters are data: `data/creatures.txt` (format in its header; F5 reloads it, then every creature respawns; errors per line, the old data stays). A species (`CreatureDef`, `game/creatures/creature_db.h`) has:
  - a body plan from a C++ vocabulary, shaped by proportions in meters (`body quadruped|bird|blob|mushroom length= height= width= legs= head= neck= slope= snout= tilt= feet=`) and a `size`, plus an individual size spread (`vary`);
  - paints per part (`paint body=.. belly=.. head=.. snout=.. legs=.. feet=.. ears=.. inner=.. horns=.. tail=.. spots=.. wool=.. mane=.. eyes=.. beak=.. comb=.. cap=..`: palette colors or materials; unpainted parts fall back along a chain, belly -> body...), and weighted color variants (`look <name> weight=N part=paint...`);
  - features with a chance per individual: ears (round, pointed, long, floppy), horns (nubs, curled, antlers, swept, tusks), tails (puff, bushy, thin, curly, short, fan), wool puffs, spots (patches, dots), comb, beard, mane ruff, nose (button, pig, beak, bill);
  - gait (walk: trot to gallop; hop; waddle; bounce), walk and run speeds, health, attack (damage, range, cooldown, wind-up, knockback), temper (passive, skittish, neutral, aggressive), senses (alert, flee and leash distances), group kind and size (alone, herd, flock, pack), roam distance, habitat (ground kinds, ranges of the nature fields and height, open water nearby), settlement rule (`any`, `near <m> [hut village town]`, `away <m>`), spawn weight, loot table, `solid`, `grazes`, `swims` (floats and paddles on water instead of stopping at the shore).
  - The species: sheep, rabbits (meadows), ducks (shores; they swim), chickens and cows (near huts and villages), deer, foxes, boars, wolves (forests; wolves cold and remote), goats (mountains), slimes in five colors and shroomlings (monsters, far from settlements). Wool, fur and feather materials are in data/materials.txt; drops (wool, raw meat, feather, hide, antler, slime gel, bone, fang, egg) in data/items.txt; loot tables named after the species in data/loot.txt.
- `buildCreature(def, look, features, layerOf)` (`creature_builder.cpp`, pure CPU) builds a `CreatureBuild`: a skinned mesh on an engine rig (rest pose, feet at the origin, facing -Z) and a `CreatureShape` (bone roles, height, length, radius, stride, hop height, how far the neck bends to graze, bounds). `creatureShape(def)` gives the shape without building anything (the simulation uses it). Like characters: smooth ellipsoids and lathes only, paired parts built on the right and mirrored, big chibi heads and eyes with a glint and cheeks; eyes, cheeks, spots, nostrils and tusks are flagged no-outline. Rigs (at most 12 bones): quadruped root -> body -> neck -> head -> ears, body -> tail_1 -> tail_2, root -> four legs; bird root -> body -> neck -> head, body -> wings, tail, root -> legs; blob root -> body; mushroom root -> body (stem) -> cap, root -> feet.
- Spawning (`creature_spawn.h`) is a pure function of (seed, 96 m spawn cell): `spawnGroupsInCell` makes up to 5 attempts; each lands on a point, samples its habitat (`sampleHabitat`: surface, `groundAt`, `natureFieldsAt`, open water within 30 m, the gap to the nearest hut, village and town), picks a species whose habitat fits by weight, and stands its members around the point on dry, walkable ground out of buildings (monsters and wolves keep their distance from settlements). Each member gets a stable id (`creatureId`: cell, attempt, member), a look, rolled features and a size. `nearestSpawnGroup` searches outward for a species.
- `Creatures` (`creatures.h`, pure, no GL) is the population:
  - `update` spawns groups whose home comes within 140 m (nearest first, capped at 120 creatures) and drops them when home and members are past 180 m. Kill records (`waitingToRespawn`, `respawnTick`) keep a killed creature away for 5 minutes of simulation ticks, whatever the streaming does. Runtime randomness is a hash of (creature id, a counter).
  - `tick` runs the groups: herds, flocks and packs follow their leader into slots around it (re-rolled now and then), keep apart (by body length) and loosely align; leaders and loners rest (idle or graze) and amble to points within `roam` of home. Movement is `stepPlayer` with a synthesized input (slopes, water, colliders: the world's, the chests', solid creatures and the player), with stuck recovery; swimmers wade in and float at a third of their height below the surface (`CreatureMotion::swim` turns the waddle into paddling, and they cast no shadow there). Beyond 95 m they freeze unless fleeing or hunting.
  - Senses: a creature notices the player within its alert distance after a moment (sooner up close; the distance grows 1.6x for a sprinting player and shrinks to 0.55x for one standing still). Skittish groups watch for 1.3 s, then flee together if the player is still close, picking dry, gentle directions away; passive ones flee only when hurt. Aggressive groups hunt: one attacks while pack mates circle, taking turns (`CreatureGroup::attacker`); an attack is a wind-up, a lunge (bouncers hop) and a hit check at the strike frame (in reach, in front). Neutral ones fight back with their nearby mates when hit and flee when badly hurt. Hunters give up past their leash, far from the player, near a settlement or when the player is defeated, then walk home healing.
- Combat API (for weapons): `near(center, radius)`, `inArc(origin, yaw, halfAngle, reach)` (swings) and `alongSegment(a, b, thickness)` (thrusts, arrows) return `CreatureTarget`s (id, species, feet, radius, height, health) nearest first or along the segment; `hit(id, CreatureHit{damage, knockback, source})` damages one: white flash (`CharacterInstance::flash`), hit recoil, knockback that slides with collisions (lighter ones fly farther), its temper's answer, and at 0 health death: the fall (blobs splat), loot from its table thrown into the `LootSink` (`RpgApp::spawnGroundItem` in the game; rolls are a pure function of seed, id and kill count), a kill record and a `CreatureDeath` event; the rest of its group answers too. The body lies 4 s, then sinks away. `collidersNear` gives the solid ones to the player's query. `freeze(id, s)` is hit-stop (no movement or animation, flash held); `stagger(id, s, source)` makes a parried attacker reel (no attacks for a while); `slow(id, s)` halves its speeds (frost).
- Creature attacks reach the player as `CreatureAttack` events (attacker, damage, direction, knockback) from `tick`; `RpgApp::tickCreatures` turns them into `hurtPlayer`.
- Health is in weapon-damage units (a wooden sword hits for about 8; a wolf has 60).
- Animation (`creature_anim.h`): the simulation leaves a `CreatureMotion` per tick (gait phase and amount, run, air, graze, alert, look, wind-up, strike, hurt, dead), blended for rendering; `animateCreature` poses by plan: trot with diagonal pairs easing into a gallop, hops with trailing hind legs, a rolling waddle with a pumping head and pecks, squash-and-stretch bounces (per-bone scale), breathing, ear flicks, tail wags, grazing that bends the neck down to the grass, wind-ups and lunges, recoils, and death on top (`blendPose` to lying on its side).
- `CreatureView` builds models lazily (nearest first, 2 ms per frame), shared per (species, look, features), and draws creatures within 90 m that pass the frustum, through the `CharacterRenderer` with everyone else. The Creatures view (`Bestiary`) shows every species, then every other color, idling in rows with labels.
- Release cost (100 creatures, ~42 on screen): 0.05 ms per tick to simulate, 0.1 ms per frame to pose them. `rpglite_tests -tc="creatures: timing" --no-skip` times 100 on flat ground.

### Skills
- Skills are data: `data/skills.txt` (format in its header; F5 reloads it; errors per line, the old data stays). A skill has an id, name, group (its heading in the Skills window), icon item, description, an XP curve (shared `curve <base> <growth> [<max>]`, or its own: level L to L + 1 takes base * growth^(L-1) XP, up to level 50), the weapon classes whose damage trains it (`weapons`, `unarmed` for bare hands; one skill per class) with `rate` XP per damage, and small per-level bonuses: `damage` (with its weapons) and `gather` (gathering power on its resources). A new skill is a data-only change; resources point at it by id.
- The skills: woodcutting, mining, foraging (Gathering); melee (sword, axe, spear, dagger, hammer, pickaxe, unarmed), archery (bow), magic (staff) (Combat); smithing, woodworking, cooking (Crafting: XP from data/recipes.txt).
- `PlayerSkills` (`game/skills/skills.h`, pure): total XP per skill id (`all()`: the plain map to save); `addXp` returns a `SkillGain` (levels before and after), `level`, `progress` (XP into the level and needed), `damageScale` / `gatherScale`, `setLevel(level, fraction)`.
- `RpgApp::addSkillXp(skill, xp)` is the entry point: an XP toast, and on a level-up a toast ("Mining 5!"), the same words over the player's head and `levelUpBurst` (`game/skills/level_up.h`: rings and a spiral of Butter, Yellow and Cream sparkles). Combat XP comes from `PlayerCombat::dealt()` each tick, gathering XP from `GatherEvents`, crafting XP from `Workshop::craft`.

### Gathering
- Resources are data: `data/resources.txt` (format in its header; F5 reloads it after items and skills; validated against items, loot tables and skills). A resource covers prop kinds and variants (`find(kind, variant)` is a table lookup), and gives the tool kind and tier it needs (`tool hand`: picked with E), the skill and level it needs and trains, its health, XP, loot table (none: the prop's own item), what stands in its place (`leaves stump 0.8`), its regrowth in game days, how it goes (`fall topple|shatter|vanish`), its chip colors and its bar's height.
- Trees (oak, birch, old oak, blossom, pine; axe, woodcutting 1-8), fallen logs, rocks and boulders, the five ore tiers (pickaxe tier N, mining 1/10/20/30/40) and by-hand things (berry bushes, sticks, stones, flowers, mushrooms; foraging).
- Gates (`checkGate`, pure): the tool kind, then its tier, then the skill level; `gateMessage` says "Needs an axe", "Needs a tier 3 pickaxe", "Needs Mining 12". Each hit gathers `gatherPower`: the tool's power x the attack's damage x its charge x the skill's `gatherScale`.
- `Gathering` (`game/gathering/gathering.h`, pure, no GL; `RpgApp::gathering()`) ticks after combat with a `GatherInput` (the player, the attack in its active phase, the swing id, the tool in hand) and a `GatherWorld` (the World, particles, prop models, loot, skills, seed, clock):
  - The attack's hit shape (arc, thrust, slam) against the tool resources near the player (`World::propsNear` with `ResourceDb::toolKinds()`; trunks and rocks by their collider) hits the best one once per swing: chips in its colors, a little hit-stop and shake (`GatherEvents::hitstop/shake` -> `PlayerCombat::impact`), and its progress bar. A gated hit with a tool clanks (sparks, a jolt) and says why, floating above it, unless the swing hit a creature; a weapon that isn't a tool (a sword, bare hands) only thuds: a few chips, no words.
  - Untouched work heals after 12 s. At 0 health it's gathered: `World::harvestProp` (or `removeProp` for `regrow 0`), XP, and the loot: trees topple (`FallingProp`: they tip away from the player over their base, slow then fast, `fallEndAngle` stops them where the crown meets the ground, they bounce, lie 1.3 s, then sink; dust, shaken-off leaves and the loot land along the trunk), rocks shatter (chips, dust, the loot thrown out).
  - `focus()` is the hint: the tool resource in front (with any tool in hand), its name and bar, or what it needs. `targetInFront` and `nearestGatherable` are the queries (aim assist, --autoharvest). `pick(id, ...)` picks by-hand resources (E).
  - Drops go through `RpgApp::spawnGroundItem`, picked things into the inventory (`giveItems`).
- `GatheringView` (`game/gathering/gathering_view.*`) draws falling props (one lit mesh per kind and variant, uploaded on first use; `clear()` after a materials reload) in the lit pass after chests, and the bars and the hint (a small Cream panel; just a bar while an interaction prompt shows).
- Release cost: about 0.001 ms per tick idle, 0.003 ms while chopping (whole frames stay about 0.23 ms). The ore pass adds about 0.01 ms to a chunk's props when the settlement search is cold, nothing measurable when it's warm.

### Crafting
- Recipes are data: `data/recipes.txt` (format in its header; F5 reloads it after items and skills; errors per line, the old data stays). `RecipeDb` (`game/crafting/recipes.h`, pure): a recipe has an id, `makes <item> [<count>]` (default: the item named like it), `needs <item> [<count>]` lines, a `station` (hand, workbench, campfire, furnace, anvil), the `skill` and level it needs and trains, the `xp` it gives and a `group` heading. `validate` checks every item and skill, and every item's `places`. `at(station, items)` lists a station's recipes by group (in the order groups first appear), then the output's tier, then file order.
- Stations (`Station`, a C++ vocabulary): `stationId`, `stationName`, `parseStation`, and the prop kind each is in the world (`stationProp`, `stationOfProp`). Hand recipes are made from the inventory window; the others at a station standing in the world: the settlements' (see Settlements) or one the player placed.
- The pure rules (`game/crafting/crafting.h`, tested): `timesCraftable` (how many times the container holds every input), `checkCraft` (the skill gate first, then the inputs: `CraftBlock::Skill` / `Missing`), `craft(recipe, times, container, db, level)` (takes the inputs from anywhere, then adds the output, which may land where the inputs were; what doesn't fit comes back as `leftover`), `craftNeedsText` ("Needs Smithing 20").
- The tier ladder (copper, iron, silver, gold, moonsteel; item tiers 2-6, stone and wood are 1): ore -> ingot at the furnace (2 ore and a log; moonsteel also takes a silver ingot), ingots and handles -> pickaxe, axe, sword, spear, dagger, hammer at the anvil, bows and staffs at the workbench (with fiber, slime gel or moonstone). Smithing 1/10/20/30/40 by tier, as Mining is for the ores (woodworking 5/12/22/32/42 for bows and staffs); a tier's pickaxe (`tool pickaxe tier=N`) mines the next tier's ore. By hand: planks, handles, arrows, stone tools, the workbench and the campfire; at the workbench the furnace, the anvil (copper ingots) and wooden weapons; at the campfire food.
- `Workshop` (`game/crafting/workshop.h`, no GL; `RpgApp::workshop()`) ties it to the game through a `WorkshopWorld` (the World, the inventory, item and skill data, particles, the ground and colliders, and callbacks: `give`, `made`, `addXp`, `toast`):
  - `tickPlacement(hand, slot, feet, facing, place, turn, w)`: with an item that `places` a station in hand, `preview()` is where it would go (`placeStation`, `game/crafting/placement.h`, pure: a step in front, its front toward the player, turned by RMB in 45 degree steps; it fits on dry ground under `kPlaceSteepness`, stepping at most `kPlaceMaxStep` under its footprint, clear of every collider in the player's query; else `PlaceBlock::Steep`, `Water` or `Blocked` with `placeBlockText`). LMB places it (`World::placeProp`, a puff of dust) and uses up the item, or toasts why not. While a placeable is in hand LMB and RMB aren't combat's.
  - `gather` makes the stations near the player interactables ("Use Workbench", with its item's icon; placed ones also "Hold: Pick up", which gives the item back: `pickUp`). Using one opens its crafting window (`RpgApp::openCrafting`); walking more than `kUseRange` (3.5 m) away closes it.
  - `craft(request, at, w)`: says why not ("Needs Smithing 20", "Missing Copper Ingot"), else runs `craft`, toasts the output (the rest dropped), gives the XP and plays the station's burst (`StationEffects::craftBurst`: sparks off the anvil, a puff of flame from the furnace's mouth and smoke from its chimney, smoke and a flare from the campfire, shavings off the workbench, motes by hand).
  - `tick` finds the campfires within 60 m three times a second and keeps them burning (`StationEffects::tick`: flames, sparks, a thread of smoke, within 45 m); `fires()` goes to `AmbientInputs::fires`, so campfires glow and light the ground at night like the lanterns.
- `StationGhosts` (`game/crafting/station_view.*`) uploads each station's prop model for the preview, drawn with `WorldRenderer::drawGhost` (Mint where it fits, Rose where not).

### Food
- Food items carry `food heal=N stamina=N mana=N` (data/items.txt). Raw food restores a little (apple 10, berries 6, mushroom 5, raw meat 4, egg 6); campfire cooking much more (cooked meat 30, baked apple 20, mushroom skewer 24, fried egg 22, berry tart 40, hearty stew 70 with stamina and mana).
- `Eating` (`game/play/eating.h`, pure, tested): RMB with food in the hand slot starts it, timed and posed by data/weapons.txt's `eat` attack (the hand up to the mouth, a nod or two; `PlayerPoseLayers` carries the pose when no attack runs). The bite lands at the end of the active phase: `tick` returns `Bite` and RpgApp uses one up, restores its stats, floats "+30" (Mint) over the player and drops a few crumbs; the food shows in the hand until then (`GroundItemModels::drawHeld`). Before the bite a hit, a dodge, an attack, another hand slot or item, a window or a defeat interrupts it and the food is kept. The player walks at half speed meanwhile.

### Main loop
- Simulation runs on a fixed timestep (60 Hz, `engine/core/fixed_timestep`, integer nanoseconds). A frame may run zero or several ticks. `render(alpha)` blends between the last two simulation states.
- Gameplay code lives in `tick()`, uses `ctx.tickSeconds` and never reads real frame time.
- `Input::pressed/released`, the mouse deltas and the wheel are tick-scoped. `engine::run` clears them after each tick, so every press reaches exactly one tick. Read them in `tick()`, not in `render()`.
- Mouse capture (relative mode) is settled at the end of each tick: on in the World view unless Esc released it or a window is open. `RpgApp::playing()` is true while it's captured and no window is open. Read gameplay mouse buttons (attacks) only then, so the click that takes the mouse back never attacks.

### Rendering
- Single forward pass with one directional light, ambient light and distance fog. The look is low-poly / flat-shaded.
- `WorldRenderer` (`game/render/world_renderer.*`) owns the world's shaders (lit, unlit, terrain, characters, effects, sky) and draws the World view pass by pass from a `WorldRenderer::Frame` (camera, the blended `SkyState`, its `LightingSettings` with fog and lamps, the pushers, `uTime`). The other views use `bindPlainLit`, `bindUnlit2D` and `characters()`.
- World draw order: the sky (dome, stars, clouds), terrain (with its water), settlement ground paint, prop shadows, big props (with buildings), detail props, ground items, chests, falling trees, the station placement preview (see-through), characters, creatures and the held weapon (bodies, then outlines, then blob shadows), arrows (and the food in hand while eating), the effects batch (particles, weapon trails, shockwaves, the bow string, bolts, butterflies, birds, lamp halos, rain: one draw), then the UI (gathering bars and hint, combat overlay, floating texts, HUD, windows, speech bubbles).
- Keep draw calls few: batch by shader and texture array, and avoid per-object GL state changes. The sky is three draws (two by day: no stars).
- Camera fade (`shaders/common/camera_fade.glsl`, mirrored in `game/render/camera_fade.*` for tests): world geometry drawn with `lit.frag` doesn't clip into the camera. Fragments closer to the eye than 1.7 m thin out (gone at 0.55 m), and those within 0.9 m of the segment from the eye to the player's head, in front of the player, thin out up to 80%: a 4x4 Bayer threshold on blocks of screen pixels (2 at 900p) discards them, so it stays crisp, costs no extra pass and needs no sorting. Terrain and characters are never faded; the free camera keeps only the near fade.
- Living water (`terrain.frag`, on the water material's layer): a gentle swell of three waves lights the surface (normals from the analytic slope), broken crest dashes ride its tops, the texture drifts a texel at a time, and a few texels glint where the sun or moon reflects toward the eye. On the land, a band of foam laps up and down just above the waterline, with a darker wet band above it. All of it snaps to the 16 px/m grid.

### Time of day, sky and weather
- `TimeOfDay` (`game/env/time_of_day.h`, pure) is the clock: `totalHours()` since day 0, 00:00 (a double, never wraps), `hour()`, `day()`. It ticks in the fixed step (F4: 90x), stops with `--freeze-after` and blends between ticks. A day lasts 24 real minutes by default.
- The sun rises in the east (+X) at 6:00, is highest in the south (+Z) at 12:30 (48 degrees) and sets in the west at 19:00 (`sunDirection`); the moon is opposite it (`moonDirection`), up all night, with a phase a day (`moonPhase`, 0 new .. 4 full).
- `skyAt(hour, rain, day)` is a `SkyState`, blended from 12 palette keyframes (soft pastel day; peach and pink dawn and dusk; lavender and denim night): the sky's zenith and horizon (= fog), the key light (the sun, or the moon while the sun is down; its intensity fades to 0 at the horizon, so the swap never shows), ambient sky and ground colors and intensity, cloud colors, the sun's halo, and `daylight`, `night`, `stars` and `clouds` amounts. The day keys equal the old fixed lighting. Rain greys it toward stone (slate at night), dims the key light and fills in the clouds.
- Systems read the time through `RpgApp::clock()` and `sky()` (as of the last tick): villagers get `setHour`, ambient life the `SkyState`; render blends the clock between ticks and recomputes the sky.
- Weather (`game/env/weather.h`): `rainAt(seed, totalHours)` is a pure schedule: 4-hour slots, each raining with an 18% chance at its own strength, ramping in and out over 0.6 h on both sides; never on the first day. `--weather` forces it.
- `SkyRenderer` (`game/render/sky_renderer.*`) draws, before the world: the dome (`sky.*`, one screen triangle: the gradient, the sun's disc and stepped halo, the moon with its phase and craters, computed per block of sky pixels so edges are crisp), the stars (`stars.*`: `starField(seed)`, 700 one- or two-sky-pixel squares snapped to the pixel grid, twinkling a whole number of times a minute, turning about a pole once a day, fading at the horizon) and the clouds (`clouds.*`), then clears the depth.
- Clouds (`cloudField(seed)`, `game/env/sky_field.h`): one 1536 m tile of puffy, flat-bottomed, faceted clouds at 270-330 m (above every mountain), one static mesh whose vertices know their cloud's center. The vertex shader slides the tile with the wind (`cloudDrift`, 3.5 m/s along the foliage's wind) and wraps each cloud to the copy nearest the camera, so the sky has no edge. Each cloud has a rank and shows while it's below `SkyState::clouds`, so rain fills the sky in. They're shaded flat toward the key light and haze into the horizon color before they could wrap, with their own far plane.

### Ambient life
- `AmbientLife` (`game/env/ambient_life.*`) ticks with the world near the player and draws into the effects batch. Every decision is a hash of (seed, tick count, salt), so a run replays the same; spawns are capped and respect habitats (`natureFieldsAt`, settlements, water):
  - butterflies (up to 12) over meadows and blossom by day: two pairs of pastel wings, inked like the characters (a slightly bigger black copy drawn first), beating, mostly spread flat, wandering around a home spot and fleeing the player;
  - fireflies (up to 70) at dusk and night near forests, shores and water (few in settlements): a pulsing Butter dot in a Yellow halo, a pair of particles sharing a seed so they move as one;
  - leaves from the round trees nearby (pink petals from blossom trees), drifting down and resting on the ground; chimney smoke (grey-lavender puffs, more at night) from `chimneyTop(building)`; dust motes in the sun; footstep dust when sprinting (colored by the ground) and on hard landings; splashes and foam rings wading; town fountain spray (the jet into the bowl, drips into the basin);
  - now and then by day a flock of birds: thin V silhouettes in formation, flapping and gliding, crossing far overhead;
  - after dark, a soft diamond and square halo around every lantern and campfire (`AmbientInputs::fires`, from the `Workshop`), and the 12 nearest the camera as `LightingSettings::lamps`;
  - rain: streaks in world-anchored cells around the camera, each drop's height a pure function of the ambient clock (nothing simulated), rings on the water and drops bouncing on the ground.
- Particles aren't lit, so after dark they take the next darker palette color of their family (`dimmed`), each with probability `night`.
- Release cost: about 0.005 ms per tick; the sky about 0.002 ms of CPU per frame; the ambient batch up to 0.035 ms in rain. Whole frames: about 0.2 ms in the open, 0.5 ms over a town (the lamps add about 0.07 ms at night).

### Particles and effects
- `engine::FxBatch` (`engine/gfx/fx.h`, pure) is a list of unlit, blended world-space triangles with per-vertex sRGB colors and alpha: `quad`, `square(center, size, right, up)`. `FxRenderer` (`shaders/fx.*`) streams a whole batch in one draw: blended, depth-tested without writing depth, double-sided, with the scene's fog. The game fills one batch per frame (`RpgApp::fx_`) and draws it after the characters.
- `engine::ParticleSystem` (`engine/gfx/particles.h`, pure, fixed capacity; the game's is `RpgApp::particles()`, 4096) simulates camera-facing square particles in the fixed tick: fill in an `engine::Particle` (position, velocity, sRGB color with alpha, `size` -> `endSize`, `life`, `gravity` (negative rises), `drag`, `fadeIn`/`fadeOut` shares of the life, `wobble` + `wobbleRate` for a sideways sway (leaves, butterflies), `floor` to land on and rest at, `seed`), then `emit` it, `burst(base, count, direction, spread, speedMin, speedMax, seed)` copies in a cone, or `ring(base, count, radius, speed, seed)` copies racing outward. Randomness comes only from the seeds (hashes). `append(batch, cameraRight, cameraUp, alpha)` adds one quad each, blended between ticks. Colors come from `Pal`. Release cost: 300 alive, 0.005 ms per tick plus batch (`rpglite_tests -tc="particles: timing" --no-skip`).

### UI
- `engine/ui` knows nothing about the game:
  - `BitmapFont` / `builtinFont()`: a one-bit pixel font authored in `font.cpp` (5x7 capitals and digits, lowercase with descenders, proportional widths). Char 127 is a heart (`kHeartChar`), 128-137 are small 3x5 digits (`smallDigits()`) for item counts, 138 a lightning bolt (`kStaminaChar`) and 139 a star (`kManaChar`). `lineWidth`, `measureText` and `wrapText` are pure and tested.
  - `UiBatch`: CPU-side quads in window pixels, y down: `rect`, `border`, `panel`, `image` (a texture-array layer), `text` and `textOutlined` (an 8-way outline, for text over the world). Quads draw in the order added. Consecutive quads with the same texture share a draw, and flat ones join any draw. Add things in passes (frames, then icons, then text) so a frame needs only a few draw calls.
  - `UiRenderer` owns the glyph texture and `shaders/ui.*`. It streams the batch into one buffer and draws it after the 3D scene, blended, without depth.
  - `uiScaleToFit` picks the largest whole UI scale at which a design area fits the window in real pixels, so high pixel density gets a bigger scale. Everything is drawn on that pixel grid; never draw text or icons at fractional scales.
- `game/ui/ui_style.*` holds the look and metrics, in UI pixels (`ui::Canvas` converts):
  - 400 x 240 design area: scale 3 at 1600x900, 4 at 1080p.
  - 20 px slots with 16 px icons, Cream panels with a black ink border, Sand slots, Butter for the hand slot.
  - Colors come from `Pal` through `ui::rgba(Pal, alpha)`.
- `drawSpeechBubble` (`game/ui/speech_bubble.*`): a Cream panel with the speaker's name and word-wrapped text, its tail pointing at a screen point. The prompt hides over a villager who is talking.
- `Hud` (`game/ui/hud.*`) draws the hotbar, the health bar, the interaction prompt above its target (projected; above the hotbar when off screen), toasts at the bottom right and the hand item's name; with a station in hand, `View::hint` over it ("LMB place   RMB turn", or why it doesn't fit, in Pink); and under a prompt whose target has a hold action (`Interactable::hold`), "Hold: Pick up" filling up with `View::holdProgress`. Hooks:
  - `hud().setHealth(current, max)`: a drop leaves a trailing segment.
  - `hud().setStamina(current, max, exhausted)` and `setMana(current, max, inUse)`: thinner bars mirrored on the right above the hotbar, shown while not full (mana also while a staff is in hand).
  - `hud().toast(text, iconItem, color)` and `hud().itemToast(item, count, db)`, which merges repeats ("+3 Stick"); `xpToast(skill, name, xp, icon)` does the same for XP ("+25 Woodcutting", Violet).
- `FloatingTexts` (`game/ui/floating_text.*`): words rising from a world point and fading ("Needs Mining 12", "Mining 5!"); repeats replace each other.
- `SkillsScreen` (`game/ui/skills_screen.*`, K): every skill under its group's heading, groups kept whole in the shortest column (three of them for three groups, when they fit; else two), each row an icon slot, the level and an XP bar; hovering shows the description and what the level gives. `layout()` is pure. `RpgApp::windowOpen()` is true while it or the inventory screen is open.
- `InventoryScreen` (`game/ui/inventory_screen.*`) is the inventory window, the chest window and the crafting window (`Mode::Inventory`, `Chest`, `Crafting`):
  - The backpack grid ends with the hotbar row. The chest window puts the chest's grid beside it (above it on narrow windows); the inventory window puts the hand-crafting panel beside it, the crafting window (`openCrafting(station, prop id)`) the station's, as tall as the screen allows and as wide as it allows up to 330 UI px. `layout()` is pure; `top()` (where toasts stack) leaves the crafting panel out.
  - `CraftingPanel` (`game/ui/crafting_panel.*`): the station's recipes (`RecipeDb::at`) as a list scrolled by whole entries with the wheel, under group headings, with a tier line inside groups that span tiers; each row the output's icon, name and count, locked ones greyed with "Lv 20" in Rose, short ones in Umber. The selected recipe's details (beside the list from 290 UI px wide, else under it): the output's slot, name and kind ("Sword, tier 3", "Food: +30 health"), each ingredient with have/need (short ones in Rose), the skill it trains and its XP or "Needs Smithing 20" in Rose, the Craft button (shift: "Craft x5") and, with room, the description. `handleInput` returns a `Request` (recipe, times) for the game to make; `layout()` is pure.
  - Mouse: left click picks up, puts down, merges or swaps; right click takes half or puts down one; shift-click moves a stack across (chest <-> player, hotbar <-> backpack); a click outside the windows drops the held stack in front of the player.
  - Tooltips sit beside the window (weapons and tools show their tier, food what it heals). Opening a window puts the pointer on the hand slot (or the chest's first item).

### Items and inventories
- Items are data: `data/items.txt` (format in its header). Each has an id, name, category (material, food, tool, weapon, misc), an optional weapon class (sword, axe, spear, dagger, hammer, bow, staff, pickaxe; `kLastWeaponClass`) with its fighting numbers (`damage`, attack `speed`, `reach`, `tier`: better weapons later only change these), an optional `tool <kind> [tier=N] [power=N]` (gathering: the kind resources ask for, the tier, defaulting to the item's, and the power of each hit), max stack, ground size, description and a 16x16 ASCII icon. Weapons and tools may name the materials their model is built from by part (`look metal=metal_iron trim=... wood= grip= gem=`); food what eating one restores (`food heal=N stamina=N mana=N`); stations the station they place (`places workbench`). Arrows (`arrow`) are the bow's ammunition. Icon characters map to `Pal` colors (`color <char> <Pal>`, shared or per item), and the baker adds a 1 px black outline around the shape. `icon_from <item>` reuses another item's icon rows (chains work) and `recolor <char>=<Pal> ...` repaints characters in it: the tier ladder's 40 weapons and tools are 8 drawings and their recolors. Errors are reported per line and the old data stays, as with materials.
- `Items` (`game/items/items.h`) loads `data/items.txt` and `data/loot.txt` together and bakes the icons into a `TextureArray` (one layer per item, then a "?" icon for unknown ids). `ItemDb::find(id)` returns the `ItemDef`; `maxStack`, `name` and `iconLayer` also work for unknown ids. Ids are strings and stay stable: stacks, loot tables and props refer to them.
- `Container` (`game/items/inventory.h`) is a row of slots holding `ItemStack {item, count}`:
  - `add` tops up stacks, then fills empty slots, and returns the leftover. `remove`, `count` and `room` also take optional slot ranges.
  - `leftClickSlot`, `rightClickSlot` and `quickMove` are the mouse rules. All of it is pure and tested.
- `PlayerInventory` is one 32-slot container: hotbar 0-7, then backpack 8-31, so adding fills the hotbar first. `selected` is the hand slot; combat reads `inventory().selectedStack()` and `items().db().find(id)->weapon` to equip.
- Loot tables (`data/loot.txt`): `always` entries plus `rolls` weighted picks. `rollLoot(table, seed)` is a pure function, and `scatterInto` spreads the stacks over a container's empty slots. `player_start` is the starting kit; creatures drop from the tables named after them, resources from the tables data/resources.txt names (rolled from seed, prop id and times gathered).
- What there is: gathered materials (`log`, `stick`, `stone`, `flint`, `fiber`, `pine_cone`), ores `copper_ore`, `iron_ore`, `silver_ore`, `gold_ore`, `moonstone` (tiers 1-5), creature drops; crafted `plank`, `handle`, the ingots (`copper_ingot` .. `moonsteel_ingot`, tiers 2-6) and the tier ladder's tools and weapons (`<metal>_<class>`: copper, iron, silver, gold, moonsteel x sword, axe, pickaxe, spear, dagger, hammer, bow, staff); the station items (`workbench`, `campfire`, `furnace`, `anvil`); raw and cooked food. A new tier is new items (a recolor and a `look`) and recipes, no code.

### Combat
- Movesets are data: `data/weapons.txt` (format in its header; F5 reloads it and stops the attack in progress; errors per line, the old data stays). `WeaponDb` (`game/combat/weapons.h`) holds a `Moveset` per weapon class plus `unarmed` (anything else in hand) and `dodge` (the roll): the hand, the weapon's rest grip angle, an additive stance, the trail color, `aim` (bows) and its `AttackDef`s; and the `ProjectileDef`s (arrow, bolt). An attack has its input (LMB/RMB), timing (windup / active / recovery ms, divided by the weapon's speed), combo link, damage multiplier, hit shape (arc: half-angle + reach; thrust: length + thickness + pierce; slam: radius around a point in front), projectile, knockback, lunge, movement while attacking, stamina and mana costs, charge, hold (guards), guard share and parry window, i-frames, armor, hit-stop, slow, camera shake, and pose keys per bone (degrees; smoothstep between keys, `linear` into a key; bones root/body/head/arms/legs, `grip` turns the weapon in the hand, `offset` moves the body).
- The moves: sword slash -> backhand -> thrust (pierces 2), RMB guard (blocks 80% from the front; raised under 200 ms before a blow: parry, the attacker reels); axe two wide cleaves, RMB charged overhead chop; pickaxe an overhead pick that chains into itself, RMB a charged heave; spear three long thrusts through two in a line, RMB lunge dash; dagger three quick cuts and a spinning flurry, RMB backstep with i-frames; hammer overhead smash with a shockwave around the impact, RMB charged whirlwind; bow hold to draw (faster, harder arrows), RMB aims over the shoulder (crosshair, slower walk), one arrow per shot ("No arrows" without); staff homing magic bolts (mana), RMB frost nova (damages, knocks back and slows all around); unarmed one-two punch; the roll (i-frames, 18 stamina).
- data/weapons.txt also holds `moveset eat`: not a weapon class; its one attack's timing and pose are eating's (see Food).
- `ActionRunner` (`game/combat/attack.h`, pure) is the attack timeline: windup -> active -> recovery by time; charge attacks wait at the end of the windup while held and strike on release; hold attacks stay at the start of the active phase while held; clicks from the active phase on are buffered and start `next` at the link; after an attack its combo window keeps `next` open, later clicks start over; the dodge cuts into anything but an active strike. It emits Start / Release / End / Cancel events, and asks an `ActionGate` (stamina, mana, ammo) before starting.
- `PlayerCombat` (`game/combat/combat.h`, no GL; `RpgApp::combat()`) runs the moveset of the item in hand for the player: on Start, aim assist turns the player toward the best creature (`softTarget`: within reach + 2 m and 70 degrees of the move direction, or of the camera's; hunters count closer), else toward `CombatWorld::fallbackTarget` (what the tool in hand gathers), and fights raise villager alarms; during the active phase `attackTargets` (the shape against `Creatures::inArc` / `alongSegment` / `near`) hits each creature at most once per swing; Release shoots projectiles and starts slam effects. Damage is weapon damage x attack multiplier x charge x `CombatWorld::damageScale` (the weapon's skill), through `rollDamage` (game/combat/damage.h: +-10% and a 10% chance of a 1.6x crit, hashed from swing and target ids). A hit: `Creatures::hit`, hit-stop (the player's action and the target freeze 35-120 ms by damage; longer for crits), camera shake, sparks, a floating number, the creature's health bar. `defend` handles blows on the player: i-frames, then `resolveGuard` (front only), blocks cost stamina (out of it: the guard breaks), then the hit. It also builds the `PlayerDrive` (movement scale, lunges eased out over mid-windup..end of active, facing, i-frames) and the pose layers (cross-fading 90 ms between attacks, fading out over the end of the recovery).
- `Projectiles` (`game/combat/projectiles.h`, pure): gravity, homing toward the target picked at the shot, the first creature along each tick's segment (`alongSegment`) is hit; arrows stick in the ground (bisected) or props (`insideCollider`) for their `stick` seconds, bolts fizzle; bursts hurt others nearby at half damage. Aimed shots fly at what the crosshair's ray meets (a creature, the ground, or 70 m), lifted for gravity.
- `PlayerCombat::dealt()` lists the damage dealt this tick by weapon class (arrows and bolts carry the class that shot them), for skills; `impact(hitstop, shake)` lets other blows (gathering) freeze the swing and shake the camera; `swingHitCreature()`.
- Feedback state lives in `PlayerCombat` (numbers, health bars of creatures hit in the last 4 s or hunting within 26 m, shockwaves, shake); `CombatView` (`game/combat/combat_view.*`) draws it: the held weapon as an outlined one-bone character through the `CharacterRenderer`, arrows (lit, one draw each), into the effects batch the weapon trail (the striking part's sweep over the last 0.11 s of the swing, re-evaluated from the pose layers, so frozen poses and hit-stop show it too), shockwave rings, bolt cores, arrow streaks and the bow string (pulled to the right hand while drawing, an arrow nocked), and the overlay: floating numbers (crits bigger in Yellow, the player's in Pink, "Parry!"), compact health bars, the crosshair and the defeat screen. Effects use the particle system (sparks, dust, frost, bolt sparkles).
- Weapon models (`game/combat/weapon_models.*`, pure): low-poly lofts and boxes in weapon materials (`handle`, `wood_light`, `grip_wrap`, `flint_head`, `blade`, `trim_gold`, `gem` by default; the item's `look` replaces any part's: the tier metals `metal_copper`, `metal_iron`, `metal_silver`, `metal_gold`, `metal_moon` and the staff gems `gem_mint`, `gem_sky`, `gem_pearl`, `gem_sun`, `gem_moon`; bows with a `trim` get capped tips and grip bands), cached per item id, the grip at the origin, the business end along +Y, scaled 1.2x (chibi hands, big weapons). `smoothShell` adds a welded, averaged-normal copy a hair inside that only the outline pass shows, so flat-shaded weapons get the characters' ink outline.
- Tests (`tests/combat/combat_test.cpp`) cover the parser, timeline, combos, charge, guards and dodges, hits once per swing and pierce, damage determinism, projectiles, vitals and defeat. Release cost: 0.002 ms per tick for combat in a wolf fight.

### Interaction
- `Interactions` (`game/play/interaction.h`) is a registry of `InteractionSource {name, gather, interact}`. Each tick it gathers `Interactable`s within reach (2 m) from every source, and `chooseInteractable` (pure, tested) picks the nearest, counting things beside the player 1.75x farther and things behind 2.5x. E calls the chosen one's source.
- To add a kind (NPCs, doors, crafting stations), register a source with `interactions().add(...)`, like `RpgApp::registerInteractions` does; nothing else changes. An `Interactable` carries the source's own id, a position, the prompt's height, a verb, a name, an optional icon item and a count.
- An `Interactable` may also have a `hold` action (placed stations: "Pick up"): E then acts on release, and held for half a second does the hold action instead.
- Current sources: crafting stations ("Use Workbench": its crafting window; `Workshop::gather`), props picked by hand (pickables and by-hand resources such as berry bushes: "Pick Berries"; `Gathering::pick`), ground items, chests and villagers ("Talk to <name>"). Picking up adds to the inventory with a toast, or says "Inventory full" and leaves the thing where it is.

### Ground items
- `GroundItems` (`game/world/ground_items.h`) holds every stack lying in the world, in memory whatever the chunk streaming does. It's pure:
  - `spawn(item, count, position, velocity)`; the game's entry point for loot drops is `RpgApp::spawnGroundItem`.
  - `tick`: gravity, up to two bounces, pushed off colliders, then settled flat on the surface, tilted to its normal and sunk 1 cm. A settled item never moves again: no floating or bobbing.
  - A stack that settles within 0.6 m of a settled stack of the same item merges into it.
- Models: items given by pickable props reuse the prop model (tall ones like the flower lie on their side). Other items are their icon extruded into a 1.5 px thick slab (`extrudeIcon`), sized by `ItemDef::groundSize()`. Stacks of 2+ show two copies, 5+ three. They're drawn with the lit shader, one draw per copy, within 45 m.

### Chests
- `Chests` (`game/world/chests.h`) keeps every chest ever placed, with its contents.
  - `place(ChestPlacement{id, position, yaw, lootTable, name, slots})` registers one. If the id is known it returns the existing chest unchanged, so chunk-based placement can call it on every generation.
  - Ids come from `chestId(kind, a, b, index)`. `chestBaseHeight` gives the base height that keeps every corner on the ground.
  - Contents are rolled on first open from the loot table, as a pure function of (world seed, chest id), and changes stay.
  - Chests block movement with a box collider (`chestCollider`), included in the player's collider query.
- `treasureChestFor(ground, props)` is the procedural pass, run from a chunk listener: about 1 in 10 forest-land chunks gets a "Treasure Chest" on gentle grass or dirt, clear of trunks, rocks and bushes.
- The starter chest (loot `starter_chest`: one of every test weapon) is placed a few steps in front of the spawn, in a new game only. It's `ChestPlacement::once` (nothing places it again), so saves keep it even unopened.
- `settlementChestsFor(ground)` gives the settlements' chests standing in a chunk (`Settlement::chests`, beside huts, behind village houses, by town houses and the tavern). Ids are `chestId("hut" | "village" | "town", cell x, cell z, index)`, loot `hut_chest`, `village_chest`, `town_chest`.
- `ChestModel`: a plank box with dark trim, a lock and a black inside, and a beveled lid hinged at the back. The lid opens (eased, 4 per second) while the chest window is open.

### Settlements
- `game/world/settlements.h` is the API. `settlement_layout.cpp` lays settlements out and `buildings.cpp` builds the models. Everything is a pure function of (seed, grid cell), generated on first use into a small per-thread cache (`clearSettlementCache` for tests).
- Sites come from two coarse grids over the *raw* terrain (`rawTerrainHeight`), so shaping the ground can't feed back into them:
  - region cells (`kRegionCell`, 512 m): at most one village (5-12 houses) or town (15-40 buildings);
  - hut cells (`kHutCell`, 192 m): at most one lone hut, at a forest edge (`forestRegion`), its back to the trees, well away from villages.
  - A site needs dry, gentle land below the snow: a plane fitted to ~20 raw samples with a small residual.
  - A settlement's `influence` (how far it shapes the ground) never leaves its cell, so a point only needs the settlements of its own two cells.
  - `settlementName` builds names from syllables: "Brindlemoor", "Little Ashford", huts "Mara's Hut" or "Woodcutter's Cabin".
- Ground: `Settlement::shapeHeight` (via `shapeTerrain` in `terrainHeight`), so ChunkGround, props, physics and the mesh all agree.
  - Inside `radius` the raw bumps soften toward the fitted plane (`keep`: towns 0, level; villages 0.3; huts 0.5), easing back to the raw land out to `influence` (further where the land outside rises or falls a lot).
  - `GroundPad`s flatten under huts, village houses, greens and plazas, blending out over a few meters (w^8-weighted where they overlap). A building's `baseHeight` is the shaped height at its center; placement rejects village houses whose pad would fight a neighbor's.
  - Bare dirt vertices inside settlements become grass.
- Paint: paths, streets, plazas, yards and beds (`GroundStrip`, `GroundPatch`; paints Cobble, Path, Soil with the materials `paving`, `path`, `soil`). `appendGroundPaint` clips them to the chunk's ground triangles, a few centimeters up, into a terrain-format mesh drawn right after the terrain with polygon offset. Cobble is emitted first, so it wins where paints overlap. Dirt paths get slightly ragged edges.
- Buildings (`Building`): footprint centered on `center`, front (door) at local -Z, `rotationY(yaw)`, standing on `baseHeight` with the floor `kFloor` higher.
  - Kinds: Hut (logs or planks, thatch), Cottage and House (plaster with timber frames, planks or fieldstone; tiles or thatch), TownHouse and Shop (two or three stories, stone or brick below, jetties, awnings), Tavern (hip roof, hanging sign), MarketHall (open floor on columns).
  - The layout picks the look (`WallLook`, `RoofLook`, `DoorLook`, shutters, flower boxes, chimney, porch...); `BuildingLook` (in `PropModels::buildingLook()`) maps it to materials.
  - `buildingModel` / `appendBuilding` build them from boxes and prisms: plinth, walls per story, timber frame or quoins, door with frame and step, windows with frames, sills and shutters, gabled or hipped roof with overhangs and a ridge cap.
  - `appendBuildingColliders`: a box around the walls (the market hall: its columns). Solid, no interiors yet.
  - Town walls and fences are `Settlement::walls`: straight runs (kinds TownWall, TownFence) following a smoothed outline around the town, built and collided the same way.
- World: each chunk merges the buildings and wall runs centered in it (`buildingsInChunk`) into its big-prop mesh and colliders; their bounds cover them wherever they reach.
- Props: settlement props come from `Settlement::props` in placeProps' settlement pass, so they get ids, colliders, shadows and removal like any prop. Layouts also plant trees and stumps.
- Crafting stations: after the layout, `Layout::stations()` (its own dice, salted from the site's hash) adds `Settlement::stations` without touching anything else: towns a smithy corner (a furnace and an anvil side by side against a wall of the building nearest the plaza, shops preferred), villages a workbench against a house and (65%) a campfire at the green's edge or in a yard, 3 m from any wall. Every spot keeps clear of buildings, walls, paths (towns may use the cobbles), props, chests, doors, spots and every straight walk between the villagers' spots, so the walk graph is the same with or without them (a test checks). placeProps puts them in the world in its last layer.
- Nature: `SettlementMask` (a 0.5 m raster per chunk; `settlementGroundAt` for one point) says Wild, Grounds, Clear or Paved. placeProps keeps trees, rocks and bushes off Clear and Paved ground, out of towns and thinned in villages, and everything off Paved ground. Treasure chests stay out of settlements.
- Entering a settlement's radius shows a toast, "Welcome to <name>" (huts: just the name). `RpgApp::currentSettlement()` and the status line show it.
- Queries for later systems:
  - `settlementsNear(seed, x, z, r)`, `settlementAt(seed, x, z, margin)`, `nearestSettlement(seed, x, z, kind, maxDistance)`, `settlementsInChunk`, `buildingsInChunk`.
  - `Settlement`: id, kind, name, center, radius, influence, `heart` and `heartRadius` (the plaza, green or yard), `approach` (where the main road comes in), buildings, stalls, spots, chests, props, stations, strips, patches, walls.
  - `Building`: `door()`, `facing()`, `doorFront()`, `floorHeight()`, `contains()`, `distance()`.
  - `MarketStall`: position, yaw, the `vendor` spot behind the counter, the `customer` spot in front, its prop variant. Shops later: one per stall, plus the Shop and Tavern buildings.
  - `SettlementSpot`: Door (with the building's index), Plaza, Vendor, Well, Bench and Street spots, each with a facing. Villagers: live at Door spots, wander between Plaza, Well, Bench and Street spots inside `heart` / `radius`.
- Tuning: `rpglite_tests -tc="settlements: dump" --no-skip` lists the settlements around the origin for a few seeds; `-tc="settlements: timing" --no-skip` times layouts, models and chunk passes (use a Release build).

### Saving
- One save per world: `world_<seed>.sav` in the user data directory (`engine::userDataDir("", "rpglite")` + `saves`, SDL's pref path: `%APPDATA%\rpglite\saves\` on Windows) or in `--save-dir`, so `--seed` picks the world. Test runs have no save at all unless `--save-dir` is given (see Commands), so screenshots and checks never touch the player's.
- When: `init` loads it (after the data, before the first tick; else a new game: only a new game gets the starter chest and the starting kit), every 3 minutes of World-view play it autosaves (not while defeated), F6 saves, F9 reloads the last save (`restoreGame` over the running game, then the chunks around the player regenerate: about 140 ms in Release), and F10 or closing the window saves on the way out (`ctx.quitRequested` tells a quit from the end of a `--quit-after` run). Toasts: "Saved", "Loaded", "Save failed", "Save damaged: backup loaded" / "Save damaged: new game".
- What (`SaveGame`, `game/save/save_game.h`, plain data, one section each):
  - `[game]` the seed (a save of another world is refused), `[clock]` `TimeOfDay::totalHours` (the weather follows from it);
  - `[player]` position, facing, the follow camera, health, stamina and mana, the look (race, class, hair, colors, variation, features), the respawn point and the last settlement entered (a point inside it). Saved while defeated, the player is saved where they'd wake up, restored;
  - `[inventory]` all 32 slots and the hand slot (a stack held on the mouse in an open window goes back in, or at the player's feet), `[skills]` XP per skill id;
  - `[world]` removed, harvested (regrow time, stand-in) and placed props; `[gathering]` how many times each prop was gathered (its loot seeds);
  - `[chests]` every chest whose loot was rolled (opened once), with its placement and contents, and those placed once (`ChestPlacement::once`: the starter chest);
  - `[ground_items]` every stack lying in the world (or still flying; the loot of a tree still falling is saved where it will land);
  - `[creatures]` kill records: seconds until a killed creature may come back (ticks don't survive a restart) and kill counts (loot seeds).
  - Not saved: villagers and creatures themselves (they come back from data), work in progress (a tree's damage, attacks, projectiles, particles), villagers' talk counts (they reset when villagers leave anyway), the free camera, the weather override.
- Format (`game/save/save_format.h`): versioned text in the spirit of the data files: `rpglite-save 1`, `[section]`s of lines (a key, then words), then `end` (without it the file was cut short). Floats are written in their shortest exact form (round trips are bit for bit), ids in hex, empty words as `-`, a chest's name (spaces) last on its line; maps are written sorted, so equal games give equal files. Unknown sections and keys are skipped and missing ones keep their defaults, so older saves load in newer games and the other way round; `kSaveVersion` only goes up for changes old readers would misread. Unknown item and skill ids are kept; a prop kind the game doesn't know is left out. A bad line in a known section (or a non-finite number) makes the whole file damaged.
- Files and threads (`GameSaves`, `game/save/game_saves.h`): `save(SaveGame)` hands the snapshot to a worker (`std::async`) that formats it and writes it with `engine::writeFileAtomic` (into `.tmp`, which replaces the save in one rename; the previous save is copied to `.bak` first); writes never overlap, `poll()` reports finished ones, `flush()` waits. A save that doesn't load (damaged, cut short, a newer format, another world's) is renamed aside (`.damaged`, `.damaged2`...: never deleted), then the `.bak` is tried; with no good backup a new game starts.
- RpgApp's side is in `game/save/game_state.cpp` (RpgApp members, like start_options.cpp): `startSaves` (where saves go, then the load), `captureGame` (copies the state out: the only cost on the main thread), `restoreGame` (puts it back: what's under way stops, `World::restore` drops the chunks so they regenerate with the save's changes, chests and ground items are replaced, creatures respawn from data minus the kill records), `tickSaves` (F6, F9, autosaves, toasts) and `saveOnExit`. Start options that a save also holds (`--time`, `--camera`, the look) apply over a loaded save.
- Systems' hooks: `World::restore`, `Chests::clear` / `restore`, `GroundItems::clear` / `restore`, `Gathering::gatheredCounts` / `restore` / `pendingDrops`, `Creatures::killRecords` / `restoreKills`, `PlayerSkills::all` / `restore`, `TimeOfDay::setTotalHours`, `PlayerController::restore`.
- Adding a section (shops, the skill tree, pets): a field in `SaveGame` for the system's plain state (defaulting to "nothing yet"), a write and a read function and a row in `kSections` (save_game.cpp), and a line each in `captureGame` and `restoreGame`. Extend `sampleGame` / `checkSame` in `tests/save/save_test.cpp` so the round trip covers it.
- Release costs: a fresh game's save is about 1.5 KB (0.03 ms to capture, 0.05 ms to format, about 2 ms to write off the main thread; loading 0.1 ms plus 0.5 ms to restore). A busy world (5000 removed and 3000 harvested props, 1000 opened chests, 1000 ground items, 500 kill records) is 543 KB: 1 ms to capture on the main thread, 2 ms to format and 1-9 ms to write on the save thread; loading it takes about 11 ms (the first read of a new file includes the virus scanner's 5 ms; the read itself is 0.25 ms, the parse 2.5 ms, the restore 2.5 ms). `rpglite_tests -tc="save: timing" --no-skip` times it (with `RPGLITE_SAVE_DUMP=<dir>` it leaves that busy save there, for `rpglite --seed 4242 --save-dir <dir>`).
