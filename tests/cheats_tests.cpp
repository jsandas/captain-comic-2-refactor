#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "comic2/audio.hpp"
#include "comic2/bootstrap.hpp"
#include "comic2/cheats.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/dispatcher.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/game_state.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"
#include "comic2/ui.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void set_env_var(const char *name, const char *value) {
#ifdef _WIN32
  _putenv_s(name, value == nullptr ? "" : value);
#else
  if (value == nullptr) {
    unsetenv(name);
  } else {
    setenv(name, value, 1);
  }
#endif
}

struct ScopedEnvVar {
  std::string name;
  std::optional<std::string> prior;

  ScopedEnvVar(const char *var_name, const char *new_value) : name(var_name) {
    if (const char *existing = std::getenv(var_name); existing != nullptr) {
      prior = existing;
    }
    set_env_var(name.c_str(), new_value);
  }
  ~ScopedEnvVar() {
    if (prior.has_value()) {
      set_env_var(name.c_str(), prior->c_str());
    } else {
      set_env_var(name.c_str(), nullptr);
    }
  }
};

std::filesystem::path find_reference_original_root() {
  const std::array<std::filesystem::path, 3> candidates = {{
      "reference/original",
      "../reference/original",
      "../../reference/original",
  }};
  std::error_code ec;
  const auto it =
      std::find_if(candidates.begin(), candidates.end(),
                   [&ec](const std::filesystem::path &candidate) {
                     return std::filesystem::exists(candidate / "FR000.1", ec);
                   });
  if (it != candidates.end()) {
    return std::filesystem::weakly_canonical(*it, ec);
  }
  return {};
}

comic2::RoomTileGrid make_solid_floor_grid(std::uint16_t w, std::uint16_t h,
                                           std::uint8_t fill_tile = 0x50U) {
  comic2::RoomTileGrid grid{};
  grid.tile_w = w;
  grid.tile_h = h;
  grid.row_pointers.resize(h);
  grid.tile_data.assign(static_cast<std::size_t>(w) * h, fill_tile);
  for (std::uint16_t y = 0; y < h; ++y) {
    grid.row_pointers[y] = static_cast<std::uint16_t>(y * w);
  }
  return grid;
}

void test_gate_17a_gating_and_binding_conflict() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = false;

  const auto baseline_player = state.player;
  const auto baseline_level = state.current_level;
  const auto baseline_room = state.current_room;

  expect(!comic2::apply_cheat_command(state,
                                      comic2::CheatCommand::toggle_noclip()),
         "Gate 17-A: noclip command must fail when debug is disabled");
  expect(!state.cheats.noclip, "Gate 17-A: noclip must stay false");
  expect(!comic2::apply_cheat_command(state,
                                      comic2::CheatCommand::toggle_god_mode()),
         "Gate 17-A: god mode command must fail when debug is disabled");
  expect(!state.cheats.god_mode, "Gate 17-A: god mode must stay false");
  expect(!comic2::apply_cheat_command(state,
                                      comic2::CheatCommand::grant_item(
                                          comic2::CheatItemKind::AllEquipment)),
         "Gate 17-A: grant_item must fail when debug is disabled");
  expect(state.player == baseline_player,
         "Gate 17-A: player state must not change without debug");
  expect(state.current_level == baseline_level &&
             state.current_room == baseline_room,
         "Gate 17-A: level/room must not change without debug");

  comic2::enqueue_cheat_command(state,
                                comic2::CheatCommand::toggle_debug_overlay());
  expect(state.cheats.pending_commands.empty(),
         "Gate 17-A: enqueue_cheat_command must ignore commands without debug");

  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  comic2::InputState fkey_input{};
  for (std::uint8_t sc = 0x3BU; sc <= 0x43U; ++sc) {
    fkey_input.last_dos_scancode = sc;
    fkey_input.cheat_function_key =
        static_cast<std::uint8_t>(1U + (sc - 0x3BU));
    expect(!comic2::handle_cheat_input(state, fkey_input),
           "Gate 17-A: F1..F9 must be ignored when debug is disabled");
  }
  expect(state.cheats.active_prompt == comic2::CheatPromptKind::None,
         "Gate 17-A: prompts must not open without debug");
  expect(!state.cheats.overlay_enabled && !state.cheats.paused,
         "Gate 17-A: overlay/pause must stay false without debug");

  state.cheats.overlay_enabled = true;
  comic2::EgaPlanarSurface clean_surface(320, 200);
  clean_surface.clear(0x02U);
  comic2::EgaPlanarSurface gated_surface = clean_surface;
  comic2::render_debug_overlay(gated_surface, state);
  for (std::size_t p = 0; p < 4U; ++p) {
    const auto a = clean_surface.plane(p);
    const auto b = gated_surface.plane(p);
    expect(std::equal(a.begin(), a.end(), b.begin()),
           "Gate 17-A: render_debug_overlay must be no-op when debug_enabled "
           "is false");
  }

  // Binding conflict helper audit
  comic2::DosKeyBindings default_bindings{};
  expect(!comic2::has_cheat_key_binding_conflict(default_bindings),
         "Default key bindings must not conflict with F1..F10");
  comic2::DosKeyBindings conflicting = default_bindings;
  conflicting.fire = 0x3BU; // F1
  expect(comic2::has_cheat_key_binding_conflict(conflicting),
         "F1 key binding must be flagged as a conflict");

  // Suppress F-keys during interactive key rebinding even with debug enabled.
  state.cheats.debug_enabled = true;
  state.cheats.overlay_enabled = false;
  state.ui.key_rebinding_active = true;
  fkey_input.cheat_function_key = 3U;
  fkey_input.last_dos_scancode = 0x3DU;
  expect(!comic2::handle_cheat_input(state, fkey_input),
         "F-keys must be suppressed during key rebinding");
  expect(dispatcher.run_cheat_commands(state) == 0U,
         "No commands should be queued during key rebinding");
}

