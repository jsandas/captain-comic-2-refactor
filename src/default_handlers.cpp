#include "comic2/default_handlers.hpp"

#include <algorithm>
#include <limits>
#include <utility>

#include "comic2/audio.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"

namespace comic2 {

namespace {

const PlayerMotionConfig kDefaultMotion = make_original_dos_motion_config();
constexpr std::int16_t kViewportWidthPixels = 320;
constexpr std::int16_t kViewportHeightPixels = 200;
constexpr std::int16_t kPlayerHeightPixels = 32;
constexpr TileCollisionConfig kDefaultCollision{
    .floor_tile_threshold = 0x2A,
    .ceiling_tile_threshold = 0x1C,
    .hazard_tile_min = 0xF0,
    .hazard_tile_max = 0xFF,
};

bool has_floor_support_data(const RuntimeState &state) {
  const auto &grid = state.room_grid;
  if (grid.tile_w == 0 || grid.tile_h == 0) {
    return false;
  }

  if (grid.row_pointers.size() < grid.tile_h) {
    return false;
  }

  const std::size_t last_row =
      static_cast<std::size_t>(grid.row_pointers[grid.tile_h - 1]);
  const std::size_t min_required = last_row + grid.tile_w;
  return grid.tile_data.size() >= min_required;
}

void check_player_pit_death(RuntimeState &state) {
  if (state.cheats.debug_enabled &&
      (state.cheats.god_mode || state.cheats.noclip)) {
    return;
  }
  if (!has_floor_support_data(state) || state.player.hp == 0) {
    return;
  }
  const std::int16_t room_height_px =
      static_cast<std::int16_t>(state.room_grid.tile_h * 16);
  if (state.player.y > room_height_px) {
    state.player.hp = 0;
    state.player.death_timer_ticks = 3;
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Death);
    state.player.is_animation_active = true;
    state.transition_state.player_frozen = true;
    state.flags.player_special_state_active = true;
    queue_audio_event(state, AudioEvent::Death);
  }
}

enum class TransitionZoneSide : std::uint8_t {
  LeftEdge,
  RightEdge,
  Interior,
};

TransitionZoneSide classify_transition_zone_side(const RuntimeState &state,
                                                 const RoomTransitionZone &zone,
                                                 std::int16_t room_width) {
  if (zone.x <= 0) {
    return TransitionZoneSide::LeftEdge;
  }

  const std::int16_t player_width = state.player.is_swimming ? 32 : 16;
  if (state.room_grid.tile_w > 0) {
    return zone.x < static_cast<std::int16_t>(room_width - player_width)
               ? TransitionZoneSide::Interior
               : TransitionZoneSide::RightEdge;
  }

  if (!state.player.is_swimming && state.level_data != nullptr &&
      state.current_room < state.level_data->transition_zones.size()) {
    const auto &room_zones =
        state.level_data->transition_zones[state.current_room];
    const bool has_zone_further_right = std::any_of(
        room_zones.begin(), room_zones.end(),
        [&](const RoomTransitionZone &other) { return other.x > zone.x; });
    if (has_zone_further_right) {
      return TransitionZoneSide::Interior;
    }
  }

  return TransitionZoneSide::RightEdge;
}

std::int8_t horizontal_approach_dir(const RuntimeState &state) {
  if (state.player.x_vel != 0) {
    return state.player.x_vel < 0 ? -1 : 1;
  }
  if (state.player.last_step_dir != 0) {
    return state.player.last_step_dir < 0 ? -1 : 1;
  }
  if (state.input.left_pressed != state.input.right_pressed) {
    return state.input.left_pressed ? -1 : 1;
  }
  return 0;
}

bool is_moving_into_transition_zone(const RuntimeState &state,
                                    const RoomTransitionZone &zone,
                                    std::int16_t room_width) {
  if (state.carrier.state == 2U || state.minecart.state == 2U) {
    return true;
  }

  const std::int8_t horiz_dir = horizontal_approach_dir(state);
  switch (classify_transition_zone_side(state, zone, room_width)) {
  case TransitionZoneSide::LeftEdge:
    return horiz_dir < 0;
  case TransitionZoneSide::RightEdge:
    return horiz_dir > 0;
  case TransitionZoneSide::Interior: {
    const bool moving_vertically = state.player.is_airborne ||
                                   state.player.y_vel != 0 ||
                                   state.player.prev_y_vel != 0;
    const bool warped_into_zone = state.input.teleport_pressed &&
                                  (state.player.x != state.room_entrance_x ||
                                   state.player.y != state.room_entrance_y);
    return horiz_dir != 0 || moving_vertically || warped_into_zone;
  }
  }
  return false;
}

void update_room_transition_from_player_bounds(RuntimeState &state) {
  const std::int16_t room_width =
      state.room_grid.tile_w > 0
          ? static_cast<std::int16_t>(state.room_grid.tile_w * 16)
          : static_cast<std::int16_t>(kViewportWidthPixels);
  if (state.level_data != nullptr) {

    std::optional<RoomTransitionZone> matched_zone = check_room_transition_zone(
        state.current_level, state.current_room, state.player.x, state.player.y,
        state.story_script_progress);

    if (!matched_zone.has_value() && state.player.x <= 0) {
      matched_zone = check_room_transition_zone(
          state.current_level, state.current_room, 0, state.player.y,
          state.story_script_progress);
    }
    const std::int16_t right_edge_x = static_cast<std::int16_t>(
        room_width - (state.player.is_swimming ? 32 : 16));
    if (!matched_zone.has_value() && state.player.x >= right_edge_x) {
      matched_zone = check_room_transition_zone(
          state.current_level, state.current_room, right_edge_x, state.player.y,
          state.story_script_progress);
      if (!matched_zone.has_value() &&
          right_edge_x != static_cast<std::int16_t>(room_width - 16)) {
        matched_zone = check_room_transition_zone(
            state.current_level, state.current_room,
            static_cast<std::int16_t>(room_width - 16), state.player.y,
            state.story_script_progress);
      }
      if (!matched_zone.has_value()) {
        matched_zone = check_room_transition_zone(
            state.current_level, state.current_room, room_width, state.player.y,
            state.story_script_progress);
      }
    }

    if (matched_zone.has_value() && matched_zone->target_level != 0xFFFF) {
      if (!is_moving_into_transition_zone(state, *matched_zone, room_width)) {
        return;
      }

      std::int16_t target_x = 0;
      std::optional<std::int16_t> target_y;

      const auto *target_lvl_data =
          get_level_runtime_data(matched_zone->target_level);
      if (target_lvl_data != nullptr &&
          matched_zone->target_room <
              target_lvl_data->transition_zones.size()) {
        const auto &target_zones =
            target_lvl_data->transition_zones[matched_zone->target_room];
        if (matched_zone->spawn_index < target_zones.size()) {
          // List B ([0x6f4], 12-byte records; 1000:2210-2241) spawns at
          // spawn_zone.x ([cs:SI]) and spawn_zone.y_max ([cs:SI+0x04])
          // verbatim, unlike List A 18-byte doorways (1000:2164-2185 in
          // player_controller.cpp) which add width >> 1.
          const auto &spawn_zone = target_zones[matched_zone->spawn_index];
          target_x = spawn_zone.x;
          target_y = spawn_zone.y_max;
        }
      }

      state.pending_room_transition = PendingRoomTransition{
          .target_room = matched_zone->target_room,
          .target_player_x = target_x,
          .target_level = matched_zone->target_level,
          .target_player_y = target_y,
      };
      state.flags.level_transition_pending = true;
      return;
    }
  }

  if (state.player.x < 0) {
    if (state.current_room == 0) {
      state.player.x = 0;
      return;
    }

    state.pending_room_transition = PendingRoomTransition{
        .target_room = static_cast<std::uint16_t>(state.current_room - 1),
        .target_player_x = static_cast<std::int16_t>(std::max<std::int32_t>(
            0, static_cast<std::int32_t>(room_width) - 16)),
        .target_level = std::nullopt,
        .target_player_y = std::nullopt,
    };
    state.flags.level_transition_pending = true;
    return;
  }

  if (state.player.x >= room_width) {
    state.pending_room_transition = PendingRoomTransition{
        .target_room = static_cast<std::uint16_t>(state.current_room + 1),
        .target_player_x = 0,
        .target_level = std::nullopt,
        .target_player_y = std::nullopt,
    };
    state.flags.level_transition_pending = true;
  }
}

void complete_pending_room_transition(RuntimeState &state) {
  auto &transition = state.transition_state;
  if (transition.completed) {
    return;
  }

  transition.completed = true;
  transition.active = false;
  transition.player_frozen = false;

  state.current_room = transition.target_room;
  state.is_dark_room =
      is_cavern_room_dark(state.current_level, state.current_room);
  update_room_lighting_palette(state);
  state.player.x = align_player_x_to_grid(transition.target_player_x);
  // DOS map_load_room (1000:1b8d) preserves [0x89d] (is_swimming) across
  // underwater room transitions; handle_swimming_movement (1000:2fa9..2feb)
  // automatically exits swimming on the first tick in a dry room.
  const std::int16_t player_h =
      state.player.is_swimming ? 16 : kPlayerHeightPixels;
  const std::int16_t max_y =
      state.room_grid.tile_h > 0
          ? static_cast<std::int16_t>(std::max<std::int32_t>(
                0, static_cast<std::int32_t>(state.room_grid.tile_h) * 16 -
                       player_h))
          : static_cast<std::int16_t>(kViewportHeightPixels - player_h);
  state.player.y =
      std::clamp(state.player.y, static_cast<std::int16_t>(0), max_y);
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.is_hover_active = false;
  state.player.drop_through_ticks = 0;
  state.player.can_land_on_platform = true;
  state.player.teleport_on_land = false;
  state.player.prev_y_vel = 0;
  state.player.on_ice = false;
  state.player.last_step_dir = 0;
  state.player.wand_action_active = false;
  state.player.pickaxe_action_active = false;
  state.player.action_lock_ticks = 0;
  state.player.death_freeze_ticks = 0;
  state.player.splash_overlay = SplashOverlayState{};
  state.transient_tile_effects = {};
  state.ui.npc_dialog_active = false;
  state.room_entrance_x = state.player.x;
  state.room_entrance_y = state.player.y;
  state.warp_beacon = std::nullopt;
}

void advance_transition_state(RuntimeState &state) {
  auto &transition = state.transition_state;
  if (!transition.active) {
    transition.player_frozen = false;
    return;
  }

  constexpr std::uint16_t kTransitionDurationTicks = 32;

  transition.player_frozen = true;
  transition.frame_index =
      static_cast<std::uint16_t>(transition.frame_index + 1U);
  transition.tick_count =
      static_cast<std::uint16_t>(transition.tick_count + 1U);
  if (transition.tick_count >= kTransitionDurationTicks) {
    transition.active = false;
    transition.player_frozen = false;
    return;
  }

  const std::int32_t vp_h =
      state.bezel_frame.has_value() ? kPlayfieldHeight : kViewportHeightPixels;
  camera_update_y_follow_comic_clamped(
      state, vp_h, std::max<std::int32_t>(0, state.room_grid.tile_h * 16),
      kCameraCenterOffsetY);
}

void apply_default_airborne_physics(RuntimeState &state) {
  apply_airborne_physics_tick(state, kDefaultMotion, kDefaultCollision);
  update_player_mode_cycle(state);
  update_room_transition_from_player_bounds(state);
  check_player_pit_death(state);
}

void detect_proximity_room_event_trigger(RuntimeState &state) {
  if (state.flags.room_event_triggered || state.ui.room_event_consumed) {
    return;
  }

  for (const auto &mapped_object : state.mapped_objects) {
    if ((mapped_object.state_flags & 0x0001U) == 0U) {
      continue;
    }

    const std::int16_t object_left =
        static_cast<std::int16_t>(mapped_object.world_x);
    const std::int16_t object_top =
        static_cast<std::int16_t>(mapped_object.world_y);
    const std::int16_t object_right = object_left + 16;
    const std::int16_t object_bottom = object_top + 16;

    const std::int16_t player_left = state.player.x;
    const std::int16_t player_top = state.player.y;
    const std::int16_t player_right = player_left + 16;
    const std::int16_t player_bottom = player_top + 32;

    const bool overlaps =
        (object_right > player_left) && (object_left < player_right) &&
        (object_bottom > player_top) && (object_top < player_bottom);
    if (overlaps) {
      state.triggered_event_descriptor = mapped_object.descriptor_ptr;
      state.flags.room_event_triggered = true;
      return;
    }
  }
}

void queue_room_event_message(RuntimeState &state) {
  if (!state.flags.room_event_triggered) {
    return;
  }

  if (state.ui.room_event_consumed) {
    state.flags.room_event_triggered = false;
    return;
  }

  state.flags.room_event_triggered = false;
  if (!state.ui.pending_event_message.empty()) {
    return;
  }

  state.ui.room_event_consumed = true;
  state.ui.room_event_modal_active = true;
  if (!ent_process_interaction_script_and_queue_message(
          state, state.triggered_event_descriptor)) {
    state.ui.pending_event_message = "Room Event Triggered";
  }
}

std::string interaction_message_for_descriptor(std::uint16_t descriptor_ptr) {
  switch (descriptor_ptr) {
  case 0x8976:
    return "Room Event Triggered";
  case 0x8C50:
    return "Object Interaction";
  case 0x921B:
    return "Object Interaction";
  case 0x930A:
    return "Object Interaction";
  default:
    return "Object Interaction";
  }
}

void handle_mapped_object_interaction(RuntimeState &state) {
  if (state.ui.room_event_consumed) {
    return;
  }

  for (const auto &mapped_object : state.mapped_objects) {
    if ((mapped_object.state_flags & 0x0002U) == 0U) {
      continue;
    }

    const std::int16_t object_left =
        static_cast<std::int16_t>(mapped_object.world_x);
    const std::int16_t object_top =
        static_cast<std::int16_t>(mapped_object.world_y);
    const std::int16_t object_right = object_left + 16;
    const std::int16_t object_bottom = object_top + 16;

    const std::int16_t player_left = state.player.x;
    const std::int16_t player_top = state.player.y;
    const std::int16_t player_right = player_left + 16;
    const std::int16_t player_bottom = player_top + 32;

    const bool overlaps =
        (object_right > player_left) && (object_left < player_right) &&
        (object_bottom > player_top) && (object_top < player_bottom);
    if (overlaps) {
      if (state.ui.pending_event_message.empty()) {
        if (!ent_process_interaction_script_and_queue_message(
                state, mapped_object.descriptor_ptr)) {
          state.ui.pending_event_message =
              interaction_message_for_descriptor(mapped_object.descriptor_ptr);
        }
      }
      return;
    }
  }
}

void show_pending_room_event_message(RuntimeState &state) {
  if (state.ui.pending_event_message.empty() || state.ui.modal_active) {
    return;
  }

  state.ui.modal_active = true;
  state.ui.modal_prompt = state.ui.pending_event_message;
  state.ui.pending_event_message.clear();
  state.ui.modal_game_over = false;
  state.ui.level_complete_modal = false;
  state.transition_state.player_frozen = true;
}

void apply_default_grounded_physics(RuntimeState &state) {
  apply_grounded_physics_tick(state, kDefaultMotion, kDefaultCollision);
  if (!state.transition_state.player_frozen &&
      state.player.death_freeze_ticks == 0U && state.input.fire_pressed &&
      !state.player.is_swimming && !state.player.is_hover_active &&
      state.carrier.state <= 1U && state.minecart.state <= 1U) {
    // Authentic DOS mode dispatch (1000:26c8..2714):
    // Mode 1 (Pickaxe, DS:0x021D) -> 1000:30c6, Mode 3 (Wand, DS:0x021F) ->
    // 1000:3468.
    if (state.player.active_action_mode == kActionModePickaxe) {
      try_start_wand_action(state);
    } else if (state.player.active_action_mode == kActionModeWand) {
      try_start_pickaxe_action(state);
    }
  }
  update_player_mode_cycle(state);
  update_room_transition_from_player_bounds(state);
  check_player_pit_death(state);
}

void reset_runtime_for_new_game(RuntimeState &state) {
  state.player = PlayerState{};
  state.player.x = 64;
  state.player.y = 96;
  state.player.is_physics_active = true;
  state.player.facing_right = true;
  state.player.hp = 12;
  state.player.firepower = 1;
  state.player.gems = 0;
  state.player.lives = 3;
  state.player.invuln_ticks = 0;
  state.room_entrance_x = 64;
  state.room_entrance_y = 96;
  state.warp_beacon = std::nullopt;
  state.current_room = 0;
  state.current_level = 0;
  state.level_data = get_level_runtime_data(0);
  state.level_complete = false;
  state.level_completion_gems_required = 0;
  state.pending_room_transition.reset();
  state.flags = DispatcherFlags{};
  state.ui = UiState{};
  state.progression = ProgressionState{};
  state.transition_state = RoomTransitionState{};
  state.door_animation = DoorAnimationState{};
  state.projectiles.clear();
  state.projectile_impact_sparks.clear();
  state.runtime_slots.clear();
  state.active_entities.clear();
  state.mapped_objects.clear();
  state.room_monsters.clear();
  state.stage_boss_alive.fill(1U);
  state.current_room_boss_alive = 1U;
  state.boss_hp = 0U;
  state.active_monster_count = 0U;
  state.carrier = CarrierState{};
  state.minecart = MinecartState{};
  state.transient_tile_effects = {};
  state.unlocked_door_ptrs.clear();
  state.activation_state = EntityActivationState{};
  state.activation_toggle = 1;
  state.camera_x = 0;
  state.camera_y = 0;
  reset_world_collectibles(state);
}

void reset_player_state_for_level_entry(RuntimeState &state) {
  state.player.x = 64;
  state.player.y = 96;
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;
  state.player.is_swimming = false;
  state.player.is_hover_active = false;
  state.player.drop_through_ticks = 0;
  state.player.can_land_on_platform = true;
  state.player.teleport_on_land = false;
  state.player.prev_y_vel = 0;
  state.player.on_ice = false;
  state.player.last_step_dir = 0;
  state.player.wand_action_active = false;
  state.player.pickaxe_action_active = false;
  state.player.action_lock_ticks = 0;
  state.player.death_freeze_ticks = 0;
  state.player.splash_overlay = SplashOverlayState{};
  state.transient_tile_effects = {};
  state.player.is_animation_active = false;
  state.player.is_attack_active = false;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  state.player.animation_frame = 0;
  state.player.animation_ticks = 0;
  state.player.attack_overlay_ticks = 0;
  state.player.death_timer_ticks = 0;
  state.player.overlay_active = false;
  state.player.overlay_ticks = 0;
  state.player.overlay_sprite_frame = 0;
  state.player.overlay_required_item_ptr = 0U;
  state.player.active_mode_effect = 0;
  state.player.mode_effect_ticks = 0;
  state.player.invuln_ticks = 0;
  state.player.damage_recoil_ticks = 0;
  state.player.facing_right = true;
  state.player.hp = 12;
  state.player.fireball_meter_counter = 0U;
  state.player.shield_meter_subbars = 0U;
  state.player.shield_fill_countdown = 12U;
  if (state.player.fuel < 25U) {
    state.player.fuel = 25U;
  }
  state.transition_state = RoomTransitionState{};
  state.door_animation = DoorAnimationState{};
  state.flags.level_transition_pending = false;
  state.flags.player_special_state_active = false;
  state.flags.room_event_triggered = false;
  state.flags.timed_overlay_pending = false;
  state.flags.distance_interaction_active = false;
  state.flags.special_logic1_active = false;
  state.flags.special_logic2_active = false;
  state.flags.tile_hazard_triggered = false;
  state.pending_room_transition.reset();
  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  state.ui.modal_lines.clear();
  state.ui.modal_width_cells = 0;
  state.ui.modal_height_cells = 0;
  state.ui.modal_confirmed = false;
  state.ui.modal_game_over = false;
  state.ui.game_over = false;
  state.ui.level_complete_modal = false;
  state.ui.pending_event_message.clear();
  state.ui.room_event_consumed = false;
  state.ui.room_event_modal_active = false;
  state.ui.npc_dialog_active = false;
  state.level_complete = false;
  state.level_completion_gems_required = 0;
  state.projectiles.clear();
  state.runtime_slots.clear();
  state.active_entities.clear();
  state.mapped_objects.clear();
  state.room_monsters.clear();
  state.boss_hp = 0U;
  state.active_monster_count = 0U;
  state.carrier = CarrierState{};
  state.minecart = MinecartState{};
  state.transient_tile_effects = {};
  state.activation_state = EntityActivationState{};
  state.activation_toggle = 1;
  state.camera_x = 0;
  state.camera_y = 0;
}

} // namespace

