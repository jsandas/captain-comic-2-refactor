#include "comic2/player_controller.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>

#include "comic2/audio.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/level_data.hpp"
#include "comic2/renderer.hpp"
#include "comic2/ui.hpp"

namespace comic2 {

namespace {

struct PickaxeTransformRule {
  std::uint16_t src_desc;
  std::uint16_t dst_desc;
  std::uint16_t dst_flags;
};

// Authentic 11-entry Pickaxe object transformation table from unpacked.exe
// (DS:0x0944..0x0987, used at 1000:3519).
constexpr std::array<PickaxeTransformRule, 11> kPickaxeTransformTable = {{
    {0x9D5EU, 0xA28EU, 0x0009U},
    {0x9CB8U, 0x9C12U, 0x0004U},
    {0xA142U, 0xB094U, 0x0080U},
    {0xADFCU, 0xAFEEU, 0x0080U},
    {0xAEA2U, 0x9D5EU, 0x0006U},
    {0xAF48U, 0x9D5EU, 0x0006U},
    {0xB286U, 0xB1E0U, 0x0080U},
    {0xA1E8U, 0x9CB8U, 0x0005U},
    {0xAA18U, 0x9E04U, 0x0007U},
    {0xB5C4U, 0xB66AU, 0x0080U},
    {0xB85CU, 0xAFEEU, 0x0080U},
}};

bool has_valid_room_grid(const RoomTileGrid &grid) {
  return grid.tile_w > 0 && grid.tile_h > 0 &&
         grid.row_pointers.size() >= grid.tile_h;
}

std::int32_t viewport_width_px(const RuntimeState &state) {
  return state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
}

std::int32_t viewport_height_px(const RuntimeState &state) {
  return state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
}

void scroll_camera_x_if_valid(RuntimeState &state, bool moving_right,
                              bool swimming) {
  if (!has_valid_room_grid(state.room_grid)) {
    return;
  }
  camera_scroll_x_deadzone(state, viewport_width_px(state),
                           static_cast<std::int32_t>(state.room_grid.tile_w) *
                               16,
                           moving_right, swimming);
}

void scroll_camera_y_if_valid(RuntimeState &state) {
  if (!has_valid_room_grid(state.room_grid)) {
    return;
  }
  camera_scroll_y_deadzone(state, viewport_height_px(state),
                           static_cast<std::int32_t>(state.room_grid.tile_h) *
                               16);
}

void step_horizontal_momentum(RuntimeState &state,
                              const PlayerMotionConfig &effective_motion,
                              const TileCollisionConfig &collision,
                              bool swimming) {
  if (effective_motion.accumulate_air_drift) {
    if (state.input.left_pressed) {
      state.player.facing_right = false;
      state.player.x_vel = static_cast<std::int16_t>(std::max<std::int32_t>(
          state.player.x_vel - effective_motion.air_drift_step,
          -effective_motion.max_air_drift));
    }
    if (state.input.right_pressed) {
      state.player.facing_right = true;
      state.player.x_vel = static_cast<std::int16_t>(std::min<std::int32_t>(
          state.player.x_vel + effective_motion.air_drift_step,
          effective_motion.max_air_drift));
    }
    if (state.player.x_vel < 0) {
      ++state.player.x_vel;
      if (swimming) {
        move_left_step_swimming(state, effective_motion, collision);
      } else {
        move_left_step_grounded(state, effective_motion, collision);
      }
    } else if (state.player.x_vel > 0) {
      --state.player.x_vel;
      if (swimming) {
        move_right_step_swimming(state, effective_motion, collision);
      } else {
        move_right_step_grounded(state, effective_motion, collision);
      }
    }
    return;
  }

  const std::int16_t clamped_step =
      (effective_motion.max_air_drift > 0)
          ? std::min(effective_motion.air_drift_step,
                     effective_motion.max_air_drift)
          : effective_motion.air_drift_step;
  if (state.input.left_pressed && !state.input.right_pressed) {
    state.player.facing_right = false;
    state.player.x = static_cast<std::int16_t>(state.player.x - clamped_step);
    state.player.x_vel = static_cast<std::int16_t>(-clamped_step);
  } else if (state.input.right_pressed && !state.input.left_pressed) {
    state.player.facing_right = true;
    state.player.x = static_cast<std::int16_t>(state.player.x + clamped_step);
    state.player.x_vel = clamped_step;
  } else {
    state.player.x_vel = 0;
  }
}

bool player_owns_action_mode(const PlayerState &player, std::uint8_t mode) {
  switch (mode) {
  case kActionModeBlaster:
    return true;
  case kActionModePickaxe:
    return player.pickaxe_equipped;
  case kActionModeJetpack:
    return player.jetpack_equipped;
  case kActionModeWand:
    return player.wand_equipped;
  default:
    return false;
  }
}

void run_airborne_physics_body(RuntimeState &state,
                               const PlayerMotionConfig &effective_motion,
                               const TileCollisionConfig &collision) {
  // 1. Variable-height accumulative jump thrust (1000:2a10..2a31).
  if (state.player.jump_counter > 0U) {
    --state.player.jump_counter;
    if (state.player.jump_counter > 0U) {
      if (state.input.jump_pressed) {
        state.player.y_vel = static_cast<std::int16_t>(
            state.player.y_vel + effective_motion.jump_impulse);
      } else if (effective_motion.truncate_jump_on_release) {
        state.player.jump_counter = 0U;
      }
    }
  }

  // 2. Vertical integration & gravity (1000:2a31..2a53).
  state.player.prev_y_vel = state.player.y_vel;
  std::int32_t next_y =
      static_cast<std::int32_t>(state.player.y) + state.player.y_vel;
  if (next_y < 0) {
    next_y = 0;
  }
  state.player.y = static_cast<std::int16_t>(next_y);
  state.player.y_vel = static_cast<std::int16_t>(std::min<std::int32_t>(
      static_cast<std::int32_t>(state.player.prev_y_vel) +
          effective_motion.gravity_per_tick,
      effective_motion.max_fall_speed));

  // 3. Horizontal air momentum & 8-px stepping (1000:2a54..2a9e).
  step_horizontal_momentum(state, effective_motion, collision,
                           /*swimming=*/false);

  // 4. Ceiling collision when post-gravity y_vel <= 0 (1000:2a9e..2ad2).
  bool hit_ceiling = false;
  if (state.player.y_vel <= 0 && has_valid_room_grid(state.room_grid)) {
    const FloorCollisionResult ceil_res = check_floor_collision(
        state, state.player.x, state.player.y,
        effective_wall_threshold(state, collision), /*trigger_arm=*/2U);
    if (ceil_res.hit) {
      state.player.y_vel = 0;
      state.player.y =
          static_cast<std::int16_t>((state.player.y & 0xFFF0) + 10);
      hit_ceiling = true;
    }
  }

  // 5. Falling / landing & anti-tunneling (1000:2ad2..2b8d).
  bool landed = false;
  if (!hit_ceiling && state.player.prev_y_vel > 0) {
    // 5a. Stage 2 carrier catch (1000:2ad9..2ae5).
    if (state.carrier.state == 1U && check_stage2_carrier_catch(state)) {
      scroll_camera_y_if_valid(state);
      return;
    }

    if (has_valid_room_grid(state.room_grid)) {
      std::int16_t land_threshold = effective_floor_threshold(state, collision);
      if (state.player.drop_through_ticks > 0U) {
        --state.player.drop_through_ticks;
        land_threshold = effective_wall_threshold(state, collision);
      }

      const FloorCollisionResult primary = check_floor_collision(
          state, state.player.x, static_cast<std::int16_t>(state.player.y + 32),
          land_threshold,
          /*trigger_arm=*/1U);
      if (primary.hit) {
        if (state.player.can_land_on_platform) {
          state.player.y = static_cast<std::int16_t>(state.player.y & 0xFFF0);
          state.player.y_vel = 0;
          state.player.is_airborne = false;
          state.player.is_physics_active = false;
          landed = true;
        }
      } else {
        if (is_water_tile(primary.last_tile_id, state, collision)) {
          handle_water_entry(state, collision);
          return;
        }
        state.player.can_land_on_platform = true;
      }

      if (!landed) {
        const FloorCollisionResult secondary = check_floor_collision(
            state, state.player.x,
            static_cast<std::int16_t>(state.player.y + 40), land_threshold,
            /*trigger_arm=*/1U);
        if (secondary.hit) {
          state.player.y =
              static_cast<std::int16_t>((state.player.y + 8) & 0xFFF0);
          state.player.y_vel = 0;
          state.player.is_airborne = false;
          state.player.is_physics_active = false;
          landed = true;
        }
      }
    }
  } else if ((hit_ceiling || state.player.prev_y_vel <= 0) &&
             has_valid_room_grid(state.room_grid)) {
    // 6. Rising / apex one-way platform latch (loc_2b4c, 1000:2b4c..2b6b).
    const FloorCollisionResult apex_res = check_floor_collision(
        state, state.player.x, static_cast<std::int16_t>(state.player.y + 32),
        effective_floor_threshold(state, collision), /*trigger_arm=*/0U);
    state.player.can_land_on_platform = !apex_res.hit;
  }

  // 7. Finalize airborne frame (1000:2b6b..2b8d).
  if (!landed) {
    state.player.is_airborne = true;
    state.player.is_physics_active = true;
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Jump);
  }
  scroll_camera_y_if_valid(state);
}

struct TimedOverlayTickGuard {
  RuntimeState &state;
  ~TimedOverlayTickGuard() { step_timed_overlay_countdown(state); }
};

void trigger_mode2_blocked_hint(RuntimeState &state) {
  if (state.player.is_swimming ||
      state.player.active_action_mode != kActionModeJetpack) {
    return;
  }
  const bool no_fuel = (state.player.fuel == 0U);
  const bool stage14 = (state.current_level == 14U);
  if (!no_fuel && !stage14) {
    return;
  }
  if (!state.input.up_pressed && !state.input.fire_pressed) {
    return;
  }
  start_timed_overlay_sprite(state, no_fuel ? 1U : 2U,
                             no_fuel ? kEmptyFuelHintPtr : kProhibitedLockPtr);
  state.input.up_pressed = false;
}

void run_epilogue_after_movement(RuntimeState &state,
                                 const PlayerMotionConfig &motion,
                                 const TileCollisionConfig &collision) {
  if (state.carrier.state != 0U) {
    update_stage2_carrier(state, collision);
  }
  replenish_jump_counter_epilogue(state, motion);
  update_transient_tile_effects(state);
}

void run_stage9_ice_check(RuntimeState &state,
                          const PlayerMotionConfig &effective_motion,
                          const TileCollisionConfig &collision) {
  if (state.player.is_airborne) {
    return;
  }
  state.player.on_ice = false;
  if (state.current_level != 9U || state.player.ice_cleats_equipped ||
      !has_valid_room_grid(state.room_grid)) {
    return;
  }

  const std::int16_t foot_y = static_cast<std::int16_t>(state.player.y + 32);
  const std::int16_t t0 =
      get_tile_or_open_at_pixels(state.room_grid, state.player.x, foot_y);
  bool on_ice = (t0 >= 0x1C && t0 <= 0x1E);
  if (!on_ice && (state.player.x & 8) != 0) {
    const std::int16_t t1 = get_tile_or_open_at_pixels(
        state.room_grid, static_cast<std::int16_t>(state.player.x + 16),
        foot_y);
    on_ice = (t1 >= 0x1C && t1 <= 0x1E);
  }
  if (!on_ice) {
    return;
  }

  state.player.on_ice = true;
  const std::uint8_t saved_anim_state = state.player.animation_state;
  if (state.player.last_step_dir < 0) {
    move_left_step_grounded(state, effective_motion, collision);
  } else {
    move_right_step_grounded(state, effective_motion, collision);
  }
  state.player.animation_state = saved_anim_state;
}

void apply_noclip_movement_tick(RuntimeState &state,
                                const PlayerMotionConfig &motion) {
  auto &player = state.player;
  const std::int16_t step = motion.walk_step > 0 ? motion.walk_step : 8;
  std::int32_t cand_x = player.x;
  std::int32_t cand_y = player.y;

  if (state.input.left_pressed && !state.input.right_pressed) {
    player.facing_right = false;
    cand_x -= step;
  } else if (state.input.right_pressed && !state.input.left_pressed) {
    player.facing_right = true;
    cand_x += step;
  }
  if (state.input.up_pressed || state.input.jump_pressed) {
    cand_y -= step;
  }
  if (state.input.down_pressed) {
    cand_y += step;
  }

  const bool valid_grid = has_valid_room_grid(state.room_grid);
  player.x =
      align_player_x_to_grid(cand_x, valid_grid ? &state.room_grid : nullptr);
  const std::int32_t max_y =
      valid_grid
          ? std::max<std::int32_t>(
                0, static_cast<std::int32_t>(state.room_grid.tile_h) * 16 - 32)
          : std::numeric_limits<std::int16_t>::max();
  player.y =
      static_cast<std::int16_t>(std::clamp<std::int32_t>(cand_y, 0, max_y));
  player.x_vel = 0;
  player.y_vel = 0;
  player.is_airborne = false;
  player.is_physics_active = false;
  player.is_swimming = false;
  player.is_hover_active = false;
  state.comic_x = player.x;
  state.comic_y = player.y;

  if (valid_grid) {
    const std::int32_t room_w =
        static_cast<std::int32_t>(state.room_grid.tile_w) * 16;
    const std::int32_t room_h =
        static_cast<std::int32_t>(state.room_grid.tile_h) * 16;
    camera_update_x_follow_comic_clamped(state, viewport_width_px(state),
                                         room_w);
    camera_update_y_follow_comic_clamped(state, viewport_height_px(state),
                                         room_h);
  }
  replenish_jump_counter_epilogue(state, motion);
}

} // namespace

