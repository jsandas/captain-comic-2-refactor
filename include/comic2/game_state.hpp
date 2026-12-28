#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "comic2/audio.hpp"
#include "comic2/cheats.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/projectiles.hpp"
#include "comic2/resource_formats.hpp"
#include "comic2/types.hpp"

namespace comic2 {

struct LevelRuntimeData;

enum class GameLifecycleState {
  Title = 0,
  Intro = 1,
  Menu = 2,
  Gameplay = 3,
  Save = 4,
  Victory = 5,
  GameOver = 6,
  Quit = 7,
};

enum class MenuState {
  None = 0,
  Pause = 1,
  Options = 2,
  Help = 3,
  GameSelect = 4,
};

struct InputState {
  bool jump_pressed = false;
  bool left_pressed = false;
  bool right_pressed = false;
  bool up_pressed = false;
  bool down_pressed = false;
  bool fire_pressed = false;
  bool mode_activate_pressed = false;
  bool mode_prev_pressed = false;
  bool mode_next_pressed = false;
  bool inventory_pressed = false;
  bool teleport_pressed = false;
  bool pause_pressed = false;
  bool any_key_pressed = false;
  bool sdl_keyboard_active = false;
  std::uint8_t last_dos_scancode = 0;
  std::uint8_t cheat_function_key = 0; // 1..9 for F1..F9
  bool shift_held = false;

  bool operator==(const InputState &) const = default;
};

enum class PlayerAnimationState : std::uint8_t {
  Idle = 0,      // ds:0x08ae = 0
  WalkCycle = 1, // ds:0x08ae = 1
  Jump = 2,      // ds:0x08ae = 2 (authentic Jump/Fall)
  JumpRise = 2,  // alias for Jump
  Swim = 3,      // ds:0x08ae = 3
  Wand = 4,      // ds:0x08ae = 4
  Hover = 5,     // ds:0x08ae = 5
  Pickaxe = 6,   // ds:0x08ae = 6
  // Extended UI/combat compatibility states:
  JumpFall = 7,
  Attack = 8,
  Hurt = 9,
  Death = 10,
  WallClimb = 11,
};

constexpr std::size_t kComicSpritesPerFacing = 17U;
constexpr std::size_t kAnimationFrameOffsetIdle = 0U;
constexpr std::size_t kAnimationFrameOffsetWalk = 1U;
constexpr std::size_t kAnimationFrameOffsetJump = 4U;
constexpr std::size_t kAnimationFrameOffsetSwim = 5U;
constexpr std::size_t kAnimationFrameOffsetWand = 8U;
constexpr std::size_t kAnimationFrameOffsetHover = 11U;
constexpr std::size_t kAnimationFrameOffsetPickaxe = 14U;
constexpr std::size_t kAnimationFrameOffsetWallClimb = 0U;
constexpr std::size_t kAnimationFrameOffsetAttack = 0U;
constexpr std::size_t kAnimationFrameOffsetHurt = 0U;
constexpr std::size_t kAnimationFrameOffsetDeath = 0U;

inline bool is_animated_state(PlayerAnimationState state) {
  return state == PlayerAnimationState::WalkCycle ||
         state == PlayerAnimationState::Swim ||
         state == PlayerAnimationState::Wand ||
         state == PlayerAnimationState::Hover ||
         state == PlayerAnimationState::Pickaxe;
}

inline std::size_t get_state_frame_offset(PlayerAnimationState state) {
  switch (state) {
  case PlayerAnimationState::WalkCycle:
    return kAnimationFrameOffsetWalk;
  case PlayerAnimationState::WallClimb:
    return kAnimationFrameOffsetWallClimb;
  case PlayerAnimationState::Swim:
    return kAnimationFrameOffsetSwim;
  case PlayerAnimationState::Jump:
  case PlayerAnimationState::JumpFall:
    return kAnimationFrameOffsetJump;
  case PlayerAnimationState::Wand:
    return kAnimationFrameOffsetWand;
  case PlayerAnimationState::Hover:
    return kAnimationFrameOffsetHover;
  case PlayerAnimationState::Pickaxe:
    return kAnimationFrameOffsetPickaxe;
  case PlayerAnimationState::Attack:
    return kAnimationFrameOffsetAttack;
  case PlayerAnimationState::Hurt:
    return kAnimationFrameOffsetHurt;
  case PlayerAnimationState::Death:
    return kAnimationFrameOffsetDeath;
  default:
    return kAnimationFrameOffsetIdle;
  }
}

struct SplashOverlayState {
  std::uint8_t timer = 0; // ds:0x089e
  std::int16_t x = 0;     // ds:0x089f
  std::int16_t y = 0;     // ds:0x08a1