void reset_player_respawn_state(RuntimeState &state) {
  state.player.hp = 12;
  state.player.fireball_meter_counter = 0;
  state.player.shield_meter_subbars = 0;
  state.player.shield_fill_countdown = 12;
  if (state.player.fuel < 25U) {
    state.player.fuel = 25U;
  }
  state.player.x = 160;
  state.player.y = 160;
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.is_swimming = false;
  state.player.is_hover_active = false;
  state.player.drop_through_ticks = 0;
  state.player.can_land_on_platform = true;
  state.player.teleport_on_land = false;
  state.player.prev_y_vel = 0;
  state.player.on_ice = false;
  state.player.last_step_dir = 0;
  state.player.wand_action_active = false;
  state.player.pickaxe_action_active = false;
  state.player.action_lock_ticks = 0;
  state.player.death_freeze_ticks = 0;
  state.player.splash_overlay = SplashOverlayState{};
  state.transient_tile_effects = {};
  state.player.invuln_ticks = 0;
  state.player.damage_recoil_ticks = 0;
  state.player.death_timer_ticks = 0;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  state.player.animation_frame = 0;
  state.player.animation_ticks = 0;
  state.player.is_animation_active = false;
  state.player.is_attack_active = false;
  state.player.attack_overlay_ticks = 0;
  state.player.overlay_active = false;
  state.player.overlay_ticks = 0;
  state.player.overlay_sprite_frame = 0;
  state.player.overlay_required_item_ptr = 0U;
  state.player.active_mode_effect = 0;
  state.player.mode_effect_ticks = 0;
  state.player.is_physics_active = true;
  state.transition_state.player_frozen = false;
  state.door_animation = DoorAnimationState{};
  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  state.ui.modal_lines.clear();
  state.ui.modal_width_cells = 0;
  state.ui.modal_height_cells = 0;
  state.ui.modal_game_over = false;
  state.ui.game_over = false;
  state.ui.level_complete_modal = false;
  state.ui.pending_event_message.clear();
  state.ui.room_event_modal_active = false;
  state.ui.npc_dialog_active = false;
  state.level_complete = false;
  state.level_completion_gems_required = 0;
  state.flags.player_special_state_active = false;
}