void run_player_frame_prologue(RuntimeState &state) {
  auto &player = state.player;
  ++player.frame_counter;

  // Cycle authentic anim_frame 1 -> 2 -> 3 -> 1 every tick (1000:2359).
  player.animation_frame =
      (player.animation_frame >= 3U || player.animation_frame == 0U)
          ? 1U
          : static_cast<std::uint8_t>(player.animation_frame + 1U);

  if (player.hp == 0) {
    player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Death);
  } else if (player.damage_recoil_ticks > 0) {
    player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Hurt);
  } else {
    player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  }

  if (player.door_cooldown > 0U) {
    --player.door_cooldown;
  }
  if (player.splash_overlay.timer > 0U) {
    --player.splash_overlay.timer;
  }
}

void start_timed_overlay_sprite(RuntimeState &state, std::uint8_t sprite_frame,
                                std::uint16_t required_item_ptr) {
  auto &player = state.player;
  // Match DOS ent_destroy (1000:3610..3629): refuse to start, replace, or
  // replay sound while [0x91e] != 0.
  if (player.overlay_ticks != 0U) {
    return;
  }
  player.overlay_active = true;
  player.overlay_ticks = 8U;
  player.overlay_sprite_frame = sprite_frame;
  player.overlay_required_item_ptr = required_item_ptr;
  queue_audio_event(state, AudioEvent::TimedOverlayStart);
}

void step_timed_overlay_countdown(RuntimeState &state) {
  auto &player = state.player;
  // Match DOS 1000:2953..2965: decrement [0x91e] after gameplay (before
  // render) on every non-modal frame.
  if (player.overlay_ticks == 0U || state.ui.modal_active) {
    return;
  }
  --player.overlay_ticks;
  if (player.overlay_ticks == 0U) {
    player.overlay_active = false;
    player.overlay_required_item_ptr = 0U;
  }
}

void replenish_jump_counter_epilogue(RuntimeState &state,
                                     const PlayerMotionConfig &motion) {
  if (!state.player.is_airborne && !state.input.jump_pressed) {
    const std::uint8_t capacity =
        get_effective_motion_config(state, motion).default_jump_ticks;
    state.player.jump_counter = capacity;
    state.player.jump_counter_max = capacity;
  }
}

bool move_left_step_grounded(RuntimeState &state,
                             const PlayerMotionConfig &motion,
                             const TileCollisionConfig &collision) {
  state.player.last_step_dir = -1;
  if (has_valid_room_grid(state.room_grid) && state.player.x <= 0) {
    state.player.x_vel = 0;
    return false;
  }

  const std::int16_t cand_x =
      static_cast<std::int16_t>(state.player.x - motion.walk_step);
  if (!tile_check_horizontal_step_clear(state, cand_x, collision)) {
    state.player.x_vel = 0;
    return false;
  }

  state.player.x = cand_x;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::WalkCycle);
  scroll_camera_x_if_valid(state, /*moving_right=*/false, /*swimming=*/false);
  return true;
}

bool move_right_step_grounded(RuntimeState &state,
                              const PlayerMotionConfig &motion,
                              const TileCollisionConfig &collision) {
  state.player.last_step_dir = 1;
  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t room_w_px =
        static_cast<std::int16_t>(state.room_grid.tile_w * 16);
    if (state.player.x + 16 >= room_w_px) {
      state.player.x_vel = 0;
      return false;
    }
  }

  const std::int16_t cand_x =
      static_cast<std::int16_t>(state.player.x + motion.walk_step);
  const std::int16_t right_edge_x = static_cast<std::int16_t>(cand_x + 15);
  if (!tile_check_horizontal_step_clear(state, right_edge_x, collision)) {
    state.player.x_vel = 0;
    return false;
  }

  state.player.x = cand_x;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::WalkCycle);
  scroll_camera_x_if_valid(state, /*moving_right=*/true, /*swimming=*/false);
  return true;
}