  bool operator==(const SplashOverlayState &) const = default;
};

struct MinecartState {
  std::uint8_t state = 0;    // ds:0x092c (0=inactive, 1=ready, 2=mounted)
  std::int8_t vel_y_dir = 0; // ds:0x092d
  std::int16_t vel_y = 0;    // ds:0x092e
  std::int16_t x = 0;        // ds:0x0930
  std::int16_t y = 0;        // ds:0x0932

  bool operator==(const MinecartState &) const = default;
};

struct CarrierState {
  std::uint8_t state = 0; // ds:0x0924 (0=inactive, 1=ready, 2=mounted)
  std::uint8_t phase = 2; // ds:0x0925 (1=down, 2=flat, 3=up)
  std::int16_t vel_x = 0; // ds:0x0926 (0 or 8)
  std::int16_t x = 0;     // ds:0x0928
  std::int16_t y = 0;     // ds:0x092a

  bool operator==(const CarrierState &) const = default;
};

struct TransientTileEffect {
  std::uint8_t type = 0; // 0=free, 1=wand tile swap, 2=pickaxe sparkle
  std::uint8_t replacement_tile = 0;
  std::uint8_t frame = 0; // increments 0->1->2->3; commits & frees at 3
  std::int16_t x = 0;
  std::int16_t y = 0;

  bool operator==(const TransientTileEffect &) const = default;
};

struct CrystalShatterEffect {
  bool active = false;
  std::uint8_t frame = 0; // 0..6 (7 frames, DOS 1000:401B..406E)
  std::int16_t x = 0;
  std::int16_t y = 0; // item.y - 0x10

  bool operator==(const CrystalShatterEffect &) const = default;
};

struct FinaleCutsceneState {
  bool active = false;
  bool started = false;
  std::uint8_t phase = 0; // 0=curtain (50 frames), 1=under Comic, 2=lift Comic
  std::uint16_t frame = 0;
  std::int16_t beam_y_offset = 0xC0;
  std::int16_t x_jitter = 0;

  bool operator==(const FinaleCutsceneState &) const = default;
};

struct ProjectileImpactSpark {
  std::int16_t x = 0;
  std::int16_t y = 0;

  bool operator==(const ProjectileImpactSpark &) const = default;
};

struct PlayerState {
  std::int16_t x = 0;     // ds:0x06c6
  std::int16_t y = 0;     // ds:0x06c8
  std::int16_t x_vel = 0; // ds:0x0892: horizontal momentum counter (-5..+5)
  std::int16_t y_vel =
      0; // ds:0x0894: vertical velocity in pixels/tick (-15..+23)

  bool is_airborne = false;
  bool is_physics_active = false; // ds:0x0897
  bool is_swimming = false;       // ds:0x089d
  bool is_hover_active = false;   // ds:0x08a6
  bool is_animation_active = false;
  bool is_attack_active = false;
  bool facing_right = true; // ds:0x08ad (1=Right, 2=Left)

  std::uint8_t drop_through_ticks = 0; // ds:0x089a
  bool can_land_on_platform = true;    // ds:0x089b
  bool teleport_on_land = false;       // ds:0x089c
  std::int16_t prev_y_vel = 0;         // ds:0x9620
  bool on_ice = false;                 // ds:0x9628
  std::int8_t last_step_dir = 0;       // ds:0x9629 (-1=left, +1=right)
  std::uint8_t door_cooldown = 0;      // ds:0x962a
  std::uint8_t frame_counter = 0;      // ds:0x962b
  std::uint8_t active_action_mode =
      0; // ds:0x0896 (0=Blaster,1=Wand,2=Jetpack,3=Pickaxe)
  bool wand_action_active = false;    // ds:0x08a3
  bool pickaxe_action_active = false; // ds:0x08a7
  std::uint8_t action_lock_ticks = 0; // ds:0x08a4
  std::uint8_t action_dir = 0;        // ds:0x08a5 (1=Right, 2=Left)

  std::uint8_t animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Idle); // ds:0x08ae
  std::uint8_t animation_frame = 0;                          // ds:0x08af
  std::uint8_t animation_ticks = 0;
  std::uint8_t attack_overlay_ticks = 0;
  std::uint8_t death_timer_ticks = 0;
  bool overlay_active = false;
  std::uint8_t overlay_ticks = 0;
  std::uint8_t overlay_sprite_frame = 0;
  std::uint16_t overlay_required_item_ptr = 0;
  std::uint8_t active_mode_effect = 0;
  std::uint8_t mode_effect_ticks = 0;
  SplashOverlayState splash_overlay{};

