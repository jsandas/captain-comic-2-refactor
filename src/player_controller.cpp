#include "comic2/player_controller.hpp"

#include <algorithm>

#include "comic2/audio.hpp"
#include "comic2/projectiles.hpp"
#include "comic2/renderer.hpp"

namespace comic2 {

namespace {

bool has_valid_room_grid(const RoomTileGrid &grid) {
  return grid.tile_w > 0 && grid.tile_h > 0 &&
         grid.row_pointers.size() >= grid.tile_h;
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
        queue_audio_event(state, AudioEvent::JumpTruncate);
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
      move_left_step_grounded(state, effective_motion, collision);
    } else if (state.player.x_vel > 0) {
      --state.player.x_vel;
      move_right_step_grounded(state, effective_motion, collision);
    }
  } else {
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
  if (!hit_ceiling && state.player.prev_y_vel > 0 &&
      has_valid_room_grid(state.room_grid)) {
    std::int16_t land_threshold = effective_floor_threshold(state, collision);
    if (state.player.drop_through_ticks > 0U) {
      --state.player.drop_through_ticks;
      land_threshold = effective_wall_threshold(state, collision);
    }

    const FloorCollisionResult primary = check_floor_collision(
        state, state.player.x, static_cast<std::int16_t>(state.player.y + 32),
        land_threshold, /*trigger_arm=*/1U);
    if (primary.hit) {
      if (state.player.can_land_on_platform) {
        state.player.y = static_cast<std::int16_t>(state.player.y & 0xFFF0);
        state.player.y_vel = 0;
        state.player.is_airborne = false;
        state.player.is_physics_active = false;
        landed = true;
      }
    } else {
      state.player.can_land_on_platform = true;
    }

    if (!landed) {
      const FloorCollisionResult secondary = check_floor_collision(
          state, state.player.x, static_cast<std::int16_t>(state.player.y + 40),
          land_threshold, /*trigger_arm=*/1U);
      if (secondary.hit) {
        state.player.y =
            static_cast<std::int16_t>((state.player.y + 8) & 0xFFF0);
        state.player.y_vel = 0;
        state.player.is_airborne = false;
        state.player.is_physics_active = false;
        landed = true;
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
  if (has_valid_room_grid(state.room_grid)) {
    const std::int32_t vp_h =
        state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
    camera_scroll_y_deadzone(
        state, vp_h, static_cast<std::int32_t>(state.room_grid.tile_h) * 16);
  }
}

} // namespace

namespace detail {

bool has_active_mode_effect(const RuntimeState &state,
                            std::uint8_t requested_mode) {
  return state.player.active_mode_effect == requested_mode &&
         state.player.mode_effect_ticks > 0U;
}

void update_facing_direction_from_input(RuntimeState &state) {
  const bool move_left = state.input.left_pressed;
  const bool move_right = state.input.right_pressed;

  if (move_left && !move_right) {
    state.player.facing_right = false;
  } else if (move_right && !move_left) {
    state.player.facing_right = true;
  }
}

} // namespace detail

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
  if (has_valid_room_grid(state.room_grid)) {
    const std::int32_t vp_w =
        state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
    camera_scroll_x_deadzone(
        state, vp_w, static_cast<std::int32_t>(state.room_grid.tile_w) * 16,
        /*moving_right=*/false, /*swimming=*/false);
  }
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
  if (has_valid_room_grid(state.room_grid)) {
    const std::int32_t vp_w =
        state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
    camera_scroll_x_deadzone(
        state, vp_w, static_cast<std::int32_t>(state.room_grid.tile_w) * 16,
        /*moving_right=*/true, /*swimming=*/false);
  }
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

  if (detail::has_active_mode_effect(state, kModeSpeedBoost)) {
    effective_motion.walk_step =
        static_cast<std::int16_t>(effective_motion.walk_step * 2);
    effective_motion.air_drift_step =
        static_cast<std::int16_t>(effective_motion.air_drift_step * 2);
  }

  if (detail::has_active_mode_effect(state, kModeJumpBoost)) {
    effective_motion.jump_impulse =
        static_cast<std::int16_t>(effective_motion.jump_impulse - 2);
    effective_motion.default_jump_ticks =
        static_cast<std::uint8_t>(effective_motion.default_jump_ticks + 1);
  }

  // Authentic Gravity Boots behavior (1000:269b): adds +1 jump tick only,
  // preserving jump_impulse == -7.
  if (state.player.boots_equipped &&
      !detail::has_active_mode_effect(state, kModeJumpBoost)) {
    effective_motion.default_jump_ticks =
        static_cast<std::uint8_t>(effective_motion.default_jump_ticks + 1);
  }

  return effective_motion;
}

bool player_check_jump_tile_collision(const RuntimeState &state,
                                      std::int16_t test_x, std::int16_t test_y,
                                      const TileCollisionConfig &collision,
                                      const PlayerMotionConfig &motion) {
  const std::int16_t probe_y =
      static_cast<std::int16_t>(test_y + motion.feet_probe_offset_y);
  const std::int16_t tile_id =
      get_tile_or_open_at_pixels(state.room_grid, test_x, probe_y);
  return is_solid_wall_tile(tile_id, state, collision);
}

void apply_input_tick(RuntimeState &state, const PlayerMotionConfig &motion,
                      const TileCollisionConfig &collision) {
  apply_grounded_physics_tick(state, motion, collision);
  if (state.transition_state.player_frozen) {
    return;
  }
  if (state.input.fire_pressed) {
    try_player_fire_projectile(state);
  }
}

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

  // 1. Jump / Drop-through initiation (1000:243f..24a2) runs BEFORE clearing
  // x_vel so a running jump carries x_vel into player_update_physics.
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
    replenish_jump_counter_epilogue(state, motion);
    return;
  }

  // External upward velocity guard.
  if (state.player.y_vel < 0) {
    state.player.is_airborne = true;
    state.player.is_physics_active = true;
    return;
  }

  // 2. Grounded horizontal walk & 1-tick turn-in-place (1000:2548..2570).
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

  // 3. Floor support & ledge walk-off (1000:2570..25ba).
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
      return;
    }
    state.player.is_airborne = false;
    state.player.is_physics_active = false;
  }

  replenish_jump_counter_epilogue(state, motion);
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
  run_airborne_physics_body(state, effective_motion, collision);
  replenish_jump_counter_epilogue(state, motion);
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