bool move_player_left(RuntimeState &state, const PlayerMotionConfig &motion,
                      const TileCollisionConfig &collision) {
  if (state.player.facing_right) {
    state.player.facing_right = false;
    return false;
  }
  if (state.player.on_ice) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::WalkCycle);
    return false;
  }
  return move_left_step_grounded(state, motion, collision);
}

bool move_player_right(RuntimeState &state, const PlayerMotionConfig &motion,
                       const TileCollisionConfig &collision) {
  if (!state.player.facing_right) {
    state.player.facing_right = true;
    return false;
  }
  if (state.player.on_ice) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::WalkCycle);
    return false;
  }
  return move_right_step_grounded(state, motion, collision);
}

PlayerMotionConfig
get_effective_motion_config(const RuntimeState &state,
                            const PlayerMotionConfig &motion) {
  PlayerMotionConfig effective_motion = motion;

  // Authentic Gravity Boots behavior (1000:269b): adds +1 jump tick only,
  // preserving jump_impulse == -7.
  if (state.player.boots_equipped) {
    effective_motion.default_jump_ticks =
        static_cast<std::uint8_t>(effective_motion.default_jump_ticks + 1);
  }

  return effective_motion;
}

bool player_check_jump_tile_collision(const RuntimeState &state,
                                      std::int16_t test_x, std::int16_t test_y,
                                      const TileCollisionConfig &collision,
                                      const PlayerMotionConfig &motion) {
  if (state.cheats.debug_enabled && state.cheats.noclip) {
    return false;
  }
  const std::int16_t probe_y =
      static_cast<std::int16_t>(test_y + motion.feet_probe_offset_y);
  const std::int16_t tile_id =
      get_tile_or_open_at_pixels(state.room_grid, test_x, probe_y);
  return is_solid_wall_tile(tile_id, state, collision);
}

void handle_water_entry(RuntimeState &state,
                        const TileCollisionConfig &collision) {
  auto &player = state.player;
  queue_audio_event(state, AudioEvent::WaterSplashIn);

  // Transform 16x32 hitbox into 32x16 horizontal swimming body (1000:2dd0).
  player.y = static_cast<std::int16_t>(player.y + 16);
  player.x = static_cast<std::int16_t>(
      std::max<std::int32_t>(0, static_cast<std::int32_t>(player.x) - 8));

  player.splash_overlay.y = static_cast<std::int16_t>(player.y - 20);
  player.splash_overlay.x = static_cast<std::int16_t>(
      std::max<std::int32_t>(0, static_cast<std::int32_t>(player.x) - 4));
  player.splash_overlay.timer = 2U;

  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t floor_thresh =
        effective_floor_threshold(state, collision);
    if (get_tile_or_open_at_pixels(state.room_grid, player.x, player.y) <=
        floor_thresh) {
      player.x = static_cast<std::int16_t>(player.x + 8);
    }
    if (get_tile_or_open_at_pixels(state.room_grid,
                                   static_cast<std::int16_t>(player.x + 31),
                                   player.y) <= floor_thresh) {
      player.x = static_cast<std::int16_t>(player.x - 8);
    }
  }

  player.is_physics_active = false;
  player.is_airborne = false;
  player.is_hover_active = false;
  player.is_swimming = true;
  player.active_action_mode = kActionModeBlaster;
  state.ui.active_mode_mask = 0x01U;
  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Swim);
  scroll_camera_y_if_valid(state);
}

void handle_water_exit(RuntimeState &state, bool with_jump) {
  auto &player = state.player;
  queue_audio_event(state, AudioEvent::WaterSplashOut);

  // Restore 16x32 upright hitbox from 32x16 swimming body (1000:2e59 / 2ea0).
  player.y = static_cast<std::int16_t>(player.y - 16);
  player.x = static_cast<std::int16_t>(player.x + 8);

  player.splash_overlay.y = static_cast<std::int16_t>(player.y - 6);
  player.splash_overlay.x = static_cast<std::int16_t>(
      std::max<std::int32_t>(0, static_cast<std::int32_t>(player.x) - 12));
  player.splash_overlay.timer = 2U;

  player.jump_counter = with_jump ? player.jump_counter_max : 0U;
  player.is_swimming = false;
  player.is_physics_active = true;
  player.is_airborne = true;
  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Jump);
  scroll_camera_y_if_valid(state);
}

bool move_left_step_swimming(RuntimeState &state,
                             const PlayerMotionConfig &motion,
                             const TileCollisionConfig &collision) {
  state.player.last_step_dir = -1;
  if (has_valid_room_grid(state.room_grid) && state.player.x <= 0) {
    state.player.x_vel = 0;
    return false;
  }

  const std::int16_t cand_x =
      static_cast<std::int16_t>(state.player.x - motion.walk_step);
  if (!check_swim_side_clear(state, cand_x, state.player.y, collision)) {
    state.player.x_vel = 0;
    return false;
  }

  state.player.x = cand_x;
  scroll_camera_x_if_valid(state, /*moving_right=*/false, /*swimming=*/true);
  return true;
}

bool move_right_step_swimming(RuntimeState &state,
                              const PlayerMotionConfig &motion,
                              const TileCollisionConfig &collision) {
  state.player.last_step_dir = 1;
  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t room_w_px =
        static_cast<std::int16_t>(state.room_grid.tile_w * 16);
    if (state.player.x + 32 >= room_w_px) {
      state.player.x_vel = 0;
      return false;
    }
  }

  const std::int16_t cand_x =
      static_cast<std::int16_t>(state.player.x + motion.walk_step);
  const std::int16_t right_edge_x = static_cast<std::int16_t>(cand_x + 31);
  if (!check_swim_side_clear(state, right_edge_x, state.player.y, collision)) {
    state.player.x_vel = 0;
    return false;
  }

  state.player.x = cand_x;
  scroll_camera_x_if_valid(state, /*moving_right=*/true, /*swimming=*/true);
  return true;
}

void handle_swimming_movement(RuntimeState &state,
                              const PlayerMotionConfig &motion,
                              const TileCollisionConfig &collision) {
  auto &player = state.player;

  // 1. Vertical buoyancy & swim-up (1000:2edc..2f43).
  std::int32_t target_y = static_cast<std::int32_t>(player.y) + player.y_vel -
                          (state.input.up_pressed ? 2 : 0);
  if (target_y < 0) {
    target_y = 0;
  }
  const std::int16_t cand_y = static_cast<std::int16_t>(target_y);

  if (player.y_vel > 0) {
    if (!check_swim_vertical_clear(state, player.x,
                                   static_cast<std::int16_t>(cand_y + 15),
                                   collision)) {
      player.y = static_cast<std::int16_t>(cand_y & 0xFFF0);
    } else {
      player.y = cand_y;
    }
  } else if (player.y_vel < 0) {
    if (!check_swim_vertical_clear(state, player.x, cand_y, collision)) {
      player.y = static_cast<std::int16_t>((cand_y & 0xFFF0) + 16);
    } else {
      player.y = cand_y;
    }
  } else {
    player.y = cand_y;
  }

  // Natural buoyancy acceleration: -5/tick capped at -4 (1000:2f31..2f43).
  player.y_vel = static_cast<std::int16_t>(
      std::max<std::int32_t>(static_cast<std::int32_t>(player.y_vel) - 5, -4));

  // 2. Horizontal 32-px swimming momentum (1000:2f44..2f8d).
  step_horizontal_momentum(state, motion, collision, /*swimming=*/true);

  // 3. Dive input (1000:2f8e..2fa8).
  if (state.input.down_pressed) {
    player.y_vel = static_cast<std::int16_t>(
        std::min<std::int32_t>(static_cast<std::int32_t>(player.y_vel) + 7, 4));
  }

  // 4. Surface float & water exit checks (1000:2fa9..2feb).
  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t water_top = effective_water_threshold(state);
    const std::int16_t top_tile = get_tile_or_open_at_pixels(
        state.room_grid, static_cast<std::int16_t>(player.x + 16), player.y);
    if (top_tile > water_top) {
      player.y = static_cast<std::int16_t>((player.y & 0xFFF0) + 12);
      if (state.input.jump_pressed) {
        handle_water_exit(state, /*with_jump=*/true);
        return;
      }
    }

    const std::int16_t mid_tile = get_tile_or_open_at_pixels(
        state.room_grid, static_cast<std::int16_t>(player.x + 16),
        static_cast<std::int16_t>(player.y + 8));
    if (mid_tile > water_top) {
      handle_water_exit(state, /*with_jump=*/false);
      return;
    }
  }

  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Swim);
  scroll_camera_y_if_valid(state);
}

