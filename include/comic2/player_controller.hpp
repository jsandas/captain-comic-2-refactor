#pragma once

#include <cstdint>

#include "comic2/game_state.hpp"
#include "comic2/tile_collision.hpp"

namespace comic2 {

inline constexpr std::uint8_t kActionModeBlaster =
    0U; // Row 0 (Y=0x5E) Blastola Cola
inline constexpr std::uint8_t kActionModePickaxe =
    1U; // Row 1 (Y=0x77, DS:0x021D, 0x9EAA)
inline constexpr std::uint8_t kActionModeJetpack =
    2U; // Row 2 (Y=0x90, DS:0x021E, 0x9F50)
inline constexpr std::uint8_t kActionModeWand =
    3U; // Row 3 (Y=0xA9, DS:0x021F, 0x9FF6)

// Authentic DOS 8086 constants verified from
// reference/comic2/comic2_standalone.asm:
// - player_update_physics (1000:2a10):
//     sub word [0x894], 0x7  -> jump impulse per tick: -7
//     add CX, 0x5            -> gravity acceleration per tick: +5
//     cmp CX, 0x17           -> terminal fall velocity: 23 (0x17)
//     cmp CX, -5 / 5         -> air drift limits: [-5, 5]
// - player_do_jump (1000:2d61):
//     add BX, 0xd            -> feet probe Y offset: 13
// - loc_243f / loc_2698:
//     [DS:0x0899]            -> default max jump capacity: 5 ticks (6 with
//     boots)
// - loc_2484:
//     mov word [0x894], 0x5  -> fall start velocity: 5
inline constexpr std::int16_t kOriginalDosWalkStep = 8;
inline constexpr std::int16_t kOriginalDosJumpImpulse = -7;
inline constexpr std::int16_t kOriginalDosAirDriftStep = 1;
inline constexpr std::int16_t kOriginalDosMaxAirDrift = 5;
inline constexpr std::int16_t kOriginalDosGravityPerTick = 5;
inline constexpr std::int16_t kOriginalDosMaxFallSpeed = 23;
inline constexpr std::int16_t kOriginalDosFallStartVelocity = 5;
inline constexpr std::int16_t kOriginalDosFeetProbeOffsetY = 13;
inline constexpr std::uint8_t kOriginalDosDefaultJumpTicks = 5;

struct PlayerMotionConfig {
  std::int16_t walk_step = 8;
  std::int16_t jump_impulse = -7;
  std::int16_t air_drift_step = 1;
  std::int16_t max_air_drift = 5;
  std::int16_t gravity_per_tick = 5;
  std::int16_t max_fall_speed = 23;
  std::int16_t fall_start_velocity = 5;
  std::int16_t feet_probe_offset_y = kOriginalDosFeetProbeOffsetY;
  std::uint8_t default_jump_ticks = 5;
  bool truncate_jump_on_release = true;
  bool accumulate_air_drift = true;
};

inline PlayerMotionConfig make_original_dos_motion_config() {
  return PlayerMotionConfig{
      .walk_step = kOriginalDosWalkStep,
      .jump_impulse = kOriginalDosJumpImpulse,
      .air_drift_step = kOriginalDosAirDriftStep,
      .max_air_drift = kOriginalDosMaxAirDrift,
      .gravity_per_tick = kOriginalDosGravityPerTick,
      .max_fall_speed = kOriginalDosMaxFallSpeed,
      .fall_start_velocity = kOriginalDosFallStartVelocity,
      .feet_probe_offset_y = kOriginalDosFeetProbeOffsetY,
      .default_jump_ticks = kOriginalDosDefaultJumpTicks,
      .truncate_jump_on_release = true,
      .accumulate_air_drift = true,
  };
}

inline std::uint16_t encode_fuel_bcd(std::uint8_t decimal_fuel) {
  const std::uint8_t clamped = decimal_fuel > 99U ? 99U : decimal_fuel;
  const std::uint8_t tens = static_cast<std::uint8_t>(clamped / 10U);
  const std::uint8_t ones = static_cast<std::uint8_t>(clamped % 10U);
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(tens) << 8U) |
                                    ones);
}

inline std::uint8_t decode_fuel_bcd(std::uint16_t bcd_fuel) {
  const std::uint8_t tens = static_cast<std::uint8_t>((bcd_fuel >> 8U) & 0xFFU);
  const std::uint8_t ones = static_cast<std::uint8_t>(bcd_fuel & 0xFFU);
  const std::uint16_t total =
      static_cast<std::uint16_t>(tens) * 10U + static_cast<std::uint16_t>(ones);
  return static_cast<std::uint8_t>(total > 99U ? 99U : total);
}

