cmake_minimum_required(VERSION 3.25)
project(rpglite LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(RPGLITE_BUILD_TESTS "Build the unit test executable" ON)

include(FetchContent)

# --- Dependencies ------------------------------------------------------------
# SDL3: window, GL context, input, timing. Built static so there is no DLL to ship.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
  URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SYSTEM
)
FetchContent_MakeAvailable(SDL3)

# --- Shared compile settings for our own targets ------------------------------
function(rpglite_target_defaults target)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow)
  if(MINGW)
    # Fully static exe: no libstdc++/libgcc/winpthread DLLs needed next to it.
    target_link_options(${target} PRIVATE -static)
  endif()
endfunction()

# --- Engine (static library, knows nothing about the game) --------------------
add_library(engine STATIC
  engine/anim/ik.cpp
  engine/anim/rig.cpp
  engine/app/app.cpp
  engine/core/file.cpp
  engine/core/fixed_timestep.cpp
  engine/core/log.cpp
  engine/core/text.cpp
  engine/gfx/fx.cpp
  engine/gfx/gl.cpp
  engine/gfx/mesh.cpp
  engine/gfx/iso_surface.cpp
  engine/gfx/mesh_data.cpp
  engine/gfx/particles.cpp
  engine/gfx/shader.cpp
  engine/gfx/skinned_mesh.cpp
  engine/gfx/texture_array.cpp
  engine/math/noise.cpp
  engine/proc/material_library.cpp
  engine/proc/pattern.cpp
  engine/proc/texture_recipe.cpp
  engine/platform/input.cpp
  engine/platform/paths.cpp
  engine/platform/screenshot.cpp
  engine/platform/time.cpp
  engine/platform/window.cpp
  engine/ui/font.cpp
  engine/ui/ui_batch.cpp
  engine/ui/ui_renderer.cpp
)
target_include_directories(engine PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(engine PUBLIC SDL3::SDL3-static)
rpglite_target_defaults(engine)

# --- Game ---------------------------------------------------------------------
# All game code except main() is a library, so tests can link it.
add_library(game STATIC
  game/character/appearance.cpp
  game/character/character_anim.cpp
  game/character/character_builder.cpp
  game/character/head_shape.cpp
  game/character/face.cpp
  game/character/character_db.cpp
  game/character/character_renderer.cpp
  game/character/lineup.cpp
  game/combat/attack.cpp
  game/combat/combat.cpp
  game/combat/combat_view.cpp
  game/combat/damage.cpp
  game/combat/projectiles.cpp
  game/combat/weapon_models.cpp
  game/combat/weapons.cpp
  game/crafting/crafting.cpp
  game/crafting/placement.cpp
  game/crafting/recipes.cpp
  game/crafting/station_effects.cpp
  game/crafting/station_view.cpp
  game/crafting/workshop.cpp
  game/creatures/bestiary.cpp
  game/creatures/creature_anim.cpp
  game/creatures/creature_aura.cpp
  game/creatures/creature_skin.cpp
  game/creatures/skeleton.cpp
  game/creatures/creature_builder.cpp
  game/creatures/creature_db.cpp
  game/creatures/creature_genes.cpp
  game/creatures/creature_spawn.cpp
  game/creatures/creature_view.cpp
  game/creatures/creatures.cpp
  game/creatures/genome.cpp
  game/creatures/genome_mix.cpp
  game/creatures/world_animals.cpp
  game/creatures/locomotion.cpp
  game/env/ambient_life.cpp
  game/env/sky_field.cpp
  game/env/time_of_day.cpp
  game/env/weather.cpp
  game/forging/forge_data.cpp
  game/forging/forge_piece.cpp
  game/forging/forge_session.cpp
  game/forging/forging.cpp
  game/gallery.cpp
  game/gathering/gathering.cpp
  game/gathering/gathering_view.cpp
  game/gathering/resources.cpp
  game/items/forged_shape.cpp
  game/items/inventory.cpp
  game/items/items.cpp
  game/items/loot.cpp
  game/lighting.cpp
  game/materials.cpp
  game/npc/dialogue.cpp
  game/npc/residents.cpp
  game/npc/villager_view.cpp
  game/npc/villagers.cpp
  game/play/eating.cpp
  game/play/interaction.cpp
  game/player/follow_camera.cpp
  game/player/player.cpp
  game/player/player_controller.cpp
  game/render/camera_fade.cpp
  game/render/sky_renderer.cpp
  game/render/world_renderer.cpp
  game/rpg_app.cpp
  game/save/game_saves.cpp
  game/save/game_state.cpp
  game/save/save_format.cpp
  game/save/save_game.cpp
  game/skills/level_up.cpp
  game/skills/skills.cpp
  game/start_options.cpp
  game/trade/shops.cpp
  game/trade/trade.cpp
  game/trade/trading.cpp
  game/trade/values.cpp
  game/ui/floating_text.cpp
  game/ui/forge_screen.cpp
  game/ui/forged_silhouette.cpp
  game/ui/crafting_panel.cpp
  game/ui/hud.cpp
  game/ui/inventory_screen.cpp
  game/ui/skills_screen.cpp
  game/ui/speech_bubble.cpp
  game/ui/ui_style.cpp
  game/world/buildings.cpp
  game/world/chests.cpp
  game/world/collision.cpp
  game/world/fly_camera.cpp
  game/world/ground_items.cpp
  game/world/prop_models.cpp
  game/world/props.cpp
  game/world/settlement_layout.cpp
  game/world/settlements.cpp
  game/world/station_models.cpp
  game/world/terrain.cpp
  game/world/world.cpp
)
# Equipment: worn armor and accessories, their slots, look and defense.
target_sources(game PRIVATE
  game/equipment/equip_def.cpp
  game/equipment/equipment.cpp
  game/equipment/equipment_app.cpp
  game/equipment/equipment_panel.cpp
  game/equipment/equipment_save.cpp
)
target_link_libraries(game PUBLIC engine)
# Shaders and data/ are read from the source tree at runtime, so edits show up with F5 and no rebuild.
target_compile_definitions(game PRIVATE RPGLITE_ASSET_DIR="${PROJECT_SOURCE_DIR}")
rpglite_target_defaults(game)

# The Guide (a journal of unlocks and hints) and the character editor.
target_sources(game PRIVATE
  game/guide/character_edit.cpp
  game/guide/character_editor.cpp
  game/guide/guide.cpp
  game/guide/guide_screen.cpp
  game/guide/journal.cpp
)

# The pause menu, options, rebindable controls and save slots (game/menu/).
target_sources(engine PRIVATE engine/gfx/image.cpp)
target_sources(game PRIVATE
  game/menu/bindings.cpp
  game/menu/menu_app.cpp
  game/menu/menu_saves.cpp
  game/menu/menu_style.cpp
  game/menu/options_screen.cpp
  game/menu/pause_menu.cpp
  game/menu/save_screen.cpp
  game/menu/save_slots.cpp
  game/menu/settings.cpp
)

add_executable(rpglite game/main.cpp)
target_link_libraries(rpglite PRIVATE game)
rpglite_target_defaults(rpglite)

# --- Tests --------------------------------------------------------------------
if(RPGLITE_BUILD_TESTS)
  set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
  set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
  FetchContent_Declare(doctest
    URL https://github.com/doctest/doctest/archive/refs/tags/v2.5.3.tar.gz
    URL_HASH SHA256=174ebc4e769928959614789c5b4e9c3d0a0f81a62bb608756b127bfebfb21331
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM
  )
  FetchContent_MakeAvailable(doctest)

  enable_testing()
  add_executable(rpglite_tests
    tests/test_main.cpp
    tests/anim/ik_test.cpp
    tests/anim/rig_test.cpp
    tests/character/characters_test.cpp
    tests/character/gait_test.cpp
    tests/character/face_test.cpp
    tests/combat/combat_test.cpp
    tests/core/fixed_timestep_test.cpp
    tests/crafting/crafting_test.cpp
    tests/creatures/creatures_test.cpp
    tests/creatures/genome_test.cpp
    tests/creatures/locomotion_test.cpp
    tests/creatures/silhouette_test.cpp
    tests/creatures/skeleton_test.cpp
    tests/env/ambience_test.cpp
    tests/forging/forging_test.cpp
    tests/gfx/mesh_data_test.cpp
    tests/gathering/gathering_test.cpp
    tests/gfx/particles_test.cpp
    tests/items/inventory_test.cpp
    tests/items/items_test.cpp
    tests/items/loot_test.cpp
    tests/math/frustum_test.cpp
    tests/math/math_test.cpp
    tests/math/noise_test.cpp
    tests/npc/npc_test.cpp
    tests/player/player_test.cpp
    tests/proc/material_library_test.cpp
    tests/proc/pattern_test.cpp
    tests/proc/texture_recipe_test.cpp
    tests/save/save_test.cpp
    tests/skills/skills_test.cpp
    tests/trade/trade_test.cpp
    tests/ui/font_test.cpp
    tests/ui/ui_batch_test.cpp
    tests/world/chests_test.cpp
    tests/world/collision_test.cpp
    tests/world/ground_items_test.cpp
    tests/world/interaction_test.cpp
    tests/world/props_test.cpp
    tests/world/settlements_test.cpp
    tests/world/terrain_test.cpp
  )
  # Equipment's tests.
  target_sources(rpglite_tests PRIVATE
    tests/equipment/armor_forging_test.cpp
    tests/equipment/equipment_test.cpp
  )
  target_link_libraries(rpglite_tests PRIVATE game doctest::doctest)
  # Tests check that the real data files parse.
  target_compile_definitions(rpglite_tests PRIVATE RPGLITE_ASSET_DIR="${PROJECT_SOURCE_DIR}")
  rpglite_target_defaults(rpglite_tests)
  add_test(NAME rpglite_tests COMMAND rpglite_tests)
  # The Guide and the character editor.
  target_sources(rpglite_tests PRIVATE tests/guide/guide_test.cpp)
  # The pause menu, options, controls and save slots.
  target_sources(rpglite_tests PRIVATE
    tests/menu/bindings_test.cpp
    tests/menu/menu_test.cpp
  )
endif()