bool cycle_player_action_mode(RuntimeState &state, std::int8_t delta) {
  auto &player = state.player;
  if (delta == 0 || player.is_swimming || state.carrier.state == 2U ||
      state.minecart.state == 2U) {
    return false;
  }

  // Linear scan across modes 0..3 without wrapping (1000:329a..32cb).
  for (int next = static_cast<int>(player.active_action_mode) + delta;
       next >= 0 && next < 4; next += delta) {
    const std::uint8_t candidate = static_cast<std::uint8_t>(next);
    if (!player_owns_action_mode(player, candidate)) {
      continue;
    }

    player.wand_action_active = false;
    player.active_action_mode = candidate;
    state.ui.active_mode_mask = static_cast<std::uint8_t>(1U << candidate);

    if (candidate == kActionModeJetpack) {
      if (player.fuel != 0U && state.current_level != 14U) {
        player.is_physics_active = false;
        player.is_airborne = false;
        player.is_hover_active = true;
      }
    } else if (player.is_hover_active) {
      player.is_hover_active = false;
      player.is_physics_active = true;
      player.is_airborne = true;
      player.jump_counter = 0U;
    }
    return true;
  }

  return false;
}

void handle_jetpack_hover_mode(RuntimeState &state,
                               const PlayerMotionConfig &motion,
                               const TileCollisionConfig &collision) {
  auto &player = state.player;
  if (state.current_level == 14U || player.fuel == 0U) {
    player.is_hover_active = false;
    player.is_physics_active = true;
    player.is_airborne = true;
    player.jump_counter = 0U;
    run_airborne_physics_body(state, motion, collision);
    return;
  }

  // Drain packed-BCD fuel every 4th frame unless infinite-fuel flag is set.
  if ((player.frame_counter & 3U) == 0U && !player.jetpack_infinite_fuel) {
    player.fuel =
        decode_fuel_bcd(decrement_fuel_bcd(encode_fuel_bcd(player.fuel)));
  }

  // Thrust on Fire or Up: -2/tick capped at -12 (1000:3341..3363).
  if (state.input.fire_pressed || state.input.up_pressed) {
    player.y_vel = static_cast<std::int16_t>(std::max<std::int32_t>(
        static_cast<std::int32_t>(player.y_vel) - 2, -12));
  }

  // Vertical integration & gentle gravity +1/tick capped at +8
  // (1000:3363..3387).
  std::int16_t prev = player.y_vel;
  std::int32_t next_y = static_cast<std::int32_t>(player.y) + prev;
  if (next_y < 0) {
    next_y = 0;
    prev = 0;
  }
  player.y = static_cast<std::int16_t>(next_y);
  player.prev_y_vel = prev;
  player.y_vel = static_cast<std::int16_t>(
      std::min<std::int32_t>(static_cast<std::int32_t>(prev) + 1, 8));

  // Horizontal momentum (1000:3388..33d2).
  step_horizontal_momentum(state, motion, collision, /*swimming=*/false);

  // Ceiling collision when post-gravity y_vel <= 0 (1000:33d2..3405).
  bool hit_ceiling = false;
  if (player.y_vel <= 0 && has_valid_room_grid(state.room_grid)) {
    const FloorCollisionResult ceil_res = check_floor_collision(
        state, player.x, player.y, effective_wall_threshold(state, collision),
        /*trigger_arm=*/2U);
    if (ceil_res.hit) {
      player.y_vel = 0;
      player.y = static_cast<std::int16_t>((player.y & 0xFFF0) + 10);
      hit_ceiling = true;
    }
  }

  // Floor / water / room-bottom landing when prev_y_vel > 0 (1000:3405..3460).
  if (!hit_ceiling && player.prev_y_vel > 0 &&
      has_valid_room_grid(state.room_grid)) {
    const std::int16_t land_thresh =
        state.input.down_pressed ? effective_wall_threshold(state, collision)
                                 : effective_floor_threshold(state, collision);
    const FloorCollisionResult floor_res = check_floor_collision(
        state, player.x, static_cast<std::int16_t>(player.y + 32), land_thresh,
        /*trigger_arm=*/0U);
    if (floor_res.hit) {
      player.y = static_cast<std::int16_t>(player.y & 0xFFF0);
      player.y_vel = 0;
    } else if (is_water_tile(floor_res.last_tile_id, state, collision)) {
      handle_water_entry(state, collision);
      return;
    } else {
      const std::int16_t room_h_px =
          static_cast<std::int16_t>(state.room_grid.tile_h * 16);
      if (player.y + 40 >= room_h_px) {
        player.y = static_cast<std::int16_t>(
            std::min<std::int32_t>((player.y + 8) & 0xFFF0,
                                   std::max<std::int32_t>(0, room_h_px - 32)));
        player.y_vel = 0;
      }
    }
  }

  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Hover);
  scroll_camera_y_if_valid(state);
}