  std::uint8_t jump_counter = 0; // ds:0x0898 remaining jump-thrust ticks
  std::uint8_t jump_counter_max =
      5; // ds:0x0899 base max jump capacity (5, +1 with boots)
  std::uint8_t hp = 12;
  std::uint8_t shield_power = 5; // current shield energy (default 5, max 8)
  std::uint8_t firepower = 1;    // ds:0x08ac blast power level (1-5)
  std::uint8_t gems = 0;
  std::uint8_t fuel = 25; // ds:0x0222 jetpack fuel counter
  std::uint8_t lives = 3;
  std::uint16_t score = 0;
  std::uint16_t score_high = 0;
  std::uint8_t invuln_ticks = 0; // damage invulnerability frame countdown
  std::uint8_t damage_recoil_ticks = 0;
  std::uint8_t weapon_cooldown =
      0; // ds:0x08a8 firing rate limiter cooldown timer
  std::uint8_t fireball_meter_counter =
      23; // ds:0x08ea 0..23 fireball meter counter
  std::uint8_t shield_meter_subbars = 12; // ds:0x08eb 0..12 lit shield sub-bars
  std::uint8_t shield_fill_countdown =
      0; // ds:0x08ed 12-tick room-entry/pickup shield fill countdown

  // Inventory and equipment flags (checked via item headers /
  // ds:0x021d..0x021f):
  bool boots_equipped = false;     // Gravity boots (cs:0x0e5c / cs:0x0e64)
  bool lantern_equipped = false;   // Cavern lantern illumination flag
  bool corkscrew_equipped = false; // cs:0x1018 == -1: Corkscrew fireball wave
  bool pinwheel_equipped =
      false; // cs:0x127c == -1: Pinwheel alternating wave phase
  bool wand_equipped = false;    // ds:0x021f Teleportation / action wand unlock
  bool jetpack_equipped = false; // ds:0x021e Jetpack unlock
  bool pickaxe_equipped = false; // ds:0x021d Pickaxe unlock
  std::uint8_t fireball_wave_toggle = 0; // ds:0x9a9c (toggles 0 <-> 4 per shot)
  bool ice_cleats_equipped =
      false; // cs:0x12d0 == -1: disables Stage 9 ice slide
  bool jetpack_infinite_fuel =
      false; // cs:0x14d4 == -1: disables Jetpack fuel drain
  std::uint8_t death_freeze_ticks = 0; // ds:0x08ec (e.g. minecart crash = 0x0A)
  std::uint8_t pickaxe_crystal_count =
      0; // ds:0x0226 special 0xAFEE crystal counter
  bool pedestal_suppress =
      false; // ds:0x0291 Stage 5 Room 3 respawn pedestal suppress
  std::uint8_t key_count = 0; // Door keys collected count
  std::uint16_t key_mask = 0; // Bitmask of specifically held keys (bits 0..10)
  std::uint8_t wand_charges =
      0; // Teleportation wand charges (0 = unlimited; >0 decrements per use)

  bool operator==(const PlayerState &) const = default;
};

struct DispatcherFlags {
  bool level_transition_pending = false;
  bool special_logic1_active = false;
  bool special_logic2_active = false;
  bool timed_overlay_pending = false;
  bool distance_interaction_active = false;
  bool player_special_state_active = false;
  bool tile_hazard_triggered = false;
  bool room_event_triggered = false;

  bool operator==(const DispatcherFlags &) const = default;
};

struct PendingRoomTransition {
  std::uint16_t target_room = 0;
  std::int16_t target_player_x = 0;
  std::optional<std::uint16_t> target_level = std::nullopt;
  std::optional<std::int16_t> target_player_y = std::nullopt;
  bool play_level_start_audio = true;
  bool play_arrival_door_audio = false;
  bool has_source_door_anim = false;
  bool source_door_is_waterfall = false;
  std::int16_t source_door_x = 0;
  std::int16_t source_door_y = 0;
  std::uint8_t source_tile_tl = 0;
  std::uint8_t source_tile_bl = 0;
  std::uint8_t source_tile_tr = 0;
  std::uint8_t source_tile_br = 0;
  bool has_arrival_door_anim = false;
  std::int16_t arrival_door_x = 0;
  std::int16_t arrival_door_y = 0;
  std::uint8_t arrival_tile_tl = 0;
  std::uint8_t arrival_tile_bl = 0;
  std::uint8_t arrival_tile_tr = 0;
  std::uint8_t arrival_tile_br = 0;
  bool stay_in_current_room = false;
  bool has_source_teleport_beam_out = false;
  bool has_arrival_teleport_beam_in = false;
  bool set_facing_right_on_arrival = false;
  bool set_pedestal_suppress_on_arrival = false;