void test_gate_17b_warp_all_15_levels() {
  const auto root = find_reference_original_root();
  if (root.empty()) {
    if (comic2::read_bootstrap_bool_env("COMIC2_REQUIRE_ORIGINAL_ASSETS")) {
      throw std::runtime_error("COMIC2_REQUIRE_ORIGINAL_ASSETS is set, but "
                               "reference/original is missing");
    }
    std::cerr << "Skipping Gate 17-B warp test: reference/original not found\n";
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.assets_root = root;
  state.cheats.debug_enabled = true;
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();

  for (std::uint16_t level = 0; level <= 14U; ++level) {
    comic2::enqueue_cheat_command(
        state, comic2::CheatCommand::warp_level_room(level, 0U));
    dispatcher.run_tick(state);

    expect(state.current_level == level,
           "Gate 17-B: current_level mismatch after warp");
    expect(state.current_room == 0U,
           "Gate 17-B: current_room mismatch after warp");
    expect(state.room_grid.tile_w > 0U && state.room_grid.tile_h > 0U,
           "Gate 17-B: warped room must have non-zero tile dimensions");
    expect(!state.level_tileset.empty(),
           "Gate 17-B: warped level must load tileset");
    const std::int32_t max_x =
        static_cast<std::int32_t>(state.room_grid.tile_w) * 16 - 16;
    const std::int32_t max_y =
        static_cast<std::int32_t>(state.room_grid.tile_h) * 16 - 32;
    expect(state.player.x >= 0 && state.player.x <= max_x &&
               (state.player.x & 7) == 0,
           "Gate 17-B: warped player.x must be clamped and 8px-aligned");
    expect(state.player.y >= 0 && state.player.y <= max_y,
           "Gate 17-B: warped player.y must be within room bounds");
  }

  // Invalid level & room must fail cleanly without corrupting state
  const auto good_level = state.current_level;
  const auto good_room = state.current_room;
  const auto good_tiles = state.room_grid.tile_data;
  expect(!comic2::apply_cheat_command(
             state, comic2::CheatCommand::warp_level_room(15U, 0U)),
         "Gate 17-B: level 15 warp must fail cleanly");
  expect(!comic2::apply_cheat_command(
             state, comic2::CheatCommand::warp_level_room(0U, 99U)),
         "Gate 17-B: out-of-range room warp must fail cleanly");
  expect(state.current_level == good_level && state.current_room == good_room &&
             state.room_grid.tile_data == good_tiles,
         "Gate 17-B: failed warp must preserve prior state");
}

void test_f1_noclip_bypasses_walls_hazards_and_pits() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.room_grid = make_solid_floor_grid(20U, 15U, 0x50U);
  // Build a solid wall (tile 0x05 <= wall threshold 0x1C) in column x=8
  for (std::uint16_t ty = 0; ty < 15U; ++ty) {
    comic2::set_tile_at_coords(state.room_grid, 8U, ty, 0x05U);
  }
  // Place a hazard tile (0xF2) under feet at tile (6, 8)
  comic2::set_tile_at_coords(state.room_grid, 6U, 8U, 0xF2U);
  state.player.x = 112; // tile 7
  state.player.y = 96;  // feet at y=128 (tile row 8)

  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();

  // Without noclip, moving right into wall column 8 is blocked.
  state.input.right_pressed = true;
  dispatcher.run_tick(state);
  expect(state.player.x == 112,
         "Without noclip, solid wall must block horizontal movement");

  // Enable noclip via F1
  expect(
      comic2::apply_cheat_command(state, comic2::CheatCommand::toggle_noclip()),
      "F1 noclip toggle must succeed");
  expect(state.cheats.noclip, "Noclip must be enabled");

  // Move right through wall and fly up
  state.input = {};
  state.input.right_pressed = true;
  state.input.up_pressed = true;
  dispatcher.run_tick(state);
  dispatcher.run_tick(state);
  expect(state.player.x == 128 && state.player.y == 80,
         "With noclip, player must fly freely through solid wall tiles");

  // Hazard tile check must be bypassed when noclip is active
  state.player.x = 96;
  state.player.y = 96;
  expect(!comic2::update_player_hazard_state(state, {}),
         "Noclip must bypass tile hazard detection");
  state.flags.tile_hazard_triggered = true;
  dispatcher.run_tick(state);
  expect(state.player.hp == 12U, "Noclip must bypass tile hazard damage");

  // Disable noclip and verify collision resumes
  expect(
      comic2::apply_cheat_command(state, comic2::CheatCommand::toggle_noclip()),
      "F1 noclip toggle off must succeed");
  expect(!state.cheats.noclip, "Noclip must be disabled");
}

void test_f3_debug_overlay_and_audio_log() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.room_grid = make_solid_floor_grid(20U, 15U, 0x50U);
  comic2::set_tile_at_coords(state.room_grid, 4U, 8U,
                             0xF5U); // hazard under feet
  state.player.x = 64;
  state.player.y = 96;
  state.level_data = comic2::get_level_runtime_data(0U);

  comic2::RuntimeEntitySlot32 slot{};
  slot.hitbox_w = 16U;
  slot.hitbox_h = 16U;
  slot.type_flags = 0x0001U;
  slot.behavior_state = 2U;
  slot.x = 120;
  slot.y = 96;
  state.runtime_slots.push_back(slot);

  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  dispatcher.run_tick(state);

  // Queue audio events and verify log capture (including preemption)
  comic2::queue_audio_event(state, comic2::AudioEvent::Jump);
  comic2::queue_audio_event(state, comic2::AudioEvent::Death);
  expect(state.audio.event_log.size() == 2U,
         "Audio event log must record queued events");
  expect(state.audio.event_log[0].event == comic2::AudioEvent::Jump &&
             state.audio.event_log[0].stream_offset ==
                 comic2::kSoundOffsetJumpStart &&
             state.audio.event_log[0].tick == 1U &&
             state.audio.event_log[0].accepted,
         "Audio event log entry 0 fields mismatch");
  expect(state.audio.event_log[1].event == comic2::AudioEvent::Death &&
             state.audio.event_log[1].stream_offset ==
                 comic2::kSoundOffsetPlayerDeath &&
             state.audio.event_log[1].accepted,
         "Audio event log entry 1 fields mismatch");

  // Verify cap on audio event log
  for (std::size_t i = 0; i < 40U; ++i) {
    comic2::queue_audio_event(state, comic2::AudioEvent::DoorOpen);
  }
  expect(state.audio.event_log.size() ==
             comic2::AudioDispatchState::kMaxAudioEventLogEntries,
         "Audio event log must remain bounded by kMaxAudioEventLogEntries");

  comic2::EgaPlanarSurface base(320, 200);
  base.clear(0x01U);
  comic2::EgaPlanarSurface with_overlay = base;

  expect(comic2::apply_cheat_command(
             state, comic2::CheatCommand::toggle_debug_overlay()),
         "F3 overlay toggle must succeed");
  expect(state.cheats.overlay_enabled, "Overlay must be enabled");
  comic2::render_debug_overlay(with_overlay, state);

  bool any_diff = false;
  for (std::size_t p = 0; p < 4U && !any_diff; ++p) {
    const auto a = base.plane(p);
    const auto b = with_overlay.plane(p);
    if (!std::equal(a.begin(), a.end(), b.begin())) {
      any_diff = true;
    }
  }
  expect(any_diff,
         "Debug overlay must draw telemetry and hitboxes onto surface");
}