bool try_enter_doorway(RuntimeState &state) {
  auto &player = state.player;
  if (player.door_cooldown != 0U || !state.input.up_pressed) {
    return false;
  }

  // Stage 5 Room 3 save/stage-select pedestal (1000:24b5..24e7 -> 1000:6668).
  if (state.current_level == 5U && state.current_room == 3U &&
      player.y == 0x70 && player.x >= 0x270 && player.x <= 0x2A0 &&
      static_cast<std::int8_t>(state.story_script_progress) < 5) {
    state.ui.teleporter_panel_active = true;
    state.selected_teleporter_world =
        std::min<std::uint16_t>(state.selected_teleporter_world, 5U);
    state.input.up_pressed = false;
    state.input.last_dos_scancode = 0U;
    return true;
  }

  const auto door =
      find_matching_doorway(state.current_level, state.current_room, player.x,
                            player.y, state.story_script_progress);
  if (!door.has_value()) {
    return false;
  }

  if (door->required_item_ptr != 0U) {
    const bool already_unlocked =
        std::find(state.unlocked_door_ptrs.begin(),
                  state.unlocked_door_ptrs.end(),
                  door->required_item_ptr) != state.unlocked_door_ptrs.end();
    if (!already_unlocked) {
      if (door->required_item_ptr == kProhibitedLockPtr) {
        start_timed_overlay_sprite(state, 3U, door->required_item_ptr);
        return false;
      }
      // DOS 1000:250b..2535 opens a locked doorway only when the key item
      // it references has been collected (key_mask here); keys are never
      // consumed and there is no generic key counter.
      const auto req_key = key_index_for_door_lock_ptr(door->required_item_ptr);
      const bool has_required_key =
          req_key.has_value() &&
          (player.key_mask & static_cast<std::uint16_t>(1U << *req_key)) != 0U;
      if (!has_required_key) {
        start_timed_overlay_sprite(state, 3U, door->required_item_ptr);
        return false;
      }
      state.unlocked_door_ptrs.push_back(door->required_item_ptr);
    }
  }

  player.door_cooldown = 5U;
  player.x_vel = 0;
  state.input.up_pressed = false;

  if (door->target_level == 0xFFFFU) {
    // DOS 1000:2113..2155 -> 1000:21C0..21EF: run source door enter cue/anim
    // first, then load (5,3) at (0x28,0x60) facing right and run the blocking
    // 24-frame TeleportBeamIn sequence (0x9764) before setting [0x291]=1.
    PendingRoomTransition pending{};
    if (door->anim_type == 0U) {
      queue_audio_event(state, AudioEvent::WaterfallDoor);
      pending.has_source_door_anim = true;
      pending.source_door_is_waterfall = true;
      pending.source_door_x = door->x;
      pending.source_door_y = door->y;
    } else if (door->anim_type == 0xFFU) {
      queue_audio_event(state, AudioEvent::LevelStart);
    } else {
      queue_audio_event(state, AudioEvent::DoorOpen);
      pending.has_source_door_anim = true;
      pending.source_door_is_waterfall = false;
      pending.source_door_x = door->x;
      pending.source_door_y = door->y;
      pending.source_tile_tl = door->anim_type;
      pending.source_tile_bl = door->anim_param;
      pending.source_tile_tr =
          static_cast<std::uint8_t>(door->anim_tiles & 0xFFU);
      pending.source_tile_br =
          static_cast<std::uint8_t>((door->anim_tiles >> 8U) & 0xFFU);
    }
    pending.target_room = 3U;
    pending.target_player_x = 0x28;
    pending.target_level = std::uint16_t{5U};
    pending.target_player_y = std::int16_t{0x60};
    pending.play_level_start_audio = false;
    pending.has_arrival_teleport_beam_in = true;
    pending.set_facing_right_on_arrival = true;
    pending.set_pedestal_suppress_on_arrival = true;
    state.pending_room_transition = pending;
    state.flags.level_transition_pending = true;
  } else if (door->target_level == 0xFFFEU) {
    // DOS 1000:2157 jumps straight to game_victory_sequence (level music
    // only); no teleport SFX is played.
    state.boss_victory = true;
    state.level_complete = true;
    state.ui.level_complete_modal = true;
  } else {
    // DOS plays snd_play_hit before the room load and snd_play_blast after
    // it (1000:2121 / 21a6) for ordinary doors; both use stream 0x973C.
    PendingRoomTransition pending{};
    if (door->anim_type == 0U) {
      queue_audio_event(state, AudioEvent::WaterfallDoor);
      pending.has_source_door_anim = true;
      pending.source_door_is_waterfall = true;
      pending.source_door_x = door->x;
      pending.source_door_y = door->y;
    } else if (door->anim_type == 0xFFU) {
      queue_audio_event(state, AudioEvent::LevelStart);
    } else {
      queue_audio_event(state, AudioEvent::DoorOpen);
      const bool is_time_machine_door =
          state.current_level == 11U && state.current_room == 7U &&
          door->x == 656 && door->y == 96 && door->target_level == 12U &&
          door->required_item_ptr == 0x027BU;
      if (is_time_machine_door && state.clock_placed) {
        // DOS 1000:2124..2138 (SI == 0xB8A4, [0x221] == 1): play TeleportWave
        // (DS:0x9834 via 1000:3f0a snd_play_level_music) and enter Level 12 R0.
        queue_audio_event(state, AudioEvent::Teleport);
      }
      pending.has_source_door_anim = true;
      pending.source_door_is_waterfall = false;
      pending.source_door_x = door->x;
      pending.source_door_y = door->y;
      pending.source_tile_tl = door->anim_type;
      pending.source_tile_bl = door->anim_param;
      pending.source_tile_tr =
          static_cast<std::uint8_t>(door->anim_tiles & 0xFFU);
      pending.source_tile_br =
          static_cast<std::uint8_t>((door->anim_tiles >> 8U) & 0xFFU);
      if (is_time_machine_door && !state.clock_placed) {
        // DOS 1000:213A..213D -> loc_2198: without the Clock placed
        // (DS:0x0221 != 1), keep Comic inside Level 11 Room 7 and replay the
        // door exit animation without playing TeleportWave.
        pending.stay_in_current_room = true;
        pending.target_level = std::uint16_t{11U};
        pending.target_room = 7U;
        pending.target_player_x =
            static_cast<std::int16_t>(door->x + (door->width >> 1));
        pending.target_player_y = door->y;
        pending.play_level_start_audio = false;
        pending.has_arrival_door_anim = true;
        pending.arrival_door_x = door->x;
        pending.arrival_door_y = door->y;
        pending.arrival_tile_tl = door->anim_type;
        pending.arrival_tile_bl = door->anim_param;
        pending.arrival_tile_tr =
            static_cast<std::uint8_t>(door->anim_tiles & 0xFFU);
        pending.arrival_tile_br =
            static_cast<std::uint8_t>((door->anim_tiles >> 8U) & 0xFFU);
        pending.play_arrival_door_audio = true;
        state.pending_room_transition = pending;
        state.flags.level_transition_pending = true;
        return true;
      }
    }
    const auto dst = get_room_doorway_by_index(
        door->target_level, door->target_room, door->target_door_idx);
    const std::int16_t spawn_x =
        dst.has_value() ? static_cast<std::int16_t>(dst->x + (dst->width >> 1))
                        : 0;
    const std::optional<std::int16_t> spawn_y =
        dst.has_value() ? std::optional<std::int16_t>(dst->y) : std::nullopt;
    pending.target_room = door->target_room;
    pending.target_player_x = spawn_x;
    pending.target_level = door->target_level;
    pending.target_player_y = spawn_y;
    pending.play_level_start_audio = false;
    if (dst.has_value() && dst->anim_type != 0U && dst->anim_type != 0xFFU) {
      pending.has_arrival_door_anim = true;
      pending.arrival_door_x = dst->x;
      pending.arrival_door_y = dst->y;
      pending.arrival_tile_tl = dst->anim_type;
      pending.arrival_tile_bl = dst->anim_param;
      pending.arrival_tile_tr =
          static_cast<std::uint8_t>(dst->anim_tiles & 0xFFU);
      pending.arrival_tile_br =
          static_cast<std::uint8_t>((dst->anim_tiles >> 8U) & 0xFFU);
      pending.play_arrival_door_audio = true;
    } else {
      pending.play_arrival_door_audio = false;
    }
    state.pending_room_transition = pending;
    state.flags.level_transition_pending = true;
  }
  return true;
}

bool try_start_wand_action(RuntimeState &state) {
  auto &player = state.player;
  if (player.is_airborne || player.is_swimming || player.is_hover_active ||
      player.wand_action_active || player.pickaxe_action_active) {
    return false;
  }

  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t room_w_px =
        static_cast<std::int16_t>(state.room_grid.tile_w * 16);
    if (!player.facing_right && player.x < 8) {
      return false;
    }
    if (player.facing_right && player.x > room_w_px - 24) {
      return false;
    }
  }

  player.action_dir = player.facing_right ? 1U : 2U;
  player.wand_action_active = true;
  player.action_lock_ticks = 3U;
  player.animation_frame = 1U;
  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Wand);
  player.x_vel = 0;
  return true;
}

void step_wand_action_lock(RuntimeState &state) {
  auto &player = state.player;
  if (!player.wand_action_active) {
    return;
  }

  if (player.action_lock_ticks == 3U && state.input.fire_pressed) {
    player.animation_frame = 1U;
    player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Wand);
    return;
  }

  if (player.action_lock_ticks > 0U) {
    --player.action_lock_ticks;
  }

  if (player.action_lock_ticks == 0U) {
    player.wand_action_active = false;
    player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    return;
  }

  if ((player.x & 8) == 0 && has_valid_room_grid(state.room_grid) &&
      state.level_data != nullptr) {
    const std::int16_t tx = static_cast<std::int16_t>(
        player.x + (player.action_dir == 1U ? 16 : -16));
    const std::int16_t ty = static_cast<std::int16_t>(
        player.y + (player.action_lock_ticks == 2U ? 0 : 16));
    const auto tile = get_tile_at_pixels(state.room_grid, tx, ty);
    if (tile.has_value()) {
      const auto replacement =
          evaluate_tile_trigger(state.level_data->touch_trigger, *tile);
      if (replacement.has_value()) {
        const std::int16_t aligned_tx = static_cast<std::int16_t>(tx & ~0x0F);
        const std::int16_t aligned_ty = static_cast<std::int16_t>(ty & ~0x0F);
        if (allocate_transient_tile_effect(state, /*type=*/1U, *replacement,
                                           aligned_tx, aligned_ty)) {
          queue_audio_event(state, AudioEvent::TransientBreak);
        }
      }
    }
  }

  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Wand);
}

bool try_start_pickaxe_action(RuntimeState &state) {
  auto &player = state.player;
  if (player.is_airborne || player.is_swimming || player.is_hover_active ||
      player.wand_action_active || player.pickaxe_action_active) {
    return false;
  }

  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t room_w_px =
        static_cast<std::int16_t>(state.room_grid.tile_w * 16);
    if (!player.facing_right && player.x < 8) {
      return false;
    }
    if (player.facing_right && player.x > room_w_px - 24) {
      return false;
    }
  }

  player.action_dir = player.facing_right ? 1U : 2U;
  player.pickaxe_action_active = true;
  player.action_lock_ticks = 3U;
  player.animation_frame = 1U;
  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Pickaxe);
  player.x_vel = 0;
  return true;
}

void step_pickaxe_action_lock(RuntimeState &state) {
  auto &player = state.player;
  if (!player.pickaxe_action_active) {
    return;
  }

  if (player.action_lock_ticks > 0U) {
    --player.action_lock_ticks;
  }

  if (player.action_lock_ticks == 0U) {
    player.pickaxe_action_active = false;
    player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    return;
  }

  if (player.action_lock_ticks == 1U) {
    const std::int16_t tx = static_cast<std::int16_t>(
        player.x + (player.action_dir == 1U ? 16 : -16));
    const std::int16_t ty = static_cast<std::int16_t>(player.y + 16);

    if (try_transform_room_collectible(state, tx, ty)) {
      if (player.pickaxe_action_active) {
        player.animation_state =
            static_cast<std::uint8_t>(PlayerAnimationState::Pickaxe);
      }
      return;
    }

    for (auto &obj : state.mapped_objects) {
      if ((obj.state_flags & 0x8000U) != 0U) {
        continue;
      }
      if (static_cast<std::int16_t>(obj.world_x) != tx ||
          static_cast<std::int16_t>(obj.world_y) != ty) {
        continue;
      }

      if (obj.descriptor_ptr == 0xAFEEU && is_crystal_shatter_unlocked(state)) {
        obj.room_x = kCollectibleLevelDestroyed;
        obj.state_flags |= kCollectibleHiddenFlag;
        trigger_crystal_shatter(state, tx, ty);
        return;
      }

      const auto rule_it = std::find_if(
          kPickaxeTransformTable.begin(), kPickaxeTransformTable.end(),
          [&obj](const PickaxeTransformRule &rule) {
            return obj.descriptor_ptr == rule.src_desc;
          });
      if (rule_it != kPickaxeTransformTable.end()) {
        obj.descriptor_ptr = rule_it->dst_desc;
        obj.state_flags = rule_it->dst_flags;
        allocate_transient_tile_effect(state, /*type=*/2U, 0U, tx, ty);
        queue_audio_event(state, AudioEvent::EnemyDefeat);
      }
      break;
    }
  }

  player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Pickaxe);
}