void handle_level_transition(RuntimeState &state) {
  if (state.door_animation.active()) {
    ++state.door_animation.tick;
    switch (state.door_animation.phase) {
    case DoorAnimationPhase::SlidingEnter:
      if (state.door_animation.tick < 5U) {
        return;
      }
      state.door_animation = DoorAnimationState{};
      break;
    case DoorAnimationPhase::WaterfallEnter:
      if (state.door_animation.tick < 2U) {
        return;
      }
      state.door_animation = DoorAnimationState{};
      break;
    case DoorAnimationPhase::SlidingExit:
      if (state.door_animation.tick == 2U) {
        queue_audio_event(state, AudioEvent::DoorOpen);
      }
      if (state.door_animation.tick < 6U) {
        return;
      }
      state.door_animation = DoorAnimationState{};
      // DOS parity: 1000:21a9 clears cs:0x25a (up key) and 1000:2539 sets
      // door cooldown [0x962a] = 5 upon doorway entry.
      state.input.up_pressed = false;
      state.player.door_cooldown = 5U;
      return;
    case DoorAnimationPhase::TeleportBeamOut:
      // DOS 1000:3E98..3F08 (snd_play_teleport): 20-frame beam-out sequence;
      // ticks 0..9 Comic stands, tick 10 queues 0x97CC and starts 9 rising
      // beam frames (ticks 10..18), tick 19 empty, tick 20 loads destination.
      if (state.door_animation.tick == 10U) {
        queue_audio_event(state, AudioEvent::TeleportBeamOut);
      }
      if (state.door_animation.tick < 20U) {
        return;
      }
      state.door_animation = DoorAnimationState{};
      break;
    case DoorAnimationPhase::TeleportBeamIn:
      // DOS 1000:3E1F..3E97 (snd_play_door_open): 24-frame beam-in sequence;
      // tick 10 queues 0x9764, ticks 15..23 draw 9 reverse beam frames (8..0),
      // tick 24 clears death_freeze/airborne/teleport_on_land and optionally
      // sets pedestal_suppress [0x291] = 1 (1000:21E0..21EE).
      if (state.door_animation.tick == 10U) {
        queue_audio_event(state, AudioEvent::TeleportBeamIn);
      }
      if (state.door_animation.tick < 24U) {
        return;
      }
      {
        const bool suppress =
            state.door_animation.set_pedestal_suppress_on_finish;
        state.door_animation = DoorAnimationState{};
        state.player.is_airborne = false;
        state.player.is_physics_active = false;
        state.player.teleport_on_land = false;
        if (suppress) {
          state.player.pedestal_suppress = true;
        }
      }
      return;
    case DoorAnimationPhase::None:
      break;
    }
  } else if (state.pending_room_transition.has_value() &&
             state.pending_room_transition->has_source_door_anim) {
    auto &pending_ref = *state.pending_room_transition;
    pending_ref.has_source_door_anim = false;
    state.door_animation = DoorAnimationState{
        .phase = pending_ref.source_door_is_waterfall
                     ? DoorAnimationPhase::WaterfallEnter
                     : DoorAnimationPhase::SlidingEnter,
        .tick = pending_ref.source_door_is_waterfall ? std::uint8_t{0U}
                                                     : std::uint8_t{1U},
        .door_x = pending_ref.source_door_x,
        .door_y = pending_ref.source_door_y,
        .tile_tl = pending_ref.source_tile_tl,
        .tile_bl = pending_ref.source_tile_bl,
        .tile_tr = pending_ref.source_tile_tr,
        .tile_br = pending_ref.source_tile_br,
    };
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    return;
  } else if (state.pending_room_transition.has_value() &&
             state.pending_room_transition->has_source_teleport_beam_out) {
    auto &pending_ref = *state.pending_room_transition;
    pending_ref.has_source_teleport_beam_out = false;
    state.door_animation = DoorAnimationState{
        .phase = DoorAnimationPhase::TeleportBeamOut,
        .tick = 0U,
    };
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    return;
  }

  const auto pending = state.pending_room_transition;
  state.flags.level_transition_pending = false;
  state.pending_room_transition.reset();
  if (!pending.has_value()) {
    return;
  }

  // DOS 1000:2121 (snd_play_hit = SlidingEnter) -> 1000:213A..213D ->
  // 1000:2198..21B5 (snd_play_blast = SlidingExit): e.g. Level 11 R7 Time
  // Machine door without Clock placed replays the door exit animation in the
  // current room without reloading or leaving the room.
  if (pending->stay_in_current_room) {
    if (pending->has_arrival_door_anim) {
      state.door_animation = DoorAnimationState{
          .phase = DoorAnimationPhase::SlidingExit,
          .tick = 0U,
          .door_x = pending->arrival_door_x,
          .door_y = pending->arrival_door_y,
          .tile_tl = pending->arrival_tile_tl,
          .tile_bl = pending->arrival_tile_bl,
          .tile_tr = pending->arrival_tile_tr,
          .tile_br = pending->arrival_tile_br,
      };
      state.player.animation_state =
          static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    } else if (pending->play_arrival_door_audio) {
      queue_audio_event(state, AudioEvent::DoorOpen);
    }
    return;
  }

  RuntimeState candidate_state = state;
  const std::uint16_t prev_level = state.current_level;
  const std::uint16_t target_level =
      pending->target_level.value_or(state.current_level);
  const bool level_changed = (prev_level != target_level);
  const std::int16_t aligned_target_x =
      align_player_x_to_grid(pending->target_player_x);
  candidate_state.player.x = aligned_target_x;
  if (pending->target_player_y.has_value()) {
    candidate_state.player.y = *pending->target_player_y;
  }
  if (pending->set_facing_right_on_arrival) {
    candidate_state.player.facing_right = true;
  }
  candidate_state.level_data = get_level_runtime_data(target_level);

  bool loaded = false;
  if (!candidate_state.assets_root.empty()) {
    loaded = load_room_tilemap_from_asset_root(
        candidate_state, candidate_state.assets_root, target_level,
        pending->target_room);
  }
  if (!loaded && !candidate_state.room_resource_bytes.empty()) {
    loaded = load_room_tilemap_from_resource_buffer(
        candidate_state, candidate_state.room_resource_bytes, target_level,
        pending->target_room);
  }

  const std::uint16_t effect_type =
      static_cast<std::uint16_t>((pending->target_room + target_level) % 2U);

  if (loaded) {
    // Asset-backed room loads complete immediately without a multi-tick
    // transition pause (matching original DOS room switch behavior).
    candidate_state.transition_state.completed = false;
    candidate_state.transition_state.target_room = pending->target_room;
    candidate_state.transition_state.target_player_x = aligned_target_x;
    candidate_state.transition_state.effect_type = effect_type;
    candidate_state.transition_state.frame_index = 0;
    candidate_state.transition_state.tick_count = 0;
    complete_pending_room_transition(candidate_state);
    init_room_entry_mounted_vehicles(candidate_state);
    const std::int32_t vp_w = candidate_state.bezel_frame.has_value()
                                  ? kPlayfieldWidth
                                  : kViewportWidthPixels;
    const std::int32_t vp_h = candidate_state.bezel_frame.has_value()
                                  ? kPlayfieldHeight
                                  : kViewportHeightPixels;
    camera_update_x_follow_comic_clamped(
        candidate_state, vp_w,
        std::max<std::int32_t>(0, candidate_state.room_grid.tile_w * 16),
        kCameraCenterOffsetX);
    camera_update_y_follow_comic_clamped(
        candidate_state, vp_h,
        std::max<std::int32_t>(0, candidate_state.room_grid.tile_h * 16),
        kCameraCenterOffsetY);
    ent_build_room_monster_slots_for_viewport(candidate_state);
    state = std::move(candidate_state);
    if (pending->play_level_start_audio) {
      queue_audio_event(state, AudioEvent::LevelStart);
    }
    if (pending->has_arrival_teleport_beam_in) {
      state.door_animation = DoorAnimationState{
          .phase = DoorAnimationPhase::TeleportBeamIn,
          .tick = 0U,
          .set_pedestal_suppress_on_finish =
              pending->set_pedestal_suppress_on_arrival,
      };
      state.player.animation_state =
          static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    } else if (pending->has_arrival_door_anim) {
      if (state.current_level == 11U && state.current_room == 7U &&
          pending->arrival_door_x == 656 && pending->arrival_door_y == 96) {
        // DOS 1000:218b..2195 (SI == 0xB8A4): play TeleportWave (DS:0x9834) on
        // arrival at the Level 11 Room 7 Time Machine door.
        queue_audio_event(state, AudioEvent::Teleport);
      }
      state.door_animation = DoorAnimationState{
          .phase = DoorAnimationPhase::SlidingExit,
          .tick = 0U,
          .door_x = pending->arrival_door_x,
          .door_y = pending->arrival_door_y,
          .tile_tl = pending->arrival_tile_tl,
          .tile_bl = pending->arrival_tile_bl,
          .tile_tr = pending->arrival_tile_tr,
          .tile_br = pending->arrival_tile_br,
      };
      state.player.animation_state =
          static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    } else if (pending->play_arrival_door_audio) {
      queue_audio_event(state, AudioEvent::DoorOpen);
    }
  } else if (pending->has_arrival_teleport_beam_in) {
    // Assetless teleport arrival (e.g. headless tests without FRDATA files):
    // apply destination coordinates immediately and play the 24-frame beam-in.
    state.current_level = target_level;
    state.current_room = pending->target_room;
    state.level_data = get_level_runtime_data(target_level);
    if (level_changed && target_level == 5U) {
      update_level5_crystal_progression(state, 5U);
    }
    state.player.x = aligned_target_x;
    if (pending->target_player_y.has_value()) {
      state.player.y = *pending->target_player_y;
    }
    if (pending->set_facing_right_on_arrival) {
      state.player.facing_right = true;
    }
    state.projectiles.clear();
    state.projectile_impact_sparks.clear();
    state.door_animation = DoorAnimationState{
        .phase = DoorAnimationPhase::TeleportBeamIn,
        .tick = 0U,
        .set_pedestal_suppress_on_finish =
            pending->set_pedestal_suppress_on_arrival,
    };
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  } else {
    // Without backing room assets (e.g. synthetic/headless tests), start a
    // timed transition that advances and completes across ticks.
    state.transition_state.active = true;
    state.transition_state.player_frozen = true;
    state.transition_state.completed = false;
    state.transition_state.target_room = pending->target_room;
    state.transition_state.target_player_x = aligned_target_x;
    state.transition_state.effect_type = effect_type;
    state.transition_state.frame_index = 0;
    state.transition_state.tick_count = 0;
    if (level_changed && target_level == 5U) {
      update_level5_crystal_progression(state, 5U);
    }
  }
}