void test_f4_position_warp_and_f5_grant_items() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.room_grid = make_solid_floor_grid(30U, 15U, 0x50U);

  // Pixel warp with clamping + 8px alignment
  expect(comic2::apply_cheat_command(
             state, comic2::CheatCommand::warp_position(103, 112, false)),
         "F4 pixel position warp must succeed");
  expect(state.player.x == 96 && state.player.y == 112,
         "F4 pixel warp must 8px-align X and preserve Y");

  // Tile warp
  expect(comic2::apply_cheat_command(
             state, comic2::CheatCommand::warp_position(10, 5, true)),
         "F4 tile position warp must succeed");
  expect(state.player.x == 160 && state.player.y == 80,
         "F4 tile warp must multiply tile coords by 16");

  // Out-of-bounds clamp
  expect(comic2::apply_cheat_command(
             state, comic2::CheatCommand::warp_position(9999, 9999, false)),
         "F4 out-of-bounds warp must clamp cleanly");
  expect(state.player.x == 30 * 16 - 16 && state.player.y == 15 * 16 - 32,
         "F4 out-of-bounds warp must clamp to room dimensions");

  // Grant every item kind
  state.is_dark_room = true;
  comic2::update_room_lighting_palette(state);
  expect(comic2::is_black_palette_mask(state.palette),
         "Dark room without lantern should start with black mask");

  expect(comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                                comic2::CheatItemKind::Boots)),
         "Grant Boots must succeed");
  expect(state.player.boots_equipped && state.player.jump_counter_max == 6U,
         "Boots must equip and boost jump capacity");

  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Lantern)),
         "Grant Lantern must succeed");
  expect(state.player.lantern_equipped &&
             !comic2::is_black_palette_mask(state.palette),
         "Lantern must equip and illuminate dark room palette");

  expect(
      comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                             comic2::CheatItemKind::Corkscrew)),
      "Grant Corkscrew must succeed");
  expect(state.player.corkscrew_equipped, "Corkscrew must equip");

  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Pinwheel)),
         "Grant Pinwheel must succeed");
  expect(state.player.pinwheel_equipped && !state.player.jetpack_equipped,
         "Pinwheel must equip pinwheel without equipping jetpack");

  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Jetpack)),
         "Grant Jetpack must succeed");
  expect(state.player.jetpack_equipped && state.player.fuel >= 99U,
         "Jetpack must equip jetpack and top up fuel");

  expect(comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                                comic2::CheatItemKind::Wand)),
         "Grant Wand must succeed");
  expect(state.player.wand_equipped, "Wand must equip");

  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Pickaxe)),
         "Grant Pickaxe must succeed");
  expect(state.player.pickaxe_equipped, "Pickaxe must equip");

  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::AllKeys)),
         "Grant AllKeys must succeed");
  expect(state.player.key_count == 11U && state.player.key_mask == 0x07FFU &&
             state.unlocked_door_ptrs.size() == 15U,
         "AllKeys must grant all 11 keys and unlock all 15 door pointers");

  expect(comic2::apply_cheat_command(state,
                                     comic2::CheatCommand::grant_item(
                                         comic2::CheatItemKind::Firepower, 4)),
         "Grant Firepower 4 must succeed");
  expect(state.player.firepower == 4U, "Firepower must set to 4");

  state.player.hp = 1U;
  state.player.shield_power = 0U;
  expect(comic2::apply_cheat_command(state,
                                     comic2::CheatCommand::grant_item(
                                         comic2::CheatItemKind::FullShield)),
         "Grant FullShield must succeed");
  expect(state.player.hp == 12U && state.player.shield_power == 8U &&
             state.player.shield_meter_subbars == 12U,
         "FullShield must restore HP and shield");

  const std::uint8_t prev_lives = state.player.lives;
  expect(
      comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                             comic2::CheatItemKind::ExtraLife)),
      "Grant ExtraLife must succeed");
  expect(state.player.lives == prev_lives + 1U, "ExtraLife must add 1 life");

  // AllEquipment on fresh state
  comic2::RuntimeState fresh = comic2::make_default_runtime_state();
  fresh.cheats.debug_enabled = true;
  expect(comic2::apply_cheat_command(fresh,
                                     comic2::CheatCommand::grant_item(
                                         comic2::CheatItemKind::AllEquipment)),
         "Grant AllEquipment must succeed");
  expect(fresh.player.boots_equipped && fresh.player.lantern_equipped &&
             fresh.player.corkscrew_equipped &&
             fresh.player.pinwheel_equipped && fresh.player.jetpack_equipped &&
             fresh.player.wand_equipped && fresh.player.pickaxe_equipped &&
             fresh.player.key_count == 11U && fresh.player.firepower == 5U &&
             fresh.player.shield_power == 8U,
         "AllEquipment must grant full loadout");
}