  bool operator==(const PendingRoomTransition &) const = default;
};

struct RoomTransitionState {
  bool active = false;
  bool player_frozen = false;
  bool completed = false;
  std::uint16_t effect_type = 0;
  std::uint16_t frame_index = 0;
  std::uint16_t tick_count = 0;
  std::uint16_t target_room = 0;
  std::int16_t target_player_x = 0;

  bool operator==(const RoomTransitionState &) const = default;
};

enum class DoorAnimationPhase : std::uint8_t {
  None = 0,
  SlidingEnter = 1,
  SlidingExit = 2,
  WaterfallEnter = 3,
  TeleportBeamOut = 4, // 1000:3E98..3F08 (20 frames, 0x97CC at tick 10)
  TeleportBeamIn = 5,  // 1000:3E1F..3E97 (24 frames, 0x9764 at tick 10)
};

struct DoorAnimationState {
  DoorAnimationPhase phase = DoorAnimationPhase::None;
  std::uint8_t tick = 0;
  std::int16_t door_x = 0;
  std::int16_t door_y = 0;
  std::uint8_t tile_tl = 0;
  std::uint8_t tile_bl = 0;
  std::uint8_t tile_tr = 0;
  std::uint8_t tile_br = 0;
  bool set_pedestal_suppress_on_finish = false;

  bool active() const noexcept { return phase != DoorAnimationPhase::None; }
  bool operator==(const DoorAnimationState &) const = default;
};

struct RoomEventAnchorState {
  bool active = false;
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t velocity_x = 0;
  std::int16_t velocity_y = 0;
  std::uint16_t descriptor_ptr = 0;

  bool operator==(const RoomEventAnchorState &) const = default;
};

struct RoomEventScriptState {
  bool loaded = false;
  std::vector<std::uint8_t> raw_script_bytes;
  std::vector<std::uint8_t> raw_trigger_bytes;
  std::vector<std::uint8_t> decoded_script_bytes;

  bool operator==(const RoomEventScriptState &) const = default;
};

struct EgaPaletteState {
  bool loaded = false;
  std::array<std::array<std::uint8_t, 4>, 16> entries{};
  // 18.2 Hz PIT ticks driving the per-level retrace palette script
  // (cs:0x0278, e.g. animated waterfalls on registers 3/5/13).
  std::uint32_t cycle_ticks = 0;

  bool operator==(const EgaPaletteState &) const = default;
};

struct ProgressionState {
  std::uint8_t flags = 0;
  bool gems_collected = false;
  bool firepower_unlocked = false;
  bool lives_available = false;
  std::uint8_t mode_inventory_mask = 0;

  // Inventory collection state confirmed from comic2_data.asm and savegame
  // snapshot:
  bool boots_acquired = false;
  bool lantern_acquired = false;
  bool corkscrew_acquired = false;
  bool wand_acquired = false;
  std::uint8_t keys_collected = 0;

  bool operator==(const ProgressionState &) const = default;
};