void handle_special_logic1(RuntimeState &state) {
  state.flags.special_logic1_active = false;
}

void handle_special_logic2(RuntimeState &state) {
  state.flags.special_logic2_active = false;
}

void handle_airborne_physics(RuntimeState &state) {
  apply_default_airborne_physics(state);
  state.player.is_physics_active = state.player.is_airborne;
}

void handle_timed_overlay(RuntimeState &state) {
  state.flags.timed_overlay_pending = false;

  if (!state.player.overlay_active) {
    if (state.player.overlay_ticks == 0) {
      state.player.overlay_ticks = 30;
    }
    state.player.overlay_active = true;
    return;
  }

  if (state.player.overlay_ticks > 0) {
    state.player.overlay_ticks =
        static_cast<std::uint8_t>(state.player.overlay_ticks - 1U);
  }

  if (state.player.overlay_ticks == 0) {
    state.player.overlay_active = false;
    state.player.overlay_required_item_ptr = 0U;
  }
}

void handle_grounded_physics(RuntimeState &state) {
  apply_default_grounded_physics(state);
  state.player.is_physics_active = state.player.is_airborne;
}

void handle_player_animation(RuntimeState &state) {
  state.player.is_animation_active = false;

  const auto animation_state =
      static_cast<PlayerAnimationState>(state.player.animation_state);
  auto advance_anim_frame = [](std::uint8_t frame) -> std::uint8_t {
    return (frame >= 3U || frame == 0U) ? 1U
                                        : static_cast<std::uint8_t>(frame + 1U);
  };
  if (animation_state == PlayerAnimationState::WalkCycle) {
    state.player.animation_ticks =
        static_cast<std::uint8_t>(state.player.animation_ticks + 1U);
    state.player.animation_frame =
        advance_anim_frame(state.player.animation_frame);
  } else if (state.player.is_airborne) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Jump);
  } else if (state.player.x_vel != 0 || state.player.y_vel != 0 ||
             state.input.left_pressed || state.input.right_pressed) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::WalkCycle);
    state.player.animation_frame =
        advance_anim_frame(state.player.animation_frame);
  } else {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    state.player.animation_frame = 0;
  }
}