inline std::uint16_t decrement_fuel_bcd(std::uint16_t bcd_fuel) {
  if (bcd_fuel == 0U) {
    return 0U;
  }
  std::uint8_t ones = static_cast<std::uint8_t>(bcd_fuel & 0xFFU);
  std::uint8_t tens = static_cast<std::uint8_t>((bcd_fuel >> 8U) & 0xFFU);
  if (ones == 0U) {
    if (tens == 0U) {
      return 0U;
    }
    ones = 9U;
    --tens;
  } else {
    --ones;
  }
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(tens) << 8U) |
                                    ones);
}

PlayerMotionConfig
get_effective_motion_config(const RuntimeState &state,
                            const PlayerMotionConfig &motion);
bool player_check_jump_tile_collision(
    const RuntimeState &state, std::int16_t test_x, std::int16_t test_y,
    const TileCollisionConfig &collision,
    const PlayerMotionConfig &motion = make_original_dos_motion_config());
void run_player_frame_prologue(RuntimeState &state);
void start_timed_overlay_sprite(RuntimeState &state, std::uint8_t sprite_frame,
                                std::uint16_t required_item_ptr);
void step_timed_overlay_countdown(RuntimeState &state);
void replenish_jump_counter_epilogue(RuntimeState &state,
                                     const PlayerMotionConfig &motion);
bool move_left_step_grounded(RuntimeState &state,
                             const PlayerMotionConfig &motion,
                             const TileCollisionConfig &collision);
bool move_right_step_grounded(RuntimeState &state,
                              const PlayerMotionConfig &motion,
                              const TileCollisionConfig &collision);
bool move_player_left(RuntimeState &state, const PlayerMotionConfig &motion,
                      const TileCollisionConfig &collision);
bool move_player_right(RuntimeState &state, const PlayerMotionConfig &motion,
                       const TileCollisionConfig &collision);
void handle_water_entry(RuntimeState &state,
                        const TileCollisionConfig &collision = {});
void handle_water_exit(RuntimeState &state, bool with_jump);
bool move_left_step_swimming(RuntimeState &state,
                             const PlayerMotionConfig &motion,
                             const TileCollisionConfig &collision);
bool move_right_step_swimming(RuntimeState &state,
                              const PlayerMotionConfig &motion,
                              const TileCollisionConfig &collision);
void handle_swimming_movement(RuntimeState &state,
                              const PlayerMotionConfig &motion,
                              const TileCollisionConfig &collision);
bool cycle_player_action_mode(RuntimeState &state, std::int8_t delta);
void handle_jetpack_hover_mode(RuntimeState &state,
                               const PlayerMotionConfig &motion,
                               const TileCollisionConfig &collision);
bool try_enter_doorway(RuntimeState &state);
bool try_start_wand_action(RuntimeState &state);
void step_wand_action_lock(RuntimeState &state);
bool try_start_pickaxe_action(RuntimeState &state);
void step_pickaxe_action_lock(RuntimeState &state);
void update_transient_tile_effects(RuntimeState &state);
bool check_stage2_carrier_catch(RuntimeState &state);
bool is_planar_block_visible_in_playfield(
    std::int32_t world_x, std::int32_t world_y, std::int32_t sprite_w,
    std::int32_t sprite_h, std::int32_t camera_x, std::int32_t camera_y,
    std::int32_t vp_w, std::int32_t vp_h) noexcept;
void respawn_stage2_carrier_if_offscreen(RuntimeState &state);
void update_stage2_carrier(RuntimeState &state,
                           const TileCollisionConfig &collision = {});
void handle_stage2_carrier_mounted(RuntimeState &state,
                                   const PlayerMotionConfig &motion,
                                   const TileCollisionConfig &collision);
void handle_stage9_minecart_mounted(RuntimeState &state,
                                    const TileCollisionConfig &collision);
void apply_input_tick(RuntimeState &state, const PlayerMotionConfig &motion,
                      const TileCollisionConfig &collision = {});
void apply_grounded_physics_tick(RuntimeState &state,
                                 const PlayerMotionConfig &motion,
                                 const TileCollisionConfig &collision);
void apply_airborne_physics_tick(RuntimeState &state,
                                 const PlayerMotionConfig &motion,
                                 const TileCollisionConfig &collision);
void apply_physics_tick(RuntimeState &state, const PlayerMotionConfig &motion,
                        const TileCollisionConfig &collision);

} // namespace comic2