void update_transient_tile_effects(RuntimeState &state) {
  for (auto &slot : state.transient_tile_effects) {
    if (slot.type == 0U) {
      continue;
    }
    ++slot.frame;
    if (slot.frame >= 3U) {
      if (slot.type == 1U && has_valid_room_grid(state.room_grid)) {
        set_tile_at_pixels(state.room_grid, slot.x, slot.y,
                           slot.replacement_tile);
      }
      slot = TransientTileEffect{};
    }
  }
}

bool check_stage2_carrier_catch(RuntimeState &state) {
  if (state.carrier.state != 1U) {
    return false;
  }
  const std::int16_t dx =
      static_cast<std::int16_t>(state.player.x - state.carrier.x);
  const std::int16_t dy =
      static_cast<std::int16_t>(std::abs(state.carrier.y - state.player.y));
  if (dx < 0 || dx > 16 || dy > 12) {
    return false;
  }

  state.carrier.state = 2U;
  state.carrier.vel_x = 8;
  state.player.y = static_cast<std::int16_t>((state.player.y + 8) & 0xFFF0);
  state.player.is_airborne = false;
  state.player.is_physics_active = false;
  state.player.y_vel = 0;
  return true;
}

bool is_planar_block_visible_in_playfield(
    std::int32_t world_x, std::int32_t world_y, std::int32_t sprite_w,
    std::int32_t sprite_h, std::int32_t camera_x, std::int32_t camera_y,
    std::int32_t vp_w, std::int32_t vp_h) noexcept {
  // DOS vid_blit_planar_block (1000:7DD6..7E45): full horizontal containment,
  // partial vertical overlap allowed.
  const std::int32_t sx = world_x - camera_x;
  const std::int32_t sy = world_y - camera_y;
  return sx >= 0 && sx + sprite_w <= vp_w && sy + sprite_h > 0 && sy < vp_h;
}

void respawn_stage2_carrier_if_offscreen(RuntimeState &state) {
  // DOS 1000:378E..385E (hud_render_all misnomer): offscreen unmounted Stage 2
  // carrier respawn and rail catch-up when vid_blit_planar_block returns 0.
  auto &carrier = state.carrier;
  if (carrier.state != 1U) {
    return;
  }

  std::uint16_t sprite_off = 0x0000U;
  std::int16_t draw_dy = 6;
  if (carrier.phase == 2U) {
    sprite_off = 0x0286U;
    draw_dy = 0;
  } else if (carrier.phase == 3U) {
    sprite_off = 0x050CU;
    draw_dy = 6;
  }
  std::int32_t sprite_w = 32;
  std::int32_t sprite_h = 32;
  const auto it = std::find(state.level_sprite_offsets.begin(),
                            state.level_sprite_offsets.end(), sprite_off);
  if (it != state.level_sprite_offsets.end()) {
    const std::size_t idx = static_cast<std::size_t>(
        std::distance(state.level_sprite_offsets.begin(), it));
    if (idx < state.level_sprites.size() &&
        state.level_sprites[idx].width_pixels > 0U &&
        state.level_sprites[idx].height_rows > 0U) {
      sprite_w =
          static_cast<std::int32_t>(state.level_sprites[idx].width_pixels);
      sprite_h =
          static_cast<std::int32_t>(state.level_sprites[idx].height_rows);
    }
  }

  const std::int32_t vp_w = viewport_width_px(state);
  const std::int32_t vp_h = viewport_height_px(state);
  const std::int16_t draw_y = static_cast<std::int16_t>(carrier.y + draw_dy);
  if (is_planar_block_visible_in_playfield(carrier.x, draw_y, sprite_w,
                                           sprite_h, state.camera_x,
                                           state.camera_y, vp_w, vp_h)) {
    return;
  }

  if (carrier.x <= state.player.x) {
    return; // 1000:37CF..37D3
  }

  if (state.current_room == 1U) {
    carrier.x = 0x0000;
    carrier.y = 0x0020;
    carrier.vel_x = 8;
    carrier.phase = 2U;
  } else if (state.current_room == 0U) {
    carrier.x = 0x00B0;
    carrier.y = 0x00E0;
    carrier.vel_x = 0;
  } else {
    return;
  }

  // 1000:3811..385E: catch-up scan along tiles <= 0x1B.
  if (state.player.x >= 0x0AC0) {
    return;
  }
  const std::int16_t target_x =
      static_cast<std::int16_t>(state.player.x - 0x0140);
  const std::int16_t room_h_px =
      static_cast<std::int16_t>(state.room_grid.tile_h * 16);
  while (carrier.x < target_x) {
    carrier.vel_x = 8;
    carrier.x = static_cast<std::int16_t>(carrier.x + 16);
    carrier.y = static_cast<std::int16_t>(carrier.y - 16);
    if (has_valid_room_grid(state.room_grid) && room_h_px > 0) {
      for (;;) {
        const std::int16_t tile = get_tile_or_open_at_pixels(
            state.room_grid, static_cast<std::int16_t>(carrier.x + 16),
            static_cast<std::int16_t>(carrier.y + 32));
        if (tile <= 0x1B) {
          break;
        }
        carrier.y = static_cast<std::int16_t>(carrier.y + 16);
        if (carrier.y >= room_h_px) {
          carrier.y = 0;
          break;
        }
      }
    }
  }
}

void update_stage2_carrier(RuntimeState &state,
                           const TileCollisionConfig &collision) {
  auto &carrier = state.carrier;
  if (carrier.state == 0U) {
    return;
  }

  carrier.x = static_cast<std::int16_t>(carrier.x + carrier.vel_x);
  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t mid_tile = get_tile_or_open_at_pixels(
        state.room_grid, static_cast<std::int16_t>(carrier.x + 16),
        static_cast<std::int16_t>(carrier.y + 16));
    if (mid_tile == 0x1B) {
      carrier.phase = 3U;
    } else {
      const std::int16_t probe_x = static_cast<std::int16_t>(
          carrier.phase == 2U ? carrier.x : (carrier.x + 16));
      const std::int16_t guide_tile = get_tile_or_open_at_pixels(
          state.room_grid, probe_x, static_cast<std::int16_t>(carrier.y + 32));
      if (guide_tile == 0x1A) {
        carrier.phase = 1U;
      } else if (guide_tile == 0x1B) {
        carrier.phase = 3U;
      } else if (guide_tile <= 0x19) {
        ++carrier.phase;
        if (carrier.phase == 4U) {
          --carrier.phase;
        } else {
          carrier.phase = 2U;
        }
      } else if (carrier.phase > 1U) {
        --carrier.phase;
      }
    }
  }

  if (carrier.phase == 1U) {
    carrier.y = static_cast<std::int16_t>(carrier.y + carrier.vel_x);
  } else if (carrier.phase == 3U) {
    carrier.y = static_cast<std::int16_t>(carrier.y - carrier.vel_x);
  }

  if (carrier.state >= 2U) {
    state.player.facing_right = true;
    state.player.x =
        align_player_x_to_grid(static_cast<std::int32_t>(carrier.x) + 8);
    state.player.y = carrier.y;
    if (has_valid_room_grid(state.room_grid)) {
      const std::int16_t wall_tile = get_tile_or_open_at_pixels(
          state.room_grid, static_cast<std::int16_t>(state.player.x + 8),
          state.player.y);
      if (wall_tile <= effective_wall_threshold(state, collision)) {
        carrier.state = 1U;
        state.player.is_physics_active = true;
        state.player.is_airborne = true;
        state.player.jump_counter = 0U;
        state.player.x_vel = -5;
        state.player.animation_state =
            static_cast<std::uint8_t>(PlayerAnimationState::Jump);
      }
    }
  }
}

void handle_stage2_carrier_mounted(RuntimeState &state,
                                   const PlayerMotionConfig &motion,
                                   const TileCollisionConfig &collision) {
  auto &player = state.player;
  if (player.active_action_mode != kActionModeBlaster) {
    player.active_action_mode = kActionModeBlaster;
    state.ui.active_mode_mask = 0x01U;
  }

  if (state.input.jump_pressed && player.jump_counter > 0U) {
    player.is_physics_active = true;
    player.is_airborne = true;
    player.x_vel = 5;
    state.carrier.state = 1U;
    run_airborne_physics_body(state, get_effective_motion_config(state, motion),
                              collision);
    return;
  }

  if (has_valid_room_grid(state.room_grid)) {
    const std::int32_t vp_w = viewport_width_px(state);
    const std::int32_t room_w_px =
        static_cast<std::int32_t>(state.room_grid.tile_w) * 16;
    if (player.x - state.camera_x > 0x70 && state.camera_x + vp_w < room_w_px) {
      state.camera_x += 8;
    }
    scroll_camera_y_if_valid(state);
  }
}