void handle_attack_animation(RuntimeState &state) {
  state.player.is_attack_active = false;

  if (state.player.attack_overlay_ticks > 0) {
    state.player.attack_overlay_ticks =
        static_cast<std::uint8_t>(state.player.attack_overlay_ticks - 1U);
  }

  if (state.player.is_swimming) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Swim);
  } else if (state.player.is_hover_active) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Hover);
  } else if (state.player.is_airborne) {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Jump);
  } else {
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Attack);
    if (state.player.attack_overlay_ticks == 0) {
      state.player.animation_state =
          static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    }
  }
}

void handle_distance_interaction(RuntimeState &state) {
  state.flags.distance_interaction_active = false;
}

bool check_comic_near_room_event_anchor(const RuntimeState &state) {
  const auto &anchor = state.room_event_anchor;
  if (!anchor.active) {
    return false;
  }

  const std::int16_t dx = std::abs(state.player.x - anchor.x);
  const std::int16_t dy = std::abs(state.player.y - anchor.y);
  return dx <= 16 && dy <= 12;
}

void update_room_event_anchor_motion(RuntimeState &state) {
  auto &anchor = state.room_event_anchor;
  if (!anchor.active) {
    return;
  }

  anchor.x += anchor.velocity_x;
  anchor.y += anchor.velocity_y;

  const std::int16_t max_x = 320;
  const std::int16_t max_y = 200;
  anchor.x = std::clamp(anchor.x, std::int16_t{0}, max_x);
  anchor.y = std::clamp(anchor.y, std::int16_t{0}, max_y);
}