struct UiState {
  GameLifecycleState lifecycle_state = GameLifecycleState::Title;
  bool lifecycle_enabled = false;
  MenuState menu_state = MenuState::None;
  std::size_t selected_option_index = 0;
  std::vector<std::string> option_labels;
  std::uint8_t active_mode_mask = 0;
  std::uint8_t inventory_mask = 0;
  std::uint8_t cinematic_frame = 0;
  std::uint8_t music_volume = 4;
  std::uint8_t sfx_volume = 4;
  std::uint8_t display_scale = 1;
  bool modal_active = false;
  std::uint8_t awaited_key = 0;
  std::string modal_prompt;
  std::string pending_event_message;
  std::uint8_t modal_width_cells = 0;
  std::uint8_t modal_height_cells = 0;
  std::vector<std::string> modal_lines;
  bool room_event_consumed = false;
  bool room_event_modal_active = false;
  bool npc_dialog_active =
      false; // DOS [0x921]: in-gameplay NPC/sign/note dialog
  bool modal_confirmed = false;
  bool modal_game_over = false;
  bool game_over = false;
  bool level_complete_modal = false;
  std::uint8_t active_player_slot = 0;
  std::filesystem::path persistence_dir;
  bool player_slot_menu_active = false;
  bool retire_player_mode = false;
  bool editing_player_name = false;
  std::string pending_player_name_input;
  std::size_t save_option_index = 0;
  bool key_rebinding_active = false;
  std::size_t key_rebinding_step = 0;
  DosKeyBindings pending_key_bindings{};
  std::uint16_t startup_demo_tick = 0;
  bool title_music_started = false;
  bool joystick_calibration_active = false;
  std::uint8_t joystick_calibration_step = 0;
  std::uint8_t gameplay_ui_pre_blit_ticks = 0;
  bool gameplay_initial_spawn_pending = false;
  bool gameplay_paused = false;
  bool quit_save_prompt_active = false;
  std::uint16_t quit_earned_medals = 0;
  std::uint16_t quit_medal_delta = 0;
  bool inventory_bar_active = false;    // 1000:46E6 bottom selector active
  std::uint8_t inventory_cursor = 0;    // DS:0x0890 (0..12)
  bool teleporter_panel_active = false; // 1000:6668 Stage 5 R3 6-zone panel
};

struct RuntimeState {
  std::uint16_t current_level = 0;
  std::uint16_t current_room = 0;
  const LevelRuntimeData *level_data = nullptr;
  FrdataRoomEntry room_entry{};
  std::filesystem::path assets_root;
  std::optional<PendingRoomTransition> pending_room_transition;

  RoomTileGrid room_grid;
  std::array<std::uint16_t, 2> tile_hazard_bounds{0, 0};
  // Solid wall/ceiling threshold (ds:0x0292) from the tileset header word 0.
  std::uint16_t tile_ceiling_threshold{0};
  // Signed water tile threshold (ds:0x0296) from tileset header word 2 (-1 = no
  // water).
  std::int16_t tile_water_threshold = -1;
  bool has_loaded_tile_thresholds = false;
  MinecartState minecart{}; // ds:0x092c..0x0933
  CarrierState carrier{};   // ds:0x0924..0x092b
  std::array<TransientTileEffect, 6>
      transient_tile_effects{};                  // ds:0x08b2..0x08e7
  std::vector<std::uint16_t> unlocked_door_ptrs; // unlocked door lock records
  std::vector<Ega4PlaneImage> level_tileset;
  std::vector<MaskedSpriteRecord> level_sprites;
  std::vector<std::uint16_t> level_sprite_offsets;
  std::vector<std::uint8_t> level_script_bytes;
  std::vector<std::uint8_t> room_resource_bytes;
  std::vector<std::uint8_t> level_metadata_bytes;
  FrpakCatalog frpak_catalog;
  std::vector<std::uint8_t> sprite_resource_bytes;
  std::vector<FrpakDecodedRecordCacheEntry> frpak_decode_cache;
  std::optional<Ega4PlaneImage> bezel_frame;
  std::optional<Ega4PlaneImage> title_screen;
  std::vector<Ega4PlaneImage> intro_screens;
  std::optional<Ega4PlaneImage> victory_screen;
  std::optional<Ega4PlaneImage> menu_panel;
  std::vector<MaskedSpriteRecord> menu_buttons;
  std::optional<Ega4PlaneImage> starfield_screen;
  std::optional<Ega4PlaneImage> credits_overlay;
  std::optional<Ega4PlaneImage> config_prompt_overlay;
  std::vector<MaskedSpriteRecord> demo_ship_sprites;
  std::vector<MaskedSpriteRecord> demo_flash_sprites;
  std::vector<Ega4PlaneImage> demo_overlay_images;
  std::vector<MaskedSpriteRecord> demo_beam_sprites;
  std::vector<MaskedSpriteRecord> demo_walk_sprites;

  PlayerState player;
  InputState input;
  DispatcherFlags flags;
  ProgressionState progression;
  UiState ui;
  bool is_dark_room =
      false; // Cavern darkness flag; requires lantern_equipped to illuminate
  std::int16_t room_entrance_x = 64;
  std::int16_t room_entrance_y = 96;
  std::optional<std::pair<std::int16_t, std::int16_t>> warp_beacon;
  bool level_complete = false;
  std::uint8_t level_completion_gems_required = 0;
  std::int32_t camera_x = 0;
  std::int32_t camera_y = 0;
  EgaPaletteState palette;
  RoomTransitionState transition_state;
  DoorAnimationState door_animation{};
  RoomEventAnchorState room_event_anchor;
  RoomEventScriptState room_event_script;
  std::uint8_t story_script_progress = 0;
  std::uint16_t script_dialog_step = 0;
  std::uint16_t last_interacted_descriptor = 0;
  std::uint16_t triggered_event_descriptor = 0;