void handle_stage9_minecart_mounted(RuntimeState &state,
                                    const TileCollisionConfig &collision) {
  auto &player = state.player;
  auto &cart = state.minecart;
  if (player.active_action_mode != kActionModeBlaster) {
    player.active_action_mode = kActionModeBlaster;
    state.ui.active_mode_mask = 0x01U;
  }

  cart.vel_y = static_cast<std::int16_t>(
      std::min<std::int32_t>(static_cast<std::int32_t>(cart.vel_y) + 2, 12));
  cart.x = static_cast<std::int16_t>(cart.x + 8);
  std::int16_t cand_y = static_cast<std::int16_t>(cart.y + cart.vel_y);

  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t probe_x = static_cast<std::int16_t>(cart.x + 16);
    const std::int16_t tile_a = get_tile_or_open_at_pixels(
        state.room_grid, probe_x, static_cast<std::int16_t>(cand_y + 32));
    const std::int16_t tile_c = get_tile_or_open_at_pixels(
        state.room_grid, probe_x, static_cast<std::int16_t>(cand_y + 16));
    const std::int16_t wall_t = effective_wall_threshold(state, collision);

    if (tile_a == 0x16) {
      cand_y = static_cast<std::int16_t>((cand_y + 16) & 0xFFF0);
      if (!(state.cheats.debug_enabled && state.cheats.god_mode)) {
        player.death_freeze_ticks = 10U;
        queue_audio_event(state, AudioEvent::PlayerDematerialize);
      }
    } else if (tile_c == 0x20) {
      cand_y = static_cast<std::int16_t>(cand_y & 0xFFF0);
      if (cart.vel_y >= 0) {
        cart.vel_y = -16;
      }
    } else if (tile_a <= wall_t) {
      cand_y = static_cast<std::int16_t>(cand_y & 0xFFF0);
      cart.vel_y = 1;
      if (tile_c == 0x1F) {
        // Sloped rail keeps vel_y = 1
      } else if (tile_c == 0x16) {
        if (!(state.cheats.debug_enabled && state.cheats.god_mode)) {
          player.death_freeze_ticks = 10U;
          queue_audio_event(state, AudioEvent::PlayerDematerialize);
        }
      } else {
        cart.vel_y = 0;
        if (state.input.jump_pressed && player.jump_counter > 0U) {
          cand_y = static_cast<std::int16_t>(cand_y & 0xFFF0);
          cart.vel_y = -16;
        }
      }
    }

    if (cart.vel_y < 0 && tile_c <= wall_t) {
      cand_y = cart.y;
      cart.vel_y = 0;
    }
  }

  cart.y = cand_y;
  cart.vel_y_dir = static_cast<std::int8_t>(cart.vel_y);
  player.jump_counter = state.input.jump_pressed ? 0U : player.jump_counter_max;
  player.x = align_player_x_to_grid(static_cast<std::int32_t>(cart.x) + 8);
  player.y = cart.y;
  if (player.death_freeze_ticks == 10U) {
    player.y = static_cast<std::int16_t>(player.y + 16);
    player.x = static_cast<std::int16_t>(player.x - 8);
  }

  if (has_valid_room_grid(state.room_grid)) {
    const std::int32_t vp_w = viewport_width_px(state);
    const std::int32_t room_w_px =
        static_cast<std::int32_t>(state.room_grid.tile_w) * 16;
    if (player.x - state.camera_x > 0x70 && state.camera_x + vp_w < room_w_px) {
      state.camera_x += 8;
    }
    scroll_camera_y_if_valid(state);
  }
}

void apply_input_tick(RuntimeState &state, const PlayerMotionConfig &motion,
                      const TileCollisionConfig &collision) {
  apply_grounded_physics_tick(state, motion, collision);
  if (state.transition_state.player_frozen ||
      state.player.death_freeze_ticks > 0U) {
    return;
  }
  if (state.input.fire_pressed) {
    // Authentic DOS mode dispatch (1000:26c8..2714):
    // - Mode 1 (DS:0x021D, Pickaxe, 1000:26cf -> 1000:30c6) runs the
    //   crate-breaking tile-trigger swing (anim_state = 4).
    // - Mode 3 (DS:0x021F, Wand, 1000:26c8 -> 1000:3468) runs the
    //   11-entry object transformation / crystal handler (anim_state = 6).
    if (state.player.active_action_mode == kActionModePickaxe) {
      try_start_wand_action(state);
    } else if (state.player.active_action_mode == kActionModeWand) {
      try_start_pickaxe_action(state);
    }
  }
}

namespace {

void handle_death_freeze_tick(RuntimeState &state) {
  --state.player.death_freeze_ticks;
  if (state.player.death_freeze_ticks != 0U) {
    return;
  }
  // 1000:27AD -> 1000:29E3: dematerialize countdown complete.
  queue_audio_event(state, AudioEvent::Death);
  if (state.player.lives == 0U) {
    state.player.hp = 0U;
    state.ui.game_over = true;
    state.ui.modal_active = true;
    state.ui.modal_prompt = "Game Over";
    state.ui.modal_game_over = true;
    state.flags.player_special_state_active = true;
    return;
  }
  --state.player.lives;
  // Authentic checkpoint respawn (1000:227B): restore room entrance
  // coordinates, reset motion/flags, refill shield over 12 ticks, and
  // rebuild room monsters for the recentered viewport.
  state.player.x = state.room_entrance_x;
  state.player.y = state.room_entrance_y;
  state.comic_x = state.player.x;
  state.comic_y = state.player.y;
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;
  state.player.is_swimming = false;
  state.player.is_hover_active = false;
  state.player.wand_action_active = false;
  state.player.pickaxe_action_active = false;
  state.player.action_lock_ticks = 0U;
  state.player.drop_through_ticks = 0U;
  state.player.can_land_on_platform = true;
  state.player.teleport_on_land = false;
  state.player.weapon_cooldown = 0U;
  state.player.fireball_meter_counter = 0U;
  state.player.shield_meter_subbars = 0U;
  state.player.shield_fill_countdown = 12U;
  state.player.hp = 12U;
  state.comic_hp = 12U;
  state.player.invuln_ticks = 0U;
  state.player.damage_recoil_ticks = 0U;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  state.player.animation_frame = 0U;
  state.player.animation_ticks = 0U;
  state.projectiles.clear();
  state.transient_tile_effects = {};
  if (has_valid_room_grid(state.room_grid)) {
    const std::int32_t vp_w = viewport_width_px(state);
    const std::int32_t vp_h = viewport_height_px(state);
    camera_update_x_follow_comic_clamped(
        state, vp_w, static_cast<std::int32_t>(state.room_grid.tile_w) * 16,
        kCameraCenterOffsetX);
    camera_update_y_follow_comic_clamped(
        state, vp_h, static_cast<std::int32_t>(state.room_grid.tile_h) * 16,
        kCameraCenterOffsetY);
  }
  ent_build_room_monster_slots_for_viewport(state);
}

} // namespace