void update_room_event_anchor_sprite(RuntimeState &state) {
  auto &anchor = state.room_event_anchor;
  if (!anchor.active) {
    return;
  }

  if (anchor.x > state.player.x) {
    anchor.x = 0;
    const std::int16_t lower = 0;
    const std::int16_t upper = 184;
    const std::int16_t next_y = static_cast<std::int16_t>(anchor.y - 8);
    anchor.y = std::max(lower, std::min(upper, next_y));
  }
}

std::optional<std::size_t>
resolve_interaction_script_message_index(RuntimeState &state,
                                         std::uint16_t descriptor_ptr) {
  if (state.last_interacted_descriptor != descriptor_ptr) {
    state.last_interacted_descriptor = descriptor_ptr;
    state.script_dialog_step = 0;
  }

  switch (descriptor_ptr) {
  case 0x8976:
    if (state.story_script_progress == 0) {
      if (state.script_dialog_step == 0) {
        state.script_dialog_step = 1;
        return 0U;
      }
      if (state.script_dialog_step == 1) {
        state.story_script_progress = 1;
        state.script_dialog_step = 2;
        return 9U;
      }
      return 1U;
    }
    return 1U;
  case 0x8ABE:
  case 0x8ACA:
  case 0x8AD6:
    if (state.story_script_progress < 2) {
      return 2U;
    }
    if (!state.player.corkscrew_equipped &&
        !state.progression.corkscrew_acquired) {
      // DOS 1000:487b sets [0x21d] = 1 (Pickaxe); corkscrew_equipped and
      // corkscrew_acquired remain set here for legacy interaction-script test
      // compatibility.
      state.player.corkscrew_equipped = true;
      state.player.pickaxe_equipped = true;
      state.progression.corkscrew_acquired = true;
      return 6U;
    }
    return 7U;
  case 0x8C50:
    if (state.story_script_progress >= 2) {
      return 8U;
    }
    if (state.script_dialog_step == 0) {
      state.script_dialog_step = 1;
      return 3U;
    }
    if (state.script_dialog_step == 1) {
      state.script_dialog_step = 2;
      return 4U;
    }
    state.story_script_progress = 2;
    state.script_dialog_step = 3;
    return 5U;
  case 0x921B:
    if (state.story_script_progress >= 3) {
      return 5U;
    }
    if (state.script_dialog_step == 0) {
      state.script_dialog_step = 1;
      return 0U;
    }
    if (state.script_dialog_step == 1) {
      state.script_dialog_step = 2;
      return 1U;
    }
    if (state.script_dialog_step == 2) {
      state.script_dialog_step = 3;
      return 2U;
    }
    if (state.script_dialog_step == 3) {
      state.script_dialog_step = 4;
      return 3U;
    }
    state.story_script_progress = 3;
    state.script_dialog_step = 5;
    return 4U;
  case 0x930A:
    return 0U;
  case 0x980D:
    if (state.story_script_progress < 4) {
      state.story_script_progress = 4;
      return 0U;
    }
    if (state.story_script_progress < 5) {
      return 1U;
    }
    return 2U;
  case 0x9B42:
    return 0U;
  case 0x9B80:
    return 1U;
  case 0x9B98:
    return 2U;
  case 0x9B8C:
    return 3U;
  case 0x9BA6:
    return 4U;
  case 0xB37F:
    return 5U;
  case 0xB38D:
    return 6U;
  case 0xB399:
    return 7U;
  case 0xB3A5:
    return 8U;
  case 0xB98E:
    return 9U;
  case 0xC75C:
    return 0U;
  case 0xC8EA:
    return 1U;
  case 0xCAA6:
    return 2U;
  case 0xD227:
    if (state.script_dialog_step == 0) {
      state.script_dialog_step = 1;
      return 3U;
    }
    state.script_dialog_step = 2;
    return 4U;
  case 0xD2DD:
    return 5U;
  case 0xD2E9:
    return 6U;
  case 0xD393:
    return 7U;
  case 0xD3A1:
    return 8U;
  case 0xD3AD:
    return 9U;
  case 0xD59D:
    return 10U;
  case 0xD5C3:
    return 11U;
  case 0x8507:
    return 1U;
  case 0x8513:
    return 2U;
  case 0x851F:
    return 3U;
  case 0x8537:
    if (state.script_dialog_step == 0) {
      state.script_dialog_step = 1;
      return 4U;
    }
    state.script_dialog_step = 2;
    return 5U;
  case 0x931A:
    if (state.script_dialog_step == 0) {
      state.script_dialog_step = 1;
      return 6U;
    }
    state.script_dialog_step = 2;
    return 7U;
  default:
    if (descriptor_ptr < 32U) {
      return static_cast<std::size_t>(descriptor_ptr);
    }
    return 0U;
  }
}