void test_hud_tools_keys_and_corkscrew_pinwheel_observations() {
  auto make_bezel = []() {
    comic2::Ega4PlaneImage bezel{};
    bezel.width_bytes = 40U;
    bezel.height_rows = 200U;
    bezel.row_span_bytes = 8000U;
    for (auto &plane : bezel.planes) {
      plane.assign(8000U, 0x00U);
    }
    return bezel;
  };

  auto region_has_nonzero_pixel = [](const comic2::EgaPlanarSurface &surface,
                                     std::size_t x0, std::size_t y0,
                                     std::size_t w, std::size_t h) {
    for (std::size_t y = y0; y < y0 + h; ++y) {
      for (std::size_t x = x0; x < x0 + w; ++x) {
        const std::size_t xb = x / 8U;
        const std::uint8_t mask =
            static_cast<std::uint8_t>(1U << (7U - (x % 8U)));
        for (std::size_t p = 0; p < 4U; ++p) {
          if ((surface.get_plane_byte(p, xb, y) & mask) != 0U) {
            return true;
          }
        }
      }
    }
    return false;
  };

  // Observation 1: Granting Firepower + running ticks must NOT show Jetpack
  // icon
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.cheats.debug_enabled = true;
    state.bezel_frame = make_bezel();
    state.room_grid = make_solid_floor_grid(20U, 15U, 0x50U);
    for (std::uint16_t tx = 0; tx < 20U; ++tx) {
      comic2::set_tile_at_coords(state.room_grid, tx, 8U, 0x10U);
    }
    expect(comic2::apply_cheat_command(
               state, comic2::CheatCommand::grant_item(
                          comic2::CheatItemKind::Firepower, 3)),
           "Grant Firepower 3 must succeed");
    comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
    dispatcher.run_tick(state);
    expect(!state.player.jetpack_equipped,
           "Obs 1: Firepower grant must not equip Jetpack");

    comic2::EgaPlanarSurface surf(320, 200);
    surf.clear(0x00U);
    comic2::hud_render_overlay(surf, state);
    expect(!region_has_nonzero_pixel(surf, 240U, 0x90U, 16U, 16U),
           "Obs 1: Jetpack icon slot (0x90) must stay blank when only "
           "Firepower is granted");
  }

  // Observation 2: Granting Pickaxe, Jetpack, or Wand must NOT overwrite Row 0
  // (Blastola Cola)
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.cheats.debug_enabled = true;
    state.bezel_frame = make_bezel();
    state.room_grid = make_solid_floor_grid(20U, 15U, 0x50U);
    for (std::uint16_t tx = 0; tx < 20U; ++tx) {
      comic2::set_tile_at_coords(state.room_grid, tx, 8U, 0x10U);
    }
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::Pickaxe));
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::Jetpack));
    comic2::apply_cheat_command(
        state, comic2::CheatCommand::grant_item(comic2::CheatItemKind::Wand));
    comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
    dispatcher.run_tick(state);

    comic2::EgaPlanarSurface surf(320, 200);
    surf.clear(0x00U);
    comic2::hud_render_overlay(surf, state);
    expect(!region_has_nonzero_pixel(surf, 240U, 0x5EU, 16U, 16U),
           "Obs 2: Row 0 (0x5E) Blastola Cola slot must never be overwritten");
    expect(region_has_nonzero_pixel(surf, 240U, 0x77U, 16U, 16U),
           "Obs 2: Pickaxe must render at Row 1 (0x77)");
    expect(region_has_nonzero_pixel(surf, 240U, 0x90U, 16U, 16U),
           "Obs 2: Jetpack must render at Row 2 (0x90)");
    expect(region_has_nonzero_pixel(surf, 240U, 0xA9U, 16U, 16U),
           "Obs 2: Wand must render at Row 3 (0xA9)");
  }

  // Observation 3: Corkscrew applies DS:0x9a8c wave to fireballs; Pinwheel
  // alternates phase
  {
    const auto grid = make_solid_floor_grid(40U, 20U, 0x50U);
    const comic2::ProjectileBounds bounds{0, 600, 0, 300};

    // 3a. No corkscrew -> flat trajectory
    {
      comic2::RuntimeState s = comic2::make_default_runtime_state();
      s.room_grid = grid;
      s.player.x = 40;
      s.player.y = 100;
      s.player.firepower = 2U;
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      const std::int16_t start_y = s.projectiles[0].y;
      for (int t = 0; t < 6; ++t) {
        comic2::advance_runtime_projectiles(s, bounds, 0, 0, 320, 200);
        expect(s.projectiles[0].y == start_y,
               "Obs 3: without Corkscrew, fireball Y must remain constant");
      }
    }

    // 3b. With Corkscrew alone -> two consecutive shots BOTH follow identical
    // UP-first wave {-8, -4, +4, +8, ...}
    {
      comic2::RuntimeState s = comic2::make_default_runtime_state();
      s.cheats.debug_enabled = true;
      s.room_grid = grid;
      s.player.x = 40;
      s.player.y = 100;
      s.player.firepower = 2U;
      comic2::apply_cheat_command(s, comic2::CheatCommand::grant_item(
                                         comic2::CheatItemKind::Corkscrew));
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      const std::int16_t y0 = s.projectiles[0].y;
      const std::int16_t y1 = s.projectiles[1].y;
      const std::array<std::int16_t, 9> expected_y_offsets = {0, -8, -12, -8, 0,
                                                              8, 12, 8,   0};
      for (std::size_t t = 0; t < expected_y_offsets.size(); ++t) {
        comic2::advance_runtime_projectiles(s, bounds, 0, 0, 320, 200);
        expect(s.projectiles[0].y == y0 + expected_y_offsets[t] &&
                   s.projectiles[1].y == y1 + expected_y_offsets[t],
               "Obs 3: Corkscrew alone must curve both consecutive shots "
               "UP-first along DS:0x9a8c");
      }
    }

    // 3c. With Pinwheel alone (no Corkscrew) -> authentic DOS 1000:5d79 skips
    // wave, shots stay flat
    {
      comic2::RuntimeState s = comic2::make_default_runtime_state();
      s.cheats.debug_enabled = true;
      s.room_grid = grid;
      s.player.x = 40;
      s.player.y = 100;
      s.player.firepower = 2U;
      comic2::apply_cheat_command(
          s, comic2::CheatCommand::grant_item(comic2::CheatItemKind::Pinwheel));
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      const std::int16_t y0 = s.projectiles[0].y;
      const std::int16_t y1 = s.projectiles[1].y;
      for (int t = 0; t < 6; ++t) {
        comic2::advance_runtime_projectiles(s, bounds, 0, 0, 320, 200);
        expect(s.projectiles[0].y == y0 && s.projectiles[1].y == y1,
               "Obs 3: Pinwheel without Corkscrew must keep flat trajectory "
               "per DOS 1000:5d79");
      }
    }

    // 3d. With Corkscrew + Pinwheel -> consecutive shots alternate wave phase
    // (up vs down first)
    {
      comic2::RuntimeState s = comic2::make_default_runtime_state();
      s.cheats.debug_enabled = true;
      s.room_grid = grid;
      s.player.x = 40;
      s.player.y = 100;
      s.player.firepower = 2U;
      comic2::apply_cheat_command(s, comic2::CheatCommand::grant_item(
                                         comic2::CheatItemKind::Corkscrew));
      comic2::apply_cheat_command(
          s, comic2::CheatCommand::grant_item(comic2::CheatItemKind::Pinwheel));

      // Shot 0 (toggle=0 -> starts at phase 0, goes UP by -8 on tick 2)
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      // Shot 1 (toggle=4 -> starts at phase 4, goes DOWN by +8 on tick 2)
      comic2::spawn_player_projectile(
          s.projectiles,
          comic2::ProjectileSpawnParams{
              .x = 40, .y = 100, .facing_right = true},
          &s);
      const std::int16_t y0 = s.projectiles[0].y;
      const std::int16_t y1 = s.projectiles[1].y;
      comic2::advance_runtime_projectiles(s, bounds, 0, 0, 320,
                                          200); // startup tick
      comic2::advance_runtime_projectiles(s, bounds, 0, 0, 320,
                                          200); // wave step 1
      expect(s.projectiles[0].y == y0 - 8 && s.projectiles[1].y == y1 + 8,
             "Obs 3: Pinwheel must alternate consecutive fireball wave phases "
             "(-8 vs +8)");
    }
  }

  // Observation 4: Granting AllKeys displays authentic non-shield keys across
  // slots
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.cheats.debug_enabled = true;
    state.bezel_frame = make_bezel();
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::AllKeys));

    comic2::EgaPlanarSurface surf(320, 200);
    surf.clear(0x00U);
    comic2::hud_render_overlay(surf, state);

    auto read_slot_bytes = [&](std::size_t slot) {
      std::vector<std::uint8_t> bytes;
      bytes.reserve(128U);
      const std::size_t x_byte = (8U + slot * 16U) / 8U;
      for (std::size_t p = 0; p < 4U; ++p) {
        for (std::size_t r = 0; r < 16U; ++r) {
          bytes.push_back(surf.get_plane_byte(p, x_byte, 0xB1U + r));
          bytes.push_back(surf.get_plane_byte(p, x_byte + 1U, 0xB1U + r));
        }
      }
      return bytes;
    };

    const auto slot0 = read_slot_bytes(0U);
    const auto slot1 = read_slot_bytes(1U);
    const auto slot10 = read_slot_bytes(10U);
    const auto slot11 = read_slot_bytes(11U);
    // Shield icon (0xA28E) had plane 0 row 0 = 0x3F, 0xFC; Base Key (0xA64E)
    // has 0x00, 0x00.
    expect(!(slot0[0] == 0x3FU && slot0[1] == 0xFCU),
           "Obs 4: Key slot 0 must not render the old Shield sprite");
    expect(region_has_nonzero_pixel(surf, 8U, 0xB1U, 16U, 16U),
           "Obs 4: Key slot 0 must be visible");
    expect(region_has_nonzero_pixel(surf, 8U + 10U * 16U, 0xB1U, 16U, 16U),
           "Obs 4: Key slot 10 (11th key) must be visible");
    expect(!region_has_nonzero_pixel(surf, 8U + 11U * 16U, 0xB1U, 16U, 16U),
           "Obs 4: Key slot 11 must remain empty when 11 keys are held");
    expect(slot0 != slot1 && slot1 != slot10 && slot11 != slot0,
           "Obs 4: Authentic key slots must render distinct key sprites");
  }

  // Observation 5: Bottom 13-slot inventory bar renders Corkscrew, Pinwheel,
  // Boots, Lantern, and keys
  {
    auto read_slot_bytes = [](const comic2::EgaPlanarSurface &surf,
                              std::size_t slot) {
      std::vector<std::uint8_t> bytes;
      bytes.reserve(128U);
      const std::size_t x_byte = (8U + slot * 16U) / 8U;
      for (std::size_t p = 0; p < 4U; ++p) {
        for (std::size_t r = 0; r < 16U; ++r) {
          bytes.push_back(surf.get_plane_byte(p, x_byte, 0xB1U + r));
          bytes.push_back(surf.get_plane_byte(p, x_byte + 1U, 0xB1U + r));
        }
      }
      return bytes;
    };

    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.cheats.debug_enabled = true;
    state.bezel_frame = make_bezel();

    // Grant Corkscrew alone -> slot 0 matches SEG_STACK:0xA502 (plane 2 row 1 =
    // 0x00, 0xC0), slot 1 empty
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::Corkscrew));
    {
      comic2::EgaPlanarSurface surf(320, 200);
      surf.clear(0x00U);
      comic2::hud_render_overlay(surf, state);
      const auto slot0 = read_slot_bytes(surf, 0U);
      // plane 2 (offset 64) row 1 (offset +2)
      expect(slot0[66] == 0x00U && slot0[67] == 0xC0U,
             "Obs 5: Slot 0 must render Corkscrew sprite (SEG_STACK:0xA502)");
      expect(!region_has_nonzero_pixel(surf, 24U, 0xB1U, 16U, 16U),
             "Obs 5: Slot 1 must remain empty when only Corkscrew is held");
    }

    // Grant Pinwheel -> slot 1 matches SEG_STACK:0xA5A8 (plane 0 row 1 = 0x03,
    // 0xC2)
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::Pinwheel));
    {
      comic2::EgaPlanarSurface surf(320, 200);
      surf.clear(0x00U);
      comic2::hud_render_overlay(surf, state);
      const auto slot0 = read_slot_bytes(surf, 0U);
      const auto slot1 = read_slot_bytes(surf, 1U);
      expect(slot1[2] == 0x03U && slot1[3] == 0xC2U,
             "Obs 5: Slot 1 must render Pinwheel sprite (SEG_STACK:0xA5A8)");
      expect(slot0 != slot1,
             "Obs 5: Corkscrew and Pinwheel slots must be distinct");
    }

    // Grant Boots + Lantern -> slots 2 and 3 populated and distinct
    comic2::apply_cheat_command(
        state, comic2::CheatCommand::grant_item(comic2::CheatItemKind::Boots));
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::Lantern));
    {
      comic2::EgaPlanarSurface surf(320, 200);
      surf.clear(0x00U);
      comic2::hud_render_overlay(surf, state);
      const auto slot0 = read_slot_bytes(surf, 0U);
      const auto slot1 = read_slot_bytes(surf, 1U);
      const auto slot2 = read_slot_bytes(surf, 2U);
      const auto slot3 = read_slot_bytes(surf, 3U);
      expect(region_has_nonzero_pixel(surf, 8U + 2U * 16U, 0xB1U, 16U, 16U) &&
                 region_has_nonzero_pixel(surf, 8U + 3U * 16U, 0xB1U, 16U, 16U),
             "Obs 5: Boots and Lantern must appear in slots 2 and 3");
      expect(slot2 != slot0 && slot2 != slot1 && slot3 != slot2,
             "Obs 5: Boots and Lantern sprites must be distinct");
      expect(!region_has_nonzero_pixel(surf, 8U + 4U * 16U, 0xB1U, 16U, 16U),
             "Obs 5: Slot 4 must remain empty with 4 non-key items");
    }

    // Grant AllKeys afterwards -> Corkscrew..Lantern stay in slots 0..3, keys
    // fill slots 4..12
    comic2::apply_cheat_command(state, comic2::CheatCommand::grant_item(
                                           comic2::CheatItemKind::AllKeys));
    {
      comic2::EgaPlanarSurface surf(320, 200);
      surf.clear(0x00U);
      comic2::hud_render_overlay(surf, state);
      const auto slot0 = read_slot_bytes(surf, 0U);
      const auto slot1 = read_slot_bytes(surf, 1U);
      expect(slot0[66] == 0x00U && slot0[67] == 0xC0U,
             "Obs 5: Corkscrew must remain visible in slot 0 after AllKeys");
      expect(slot1[2] == 0x03U && slot1[3] == 0xC2U,
             "Obs 5: Pinwheel must remain visible in slot 1 after AllKeys");
      for (std::size_t slot = 0; slot < 13U; ++slot) {
        expect(region_has_nonzero_pixel(surf, 8U + slot * 16U, 0xB1U, 16U, 16U),
               "Obs 5: All 13 bottom inventory slots must render cleanly "
               "without overflow");
      }
    }
  }
}