void apply_grounded_physics_tick(RuntimeState &state,
                                 const PlayerMotionConfig &motion,
                                 const TileCollisionConfig &collision) {
  if (state.transition_state.player_frozen) {
    state.player.x_vel = 0;
    return;
  }

  const PlayerMotionConfig effective_motion =
      get_effective_motion_config(state, motion);
  run_player_frame_prologue(state);
  TimedOverlayTickGuard overlay_guard{state};

  if (state.cheats.debug_enabled && state.cheats.noclip) {
    apply_noclip_movement_tick(state, effective_motion);
    return;
  }

  if (state.player.death_freeze_ticks > 0U) {
    handle_death_freeze_tick(state);
    return;
  }

  // Priority 2: Stage 2 Carrier Mounted (ds:0x0924 > 1, 1000:238e).
  if (state.carrier.state > 1U) {
    handle_stage2_carrier_mounted(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 3: Stage 9 Minecart Mounted (ds:0x092c > 1, 1000:2398).
  if (state.minecart.state > 1U) {
    handle_stage9_minecart_mounted(state, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 4: Swimming (ds:0x089d != 0, 1000:23a2).
  if (state.player.is_swimming) {
    handle_swimming_movement(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 5: Mode 2 empty fuel / Stage 14 hint (1000:23ac..23e0).
  trigger_mode2_blocked_hint(state);

  // Priority 6: Airborne Physics (ds:0x0897 != 0, 1000:23e0).
  if (state.player.is_airborne) {
    run_airborne_physics_body(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 7: Wand 3-tick action lock (ds:0x08a3 != 0, 1000:23ea).
  if (state.player.wand_action_active) {
    step_wand_action_lock(state);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 8: Pickaxe 3-tick action lock (ds:0x08a7 != 0, 1000:23f4).
  if (state.player.pickaxe_action_active) {
    step_pickaxe_action_lock(state);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 9: Stage 9 Minecart proximity mount (1000:23fe..2415).
  if (state.minecart.state == 1U) {
    const std::int16_t dx =
        static_cast<std::int16_t>(state.player.x - state.minecart.x);
    if (dx >= 0 && dx <= 0x18) {
      state.minecart.vel_y = 0;
      state.player.is_hover_active = false;
      state.minecart.state = 2U;
      handle_stage9_minecart_mounted(state, collision);
      run_epilogue_after_movement(state, motion, collision);
      return;
    }
  }

  // Priority 10: Grounded water entry probe (x+8, y+31) (1000:2416..2435).
  if (has_valid_room_grid(state.room_grid)) {
    const std::int16_t probe_tile = get_tile_or_open_at_pixels(
        state.room_grid, static_cast<std::int16_t>(state.player.x + 8),
        static_cast<std::int16_t>(state.player.y + 31));
    if (is_water_tile(probe_tile, state, collision)) {
      handle_water_entry(state, collision);
      run_epilogue_after_movement(state, motion, collision);
      return;
    }
  }

  // Priority 11: Jetpack / Hover active (ds:0x08a6 != 0, 1000:2435).
  if (state.player.is_hover_active) {
    handle_jetpack_hover_mode(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // Priority 12: Grounded Input Handling (1000:243f..267f).
  // 12a. Jump / Drop-through initiation runs BEFORE clearing x_vel.
  if (state.input.jump_pressed && state.player.jump_counter > 0U) {
    state.player.is_airborne = true;
    state.player.is_physics_active = true;
    if (state.input.down_pressed) {
      state.player.jump_counter = 0U;
      state.player.y_vel = effective_motion.fall_start_velocity;
      state.player.x_vel = 0;
      state.player.drop_through_ticks = 2U;
      queue_audio_event(state, AudioEvent::JumpTruncate);
    } else {
      if (state.player.on_ice) {
        state.player.jump_counter =
            static_cast<std::uint8_t>((state.player.jump_counter >> 1U) + 1U);
      }
      queue_audio_event(state, AudioEvent::Jump);
    }
    run_airborne_physics_body(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // External upward velocity guard.
  if (state.player.y_vel < 0) {
    state.player.is_airborne = true;
    state.player.is_physics_active = true;
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // 12b. Doorway interaction (1000:24a3..2547).
  if (try_enter_doorway(state)) {
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  // 12c. Grounded horizontal walk & 1-tick turn-in-place (1000:2548..2570).
  state.player.x_vel = 0;
  if (state.input.left_pressed) {
    state.player.x_vel =
        static_cast<std::int16_t>(-effective_motion.max_air_drift);
    move_player_left(state, effective_motion, collision);
  }
  if (state.input.right_pressed) {
    state.player.x_vel = effective_motion.max_air_drift;
    move_player_right(state, effective_motion, collision);
  }

  // 12d. Floor support & ledge walk-off (1000:2570..25ba).
  if (has_valid_room_grid(state.room_grid)) {
    const FloorCollisionResult floor_res = check_floor_collision(
        state, state.player.x, static_cast<std::int16_t>(state.player.y + 32),
        effective_floor_threshold(state, collision), /*trigger_arm=*/0U);
    if (!floor_res.hit) {
      state.player.is_airborne = true;
      state.player.is_physics_active = true;
      state.player.jump_counter = 0U;
      state.player.y_vel = effective_motion.fall_start_velocity;
      if (state.player.x_vel > 0) {
        state.player.x_vel = 1;
      } else if (state.player.x_vel < 0) {
        state.player.x_vel = -1;
      }
      run_epilogue_after_movement(state, motion, collision);
      return;
    }
    state.player.is_airborne = false;
    state.player.is_physics_active = false;
    if (state.player.teleport_on_land) {
      // DOS 1000:21B8..21EF: blocking 20-frame TeleportBeamOut (0x97CC), load
      // Level 5 Room 3 at (0x28, 0x60) facing right, then 24-frame
      // TeleportBeamIn (0x9764) and set pedestal_suppress [0x291] = 1.
      state.player.teleport_on_land = false;
      state.player.facing_right = true;
      state.pending_room_transition = PendingRoomTransition{
          .target_room = 3U,
          .target_player_x = 0x28,
          .target_level = std::uint16_t{5U},
          .target_player_y = std::int16_t{0x60},
          .play_level_start_audio = false,
          .has_source_teleport_beam_out = true,
          .has_arrival_teleport_beam_in = true,
          .set_facing_right_on_arrival = true,
          .set_pedestal_suppress_on_arrival = true,
      };
      state.flags.level_transition_pending = true;
      run_epilogue_after_movement(state, motion, collision);
      return;
    }
  }

  // 12e. Stage 9 slippery / ice floor check (1000:25ba..2621).
  run_stage9_ice_check(state, effective_motion, collision);

  // 12f. Stage 5 Room 3 teleporter pad check (1000:2621..2656 -> 1000:2253).
  if (state.current_level == 5U && state.current_room == 3U &&
      state.player.y == 0x60 && state.player.x == 0x28) {
    if (!state.player.pedestal_suppress &&
        static_cast<std::int8_t>(state.story_script_progress) < 5) {
      state.player.facing_right = true;
      state.player.x = 0x28;
      const std::uint16_t target_level =
          world_selection_to_level(state.selected_teleporter_world);
      const auto dst = get_room_doorway_by_index(target_level, 0U, 0U);
      const std::int16_t spawn_x =
          dst.has_value()
              ? static_cast<std::int16_t>(dst->x + (dst->width >> 1))
              : 0;
      const std::optional<std::int16_t> spawn_y =
          dst.has_value() ? std::optional<std::int16_t>(dst->y) : std::nullopt;
      PendingRoomTransition pending{};
      pending.target_level = target_level;
      pending.target_room = 0U;
      pending.target_player_x = spawn_x;
      pending.target_player_y = spawn_y;
      pending.play_level_start_audio = false;
      pending.has_source_teleport_beam_out = true;
      if (dst.has_value() && dst->anim_type != 0U && dst->anim_type != 0xFFU) {
        pending.has_arrival_door_anim = true;
        pending.arrival_door_x = dst->x;
        pending.arrival_door_y = dst->y;
        pending.arrival_tile_tl = dst->anim_type;
        pending.arrival_tile_bl = dst->anim_param;
        pending.arrival_tile_tr =
            static_cast<std::uint8_t>(dst->anim_tiles & 0xFFU);
        pending.arrival_tile_br =
            static_cast<std::uint8_t>((dst->anim_tiles >> 8U) & 0xFFU);
        pending.play_arrival_door_audio = true;
      }
      state.pending_room_transition = pending;
      state.flags.level_transition_pending = true;
      run_epilogue_after_movement(state, motion, collision);
      return;
    }
  } else {
    state.player.pedestal_suppress = false;
  }

  run_epilogue_after_movement(state, motion, collision);
}

void apply_airborne_physics_tick(RuntimeState &state,
                                 const PlayerMotionConfig &motion,
                                 const TileCollisionConfig &collision) {
  if (state.transition_state.player_frozen) {
    state.player.x_vel = 0;
    return;
  }

  const PlayerMotionConfig effective_motion =
      get_effective_motion_config(state, motion);
  run_player_frame_prologue(state);
  TimedOverlayTickGuard overlay_guard{state};

  if (state.cheats.debug_enabled && state.cheats.noclip) {
    apply_noclip_movement_tick(state, effective_motion);
    return;
  }

  if (state.player.death_freeze_ticks > 0U) {
    handle_death_freeze_tick(state);
    return;
  }

  if (state.carrier.state > 1U) {
    handle_stage2_carrier_mounted(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }
  if (state.minecart.state > 1U) {
    handle_stage9_minecart_mounted(state, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }
  if (state.player.is_swimming) {
    handle_swimming_movement(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }
  if (state.player.is_hover_active) {
    handle_jetpack_hover_mode(state, effective_motion, collision);
    run_epilogue_after_movement(state, motion, collision);
    return;
  }

  run_airborne_physics_body(state, effective_motion, collision);
  run_epilogue_after_movement(state, motion, collision);
}

void apply_physics_tick(RuntimeState &state, const PlayerMotionConfig &motion,
                        const TileCollisionConfig &collision) {
  if (state.player.is_airborne) {
    apply_airborne_physics_tick(state, motion, collision);
  } else {
    apply_grounded_physics_tick(state, motion, collision);
  }
}

} // namespace comic2