bool ent_process_interaction_script_and_queue_message(
    RuntimeState &state, std::uint16_t descriptor_ptr) {
  const auto &script_bytes = !state.level_script_bytes.empty()
                                 ? state.level_script_bytes
                                 : state.room_event_script.decoded_script_bytes;
  if (script_bytes.empty()) {
    state.ui.modal_width_cells = 0;
    state.ui.modal_height_cells = 0;
    state.ui.modal_lines.clear();
    return false;
  }

  const auto msg_index =
      resolve_interaction_script_message_index(state, descriptor_ptr);
  if (!msg_index.has_value()) {
    return false;
  }

  const auto msg = extract_level_script_message(
      std::span<const std::uint8_t>(script_bytes), *msg_index);
  if (!msg.has_value() || msg->text.empty()) {
    state.ui.modal_width_cells = 0;
    state.ui.modal_height_cells = 0;
    state.ui.modal_lines.clear();
    return false;
  }

  state.ui.pending_event_message = msg->text;
  state.ui.modal_width_cells = msg->width_cells;
  state.ui.modal_height_cells = msg->height_cells;
  state.ui.modal_lines = msg->lines;
  queue_audio_event(state, AudioEvent::ModalPrompt);
  return true;
}

void handle_tile_hazard(RuntimeState &state) {
  if (state.cheats.debug_enabled &&
      (state.cheats.god_mode || state.cheats.noclip)) {
    state.flags.tile_hazard_triggered = false;
    return;
  }
  state.player.hp = 0;
  state.player.death_timer_ticks = 3;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Death);
  state.player.is_animation_active = true;
  state.transition_state.player_frozen = true;
  queue_audio_event(state, AudioEvent::Death);
  state.flags.player_special_state_active = true;
  state.flags.tile_hazard_triggered = false;
}

bool handle_level_completion_transition(RuntimeState &state) {
  if (!state.level_complete || !state.ui.level_complete_modal) {
    return false;
  }

  const std::uint16_t target_level =
      static_cast<std::uint16_t>(state.current_level + 1U);
  const std::uint16_t target_room = 0U;

  RuntimeState candidate_state = state;
  candidate_state.current_level = target_level;
  candidate_state.current_room = target_room;
  reset_player_state_for_level_entry(candidate_state);
  clear_frpak_decode_cache(candidate_state);

  bool loaded = false;
  if (!candidate_state.assets_root.empty()) {
    loaded = load_room_tilemap_from_asset_root(
        candidate_state, candidate_state.assets_root,
        candidate_state.current_level, candidate_state.current_room);
  }
  if (!loaded && !candidate_state.room_resource_bytes.empty()) {
    loaded = load_room_tilemap_from_resource_buffer(
        candidate_state, candidate_state.room_resource_bytes,
        candidate_state.current_level, candidate_state.current_room);
  }

  if (!loaded) {
    state.ui.modal_active = true;
    state.ui.modal_prompt = "The End";
    state.ui.modal_confirmed = false;
    state.ui.modal_game_over = false;
    state.ui.level_complete_modal = true;
    state.flags.player_special_state_active = true;
    state.transition_state.player_frozen = true;
    state.ui.cinematic_frame =
        static_cast<std::uint8_t>(state.ui.cinematic_frame + 1U);
    return false;
  }

  state = std::move(candidate_state);
  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  state.ui.modal_confirmed = false;
  state.ui.modal_game_over = false;
  state.ui.level_complete_modal = false;
  state.level_complete = false;
  state.level_completion_gems_required = 0;
  state.flags.player_special_state_active = false;
  return true;
}

void handle_player_special_state(RuntimeState &state) {
  state.flags.player_special_state_active = true;

  if (state.level_complete && state.ui.level_complete_modal) {
    if (state.ui.modal_confirmed) {
      state.ui.modal_confirmed = false;
      handle_level_completion_transition(state);
      return;
    }

    if (!state.ui.modal_active) {
      state.ui.modal_active = true;
      state.ui.modal_prompt = "Level Complete!";
      state.ui.modal_game_over = false;
      state.ui.level_complete_modal = true;
    }
    return;
  }

  if (state.ui.game_over) {
    const bool restart_requested =
        state.ui.modal_confirmed || state.input.jump_pressed ||
        state.input.pause_pressed || state.input.right_pressed ||
        state.input.left_pressed;
    if (restart_requested) {
      reset_runtime_for_new_game(state);
      state.flags.player_special_state_active = false;
      return;
    }

    if (!state.ui.modal_active) {
      state.ui.modal_active = true;
      state.ui.modal_prompt = "Game Over";
      state.ui.modal_game_over = true;
    }
    return;
  }

  if (state.ui.modal_active && state.ui.modal_confirmed) {
    state.ui.modal_confirmed = false;
    if (state.ui.modal_game_over) {
      state.ui.game_over = true;
      state.ui.modal_active = true;
      state.ui.modal_prompt = "Game Over";
      return;
    }

    reset_player_respawn_state(state);
    return;
  }

  if (state.player.death_timer_ticks > 0) {
    state.player.death_timer_ticks =
        static_cast<std::uint8_t>(state.player.death_timer_ticks - 1U);
    if (state.player.death_timer_ticks == 0) {
      if (state.player.lives > 0) {
        state.player.lives = static_cast<std::uint8_t>(state.player.lives - 1U);
      }
      if (state.player.lives == 0) {
        state.ui.modal_active = true;
        state.ui.modal_prompt = "Game Over";
        state.ui.modal_game_over = true;
        state.ui.game_over = true;
        return;
      }

      state.ui.modal_active = true;
      state.ui.modal_prompt = "Continue?";
      state.ui.modal_game_over = false;
    }
    return;
  }

  if (state.player.lives == 0) {
    state.ui.modal_active = true;
    state.ui.modal_prompt = "Game Over";
    state.ui.modal_game_over = true;
    state.ui.game_over = true;
  }
}

void update_player_mode_cycle(RuntimeState &state) {
  if (state.input.mode_prev_pressed) {
    cycle_player_action_mode(state, -1);
  }
  if (state.input.mode_next_pressed) {
    cycle_player_action_mode(state, 1);
  }
}

void update_player_mode_activation(RuntimeState &state) {
  if (!state.input.mode_activate_pressed) {
    return;
  }

  constexpr std::uint8_t kModeBitMask = 0x0FU;
  const std::uint8_t selected_mode =
      static_cast<std::uint8_t>(state.ui.active_mode_mask & kModeBitMask);
  if (selected_mode == 0U) {
    return;
  }

  state.ui.active_mode_mask = selected_mode;
  state.player.active_mode_effect = selected_mode;
  state.player.mode_effect_ticks = 30U;
  state.flags.timed_overlay_pending = true;
  state.progression.mode_inventory_mask = static_cast<std::uint8_t>(
      state.progression.mode_inventory_mask | selected_mode);
  state.ui.inventory_mask =
      static_cast<std::uint8_t>(state.ui.inventory_mask | 0x04U);
  queue_audio_event(state, AudioEvent::ItemActivate);
}