void test_f6_god_mode_blocks_all_damage_and_death() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.room_grid = make_solid_floor_grid(20U, 15U, 0x50U);
  state.player.x = 64;
  state.player.y = 96;
  state.comic_x = 64;
  state.comic_y = 96;
  state.player.hp = 12U;
  state.comic_hp = 12U;
  state.player.shield_power = 5U;
  state.comic_shield = 5U;

  expect(comic2::apply_cheat_command(state,
                                     comic2::CheatCommand::toggle_god_mode()),
         "F6 god mode toggle must succeed");
  expect(state.cheats.god_mode, "God mode must be enabled");

  // 1. Enemy projectile overlap
  state.enemy_projectiles[0] = comic2::EnemyProjectileSlot{
      .active = true, .x = 64, .y = 96, .vx = 0, .vy = 0};
  comic2::update_enemy_projectiles(state);
  expect(state.player.hp == 12U && state.player.shield_power == 5U,
         "God mode must prevent enemy projectile damage");

  // 2. Enemy contact damage
  comic2::RuntimeEntitySlot32 enemy{};
  enemy.hitbox_w = 16U;
  enemy.hitbox_h = 16U;
  enemy.type_flags = 0x0001U;
  enemy.behavior_state = 1U;
  enemy.x = 64;
  enemy.y = 96;
  state.runtime_slots.push_back(enemy);
  comic2::apply_entity_combat(state);
  expect(state.player.hp == 12U && state.player.invuln_ticks == 0U,
         "God mode must prevent enemy contact damage");

  // 3. Direct trigger_player_death + hazard stage + pit death
  comic2::trigger_player_death(state);
  expect(state.player.hp == 12U && state.player.death_timer_ticks == 0U,
         "God mode must block trigger_player_death");

  state.player.is_physics_active = false;
  state.flags.tile_hazard_triggered = true;
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  dispatcher.run_tick(state);
  expect(state.player.hp == 12U && !state.flags.tile_hazard_triggered,
         "God mode must block TileHazard stage death");

  state.player.is_physics_active = true;
  state.player.y = 400; // below pit threshold
  dispatcher.run_tick(state);
  expect(state.player.hp == 12U, "God mode must block pit death");
}