  std::vector<MappedObject12> mapped_objects;
  std::vector<ActiveEntity8> active_entities;
  std::vector<RuntimeEntitySlot32> runtime_slots;
  std::vector<RoomMonsterDescriptor> room_monsters; // List C (ds:0x06F8)
  std::array<CollectibleItem12, 250> world_items{}; // CS:0x0AF0..0x16A7
  std::vector<ActiveRoomCollectible> room_items;    // DS:0x0700 (max 50)
  std::array<std::int16_t, 13> inventory_slots{};   // DS:0x0239 (-1 = empty)
  bool clock_placed = false;                        // DS:0x0221
  std::uint8_t dropped_item_timer = 0;              // DS:0x08A8 (20 ticks)
  std::int16_t dropped_item_x = 0;                  // DS:0x08A9
  std::uint16_t dropped_item_room_slot = 0xFFFFU;   // DS:0x08AB
  CrystalShatterEffect crystal_shatter_effect{};    // 1000:401B 7-frame FX
  FinaleCutsceneState finale_cutscene{};            // 1000:409C..4205 finale
  std::uint8_t screen_shake_ticks = 0;              // DS:0x093B (0x14 shatter)
  std::uint16_t selected_teleporter_world =
      1U; // DS:0x021A (0..5, default 1=MAGIC)
  std::array<std::uint8_t, 15> stage_boss_alive = {
      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}; // ds:0x0229..0x0237
  std::uint8_t current_room_boss_alive = 1;         // ds:0x9A23
  std::uint8_t boss_hp = 0;                         // ds:0x9A22
  std::uint8_t active_monster_count = 0;            // ds:0x9A24
  EntityActivationState activation_state;
  std::uint16_t activation_toggle = 1;

  std::vector<ProjectileState> projectiles;
  std::vector<ProjectileImpactSpark> projectile_impact_sparks;
  AudioDispatchState audio;
  CheatState cheats;

  // Authentic entity physics & combat fields
  const RoomTileGrid *grid = nullptr;
  std::int16_t comic_x = 0;
  std::int16_t comic_y = 0;
  std::uint8_t comic_hp = 12;
  std::uint8_t comic_shield = 5;
  std::uint8_t comic_invulnerability_ticks = 0;
  std::int16_t threshold_up = -1;
  std::int16_t threshold_down = -1;
  std::int16_t threshold_range = -1;

  std::array<EnemyProjectileSlot, 8> enemy_projectiles{};
  bool boss_victory = false;

  DosKeyBindings key_bindings{};
  DosConfig dos_config{};
  std::vector<std::uint8_t> savegame_mapped_objects_raw;
  std::vector<std::uint8_t> savegame_tail_bytes;
  std::vector<std::uint8_t> saved_snapshot_bytes;
};

RuntimeState make_default_runtime_state();

// Enforce the DOS 8-pixel horizontal grid invariant assumed by player width
// straddle tests (1000:25ec `test word [0x6c6], 0x8`, 1000:3004 `test CX,
// 0x0c`), mirroring the ROM's floor-mask idiom (`and AX, 0xfff0` at
// 1000:2f12/2f21 for 16-px vertical tile alignment). Floor-snaps (never rounds
// up) and clamps to non-negative (and to [0, room_w - 16] when a valid
// room_grid is supplied) so copying an external coordinate onto player.x never
// breaks 8-px alignment or pushes the 16-px hitbox into right-hand geometry.
inline std::int16_t
align_player_x_to_grid(std::int32_t raw_x,
                       const RoomTileGrid *room_grid = nullptr) {
  std::int32_t clamped = raw_x;
  if (room_grid != nullptr && room_grid->tile_w > 0U) {
    const std::int32_t max_x = std::max<std::int32_t>(
        0, static_cast<std::int32_t>(room_grid->tile_w) * 16 - 16);
    if (clamped > max_x) {
      clamped = max_x;
    }
  }
  if (clamped <= 0) {
    return 0;
  }
  clamped = std::min<std::int32_t>(
      clamped,
      static_cast<std::int32_t>(std::numeric_limits<std::int16_t>::max()));
  return static_cast<std::int16_t>(clamped & ~static_cast<std::int32_t>(7));
}

} // namespace comic2