namespace {
void expire_mode_effect_if_due(RuntimeState &state) {
  if (state.player.active_mode_effect == 0U) {
    state.player.mode_effect_ticks = 0U;
    return;
  }

  if (state.player.mode_effect_ticks > 0U) {
    state.player.mode_effect_ticks =
        static_cast<std::uint8_t>(state.player.mode_effect_ticks - 1U);
  }

  if (state.player.mode_effect_ticks == 0U) {
    state.player.active_mode_effect = 0U;
  }
}
} // namespace

void update_player_mode_effect(RuntimeState &state) {
  expire_mode_effect_if_due(state);
}

void update_progression_state(RuntimeState &state) {
  constexpr std::uint8_t kGemsFlag = 0x01U;
  constexpr std::uint8_t kFirepowerFlag = 0x02U;
  constexpr std::uint8_t kLivesFlag = 0x04U;

  if (state.player.gems > 0) {
    state.progression.gems_collected = true;
  }
  if (state.player.firepower > 1) {
    state.progression.firepower_unlocked = true;
  }
  if (state.player.lives > 0) {
    state.progression.lives_available = true;
  }

  const bool victory_flag =
      state.boss_victory || ((state.progression.flags & 0x80U) != 0U);
  state.progression.flags = victory_flag ? 0x80U : 0U;
  if (state.progression.gems_collected) {
    state.progression.flags |= kGemsFlag;
  }
  if (state.progression.firepower_unlocked) {
    state.progression.flags |= kFirepowerFlag;
  }
  if (state.progression.lives_available) {
    state.progression.flags |= kLivesFlag;
  }

  if (state.progression.gems_collected) {
    state.ui.inventory_mask =
        static_cast<std::uint8_t>(state.ui.inventory_mask | 0x01U);
  }
  if (state.progression.firepower_unlocked) {
    state.ui.inventory_mask =
        static_cast<std::uint8_t>(state.ui.inventory_mask | 0x02U);
  }
  if (state.progression.lives_available && state.ui.active_mode_mask == 0U) {
    state.ui.active_mode_mask = static_cast<std::uint8_t>(
        1U << (state.player.active_action_mode & 0x03U));
  }
  if (state.progression.mode_inventory_mask != 0U) {
    state.ui.inventory_mask =
        static_cast<std::uint8_t>(state.ui.inventory_mask | 0x04U);
  }

  state.progression.boots_acquired = state.player.boots_equipped;
  state.progression.lantern_acquired = state.player.lantern_equipped;
  state.progression.corkscrew_acquired = state.player.corkscrew_equipped;
  state.progression.wand_acquired = state.player.wand_equipped;
  state.progression.keys_collected = state.player.key_count;
}

void handle_input_fallback(RuntimeState &state) {
  update_room_event_anchor_motion(state);
  update_room_event_anchor_sprite(state);
  if (check_comic_near_room_event_anchor(state)) {
    state.triggered_event_descriptor = state.room_event_anchor.descriptor_ptr;
    state.flags.room_event_triggered = true;
  }

  detect_proximity_room_event_trigger(state);
  if (state.flags.room_event_triggered) {
    queue_room_event_message(state);
    return;
  }

  handle_mapped_object_interaction(state);
  show_pending_room_event_message(state);
  if (state.ui.modal_active && !state.ui.modal_prompt.empty() &&
      state.ui.pending_event_message.empty() &&
      (state.ui.modal_prompt == "Room Event Triggered" ||
       state.ui.room_event_modal_active)) {
    return;
  }

  if (state.level_complete) {
    if (!state.ui.level_complete_modal) {
      state.ui.modal_active = true;
      state.ui.modal_prompt = "Level Complete!";
      state.ui.modal_game_over = false;
      state.ui.level_complete_modal = true;
      state.flags.player_special_state_active = true;
      state.transition_state.player_frozen = true;
    }
    return;
  }

  if (state.transition_state.active) {
    state.transition_state.player_frozen = true;
    advance_transition_state(state);
    if (!state.transition_state.active) {
      complete_pending_room_transition(state);
    }
    return;
  }

  apply_input_tick(state, kDefaultMotion, kDefaultCollision);
  update_player_mode_cycle(state);
  update_player_mode_activation(state);
  update_player_mode_effect(state);
  update_progression_state(state);
  if (state.player.gems >= state.level_completion_gems_required &&
      state.level_completion_gems_required > 0U) {
    state.level_complete = true;
    state.ui.modal_active = true;
    state.ui.modal_prompt = "Level Complete!";
    state.ui.modal_game_over = false;
    state.ui.level_complete_modal = true;
    state.flags.player_special_state_active = true;
    state.transition_state.player_frozen = true;
  }
  update_room_transition_from_player_bounds(state);
  check_player_pit_death(state);

  // Keep grounded physics in the dispatch chain while on-foot so ledge/floor
  // transitions are evaluated via the documented stage priority path.
  if (!state.player.is_airborne && !state.player.is_swimming &&
      !state.player.is_hover_active) {
    state.player.is_physics_active = true;
  }
}

void install_default_stage_hooks(GameDispatcher &dispatcher) {
  // Keep the hook chain in DispatchStage order so the runtime path stays
  // explicit and matches the known game-loop priority sequence.
  dispatcher.set_level_transition_hook(
      [](RuntimeState &state) { handle_level_transition(state); });
  dispatcher.set_special_logic1_hook(
      [](RuntimeState &state) { handle_special_logic1(state); });
  dispatcher.set_special_logic2_hook(
      [](RuntimeState &state) { handle_special_logic2(state); });
  dispatcher.set_airborne_physics_hook(
      [](RuntimeState &state) { handle_airborne_physics(state); });
  dispatcher.set_timed_overlay_hook(
      [](RuntimeState &state) { handle_timed_overlay(state); });
  dispatcher.set_grounded_physics_hook(
      [](RuntimeState &state) { handle_grounded_physics(state); });
  dispatcher.set_player_animation_hook(
      [](RuntimeState &state) { handle_player_animation(state); });
  dispatcher.set_attack_animation_hook(
      [](RuntimeState &state) { handle_attack_animation(state); });
  dispatcher.set_distance_interaction_hook(
      [](RuntimeState &state) { handle_distance_interaction(state); });
  dispatcher.set_tile_hazard_hook(
      [](RuntimeState &state) { handle_tile_hazard(state); });
  dispatcher.set_player_special_state_hook(
      [](RuntimeState &state) { handle_player_special_state(state); });
  dispatcher.set_input_handling_hook(
      [](RuntimeState &state) { handle_input_fallback(state); });
}

GameDispatcher make_default_game_dispatcher() {
  GameDispatcher dispatcher;
  install_default_stage_hooks(dispatcher);
  return dispatcher;
}

} // namespace comic2