void test_f7_pause_and_f8_frame_step_loop_gating() {
  ScopedEnvVar force_env("COMIC2_FORCE_ENV_INPUT", "1");
  ScopedEnvVar right_env("COMIC2_INPUT_RIGHT", "1");

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.room_grid = make_solid_floor_grid(30U, 15U, 0x50U);
  for (std::uint16_t tx = 0; tx < 30U; ++tx) {
    comic2::set_tile_at_coords(state.room_grid, tx, 8U, 0x10U);
  }
  state.player.x = 64;
  state.player.y = 96;
  state.player.facing_right = true;
  state.ui.lifecycle_enabled = false;

  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  comic2::MemoryFramePresenter presenter;

  // Pause via F7
  expect(
      comic2::apply_cheat_command(state, comic2::CheatCommand::toggle_pause()),
      "F7 pause must succeed");
  expect(state.cheats.paused, "Paused flag must be set");

  const auto paused_summary = comic2::run_render_loop(
      state, dispatcher, presenter, 4, std::chrono::milliseconds(0));
  expect(paused_summary.frames_rendered == 4,
         "Paused loop must still render frames");
  expect(paused_summary.ticks_processed == 0,
         "Paused loop must process 0 gameplay ticks");
  expect(state.player.x == 64 && state.cheats.tick_counter == 0U,
         "Paused loop must freeze player position and tick counter");
  expect(presenter.has_frame(), "Paused loop must present frames");

  // Single-step via F8 while paused
  expect(comic2::apply_cheat_command(state, comic2::CheatCommand::frame_step()),
         "F8 frame step must succeed while paused");
  const auto step_summary = comic2::run_render_loop(
      state, dispatcher, presenter, 3, std::chrono::milliseconds(0));
  expect(step_summary.frames_rendered == 3,
         "Frame-step loop must render all 3 frames");
  expect(step_summary.ticks_processed == 1,
         "Frame-step must advance exactly 1 gameplay tick while paused");
  expect(state.cheats.tick_counter == 1U && state.player.x == 72,
         "Frame-step must advance player by 1 tick and stay paused");
  expect(state.cheats.paused, "Game must remain paused after single step");

  // Unpause via F7 and verify normal ticking resumes
  expect(
      comic2::apply_cheat_command(state, comic2::CheatCommand::toggle_pause()),
      "F7 unpause must succeed");
  const auto resumed_summary = comic2::run_render_loop(
      state, dispatcher, presenter, 2, std::chrono::milliseconds(0));
  expect(resumed_summary.ticks_processed == 2,
         "Resumed loop must advance ticks normally");
  expect(state.player.x == 88, "Resumed loop must continue moving player");
}

