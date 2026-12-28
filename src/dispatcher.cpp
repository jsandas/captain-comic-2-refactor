#include "comic2/dispatcher.hpp"

#include <algorithm>

#include "comic2/cheats.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/ui.hpp"

namespace comic2 {

namespace {
constexpr std::int16_t kDefaultViewportWidth =
    static_cast<std::int16_t>(EgaPlanarSurface::kDefaultWidthPixels);
constexpr std::int16_t kDefaultViewportHeight =
    static_cast<std::int16_t>(EgaPlanarSurface::kDefaultHeightRows);
} // namespace

DispatchStage GameDispatcher::choose_stage(const RuntimeState &state) {
  const auto &flags = state.flags;
  const auto &player = state.player;

  if (state.door_animation.active()) {
    return DispatchStage::LevelTransition;
  }

  if (state.transition_state.active) {
    return DispatchStage::InputHandling;
  }

  if (flags.level_transition_pending) {
    return DispatchStage::LevelTransition;
  }
  if (flags.special_logic1_active) {
    return DispatchStage::SpecialLogic1;
  }
  if (flags.special_logic2_active) {
    return DispatchStage::SpecialLogic2;
  }
  if (player.is_airborne) {
    return DispatchStage::AirbornePhysics;
  }
  if (flags.timed_overlay_pending) {
    return DispatchStage::TimedOverlay;
  }
  if (player.is_physics_active) {
    return DispatchStage::GroundedPhysics;
  }
  if (flags.player_special_state_active) {
    return DispatchStage::PlayerSpecialState;
  }
  if (player.is_animation_active) {
    return DispatchStage::PlayerAnimation;
  }
  if (player.is_attack_active) {
    return DispatchStage::AttackAnimation;
  }
  if (flags.distance_interaction_active) {
    return DispatchStage::DistanceInteraction;
  }
  if (flags.tile_hazard_triggered) {
    return DispatchStage::TileHazard;
  }
  return DispatchStage::InputHandling;
}

DispatchResult GameDispatcher::run_tick(RuntimeState &state) const {
  process_pending_cheat_commands(state);
  ++state.cheats.tick_counter;

  if (state.ui.npc_dialog_active) {
    record_stage(DispatchStage::InputHandling);
    if (state.input.last_dos_scancode == 0x1CU || state.ui.modal_confirmed) {
      state.ui.npc_dialog_active = false;
      state.ui.modal_active = false;
      state.ui.modal_prompt.clear();
      state.ui.modal_lines.clear();
      state.ui.modal_width_cells = 0U;
      state.ui.modal_height_cells = 0U;
      state.ui.modal_confirmed = false;
      state.input.last_dos_scancode = 0U;
    }
    ++state.player.frame_counter;
    return DispatchResult{.stage = DispatchStage::InputHandling,
                          .hook_executed = false};
  }

  // Authentic DOS inventory selector bar (1000:46E6..486F): freezes gameplay
  // while navigating the 13 bottom slots and choosing an item to drop.
  if (state.ui.inventory_bar_active) {
    record_stage(DispatchStage::InputHandling);
    step_inventory_bar(state);
    ++state.player.frame_counter;
    return DispatchResult{.stage = DispatchStage::InputHandling,
                          .hook_executed = false};
  }

  // Authentic DOS Stage 5 R3 6-zone teleporter panel (1000:6668..6805):
  // freezes gameplay while choosing a destination realm on the 2x3 grid.
  if (state.ui.teleporter_panel_active) {
    record_stage(DispatchStage::InputHandling);
    step_teleporter_panel(state);
    ++state.player.frame_counter;
    return DispatchResult{.stage = DispatchStage::InputHandling,
                          .hook_executed = false};
  }

  // Authentic DOS 7-frame crystal shatter loop (1000:401B..406E):
  // blocks gameplay across frames 0..6 (frame 0 is rendered on the trigger
  // tick; frames 1..6 advance here, then tick 7 deactivates and falls
  // through to finale_cutscene or normal gameplay with screen_shake_ticks).
  if (state.crystal_shatter_effect.active) {
    ++state.crystal_shatter_effect.frame;
    if (state.crystal_shatter_effect.frame < 7U) {
      record_stage(DispatchStage::InputHandling);
      ++state.player.frame_counter;
      return DispatchResult{.stage = DispatchStage::InputHandling,
                            .hook_executed = false};
    }
    state.crystal_shatter_effect = CrystalShatterEffect{};
  }

  // Authentic DOS 6-crystal rising beam finale cutscene (1000:409C..4205):
  // blocks gameplay until Comic is lifted offscreen to Level 0 Room 7.
  if (state.finale_cutscene.active) {
    record_stage(DispatchStage::InputHandling);
    step_finale_cutscene(state);
    ++state.player.frame_counter;
    return DispatchResult{.stage = DispatchStage::InputHandling,
                          .hook_executed = false};
  }

  const auto stage = choose_stage(state);
  record_stage(stage);
  const std::uint8_t prev_frame_counter = state.player.frame_counter;
  bool hook_executed = false;

  switch (stage) {
  case DispatchStage::LevelTransition:
    hook_executed = call_hook(level_transition_hook_, state);
    break;
  case DispatchStage::SpecialLogic1:
    hook_executed = call_hook(special_logic1_hook_, state);
    break;
  case DispatchStage::SpecialLogic2:
    hook_executed = call_hook(special_logic2_hook_, state);
    break;
  case DispatchStage::AirbornePhysics:
    hook_executed = call_hook(airborne_physics_hook_, state);
    break;
  case DispatchStage::TimedOverlay:
    hook_executed = call_hook(timed_overlay_hook_, state);
    break;
  case DispatchStage::GroundedPhysics:
    hook_executed = call_hook(grounded_physics_hook_, state);
    break;
  case DispatchStage::PlayerAnimation:
    hook_executed = call_hook(player_animation_hook_, state);
    break;
  case DispatchStage::AttackAnimation:
    hook_executed = call_hook(attack_animation_hook_, state);
    break;
  case DispatchStage::DistanceInteraction:
    hook_executed = call_hook(distance_interaction_hook_, state);
    break;
  case DispatchStage::TileHazard:
    hook_executed = call_hook(tile_hazard_hook_, state);
    break;
  case DispatchStage::PlayerSpecialState:
    hook_executed = call_hook(player_special_state_hook_, state);
    break;
  case DispatchStage::InputHandling:
    hook_executed = call_hook(input_handling_hook_, state);
    break;
  }

  // If crystal shatter was just triggered on this tick (frame 0), stop
  // processing the rest of the tick so frame 0 renders cleanly and gameplay
  // stays frozen across all 7 shatter frames (1000:401B..406E).
  if (state.crystal_shatter_effect.active) {
    ++state.player.frame_counter;
    return DispatchResult{.stage = stage, .hook_executed = hook_executed};
  }

  const std::int16_t vp_min_x = static_cast<std::int16_t>(state.camera_x);
  const std::int16_t vp_min_y = static_cast<std::int16_t>(state.camera_y);
  const std::int16_t vp_w = state.bezel_frame.has_value()
                                ? static_cast<std::int16_t>(kPlayfieldWidth)
                                : kDefaultViewportWidth;
  const std::int16_t vp_h = state.bezel_frame.has_value()
                                ? static_cast<std::int16_t>(kPlayfieldHeight)
                                : kDefaultViewportHeight;
  const std::int16_t room_max_x =
      (state.room_grid.tile_w > 0U)
          ? static_cast<std::int16_t>(std::max<std::int32_t>(
                static_cast<std::int32_t>(state.room_grid.tile_w) * 16 - 1,
                static_cast<std::int32_t>(vp_min_x) + vp_w))
          : static_cast<std::int16_t>(std::max<std::int32_t>(
                319, static_cast<std::int32_t>(vp_min_x) + vp_w));
  const std::int16_t room_max_y =
      (state.room_grid.tile_h > 0U)
          ? static_cast<std::int16_t>(std::max<std::int32_t>(
                static_cast<std::int32_t>(state.room_grid.tile_h) * 16 - 1,
                static_cast<std::int32_t>(vp_min_y) + vp_h))
          : static_cast<std::int16_t>(std::max<std::int32_t>(
                199, static_cast<std::int32_t>(vp_min_y) + vp_h));
  const ProjectileBounds bounds{
      .min_x = 0,
      .max_x = room_max_x,
      .min_y = 0,
      .max_y = room_max_y,
  };
  if (!state.door_animation.active()) {
    advance_runtime_projectiles(state, bounds, vp_min_x, vp_min_y, vp_w, vp_h);
  }

  if (stage != DispatchStage::LevelTransition &&
      !state.transition_state.active && !state.ui.game_over &&
      !state.level_complete) {
    // Authentic DOS order (1000:2657..279D): open inventory bar if requested,
    // collect visible room items (1000:2797), then update monsters and run
    // projectile/player contact (1000:279D).
    try_open_inventory_bar(state);
    update_room_collectibles(state);
    step_dropped_item_cooldown(state);
    step_crystal_shatter_and_screen_shake(state);
    update_entity_behaviors(state);
    apply_entity_combat(state);
    // DOS 1000:297F..2988: Stage 2 carrier offscreen check runs after screen
    // shake / entity updates, at render time.
    respawn_stage2_carrier_if_offscreen(state);

    // Ensure explosion puffs animate even while Comic is dematerializing.
    if (state.player.death_freeze_ticks > 0U) {
      update_transient_tile_effects(state);
    }

    // 1. Fireball meter counter [DS:0x08ea] (1000:26b1..26f4):
    // - When Fire is not held ([cs:0x25d] != 1) or active mode [0x896] != 0,
    //   calls hud_draw_number_word (1000:3ace), incrementing [0x8ea] up to
    //   0x17 (23).
    // - When Fire is held in mode 0 ([0x896] == 0) and [0x8ea] > 0, calls
    //   hud_draw_char (1000:3b12), decrementing [0x8ea].
    const bool mode0_active = (state.player.active_action_mode == 0U) &&
                              (state.ui.active_mode_mask == 0U ||
                               (state.ui.active_mode_mask & 0x01U) != 0U) &&
                              state.player.active_mode_effect <= 1U;
    if (!state.input.fire_pressed || !mode0_active) {
      if (state.player.fireball_meter_counter < 0x17U) {
        ++state.player.fireball_meter_counter;
      }
    } else if (state.player.fireball_meter_counter > 0U) {
      --state.player.fireball_meter_counter;
    }

    // 2. Shield meter 12-tick fill animation [DS:0x08ed] -> [DS:0x08eb]
    // (1000:29c9..29d4 -> hud_flash_item at 1000:3b51):
    if (state.player.shield_fill_countdown > 0U) {
      --state.player.shield_fill_countdown;
      if (state.player.shield_meter_subbars < 12U) {
        ++state.player.shield_meter_subbars;
      }
    }

    // 3. Advance frame_counter [DS:0x962b] (1000:2351) and timed overlay
    // countdown [DS:0x091e] (1000:2953..2965) on non-physics dispatch frames.
    if (state.player.frame_counter == prev_frame_counter) {
      ++state.player.frame_counter;
      if (stage != DispatchStage::TimedOverlay) {
        step_timed_overlay_countdown(state);
      }
    }
  }

  return DispatchResult{.stage = stage, .hook_executed = hook_executed};
}

std::size_t GameDispatcher::run_cheat_commands(RuntimeState &state) {
  return process_pending_cheat_commands(state);
}

bool GameDispatcher::call_hook(const StageHook &hook, RuntimeState &state) {
  if (!hook) {
    return false;
  }
  hook(state);
  return true;
}

void GameDispatcher::record_stage(DispatchStage stage) const {
  if (!trace_enabled_) {
    return;
  }
  trace_log_.push_back(stage);
}

const char *to_string(DispatchStage stage) noexcept {
  switch (stage) {
  case DispatchStage::LevelTransition:
    return "LevelTransition";
  case DispatchStage::SpecialLogic1:
    return "SpecialLogic1";
  case DispatchStage::SpecialLogic2:
    return "SpecialLogic2";
  case DispatchStage::AirbornePhysics:
    return "AirbornePhysics";
  case DispatchStage::TimedOverlay:
    return "TimedOverlay";
  case DispatchStage::GroundedPhysics:
    return "GroundedPhysics";
  case DispatchStage::PlayerAnimation:
    return "PlayerAnimation";
  case DispatchStage::AttackAnimation:
    return "AttackAnimation";
  case DispatchStage::DistanceInteraction:
    return "DistanceInteraction";
  case DispatchStage::TileHazard:
    return "TileHazard";
  case DispatchStage::PlayerSpecialState:
    return "PlayerSpecialState";
  case DispatchStage::InputHandling:
    return "InputHandling";
  }
  return "Unknown";
}

} // namespace comic2