void test_f9_snapshot_dump_and_restore_and_prompts() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.current_level = 3U;
  state.current_room = 2U;
  state.room_grid = make_solid_floor_grid(24U, 14U, 0x50U);
  comic2::set_tile_at_coords(state.room_grid, 5U, 7U, 0x1AU);
  state.player.x = 128;
  state.player.y = 80;
  state.player.hp = 9U;
  state.player.lives = 5U;
  state.player.firepower = 4U;
  state.player.boots_equipped = true;
  state.player.key_count = 3U;
  state.player.key_mask =
      static_cast<std::uint16_t>((1U << 4U) | (1U << 5U) | (1U << 9U));
  state.player.overlay_required_item_ptr = 0x0263U;
  state.pending_room_transition = comic2::PendingRoomTransition{
      .target_room = 4U,
      .target_player_x = 64,
      .target_level = std::uint16_t{2U},
      .target_player_y = std::int16_t{32},
      .play_level_start_audio = false,
      .play_arrival_door_audio = true,
      .has_source_door_anim = true,
      .source_door_is_waterfall = false,
      .source_door_x = 128,
      .source_door_y = 64,
      .source_tile_tl = 112U,
      .source_tile_bl = 113U,
      .source_tile_tr = 114U,
      .source_tile_br = 115U,
      .has_arrival_door_anim = true,
      .arrival_door_x = 32,
      .arrival_door_y = 48,
      .arrival_tile_tl = 120U,
      .arrival_tile_bl = 121U,
      .arrival_tile_tr = 122U,
      .arrival_tile_br = 123U,
  };
  state.cheats.noclip = true;
  state.cheats.god_mode = true;
  state.cheats.tick_counter = 42U;
  state.projectiles.push_back(
      comic2::ProjectileState{.x = 144, .y = 88, .x_vel = 16, .y_vel = 0});

  const std::filesystem::path snap_path =
      std::filesystem::temp_directory_path() / "comic2_phase17_test.snapshot";
  std::error_code ec;
  std::filesystem::remove(snap_path, ec);

  expect(comic2::apply_cheat_command(
             state, comic2::CheatCommand::dump_state(snap_path)),
         "F9 dump_state must succeed");
  expect(std::filesystem::exists(snap_path, ec),
         "Snapshot file must exist after dump");

  // Mutate state heavily
  comic2::RuntimeState mutated = comic2::make_default_runtime_state();
  mutated.cheats.debug_enabled = true;
  mutated.current_level = 1U;
  mutated.current_room = 0U;
  mutated.player.x = 16;
  mutated.player.y = 16;
  mutated.player.hp = 2U;
  mutated.player.lives = 1U;
  mutated.player.firepower = 1U;
  mutated.player.boots_equipped = false;
  mutated.player.key_count = 0U;
  mutated.player.key_mask = 0U;
  mutated.player.overlay_required_item_ptr = 0U;
  mutated.cheats.noclip = false;
  mutated.cheats.god_mode = false;
  mutated.cheats.tick_counter = 1U;

  expect(comic2::apply_cheat_command(
             mutated, comic2::CheatCommand::restore_state(snap_path)),
         "F9 restore_state must succeed");
  expect(mutated.current_level == 3U && mutated.current_room == 2U,
         "Restored level/room mismatch");
  expect(mutated.player.x == 128 && mutated.player.y == 80 &&
             mutated.player.hp == 9U && mutated.player.lives == 5U &&
             mutated.player.firepower == 4U && mutated.player.boots_equipped &&
             mutated.player.key_count == 3U &&
             mutated.player.key_mask ==
                 static_cast<std::uint16_t>((1U << 4U) | (1U << 5U) |
                                            (1U << 9U)) &&
             mutated.player.overlay_required_item_ptr == 0x0263U,
         "Restored player state mismatch");
  expect(mutated.cheats.noclip && mutated.cheats.god_mode &&
             mutated.cheats.tick_counter == 42U,
         "Restored cheat flags/tick mismatch");
  expect(mutated.projectiles.size() == 1U && mutated.projectiles[0].x == 144,
         "Restored projectile state mismatch");
  expect(mutated.pending_room_transition.has_value() &&
             mutated.pending_room_transition == state.pending_room_transition,
         "Restored pending_room_transition (including door animation fields) "
         "mismatch");
  expect(comic2::get_tile_at_pixels(mutated.room_grid, 5 * 16, 7 * 16) == 0x1AU,
         "Restored room tile grid mismatch");

  // Corrupt snapshot must fail atomically without overwriting existing state
  const std::filesystem::path bad_path =
      std::filesystem::temp_directory_path() / "comic2_phase17_bad.snapshot";
  {
    std::ofstream bad(bad_path, std::ios::binary);
    bad << "BADDATA";
  }
  expect(!comic2::apply_cheat_command(
             mutated, comic2::CheatCommand::restore_state(bad_path)),
         "Corrupt snapshot restore must fail");
  expect(mutated.player.x == 128 && mutated.current_level == 3U,
         "Failed snapshot restore must preserve existing state");

  // Snapshot with obsolete version 3 must be rejected atomically.
  {
    std::vector<std::uint8_t> v3_bytes;
    expect(comic2::serialize_runtime_state_snapshot(state, v3_bytes) &&
               v3_bytes.size() >= 8U,
           "Snapshot serialization must succeed for v3 rejection test");
    v3_bytes[4] = 3U;
    v3_bytes[5] = 0U;
    v3_bytes[6] = 0U;
    v3_bytes[7] = 0U;
    expect(!comic2::deserialize_runtime_state_snapshot(mutated, v3_bytes),
           "Obsolete v3 snapshot must be rejected after bump to v7");
    expect(mutated.player.overlay_required_item_ptr == 0x0263U,
           "Rejected v3 snapshot must preserve existing state");

    // v5 and v8 must also be rejected atomically.
    std::vector<std::uint8_t> bad_ver = v3_bytes;
    bad_ver[4] = 5U;
    expect(!comic2::deserialize_runtime_state_snapshot(mutated, bad_ver),
           "Obsolete v5 snapshot must be rejected");
    bad_ver[4] = 8U;
    expect(!comic2::deserialize_runtime_state_snapshot(mutated, bad_ver),
           "Future v8 snapshot must be rejected");
  }

  // Backward-compatible v6 snapshot loading (strip v7 collectible + shatter +
  // shake block right before the 12-byte trailing cheats section).
  {
    std::vector<std::uint8_t> v7_bytes;
    expect(comic2::serialize_runtime_state_snapshot(state, v7_bytes),
           "v7 snapshot serialization must succeed");
    constexpr std::size_t kTrailingCheatsBytes = 12U;
    const std::size_t v7_extra_bytes =
        (250U * 12U) + 4U + (state.room_items.size() * 8U) + (13U * 2U) + 1U +
        1U + 2U + 2U + 1U + 1U + (1U + 1U + 2U + 2U) + 1U;
    expect(v7_bytes.size() > v7_extra_bytes + kTrailingCheatsBytes + 8U,
           "v7 snapshot must be large enough to slice to v6");
    std::vector<std::uint8_t> v6_bytes;
    v6_bytes.insert(
        v6_bytes.end(), v7_bytes.begin(),
        v7_bytes.end() -
            static_cast<std::ptrdiff_t>(v7_extra_bytes + kTrailingCheatsBytes));
    v6_bytes.insert(v6_bytes.end(),
                    v7_bytes.end() -
                        static_cast<std::ptrdiff_t>(kTrailingCheatsBytes),
                    v7_bytes.end());
    v6_bytes[4] = 6U;
    v6_bytes[5] = 0U;
    v6_bytes[6] = 0U;
    v6_bytes[7] = 0U;

    comic2::RuntimeState v6_target = comic2::make_default_runtime_state();
    v6_target.cheats.debug_enabled = true;
    v6_target.clock_placed = true;
    v6_target.screen_shake_ticks = 9U;
    v6_target.crystal_shatter_effect.active = true;
    expect(comic2::deserialize_runtime_state_snapshot(v6_target, v6_bytes),
           "v6 snapshot must deserialize cleanly");
    expect(v6_target.current_level == 3U && v6_target.current_room == 2U &&
               v6_target.player.x == 128 && v6_target.player.y == 80 &&
               v6_target.cheats.noclip && v6_target.cheats.god_mode &&
               v6_target.cheats.tick_counter == 42U,
           "v6 snapshot must preserve player and cheat fields");
    expect(!v6_target.clock_placed &&
               !v6_target.crystal_shatter_effect.active &&
               v6_target.screen_shake_ticks == 0U,
           "v6 snapshot must reset new collectible/shatter fields to defaults");
  }

  std::filesystem::remove(snap_path, ec);
  std::filesystem::remove(bad_path, ec);

  // Interactive prompt flow (F4 PositionWarp with tile toggle + Enter, F5
  // GrantItem prompt + ESC cancel)
  comic2::RuntimeState prompt_state = comic2::make_default_runtime_state();
  prompt_state.cheats.debug_enabled = true;
  prompt_state.room_grid = make_solid_floor_grid(20U, 15U, 0x50U);

  auto send_scancode = [&](std::uint8_t sc, std::uint8_t fkey = 0U) {
    comic2::InputState in{};
    in.any_key_pressed = true;
    in.last_dos_scancode = sc;
    in.cheat_function_key = fkey;
    expect(comic2::handle_cheat_input(prompt_state, in),
           "Cheat input should handle prompt key");
  };

  send_scancode(0x3EU, 4U); // F4 -> open PositionWarp
  expect(prompt_state.cheats.active_prompt ==
             comic2::CheatPromptKind::PositionWarp,
         "F4 must open PositionWarp prompt");
  // Render prompt smoke check
  comic2::EgaPlanarSurface prompt_surface(320, 200);
  comic2::render_debug_overlay(prompt_surface, prompt_state);

  // Backspace twice to clear X, type "4", Tab, clear Y, type "3", toggle Tiles
  // ('T' = 0x14), Enter (0x1C)
  send_scancode(0x0EU);
  send_scancode(0x0EU);
  send_scancode(0x05U); // '4'
  send_scancode(0x0FU); // TAB -> field 1
  send_scancode(0x0EU);
  send_scancode(0x0EU);
  send_scancode(0x04U); // '3'
  send_scancode(0x14U); // 'T' -> tiles mode
  send_scancode(0x1CU); // ENTER -> commit
  expect(prompt_state.cheats.active_prompt == comic2::CheatPromptKind::None,
         "Enter must close PositionWarp prompt");
  expect(comic2::process_pending_cheat_commands(prompt_state) == 1U,
         "PositionWarp prompt must enqueue 1 command");
  expect(prompt_state.player.x == 64 && prompt_state.player.y == 48,
         "PositionWarp prompt tile coords (4,3) must warp to (64,48)");

  // F5 GrantItem prompt -> KEYS > submenu -> RED CASTLE KEY + BACKSPACE + ALL
  // KEYS
  send_scancode(0x3FU, 5U);
  expect(prompt_state.cheats.active_prompt ==
             comic2::CheatPromptKind::GrantItem,
         "F5 must open GrantItem prompt");
  send_scancode(0x50U); // Down
  comic2::render_debug_overlay(prompt_surface, prompt_state);
  send_scancode(0x01U); // ESC
  expect(prompt_state.cheats.active_prompt == comic2::CheatPromptKind::None,
         "ESC must cancel active cheat prompt");
  expect(prompt_state.cheats.pending_commands.empty(),
         "Cancelled prompt must not enqueue command");

  comic2::RuntimeState key_prompt_state = comic2::make_default_runtime_state();
  key_prompt_state.cheats.debug_enabled = true;
  auto send_key_prompt = [&](std::uint8_t sc, std::uint8_t fkey = 0U) {
    comic2::InputState inp{};
    inp.last_dos_scancode = sc;
    inp.cheat_function_key = fkey;
    expect(comic2::handle_cheat_input(key_prompt_state, inp),
           "Key prompt must consume input");
  };
  send_key_prompt(0x3FU, 5U); // F5 -> GrantItem
  for (int i = 0; i < 7; ++i) {
    send_key_prompt(0x50U); // Down to index 7 (KEYS >)
  }
  send_key_prompt(0x1CU); // ENTER -> GrantKey submenu
  expect(key_prompt_state.cheats.active_prompt ==
                 comic2::CheatPromptKind::GrantKey &&
             key_prompt_state.cheats.prompt_selection == 0U,
         "KEYS > must open GrantKey submenu at index 0");
  comic2::render_debug_overlay(prompt_surface, key_prompt_state);
  for (int i = 0; i < 4; ++i) {
    send_key_prompt(0x50U); // Down to index 4 (RED CASTLE KEY)
  }
  send_key_prompt(0x1CU); // ENTER -> enqueue Key(4)
  expect(key_prompt_state.cheats.active_prompt == comic2::CheatPromptKind::None,
         "Selecting key in GrantKey must close prompt");
  expect(comic2::process_pending_cheat_commands(key_prompt_state) == 1U,
         "Selecting individual key must apply 1 command");
  expect(key_prompt_state.player.key_count == 1U &&
             key_prompt_state.player.key_mask == (1U << 4U) &&
             key_prompt_state.unlocked_door_ptrs.size() == 1U &&
             key_prompt_state.unlocked_door_ptrs[0] == 0x026FU,
         "GrantKey selection 4 must grant Red Castle Key (0x026F) only");

  // Re-open GrantKey, test BACKSPACE back to GrantItem, then select ALL KEYS
  // row
  send_key_prompt(0x3FU, 5U);
  for (int i = 0; i < 7; ++i) {
    send_key_prompt(0x50U);
  }
  send_key_prompt(0x1CU); // -> GrantKey
  send_key_prompt(0x0EU); // BACKSPACE -> back to GrantItem index 7
  expect(key_prompt_state.cheats.active_prompt ==
                 comic2::CheatPromptKind::GrantItem &&
             key_prompt_state.cheats.prompt_selection == 7U,
         "Backspace in GrantKey must return to GrantItem at KEYS >");
  send_key_prompt(0x1CU); // -> GrantKey
  for (std::size_t i = 0; i < comic2::kAuthenticKeyCount; ++i) {
    send_key_prompt(0x50U); // Down to ALL KEYS row (index 11)
  }
  send_key_prompt(0x1CU);
  expect(comic2::process_pending_cheat_commands(key_prompt_state) == 1U,
         "Selecting ALL KEYS row must enqueue AllKeys command");
  expect(key_prompt_state.player.key_count == 11U &&
             key_prompt_state.player.key_mask == 0x07FFU &&
             key_prompt_state.unlocked_door_ptrs.size() == 15U,
         "ALL KEYS row in GrantKey must grant all 11 keys");
}

void test_individual_key_grants_and_hud_rendering() {
  comic2::Ega4PlaneImage bezel{};
  bezel.width_bytes = 40U;
  bezel.height_rows = 200U;
  bezel.row_span_bytes = 8000U;
  for (auto &plane : bezel.planes) {
    plane.assign(8000U, 0x00U);
  }

  auto region_has_nonzero_pixel = [](const comic2::EgaPlanarSurface &surface,
                                     std::size_t x0, std::size_t y0,
                                     std::size_t w, std::size_t h) {
    for (std::size_t y = y0; y < y0 + h; ++y) {
      for (std::size_t x = x0; x < x0 + w; ++x) {
        const std::size_t xb = x / 8U;
        const std::uint8_t mask =
            static_cast<std::uint8_t>(1U << (7U - (x % 8U)));
        for (std::size_t p = 0; p < 4U; ++p) {
          if ((surface.get_plane_byte(p, xb, y) & mask) != 0U) {
            return true;
          }
        }
      }
    }
    return false;
  };

  auto read_slot_bytes = [](const comic2::EgaPlanarSurface &surf,
                            std::size_t slot) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(128U);
    const std::size_t x_byte = (8U + slot * 16U) / 8U;
    for (std::size_t p = 0; p < 4U; ++p) {
      for (std::size_t r = 0; r < 16U; ++r) {
        bytes.push_back(surf.get_plane_byte(p, x_byte, 0xB1U + r));
        bytes.push_back(surf.get_plane_byte(p, x_byte + 1U, 0xB1U + r));
      }
    }
    return bytes;
  };

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.bezel_frame = bezel;

  // Out-of-range key index must fail
  expect(!comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Key, 11U)),
         "Key index >= 11 must fail");

  // Grant Red Castle Key (index 4 -> SEG_STACK:0xAD56, door 0x026F)
  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Key, 4U)),
         "Grant Red Castle Key must succeed");
  expect(state.player.key_count == 1U && state.player.key_mask == (1U << 4U) &&
             state.unlocked_door_ptrs.size() == 1U &&
             state.unlocked_door_ptrs[0] == 0x026FU,
         "Red Castle Key must set bit 4, count 1, and unlock 0x026F only");
  {
    comic2::EgaPlanarSurface surf(320, 200);
    surf.clear(0x00U);
    comic2::hud_render_overlay(surf, state);
    const auto slot0 = read_slot_bytes(surf, 0U);
    // 0xAD56 plane 2 row 2 = 0x00, 0xF0 (indices 68, 69); plane 3 row 2 = 0x00,
    // 0x70 (100, 101)
    expect(slot0[68] == 0x00U && slot0[69] == 0xF0U && slot0[100] == 0x00U &&
               slot0[101] == 0x70U,
           "Slot 0 must render Red Castle Key sprite (0xAD56)");
    expect(!region_has_nonzero_pixel(surf, 24U, 0xB1U, 16U, 16U),
           "Slot 1 must stay empty when only 1 key is held");
  }

  // Re-granting same key must be idempotent
  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Key, 4U)),
         "Re-granting Red Castle Key must succeed idempotently");
  expect(state.player.key_count == 1U && state.player.key_mask == (1U << 4U) &&
             state.unlocked_door_ptrs.size() == 1U,
         "Re-granting key must not increment key_count or duplicate doors");

  // Grant Key Card (5 -> 0x0273) and Teddy Bear (9 -> 0x0283)
  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Key, 5U)),
         "Grant Key Card must succeed");
  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Key, 9U)),
         "Grant Teddy Bear must succeed");
  expect(state.player.key_count == 3U &&
             state.player.key_mask ==
                 static_cast<std::uint16_t>((1U << 4U) | (1U << 5U) |
                                            (1U << 9U)) &&
             state.unlocked_door_ptrs.size() == 3U,
         "Granting 3 keys must set count=3 and unlock 3 door lock records");
  {
    comic2::EgaPlanarSurface surf(320, 200);
    surf.clear(0x00U);
    comic2::hud_render_overlay(surf, state);
    const auto slot0 = read_slot_bytes(surf, 0U);
    const auto slot1 = read_slot_bytes(surf, 1U);
    const auto slot2 = read_slot_bytes(surf, 2U);
    expect(slot0 != slot1 && slot1 != slot2 && slot0 != slot2,
           "Held keys 4, 5, 9 must render distinct sprites in slots 0..2");
    expect(!region_has_nonzero_pixel(surf, 8U + 3U * 16U, 0xB1U, 16U, 16U),
           "Slot 3 must remain empty with 3 keys held");
  }
}

} // namespace

void run_cheats_tests() {
  test_gate_17a_gating_and_binding_conflict();
  test_gate_17b_warp_all_15_levels();
  test_f1_noclip_bypasses_walls_hazards_and_pits();
  test_f3_debug_overlay_and_audio_log();
  test_f4_position_warp_and_f5_grant_items();
  test_f6_god_mode_blocks_all_damage_and_death();
  test_f7_pause_and_f8_frame_step_loop_gating();
  test_f9_snapshot_dump_and_restore_and_prompts();
  test_hud_tools_keys_and_corkscrew_pinwheel_observations();
  test_individual_key_grants_and_hud_rendering();
}
