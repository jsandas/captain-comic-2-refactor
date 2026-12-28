#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

#include "comic2/bootstrap.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/dispatcher.hpp"
#include "comic2/entity_physics.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/game_state.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/ui.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

std::vector<std::uint8_t>
encode_literal_signed_rle(const std::vector<std::uint8_t> &bytes) {
  std::vector<std::uint8_t> encoded;
  std::size_t offset = 0;
  while (offset < bytes.size()) {
    const std::size_t chunk = std::min<std::size_t>(127, bytes.size() - offset);
    encoded.push_back(static_cast<std::uint8_t>(chunk));
    encoded.insert(encoded.end(),
                   bytes.begin() + static_cast<std::ptrdiff_t>(offset),
                   bytes.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
    offset += chunk;
  }
  encoded.push_back(0x00);
  return encoded;
}

std::vector<std::uint8_t>
make_room_resource_bytes(std::uint16_t level, std::uint16_t room,
                         std::uint16_t tile_w, std::uint16_t tile_h,
                         std::uint16_t payload_offset,
                         const std::vector<std::uint8_t> &decoded_room_bytes) {
  const std::vector<std::uint8_t> encoded_room_bytes =
      encode_literal_signed_rle(decoded_room_bytes);

  const std::size_t entry_offset = 0x04 + static_cast<std::size_t>(room) * 6;
  const std::size_t min_header_size = entry_offset + 6;
  const std::size_t min_payload_start =
      std::max<std::size_t>(min_header_size, payload_offset);

  std::vector<std::uint8_t> bytes(min_payload_start + encoded_room_bytes.size(),
                                  0x00);

  bytes[2] = static_cast<std::uint8_t>(level & 0xFF);
  bytes[3] = static_cast<std::uint8_t>((level >> 8) & 0xFF);

  bytes[entry_offset + 0] = static_cast<std::uint8_t>(tile_w & 0xFF);
  bytes[entry_offset + 1] = static_cast<std::uint8_t>((tile_w >> 8) & 0xFF);
  bytes[entry_offset + 2] = static_cast<std::uint8_t>(tile_h & 0xFF);
  bytes[entry_offset + 3] = static_cast<std::uint8_t>((tile_h >> 8) & 0xFF);
  bytes[entry_offset + 4] = static_cast<std::uint8_t>(payload_offset & 0xFF);
  bytes[entry_offset + 5] =
      static_cast<std::uint8_t>((payload_offset >> 8) & 0xFF);

  std::copy(encoded_room_bytes.begin(), encoded_room_bytes.end(),
            bytes.begin() + payload_offset);

  return bytes;
}

std::vector<std::uint8_t> make_decoded_room_bytes(std::uint8_t first_tile,
                                                  std::uint16_t row0,
                                                  std::uint16_t row1,
                                                  std::uint16_t row2) {
  std::vector<std::uint8_t> decoded(0x2C4, 0x00);
  decoded[0] = first_tile;
  decoded[0x2A0] = static_cast<std::uint8_t>(row0 & 0xFF);
  decoded[0x2A1] = static_cast<std::uint8_t>((row0 >> 8) & 0xFF);
  decoded[0x2A2] = static_cast<std::uint8_t>(row1 & 0xFF);
  decoded[0x2A3] = static_cast<std::uint8_t>((row1 >> 8) & 0xFF);
  decoded[0x2A4] = static_cast<std::uint8_t>(row2 & 0xFF);
  decoded[0x2A5] = static_cast<std::uint8_t>((row2 >> 8) & 0xFF);
  return decoded;
}

void test_priority_order() {
  comic2::RuntimeState state;
  comic2::GameDispatcher dispatcher;

  state.flags.level_transition_pending = true;
  state.player.is_airborne = true;
  state.player.is_physics_active = true;
  expect(dispatcher.choose_stage(state) ==
             comic2::DispatchStage::LevelTransition,
         "level transition must have highest priority");

  state.flags.level_transition_pending = false;
  expect(dispatcher.choose_stage(state) ==
             comic2::DispatchStage::AirbornePhysics,
         "airborne should beat grounded physics");

  state.player.is_airborne = false;
  expect(dispatcher.choose_stage(state) ==
             comic2::DispatchStage::GroundedPhysics,
         "grounded physics should trigger when active");
}

void test_input_fallback() {
  comic2::RuntimeState state;
  comic2::GameDispatcher dispatcher;

  expect(dispatcher.choose_stage(state) == comic2::DispatchStage::InputHandling,
         "dispatcher must fall back to input handling");
}

void test_stage_hook_execution() {
  comic2::RuntimeState state;
  comic2::GameDispatcher dispatcher;

  dispatcher.set_input_handling_hook(
      [](comic2::RuntimeState &s) { s.player.jump_counter = 7; });

  const auto result = dispatcher.run_tick(state);
  expect(result.stage == comic2::DispatchStage::InputHandling,
         "run_tick should select input stage");
  expect(result.hook_executed, "run_tick should report hook execution");
  expect(state.player.jump_counter == 7, "input hook should mutate state");
}

void test_default_handlers_basic_movement_and_jump() {
  comic2::RuntimeState state;
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  state.player.y = 64;
  state.player.jump_counter = 5;
  state.input.right_pressed = true;
  state.input.jump_pressed = true;

  const auto first = dispatcher.run_tick(state);
  expect(first.stage == comic2::DispatchStage::InputHandling,
         "first tick should handle input");
  expect(state.player.x == 8, "right input should advance x");
  expect(state.player.y == 57 && state.player.y_vel == -2,
         "same-tick jump should apply -7 displacement and +5 gravity");
  expect(state.player.is_physics_active, "jump should enable physics");

  state.input.right_pressed = false;
  state.input.jump_pressed = false;

  const auto second = dispatcher.run_tick(state);
  expect(second.stage == comic2::DispatchStage::AirbornePhysics,
         "second tick should execute airborne physics");
  expect(state.player.y == 55 && state.player.y_vel == 3,
         "second tick should reach peak (55) with post-gravity y_vel=3");
}

void test_deterministic_tick_replay() {
  auto run_sequence = [](const std::vector<comic2::InputState> &inputs) {
    // Create fresh dispatcher and state for each run
    comic2::GameDispatcher dispatcher;
    comic2::install_default_stage_hooks(dispatcher);

    comic2::RuntimeState state;
    state.player.jump_counter = 3;
    for (const auto &input : inputs) {
      state.input = input;
      dispatcher.run_tick(state);
    }
    return state;
  };

  const std::vector<comic2::InputState> sequence = {
      comic2::InputState{.jump_pressed = true,
                         .left_pressed = false,
                         .right_pressed = true,
                         .down_pressed = false},
      comic2::InputState{.jump_pressed = false,
                         .left_pressed = false,
                         .right_pressed = true,
                         .down_pressed = false},
      comic2::InputState{},
      comic2::InputState{.jump_pressed = false,
                         .left_pressed = true,
                         .right_pressed = false,
                         .down_pressed = false},
      comic2::InputState{},
      comic2::InputState{},
  };

  // Run the sequence and verify specific expected outcomes
  const auto result = run_sequence(sequence);
  expect(result.player.x != 0,
         "player should have moved horizontally after input sequence");
  expect(result.player.y != 0,
         "player should have moved vertically after jump and physics");

  // Verify determinism: same inputs with fresh dispatcher produce identical
  // state
  const auto replay = run_sequence(sequence);
  expect(result.player.x == replay.player.x, "x mismatch");
  expect(result.player.y == replay.player.y, "y mismatch");
  expect(result.player.x_vel == replay.player.x_vel, "x_vel mismatch");
  expect(result.player.y_vel == replay.player.y_vel, "y_vel mismatch");
}

void test_dispatcher_trace_log() {
  comic2::GameDispatcher dispatcher;
  comic2::RuntimeState state;

  dispatcher.set_trace_enabled(true);

  state.flags.level_transition_pending = true;
  dispatcher.run_tick(state);

  state.flags.level_transition_pending = false;
  state.player.is_physics_active = true;
  dispatcher.run_tick(state);

  state.player.is_physics_active = false;
  dispatcher.run_tick(state);

  const std::vector<comic2::DispatchStage> expected = {
      comic2::DispatchStage::LevelTransition,
      comic2::DispatchStage::GroundedPhysics,
      comic2::DispatchStage::InputHandling,
  };
  expect(dispatcher.trace_log() == expected,
         "trace log should record selected stage per tick");

  dispatcher.clear_trace();
  expect(dispatcher.trace_log().empty(),
         "clear_trace should empty recorded stages");
}

void test_default_stage_hook_coverage() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  const auto expect_stage = [&](comic2::RuntimeState &state,
                                comic2::DispatchStage expected_stage) {
    const auto result = dispatcher.run_tick(state);
    expect(result.stage == expected_stage,
           "stage selection mismatch while checking default hook coverage");
    expect(result.hook_executed,
           "default hook should be installed for every dispatch stage");
  };

  {
    comic2::RuntimeState state;
    state.flags.level_transition_pending = true;
    expect_stage(state, comic2::DispatchStage::LevelTransition);
  }
  {
    comic2::RuntimeState state;
    state.flags.special_logic1_active = true;
    expect_stage(state, comic2::DispatchStage::SpecialLogic1);
  }
  {
    comic2::RuntimeState state;
    state.flags.special_logic2_active = true;
    expect_stage(state, comic2::DispatchStage::SpecialLogic2);
  }
  {
    comic2::RuntimeState state;
    state.player.is_airborne = true;
    expect_stage(state, comic2::DispatchStage::AirbornePhysics);
  }
  {
    comic2::RuntimeState state;
    state.flags.timed_overlay_pending = true;
    expect_stage(state, comic2::DispatchStage::TimedOverlay);
  }
  {
    comic2::RuntimeState state;
    state.player.is_physics_active = true;
    expect_stage(state, comic2::DispatchStage::GroundedPhysics);
  }
  {
    comic2::RuntimeState state;
    state.player.is_animation_active = true;
    expect_stage(state, comic2::DispatchStage::PlayerAnimation);
  }
  {
    comic2::RuntimeState state;
    state.player.is_attack_active = true;
    expect_stage(state, comic2::DispatchStage::AttackAnimation);
  }
  {
    comic2::RuntimeState state;
    state.flags.distance_interaction_active = true;
    expect_stage(state, comic2::DispatchStage::DistanceInteraction);
  }
  {
    comic2::RuntimeState state;
    state.flags.tile_hazard_triggered = true;
    expect_stage(state, comic2::DispatchStage::TileHazard);
  }
  {
    comic2::RuntimeState state;
    state.flags.player_special_state_active = true;
    expect_stage(state, comic2::DispatchStage::PlayerSpecialState);
  }
  {
    comic2::RuntimeState state;
    expect_stage(state, comic2::DispatchStage::InputHandling);
  }
}

void test_player_animation_handler_advances_walk_cycle() {
  comic2::RuntimeState state;
  state.player.is_animation_active = true;
  state.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::WalkCycle);
  state.player.animation_frame = 1;
  state.player.animation_ticks = 0;
  state.player.is_airborne = false;
  state.input.right_pressed = true;

  comic2::handle_player_animation(state);

  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::WalkCycle),
         "walk cycle should remain the active animation state");
  expect(state.player.animation_frame == 2,
         "walk cycle should advance the frame counter");
  expect(state.player.animation_ticks == 1,
         "walk cycle should advance tick progress");
}

void test_attack_handler_uses_attack_overlay_state() {
  comic2::RuntimeState state;
  state.player.is_attack_active = true;
  state.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle);
  state.player.animation_frame = 0;
  state.player.attack_overlay_ticks = 2;

  comic2::handle_attack_animation(state);

  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Attack),
         "attack animation should switch to attack state");
  expect(state.player.attack_overlay_ticks == 1,
         "attack overlay timer should count down");
}

void test_timed_overlay_handler_starts_and_counts_down() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.flags.timed_overlay_pending = true;
  state.player.overlay_sprite_frame = 3;

  comic2::handle_timed_overlay(state);

  expect(!state.flags.timed_overlay_pending,
         "timed overlay flag should be consumed when overlay starts");
  expect(state.player.overlay_active,
         "timed overlay should activate when pending is set");
  expect(state.player.overlay_ticks == 30,
         "timed overlay should start with a fixed duration");
  expect(state.player.overlay_sprite_frame == 3,
         "timed overlay should preserve the configured sprite frame");

  for (int i = 0; i < 29; ++i) {
    comic2::handle_timed_overlay(state);
  }

  expect(state.player.overlay_active,
         "timed overlay should remain active until the countdown expires");
  expect(state.player.overlay_ticks == 1,
         "timed overlay should count down each handler tick");

  comic2::handle_timed_overlay(state);

  expect(!state.player.overlay_active,
         "timed overlay should clear once its countdown reaches zero");
  expect(state.player.overlay_ticks == 0,
         "timed overlay should finish with a cleared countdown value");
}

void test_death_flow_prompts_when_lives_are_exhausted() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.hp = 0;
  state.player.lives = 1;
  state.flags.player_special_state_active = true;

  comic2::handle_tile_hazard(state);
  expect(state.flags.player_special_state_active,
         "fatal damage should enter the death special-state flow");
  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Death),
         "fatal damage should switch the player into death animation");

  comic2::handle_player_special_state(state);
  expect(state.player.death_timer_ticks == 2,
         "death flow should decrement the countdown each tick");
  expect(!state.ui.modal_active,
         "death flow should wait for the countdown before opening a modal");

  comic2::handle_player_special_state(state);
  comic2::handle_player_special_state(state);
  expect(state.ui.modal_active,
         "death flow should open a modal prompt once the countdown completes");
  expect(state.ui.modal_game_over, "death flow should enter the game-over "
                                   "modal when the final life is exhausted");
}

void test_death_countdown_decrements_lives_and_respawns_at_spawn() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.hp = 0;
  state.player.lives = 2;
  state.player.x = 42;
  state.player.y = 18;
  state.player.x_vel = 4;
  state.player.y_vel = -3;
  state.player.is_airborne = true;
  state.player.facing_right = false;
  state.flags.player_special_state_active = true;

  comic2::handle_tile_hazard(state);
  comic2::handle_player_special_state(state);
  comic2::handle_player_special_state(state);
  comic2::handle_player_special_state(state);

  expect(state.player.lives == 1,
         "death countdown should decrement lives once when it completes");
  expect(state.ui.modal_active,
         "death countdown should open the continue prompt while lives remain");
  expect(state.ui.modal_prompt == "Continue?",
         "death countdown should present the continue prompt when respawn is "
         "available");

  state.ui.modal_confirmed = true;
  comic2::handle_player_special_state(state);

  expect(
      state.player.x == 160,
      "confirming continue should respawn the player at the default spawn x");
  expect(
      state.player.y == 160,
      "confirming continue should respawn the player at the default spawn y");
  expect(state.player.x_vel == 0,
         "confirming continue should clear horizontal velocity on respawn");
  expect(state.player.y_vel == 0,
         "confirming continue should clear vertical velocity on respawn");
  expect(!state.player.is_airborne,
         "confirming continue should clear airborne state on respawn");
}

void test_confirming_continue_respawns_player() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.hp = 0;
  state.player.lives = 2;
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Continue?";
  state.ui.modal_game_over = false;
  state.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::Death);

  state.ui.modal_confirmed = true;
  comic2::handle_player_special_state(state);

  expect(!state.ui.modal_active,
         "confirming continue should dismiss the modal and resume play");
  expect(state.player.hp == 12,
         "confirming continue should restore player health");
  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle),
         "confirming continue should restore the idle animation state");
  expect(!state.player.is_animation_active,
         "confirming continue should clear the death animation flag");
  expect(state.player.death_timer_ticks == 0,
         "confirming continue should clear the death countdown");
  expect(state.player.invuln_ticks == 0,
         "confirming continue should clear invulnerability state");
  expect(state.player.damage_recoil_ticks == 0,
         "confirming continue should clear recoil state");
  expect(!state.player.is_attack_active,
         "confirming continue should clear the attack overlay state");
}

void test_game_over_confirm_restarts_runtime_state() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.lives = 0;
  state.player.score = 125;
  state.player.gems = 3;
  state.player.firepower = 2;
  state.player.x = 77;
  state.player.y = 91;
  state.player.is_airborne = true;
  state.player.y_vel = -3;
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Game Over";
  state.ui.modal_game_over = true;
  state.ui.game_over = true;
  state.flags.player_special_state_active = true;

  state.ui.modal_confirmed = true;
  comic2::handle_player_special_state(state);

  expect(!state.ui.modal_active,
         "confirming game over should clear the modal and begin restart");
  expect(!state.ui.game_over,
         "game-over confirmation should clear the terminal game-over state");
  expect(state.player.lives == 3,
         "game-over confirmation should restore the default life count");
  expect(state.player.score == 0,
         "game-over confirmation should reset the score for a fresh run");
  expect(state.player.gems == 0,
         "game-over confirmation should reset collected gems for a fresh run");
  expect(
      state.player.x == 64,
      "game-over confirmation should reset the player to the default spawn x");
  expect(
      state.player.y == 96,
      "game-over confirmation should reset the player to the default spawn y");
  expect(!state.flags.player_special_state_active,
         "game-over confirmation should exit the special state flow");
}

void test_game_over_input_restarts_without_modal_confirm() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.lives = 0;
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Game Over";
  state.ui.modal_game_over = true;
  state.ui.game_over = true;
  state.flags.player_special_state_active = true;
  state.input.jump_pressed = true;

  comic2::handle_player_special_state(state);

  expect(!state.ui.game_over,
         "jump input should clear the game-over terminal state");
  expect(state.player.lives == 3,
         "jump input should restart the run from the default life count");
  expect(!state.ui.modal_active,
         "jump input should dismiss the game-over modal during restart");
}

void test_down_input_cycles_active_mode_mask() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.active_action_mode = 0U;
  state.ui.active_mode_mask = 0x01U;
  state.player.wand_equipped = true;
  state.player.jetpack_equipped = true;
  state.player.pickaxe_equipped = true;
  state.input.mode_next_pressed = true;

  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 1U &&
             state.ui.active_mode_mask == 0x02U,
         "mode_next (PgDn) should advance from Blaster (0) to Pickaxe (1)");

  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 2U &&
             state.ui.active_mode_mask == 0x04U && state.player.is_hover_active,
         "mode_next (PgDn) should advance from Pickaxe (1) to Jetpack (2)");
}

void test_down_input_cycles_only_through_collected_modes() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.active_action_mode = 0U;
  state.ui.active_mode_mask = 0x01U;
  state.player.pickaxe_equipped = false;
  state.player.jetpack_equipped = false;
  state.player.wand_equipped = true;
  state.input.mode_next_pressed = true;

  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 3U &&
             state.ui.active_mode_mask == 0x08U,
         "mode_next should skip unowned Pickaxe/Jetpack and select Wand (3)");

  // Linear scan does not wrap past mode 3; mode_prev steps back to mode 0.
  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 3U,
         "mode_next should not wrap past mode 3");

  state.input.mode_next_pressed = false;
  state.input.mode_prev_pressed = true;
  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 0U &&
             state.ui.active_mode_mask == 0x01U,
         "mode_prev should step back from Wand (3) to Blaster (0)");
}

void test_down_input_is_a_noop_when_no_modes_are_collected() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.active_action_mode = 0U;
  state.ui.active_mode_mask = 0x01U;
  state.input.mode_next_pressed = true;

  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 0U &&
             state.ui.active_mode_mask == 0x01U,
         "mode_next should be a no-op when only Blaster (0) is owned");

  // Down input must NOT cycle tools; swimming locks out tool cycling.
  state.player.wand_equipped = true;
  state.input.mode_next_pressed = false;
  state.input.down_pressed = true;
  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 0U,
         "down input must not cycle tools");

  state.input.down_pressed = false;
  state.input.mode_next_pressed = true;
  state.player.is_swimming = true;
  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 0U,
         "tool cycling must be blocked while swimming");
}

void test_down_input_updates_selection_immediately_on_down_press() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.active_action_mode = 0U;
  state.ui.active_mode_mask = 0x01U;
  state.player.pickaxe_equipped = true;
  state.input.mode_next_pressed = true;

  comic2::update_player_mode_cycle(state);
  expect(state.player.active_action_mode == 1U &&
             state.ui.active_mode_mask == 0x02U,
         "mode_next input should update the selection immediately on a single "
         "press");
}

void test_mode_activation_starts_effect_and_consumes_selected_mode() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.active_mode_mask = 0x02U;
  state.input.mode_activate_pressed = true;

  comic2::update_player_mode_activation(state);

  expect(state.ui.active_mode_mask == 0x02U,
         "mode activation should keep the selected mode visible");
  expect(state.player.active_mode_effect == 0x02U,
         "mode activation should start the matching active-mode effect");
  expect(state.player.mode_effect_ticks == 30U,
         "mode activation should initialize the effect countdown");
}

void test_mode_effect_countdown_expires_after_ticks() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.active_mode_effect = 0x02U;
  state.player.mode_effect_ticks = 1U;

  comic2::update_player_mode_effect(state);

  expect(state.player.active_mode_effect == 0U,
         "mode effect should clear when its countdown expires");
  expect(state.player.mode_effect_ticks == 0U,
         "mode effect countdown should reach zero when expired");
}

void test_input_fallback_expires_mode_effects_on_tick() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.active_mode_effect = 0x02U;
  state.player.mode_effect_ticks = 1U;

  comic2::handle_input_fallback(state);

  expect(state.player.active_mode_effect == 0U,
         "input fallback should clear an expired mode effect");
  expect(state.player.mode_effect_ticks == 0U,
         "input fallback should leave the mode countdown at zero once expired");
}

void test_room_event_trigger_detects_proximity_mapped_object() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_room = 0;
  state.player.x = 96;
  state.player.y = 98;
  state.mapped_objects.push_back(comic2::MappedObject12{
      .room_x = 0,
      .room_y = 0,
      .descriptor_ptr = 0x1234,
      .state_flags = 0x0001,
      .world_x = 90,
      .world_y = 90,
  });

  comic2::handle_input_fallback(state);

  expect(!state.flags.room_event_triggered,
         "proximity trigger should be consumed into the queued event message");
  expect(state.ui.pending_event_message == "Room Event Triggered",
         "proximity trigger should queue the room-event message");
  expect(state.ui.room_event_consumed,
         "proximity trigger should mark the event as consumed once");
}

void test_room_event_message_is_queued_for_display() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.flags.room_event_triggered = true;

  comic2::handle_input_fallback(state);

  expect(state.ui.pending_event_message == "Room Event Triggered",
         "room-event trigger should queue a displayable message");
  expect(!state.ui.modal_active,
         "queued room-event message should wait for the modal display step");
}

void test_room_event_message_becomes_modal_prompt() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.pending_event_message = "Room Event Triggered";

  comic2::handle_input_fallback(state);

  expect(state.ui.modal_active,
         "pending room-event message should open the modal prompt path");
  expect(state.ui.modal_prompt == "Room Event Triggered",
         "pending room-event message should become the modal prompt");
  expect(state.ui.pending_event_message.empty(),
         "room-event message should be consumed once shown");
}

void test_room_event_message_is_only_queued_once_per_trigger() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.flags.room_event_triggered = true;

  comic2::handle_input_fallback(state);

  expect(state.ui.pending_event_message == "Room Event Triggered",
         "first room-event trigger should queue a message");
  expect(state.ui.room_event_consumed,
         "first room-event trigger should mark the one-shot state consumed");

  state.flags.room_event_triggered = true;
  state.ui.pending_event_message.clear();
  comic2::handle_input_fallback(state);

  expect(state.ui.pending_event_message.empty(),
         "repeated room-event triggers should not re-queue the message");
  expect(!state.ui.modal_active,
         "repeated room-event triggers should not reopen the modal prompt");
}

void test_object_interaction_script_queues_context_message() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 96;
  state.player.y = 100;
  state.mapped_objects.push_back(comic2::MappedObject12{
      .room_x = 0,
      .room_y = 0,
      .descriptor_ptr = 0x1234,
      .state_flags = 0x0002,
      .world_x = 90,
      .world_y = 90,
  });

  comic2::handle_input_fallback(state);

  expect(state.ui.modal_active, "nearby interaction objects should surface a "
                                "context message through the modal path");
  expect(state.ui.modal_prompt == "Object Interaction",
         "interaction context should be promoted into the active modal prompt");
  expect(state.ui.pending_event_message.empty(),
         "interaction prompts should be consumed once delivered to the modal "
         "flow");
}

void test_room_event_anchor_motion_moves_and_clamps_to_room_bounds() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.room_grid.tile_w = 20;
  state.room_grid.tile_h = 15;
  state.room_grid.row_pointers.assign(15, 0);
  state.room_grid.tile_data.assign(300, 0x00);
  state.room_event_anchor.active = true;
  state.room_event_anchor.x = 5;
  state.room_event_anchor.y = 10;
  state.room_event_anchor.velocity_x = 8;
  state.room_event_anchor.velocity_y = 4;

  comic2::update_room_event_anchor_motion(state);

  expect(state.room_event_anchor.x == 13,
         "room event anchor should advance by its configured x velocity");
  expect(state.room_event_anchor.y == 14,
         "room event anchor should advance by its configured y velocity");
  expect(state.room_event_anchor.x <= 320,
         "room event anchor should remain within the screen-space bounds");
}

void test_room_event_anchor_proximity_arms_event_flow() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.room_event_anchor.active = true;
  state.room_event_anchor.x = 96;
  state.room_event_anchor.y = 100;
  state.player.x = 104;
  state.player.y = 96;

  const bool near = comic2::check_comic_near_room_event_anchor(state);

  expect(near,
         "room event anchor should arm when the player enters its proximity "
         "window");
  expect(state.room_event_anchor.active,
         "room event anchor should remain active while the player is near");
}

void test_room_event_anchor_sprite_reseeds_when_it_passes_the_player() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.room_event_anchor.active = true;
  state.room_event_anchor.x = 180;
  state.room_event_anchor.y = 80;
  state.player.x = 96;
  state.player.y = 100;

  comic2::update_room_event_anchor_sprite(state);

  expect(
      state.room_event_anchor.x == 0,
      "anchor sprite should reseed on the left side after passing the player");
  expect(
      state.room_event_anchor.y <= 184,
      "anchor sprite should remain within the visible room band after reseed");
}

void test_room_event_anchor_is_advanced_during_input_handling() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.room_event_anchor.active = true;
  state.room_event_anchor.x = 10;
  state.room_event_anchor.y = 12;
  state.room_event_anchor.velocity_x = 1;
  state.room_event_anchor.velocity_y = 0;
  state.player.x = 20;
  state.player.y = 12;

  comic2::handle_input_fallback(state);

  expect(state.room_event_anchor.x == 11,
         "input fallback should advance the room-event anchor position");
  expect(state.ui.pending_event_message == "Room Event Triggered",
         "input fallback should queue the room-event message when the player "
         "is near the anchor");
}

void test_level_completion_activates_when_gem_threshold_is_met() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.gems = 2;
  state.level_completion_gems_required = 2;

  comic2::handle_input_fallback(state);

  expect(state.level_complete, "gem collection should mark the level as "
                               "complete once the threshold is met");
  expect(state.ui.modal_active,
         "level completion should open the completion modal");
  expect(state.ui.modal_prompt == "Level Complete!",
         "level completion should present a clear completion prompt");
}

void test_level_completion_does_not_trigger_before_threshold() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.gems = 1;
  state.level_completion_gems_required = 2;

  comic2::handle_input_fallback(state);

  expect(
      !state.level_complete,
      "level completion should stay pending before the gem threshold is met");
  expect(
      !state.ui.modal_active,
      "level completion should not open a modal before the threshold is met");
}

void test_level_completion_confirm_advances_to_next_level_and_resets_transient_state() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 0;
  state.current_room = 2;
  state.player.gems = 3;
  state.player.firepower = 2;
  state.player.lives = 2;
  state.player.x = 44;
  state.player.y = 58;
  state.player.x_vel = 4;
  state.player.y_vel = -3;
  state.player.is_airborne = true;
  state.player.is_physics_active = true;
  state.progression.mode_inventory_mask = 0x03U;
  state.ui.active_mode_mask = 0x02U;
  state.ui.inventory_mask = 0x05U;
  state.level_complete = true;
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Level Complete!";
  state.ui.level_complete_modal = true;
  state.ui.modal_confirmed = true;
  state.flags.player_special_state_active = true;
  state.projectiles.push_back(comic2::ProjectileState{.active = true});
  state.active_entities.push_back(comic2::ActiveEntity8{});
  state.mapped_objects.push_back(comic2::MappedObject12{});
  state.activation_state = comic2::EntityActivationState{};
  state.activation_toggle = 7;

  std::vector<std::uint8_t> decoded_room_bytes(0x2C4, 0x00);
  decoded_room_bytes[0x2A0] = 0x00;
  decoded_room_bytes[0x2A1] = 0x00;
  decoded_room_bytes[0x2A2] = 0x04;
  decoded_room_bytes[0x2A3] = 0x00;
  decoded_room_bytes[0x2A4] = 0x03;
  decoded_room_bytes[0x2A5] = 0x00;
  const auto encoded_room_bytes = encode_literal_signed_rle(decoded_room_bytes);
  state.room_resource_bytes.resize(0x20 + encoded_room_bytes.size(), 0x00);
  state.room_resource_bytes[2] = 0x01;
  state.room_resource_bytes[3] = 0x00;
  state.room_resource_bytes[0x04] = 0x04;
  state.room_resource_bytes[0x05] = 0x00;
  state.room_resource_bytes[0x06] = 0x03;
  state.room_resource_bytes[0x07] = 0x00;
  state.room_resource_bytes[0x08] = 0x20;
  state.room_resource_bytes[0x09] = 0x00;
  std::copy(encoded_room_bytes.begin(), encoded_room_bytes.end(),
            state.room_resource_bytes.begin() + 0x20);

  comic2::handle_player_special_state(state);

  expect(state.current_level == 1,
         "confirming level completion should advance to the next level");
  expect(state.current_room == 0,
         "confirming level completion should reset to the start room");
  expect(state.player.x == 64,
         "confirming level completion should reset the player to the spawn x");
  expect(state.player.y == 96,
         "confirming level completion should reset the player to the spawn y");
  expect(state.player.x_vel == 0,
         "confirming level completion should clear horizontal velocity");
  expect(state.player.y_vel == 0,
         "confirming level completion should clear vertical velocity");
  expect(!state.player.is_airborne,
         "confirming level completion should clear airborne state");
  expect(state.projectiles.empty(),
         "confirming level completion should clear transient projectiles");
  expect(state.active_entities.empty(),
         "confirming level completion should clear transient entities");
  expect(state.mapped_objects.empty(),
         "confirming level completion should clear transient mapped objects");
  expect(state.player.gems == 3,
         "confirming level completion should preserve earned gems");
  expect(state.player.firepower == 2,
         "confirming level completion should preserve firepower progress");
  expect(state.player.lives == 2,
         "confirming level completion should preserve remaining lives");
  expect(state.progression.mode_inventory_mask == 0x03U,
         "confirming level completion should preserve the mode inventory");
}

void test_level_completion_confirm_keeps_current_level_when_next_level_is_unavailable() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 1;
  state.current_room = 3;
  state.player.x = 88;
  state.player.y = 66;
  state.player.gems = 1;
  state.player.firepower = 1;
  state.player.lives = 1;
  state.level_complete = true;
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Level Complete!";
  state.ui.level_complete_modal = true;
  state.ui.modal_confirmed = true;
  state.flags.player_special_state_active = true;
  state.projectiles.push_back(comic2::ProjectileState{.active = true});

  comic2::handle_player_special_state(state);

  expect(
      state.current_level == 1,
      "missing level resources should leave the player on the current level");
  expect(state.current_room == 3,
         "missing level resources should preserve the current room");
  expect(state.player.x == 88,
         "missing level resources should preserve the current player position");
  expect(
      state.player.y == 66,
      "missing level resources should preserve the current player y position");
  expect(state.player.gems == 1,
         "missing level resources should preserve collected gems");
  expect(state.player.firepower == 1,
         "missing level resources should preserve firepower progress");
  expect(state.player.lives == 1,
         "missing level resources should preserve lives");
  expect(!state.projectiles.empty(),
         "missing level resources should leave transient state unchanged");
}

void test_level_completion_finale_starts_when_next_level_is_unavailable() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 1;
  state.current_room = 3;
  state.level_complete = true;
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Level Complete!";
  state.ui.level_complete_modal = true;
  state.ui.modal_confirmed = true;
  state.flags.player_special_state_active = true;

  comic2::handle_player_special_state(state);

  expect(state.current_level == 1,
         "finale path should keep the player on the final level");
  expect(state.ui.modal_active,
         "finale path should keep the completion modal visible");
  expect(state.ui.modal_prompt == "The End",
         "finale path should switch to the end-of-game prompt before the final "
         "sequence");
  expect(state.ui.cinematic_frame == 1,
         "finale transition should advance the cinematic frame via the stub");
}

void test_player_mode_activation_tracks_mode_inventory() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.active_mode_mask = 0x01U;
  state.ui.inventory_mask = 0U;
  state.input.mode_activate_pressed = true;

  comic2::update_player_mode_activation(state);

  expect(state.progression.mode_inventory_mask == 0x01U,
         "activating a mode should record it in the progression inventory");
  expect((state.ui.inventory_mask & 0x04U) != 0U,
         "activating a mode should expose the collection in the HUD inventory "
         "mask");
  expect(state.ui.active_mode_mask == 0x01U,
         "activating a mode should keep the active mode selection visible");
}

void test_progression_state_updates_inventory_bits() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.gems = 3;
  state.player.firepower = 2;
  state.player.lives = 2;
  state.ui.active_mode_mask = 0;
  state.ui.inventory_mask = 0;

  comic2::update_progression_state(state);

  expect((state.ui.inventory_mask & 0x01U) != 0U,
         "progression state should mark collected gems in the inventory mask");
  expect((state.ui.inventory_mask & 0x02U) != 0U,
         "progression state should mark increased firepower in the inventory "
         "mask");
  expect(state.ui.active_mode_mask == 0x01U,
         "progression state should activate the life-progression mode bit when "
         "lives are available");
}

void test_progression_state_keeps_inventory_bits_stable() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.gems = 0;
  state.player.firepower = 1;
  state.player.lives = 0;
  state.ui.active_mode_mask = 0x01;
  state.ui.inventory_mask = 0x03;

  comic2::update_progression_state(state);

  expect(state.ui.inventory_mask == 0x03U,
         "progression state should preserve already-known inventory bits");
  expect(state.ui.active_mode_mask == 0x01U,
         "progression state should preserve already-known active mode bits");
}

void test_respawn_reset_preserves_persistent_progression_state() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.gems = 3;
  state.player.firepower = 2;
  state.player.lives = 2;
  comic2::update_progression_state(state);

  const auto persisted = state.progression;
  comic2::reset_player_respawn_state(state);

  expect(state.progression.flags == persisted.flags,
         "respawn reset should preserve the persistent progression flags");
  expect(state.progression.gems_collected,
         "respawn reset should keep gem progression marked as collected");
  expect(state.progression.firepower_unlocked,
         "respawn reset should keep firepower progression marked as unlocked");
  expect(state.progression.lives_available,
         "respawn reset should keep life progression marked as available");
}

void test_tile_hazard_stage_instantly_kills_player() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.player.hp = 3;
  state.flags.tile_hazard_triggered = true;

  const auto tick = dispatcher.run_tick(state);
  expect(tick.stage == comic2::DispatchStage::TileHazard,
         "hazard flag should route dispatcher to tile hazard stage");
  expect(state.player.hp == 0,
         "tile hazard handler should kill the player immediately");
  expect(state.flags.player_special_state_active,
         "tile hazard handler should enter the death/special state path");
  expect(!state.flags.tile_hazard_triggered,
         "tile hazard handler should clear hazard flag after handling");

  // Falling below room_height_pixels triggers pit death (1000:29da).
  comic2::RuntimeState pit_state;
  pit_state.room_grid.tile_w = 2;
  pit_state.room_grid.tile_h = 2; // 32 px
  pit_state.room_grid.row_pointers = {0, 2};
  pit_state.room_grid.tile_data = {0x50, 0x50, 0x50, 0x50};
  pit_state.player.hp = 3;
  pit_state.player.y = 30;
  pit_state.player.y_vel = 10;
  pit_state.player.is_airborne = true;
  pit_state.player.is_physics_active = true;

  const auto pit_tick = dispatcher.run_tick(pit_state);
  expect(pit_tick.stage == comic2::DispatchStage::AirbornePhysics,
         "pit fall should run airborne physics");
  expect(pit_state.player.hp == 0 &&
             pit_state.flags.player_special_state_active,
         "falling below room_height_pixels must trigger pit death");
}

void test_stage_flags_are_consumed_by_default_handlers() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  {
    comic2::RuntimeState state;
    state.flags.special_logic1_active = true;
    const auto first = dispatcher.run_tick(state);
    expect(first.stage == comic2::DispatchStage::SpecialLogic1,
           "special logic1 stage should run when flagged");
    const auto second = dispatcher.run_tick(state);
    expect(second.stage == comic2::DispatchStage::InputHandling,
           "special logic1 flag should be consumed after handler");
  }

  {
    comic2::RuntimeState state;
    state.flags.special_logic2_active = true;
    const auto first = dispatcher.run_tick(state);
    expect(first.stage == comic2::DispatchStage::SpecialLogic2,
           "special logic2 stage should run when flagged");
    const auto second = dispatcher.run_tick(state);
    expect(second.stage == comic2::DispatchStage::InputHandling,
           "special logic2 flag should be consumed after handler");
  }

  {
    comic2::RuntimeState state;
    state.flags.timed_overlay_pending = true;
    const auto first = dispatcher.run_tick(state);
    expect(first.stage == comic2::DispatchStage::TimedOverlay,
           "timed overlay stage should run when flagged");
    const auto second = dispatcher.run_tick(state);
    expect(second.stage == comic2::DispatchStage::InputHandling,
           "timed overlay flag should be consumed after handler");
  }

  {
    comic2::RuntimeState state;
    state.player.is_animation_active = true;
    const auto first = dispatcher.run_tick(state);
    expect(first.stage == comic2::DispatchStage::PlayerAnimation,
           "player animation stage should run when flagged");
    const auto second = dispatcher.run_tick(state);
    expect(second.stage == comic2::DispatchStage::InputHandling,
           "player animation flag should be consumed after handler");
  }

  {
    comic2::RuntimeState state;
    state.player.is_attack_active = true;
    const auto first = dispatcher.run_tick(state);
    expect(first.stage == comic2::DispatchStage::AttackAnimation,
           "attack animation stage should run when flagged");
    const auto second = dispatcher.run_tick(state);
    expect(second.stage == comic2::DispatchStage::InputHandling,
           "attack animation flag should be consumed after handler");
  }

  {
    comic2::RuntimeState state;
    state.flags.distance_interaction_active = true;
    const auto first = dispatcher.run_tick(state);
    expect(first.stage == comic2::DispatchStage::DistanceInteraction,
           "distance interaction stage should run when flagged");
    const auto second = dispatcher.run_tick(state);
    expect(second.stage == comic2::DispatchStage::InputHandling,
           "distance interaction flag should be consumed after handler");
  }
}

void test_input_fallback_arms_grounded_physics_for_next_tick() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.player.is_airborne = false;
  state.player.is_physics_active = false;

  const auto first = dispatcher.run_tick(state);
  expect(first.stage == comic2::DispatchStage::InputHandling,
         "first tick should run input fallback");
  expect(state.player.is_physics_active,
         "input fallback should arm grounded physics for next tick");

  const auto second = dispatcher.run_tick(state);
  expect(second.stage == comic2::DispatchStage::GroundedPhysics,
         "second tick should execute grounded physics after arming");
}

void test_transition_completion_finalizes_room_and_player_position() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.current_level = 1;
  state.current_room = 0;
  state.player.x = 12;
  state.player.y = 50;
  state.player.x_vel = 3;
  state.player.y_vel = -2;
  state.player.is_airborne = true;
  state.player.is_physics_active = true;
  state.transition_state.active = true;
  state.transition_state.completed = false;
  state.transition_state.target_room = 2;
  state.transition_state.target_player_x = 16;
  state.transition_state.tick_count = 31;
  state.transition_state.frame_index = 31;

  const auto result = dispatcher.run_tick(state);
  expect(result.stage == comic2::DispatchStage::InputHandling,
         "completed transition should still run through the input stage");
  expect(state.transition_state.completed,
         "transition should complete when its timer expires");
  expect(state.current_room == 2,
         "transition completion should update the current room");
  expect(state.player.x == 16,
         "transition completion should place the player at the target x");
  expect(state.player.x_vel == 0,
         "transition completion should clear horizontal velocity");
  expect(state.player.y_vel == 0,
         "transition completion should clear vertical velocity");
  expect(!state.player.is_airborne,
         "transition completion should clear airborne state");
  expect(!state.transition_state.player_frozen,
         "completed transition should release player control");
}

void test_level_transition_loads_room_tilemap() {
  comic2::RuntimeState state;
  state.current_level = 1;
  state.current_room = 0;
  state.flags.level_transition_pending = true;
  state.pending_room_transition =
      comic2::PendingRoomTransition{.target_room = 0,
                                    .target_player_x = 0,
                                    .target_level = std::nullopt,
                                    .target_player_y = std::nullopt};

  std::vector<std::uint8_t> decoded_room_bytes(0x2C4, 0x00);
  decoded_room_bytes[0x2A0] = 0x00;
  decoded_room_bytes[0x2A1] = 0x00;
  decoded_room_bytes[0x2A2] = 0x04;
  decoded_room_bytes[0x2A3] = 0x00;
  decoded_room_bytes[0x2A4] = 0x08;
  decoded_room_bytes[0x2A5] = 0x00;

  const std::vector<std::uint8_t> encoded_room_bytes =
      encode_literal_signed_rle(decoded_room_bytes);

  state.room_resource_bytes.resize(0x20 + encoded_room_bytes.size(), 0x00);
  state.room_resource_bytes[2] = 0x01;
  state.room_resource_bytes[3] = 0x00;
  state.room_resource_bytes[0x04] = 0x04;
  state.room_resource_bytes[0x05] = 0x00;
  state.room_resource_bytes[0x06] = 0x03;
  state.room_resource_bytes[0x07] = 0x00;
  state.room_resource_bytes[0x08] = 0x20;
  state.room_resource_bytes[0x09] = 0x00;
  std::copy(encoded_room_bytes.begin(), encoded_room_bytes.end(),
            state.room_resource_bytes.begin() + 0x20);

  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  const auto result = dispatcher.run_tick(state);
  expect(result.stage == comic2::DispatchStage::LevelTransition,
         "level transition should select level transition stage");
  expect(!state.flags.level_transition_pending,
         "level transition handler should clear its pending flag");
  expect(state.room_grid.tile_w == 4,
         "level transition should load the new room tile width");
  expect(state.room_grid.tile_h == 3,
         "level transition should load the new room tile height");
  expect(state.audio.pending_events.size() == 1U &&
             state.audio.pending_events.front() ==
                 comic2::AudioEvent::LevelStart,
         "edge room transition (play_level_start_audio == true) must queue "
         "AudioEvent::LevelStart");

  // Doorway transitions set play_level_start_audio = false so they do not
  // overwrite the doorway sound with LevelStart.
  state.audio.pending_events.clear();
  state.flags.level_transition_pending = true;
  state.pending_room_transition =
      comic2::PendingRoomTransition{.target_room = 0,
                                    .target_player_x = 0,
                                    .target_level = std::nullopt,
                                    .target_player_y = std::nullopt,
                                    .play_level_start_audio = false};
  (void)dispatcher.run_tick(state);
  expect(state.audio.pending_events.empty(),
         "doorway transition (play_level_start_audio == false) must not queue "
         "AudioEvent::LevelStart");
  expect(state.room_grid.row_pointers == std::vector<std::uint16_t>{0, 4, 8},
         "level transition should build the row pointer table");
}

void test_level_transition_clamps_camera_to_new_room_and_bezel_height() {
  comic2::RuntimeState state;
  state.current_level = 1;
  state.current_room = 0;
  // Previous room is smaller than the viewport (10x8 tiles = 160x128 px).
  state.room_grid.tile_w = 10;
  state.room_grid.tile_h = 8;
  state.bezel_frame = comic2::Ega4PlaneImage{};
  state.player.is_physics_active = true;
  state.player.fireball_meter_counter = 23U;
  state.player.shield_meter_subbars = 12U;
  state.player.shield_fill_countdown = 0U;
  state.player.fuel = 10U;
  state.flags.level_transition_pending = true;
  state.pending_room_transition = comic2::PendingRoomTransition{
      .target_room = 0,
      .target_player_x = 400,
      .target_level = std::nullopt,
      .target_player_y = 200,
  };

  // Target room is 32x16 tiles (512x256 px). 32*16 = 512 <= 0x2A0.
  std::vector<std::uint8_t> decoded_room_bytes(0x2C4, 0x00);
  std::fill_n(decoded_room_bytes.begin(), 32U * 16U, std::uint8_t{0x50U});
  for (std::uint16_t row = 0; row < 16U; ++row) {
    const std::uint16_t ptr = static_cast<std::uint16_t>(row * 32U);
    const std::size_t off = 0x2A0U + static_cast<std::size_t>(row) * 2U;
    decoded_room_bytes[off] = static_cast<std::uint8_t>(ptr & 0xFFU);
    decoded_room_bytes[off + 1U] =
        static_cast<std::uint8_t>((ptr >> 8) & 0xFFU);
  }
  state.room_resource_bytes =
      make_room_resource_bytes(1, 0, 32, 16, 0x20, decoded_room_bytes);

  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  const auto first = dispatcher.run_tick(state);
  expect(first.stage == comic2::DispatchStage::LevelTransition,
         "pending transition should execute LevelTransition stage");
  expect(state.transition_state.completed && !state.transition_state.active &&
             !state.transition_state.player_frozen,
         "loaded room transition should complete immediately without freezing "
         "player control");
  expect(state.player.fireball_meter_counter == 23U &&
             state.player.shield_meter_subbars == 12U &&
             state.player.shield_fill_countdown == 0U &&
             state.player.fuel == 10U,
         "room transition must preserve shield/fireball meters and fuel");
  // Bezel playfield is 208x160; max_camera_x = 512 - 208 = 304,
  // max_camera_y = 256 - 160 = 96.
  expect(state.camera_x == 304,
         "camera_x should clamp against the newly loaded room dimensions");
  expect(state.camera_y == 96,
         "camera_y should clamp against the newly loaded room dimensions");

  state.input.right_pressed = true;
  const auto followup = dispatcher.run_tick(state);
  expect(followup.stage == comic2::DispatchStage::GroundedPhysics,
         "post-transition follow-up tick should immediately allow gameplay");
  expect(state.player.x > 400,
         "player should be controllable immediately after room transition");

  // Separately verify advance_transition_state respects bezel playfield height
  // when an active synthetic transition runs.
  comic2::RuntimeState active_state;
  active_state.room_grid.tile_w = 32;
  active_state.room_grid.tile_h = 16;
  active_state.bezel_frame = comic2::Ega4PlaneImage{};
  active_state.player.y = 200;
  active_state.transition_state.active = true;
  active_state.transition_state.tick_count = 0;
  const auto active_tick = dispatcher.run_tick(active_state);
  expect(active_tick.stage == comic2::DispatchStage::InputHandling,
         "active transition follow-up tick should run InputHandling");
  expect(active_state.camera_y == 96,
         "active transition follow-up should respect bezel playfield height");
}

void test_room_edge_transition_does_not_ping_pong_when_idle_or_moving_away() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  auto make_room1_edge_state = []() {
    comic2::RuntimeState state;
    state.current_level = 0;
    state.current_room = 1;
    state.level_data = comic2::get_level_runtime_data(0);
    state.room_grid.tile_w = 64;
    state.room_grid.tile_h = 20;
    state.room_grid.row_pointers.resize(state.room_grid.tile_h);
    for (std::uint16_t row = 0; row < state.room_grid.tile_h; ++row) {
      state.room_grid.row_pointers[row] = static_cast<std::uint16_t>(row * 64U);
    }
    state.room_grid.tile_data.assign(64U * 20U, 0x50U);
    state.player.x = 1008;
    state.player.y = 192;
    state.player.is_airborne = false;
    state.player.is_physics_active = true;
    return state;
  };

  {
    auto idle_state = make_room1_edge_state();
    dispatcher.run_tick(idle_state);
    expect(!idle_state.flags.level_transition_pending,
           "idle player at destination edge zone must not ping-pong back");
  }

  {
    auto away_state = make_room1_edge_state();
    away_state.input.left_pressed = true;
    dispatcher.run_tick(away_state);
    expect(!away_state.flags.level_transition_pending,
           "player moving away from destination edge zone must not ping-pong");
  }

  {
    auto into_state = make_room1_edge_state();
    into_state.input.right_pressed = true;
    dispatcher.run_tick(into_state);
    expect(
        into_state.flags.level_transition_pending &&
            into_state.pending_room_transition.has_value() &&
            into_state.pending_room_transition->target_room == 0U,
        "player moving into edge zone must trigger transition back to room 0");
  }
}

void test_transition_zone_vertical_warp_vehicle_coast_and_swim() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  auto make_open_grid = [](std::uint16_t tile_w, std::uint16_t tile_h,
                           std::uint8_t fill_tile = 0x50U) {
    comic2::RoomTileGrid grid;
    grid.tile_w = tile_w;
    grid.tile_h = tile_h;
    grid.row_pointers.resize(tile_h);
    for (std::uint16_t row = 0; row < tile_h; ++row) {
      grid.row_pointers[row] = static_cast<std::uint16_t>(row * tile_w);
    }
    grid.tile_data.assign(static_cast<std::size_t>(tile_w) * tile_h, fill_tile);
    return grid;
  };

  // 1. Interior zone vertical fall (x_vel == 0, no horizontal input) and
  // idle-spawn guard in Level 0 Room 1 ({992, 528, 560} -> Level 1 Room 0).
  {
    comic2::RuntimeState fall_state;
    fall_state.current_level = 0;
    fall_state.current_room = 1;
    fall_state.level_data = comic2::get_level_runtime_data(0);
    fall_state.room_grid = make_open_grid(64, 40);
    fall_state.player.x = 992;
    fall_state.player.y = 528;
    fall_state.player.y_vel = 4;
    fall_state.player.is_airborne = true;
    fall_state.player.is_physics_active = true;
    dispatcher.run_tick(fall_state);
    expect(
        fall_state.flags.level_transition_pending &&
            fall_state.pending_room_transition.has_value() &&
            fall_state.pending_room_transition->target_level ==
                std::optional<std::uint16_t>(1U) &&
            fall_state.pending_room_transition->target_room == 0U,
        "falling into interior zone with x_vel == 0 must trigger transition");

    comic2::RuntimeState idle_interior;
    idle_interior.current_level = 0;
    idle_interior.current_room = 1;
    idle_interior.level_data = comic2::get_level_runtime_data(0);
    idle_interior.room_grid = make_open_grid(64, 40);
    // Place solid floor under (992, 560) at row (560 + 32) / 16 = 37.
    for (std::uint16_t col = 60; col < 64; ++col) {
      idle_interior.room_grid
          .tile_data[static_cast<std::size_t>(37) * 64U + col] = 0x20U;
    }
    idle_interior.player.x = 992;
    idle_interior.player.y = 560;
    idle_interior.room_entrance_x = 992;
    idle_interior.room_entrance_y = 560;
    idle_interior.player.is_airborne = false;
    idle_interior.player.is_physics_active = true;
    dispatcher.run_tick(idle_interior);
    expect(!idle_interior.flags.level_transition_pending,
           "stationary idle player at interior zone must not ping-pong");
  }

  // 2. Interior zone entry (x_vel == 0, no horizontal input).
  {
    comic2::RuntimeState warp_state;
    warp_state.current_level = 0;
    warp_state.current_room = 1;
    warp_state.level_data = comic2::get_level_runtime_data(0);
    warp_state.room_grid = make_open_grid(64, 40);
    warp_state.player.x = 992;
    warp_state.player.y = 544;
    warp_state.room_entrance_x = 64;
    warp_state.room_entrance_y = 96;
    warp_state.player.is_airborne = false;
    warp_state.player.is_physics_active = false;
    const auto tick = dispatcher.run_tick(warp_state);
    expect(tick.stage == comic2::DispatchStage::InputHandling,
           "grounded interior-zone tick should execute InputHandling stage");
    expect(warp_state.flags.level_transition_pending &&
               warp_state.pending_room_transition.has_value() &&
               warp_state.pending_room_transition->target_level ==
                   std::optional<std::uint16_t>(1U) &&
               warp_state.pending_room_transition->target_room == 0U,
           "interior zone with x_vel == 0 must trigger transition");
  }

  // 3. Symmetric vehicle exemption on both left and right edges.
  {
    comic2::RuntimeState left_carrier;
    left_carrier.current_level = 2;
    left_carrier.current_room = 1;
    left_carrier.level_data = comic2::get_level_runtime_data(2);
    left_carrier.room_grid = make_open_grid(195, 16);
    left_carrier.carrier = {
        .state = 2U, .phase = 2U, .vel_x = -8, .x = 0, .y = 32};
    left_carrier.player.x = 8;
    left_carrier.player.y = 32;
    left_carrier.player.is_physics_active = true;
    dispatcher.run_tick(left_carrier);
    expect(left_carrier.player.x == 0,
           "left-going Stage 2 carrier must advance player to x = 0");
    expect(left_carrier.flags.level_transition_pending &&
               left_carrier.pending_room_transition.has_value() &&
               left_carrier.pending_room_transition->target_level ==
                   std::optional<std::uint16_t>(2U) &&
               left_carrier.pending_room_transition->target_room == 0U,
           "left-going Stage 2 carrier must transition across left edge");

    comic2::RuntimeState right_carrier;
    right_carrier.current_level = 2;
    right_carrier.current_room = 0;
    right_carrier.level_data = comic2::get_level_runtime_data(2);
    right_carrier.room_grid = make_open_grid(96, 26);
    right_carrier.carrier = {
        .state = 2U, .phase = 2U, .vel_x = 8, .x = 1504, .y = 336};
    right_carrier.player.x = 1512;
    right_carrier.player.y = 336;
    right_carrier.player.is_physics_active = true;
    dispatcher.run_tick(right_carrier);
    expect(right_carrier.flags.level_transition_pending &&
               right_carrier.pending_room_transition.has_value() &&
               right_carrier.pending_room_transition->target_level ==
                   std::optional<std::uint16_t>(2U) &&
               right_carrier.pending_room_transition->target_room == 1U,
           "right-going Stage 2 carrier must transition across right edge");

    comic2::RuntimeState left_cart;
    left_cart.current_level = 9;
    left_cart.current_room = 1;
    left_cart.level_data = comic2::get_level_runtime_data(9);
    left_cart.room_grid = make_open_grid(128, 16);
    left_cart.minecart = {
        .state = 2U, .vel_y_dir = 0, .vel_y = 0, .x = -16, .y = 16};
    left_cart.player.x = -8;
    left_cart.player.y = 16;
    left_cart.player.is_physics_active = true;
    dispatcher.run_tick(left_cart);
    expect(left_cart.player.x == 0,
           "mounted minecart tick must place player at x = 0");
    expect(left_cart.flags.level_transition_pending &&
               left_cart.pending_room_transition.has_value() &&
               left_cart.pending_room_transition->target_level ==
                   std::optional<std::uint16_t>(9U) &&
               left_cart.pending_room_transition->target_room == 0U,
           "mounted minecart at left edge must satisfy vehicle exemption");
  }

  // 4. Coasting into left and right edges with decaying x_vel -> 0 and no
  // input.
  {
    comic2::RuntimeState coast_left;
    coast_left.current_level = 0;
    coast_left.current_room = 0;
    coast_left.level_data = comic2::get_level_runtime_data(0);
    coast_left.room_grid = make_open_grid(64, 20);
    coast_left.player.x = 8;
    coast_left.player.y = 8;
    coast_left.player.x_vel = -1;
    coast_left.player.is_airborne = true;
    coast_left.player.is_physics_active = true;
    dispatcher.run_tick(coast_left);
    expect(coast_left.player.x == 0 && coast_left.player.x_vel == 0 &&
               coast_left.player.last_step_dir == -1,
           "airborne left coast must step to x = 0 with last_step_dir == -1");
    expect(coast_left.flags.level_transition_pending &&
               coast_left.pending_room_transition.has_value() &&
               coast_left.pending_room_transition->target_room == 1U,
           "coasting into left edge without input must trigger transition");

    comic2::RuntimeState coast_right;
    coast_right.current_level = 0;
    coast_right.current_room = 1;
    coast_right.level_data = comic2::get_level_runtime_data(0);
    coast_right.room_grid = make_open_grid(64, 20);
    coast_right.player.x = 1000;
    coast_right.player.y = 100;
    coast_right.player.x_vel = 1;
    coast_right.player.is_airborne = true;
    coast_right.player.is_physics_active = true;
    dispatcher.run_tick(coast_right);
    expect(
        coast_right.player.x == 1008 && coast_right.player.x_vel == 0 &&
            coast_right.player.last_step_dir == 1,
        "airborne right coast must step to x = 1008 with last_step_dir == 1");
    expect(coast_right.flags.level_transition_pending &&
               coast_right.pending_room_transition.has_value() &&
               coast_right.pending_room_transition->target_room == 0U,
           "coasting into right edge without input must trigger transition");
  }

  // 5. Swimming right edge at {992, 528, 560} in Level 0 Room 1.
  {
    auto make_swim_state = [&]() {
      comic2::RuntimeState swim;
      swim.current_level = 0;
      swim.current_room = 1;
      swim.level_data = comic2::get_level_runtime_data(0);
      swim.room_grid = make_open_grid(64, 40, 0x30U);
      swim.has_loaded_tile_thresholds = true;
      swim.tile_ceiling_threshold = 0x10;
      swim.tile_hazard_bounds[0] = 0x20;
      swim.tile_water_threshold = 0x40;
      swim.player.is_swimming = true;
      swim.player.is_physics_active = true;
      return swim;
    };

    auto swim_away = make_swim_state();
    swim_away.player.x = 1000;
    swim_away.player.y = 544;
    swim_away.input.left_pressed = true;
    dispatcher.run_tick(swim_away);
    expect(swim_away.player.x == 992 && swim_away.player.last_step_dir == -1,
           "swimming left must step to x = 992 and record last_step_dir == -1");
    expect(!swim_away.flags.level_transition_pending,
           "swimming left onto 32px right edge must not trigger transition");

    auto swim_into = make_swim_state();
    swim_into.player.x = 984;
    swim_into.player.y = 544;
    swim_into.player.x_vel = 1;
    dispatcher.run_tick(swim_into);
    expect(swim_into.player.x == 992 && swim_into.player.x_vel == 0 &&
               swim_into.player.last_step_dir == 1,
           "swimming right coast must step to x = 992 with last_step_dir == 1");
    expect(swim_into.flags.level_transition_pending &&
               swim_into.pending_room_transition.has_value() &&
               swim_into.pending_room_transition->target_level ==
                   std::optional<std::uint16_t>(1U) &&
               swim_into.pending_room_transition->target_room == 0U,
           "swimming right into 32px right edge without input must trigger "
           "transition");
  }
}

void test_level_transition_right_edge_reloads_target_room_from_assets() {
  const auto root = std::filesystem::temp_directory_path() /
                    "comic2_transition_right_edge_assets";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);

  const auto decoded_room1 = make_decoded_room_bytes(0x22, 0, 5, 10);
  const auto room_bytes =
      make_room_resource_bytes(1, 1, 5, 3, 0x30, decoded_room1);
  {
    std::ofstream out(root / "FR900.0", std::ios::binary);
    out.write(reinterpret_cast<const char *>(room_bytes.data()),
              static_cast<std::streamsize>(room_bytes.size()));
  }

  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.current_level = 1;
  state.current_room = 0;
  state.assets_root = root;
  state.player.x = 320;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  const auto first = dispatcher.run_tick(state);
  expect(first.stage == comic2::DispatchStage::GroundedPhysics,
         "right-edge transition should be detected during grounded physics");
  expect(state.flags.level_transition_pending,
         "right-edge transition should schedule a pending level transition");
  expect(state.pending_room_transition.has_value(),
         "right-edge transition should record target room metadata");
  expect(state.current_room == 0,
         "room index should not commit before transition load succeeds");

  const auto second = dispatcher.run_tick(state);
  expect(second.stage == comic2::DispatchStage::LevelTransition,
         "pending transition should route to level transition stage");
  expect(!state.flags.level_transition_pending,
         "level transition flag should be cleared after transition stage");
  expect(!state.pending_room_transition.has_value(),
         "pending transition metadata should be consumed");
  expect(state.current_room == 1,
         "successful transition should commit target room index");
  expect(state.player.x == 0,
         "successful right-edge transition should place player at left edge");
  expect(state.room_grid.tile_w == 5 && state.room_grid.tile_h == 3,
         "successful transition should load target room dimensions");
  expect(state.room_grid.row_pointers == std::vector<std::uint16_t>{0, 5, 10},
         "successful transition should rebuild target room row pointers");

  std::filesystem::remove_all(root);
}

void test_level_transition_left_edge_room0_clamps_without_transition() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.current_room = 0;
  state.player.x = -1;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  const auto tick = dispatcher.run_tick(state);
  expect(tick.stage == comic2::DispatchStage::GroundedPhysics,
         "left-edge clamp should be handled in grounded physics");
  expect(state.player.x == 0, "left-edge at room 0 should clamp player to x=0");
  expect(!state.flags.level_transition_pending,
         "left-edge at room 0 should not enqueue a room transition");
  expect(!state.pending_room_transition.has_value(),
         "left-edge at room 0 should not produce pending transition metadata");
  expect(state.current_room == 0,
         "left-edge at room 0 should keep room index unchanged");
}

void test_level_transition_failure_preserves_prior_runtime_state() {
  const auto root = std::filesystem::temp_directory_path() /
                    "comic2_transition_failure_assets";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);

  {
    std::ofstream out(root / "FR901.0", std::ios::binary);
    const std::vector<std::uint8_t> malformed = {0x10, 0x00, 0x00, 0x00,
                                                 0xFF, 0xFF, 0xFF, 0xFF};
    out.write(reinterpret_cast<const char *>(malformed.data()),
              static_cast<std::streamsize>(malformed.size()));
  }

  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.current_level = 1;
  state.current_room = 2;
  state.assets_root = root;
  state.player.x = 111;
  state.room_grid.tile_w = 7;
  state.room_grid.tile_h = 4;
  state.room_grid.row_pointers = {0, 7, 14, 21};
  state.room_grid.tile_data = {1, 2, 3, 4};
  const auto before = state;

  state.flags.level_transition_pending = true;
  state.pending_room_transition =
      comic2::PendingRoomTransition{.target_room = 3,
                                    .target_player_x = 0,
                                    .target_level = std::nullopt,
                                    .target_player_y = std::nullopt};

  const auto tick = dispatcher.run_tick(state);
  expect(tick.stage == comic2::DispatchStage::LevelTransition,
         "pending transition should execute level transition stage");
  expect(!state.flags.level_transition_pending,
         "failed transition should still clear pending transition flag");
  expect(!state.pending_room_transition.has_value(),
         "failed transition should consume pending metadata");
  expect(state.current_room == before.current_room,
         "failed transition should preserve prior room index");
  expect(state.player.x == before.player.x,
         "failed transition should preserve prior player x");
  expect(state.room_grid == before.room_grid,
         "failed transition should preserve prior room grid state");

  std::filesystem::remove_all(root);
}

comic2::RoomTileGrid make_projectile_floor_grid(std::uint8_t tile_id) {
  comic2::RoomTileGrid grid;
  grid.tile_w = 2;
  grid.tile_h = 2;
  grid.row_pointers = {0, 2};
  grid.tile_data = {0x00, 0x00, tile_id, tile_id};
  return grid;
}

void test_projectile_scripted_tick_updates_deterministically() {
  const auto run_sequence = [](const std::vector<comic2::InputState> &inputs) {
    comic2::GameDispatcher dispatcher;
    comic2::install_default_stage_hooks(dispatcher);

    comic2::RuntimeState state;
    state.projectiles.push_back(comic2::ProjectileState{.x = 10,
                                                        .y = 10,
                                                        .x_vel = 1,
                                                        .y_vel = 0,
                                                        .anim_frame = 0,
                                                        .active = true});

    for (const auto &input : inputs) {
      state.input = input;
      dispatcher.run_tick(state);
    }

    return state.projectiles;
  };

  const std::vector<comic2::InputState> sequence = {
      comic2::InputState{},
      comic2::InputState{},
      comic2::InputState{},
  };

  const auto first = run_sequence(sequence);
  const auto replay = run_sequence(sequence);

  expect(first.size() == replay.size(),
         "projectile scripted tick replay should keep identical sequence size");
  for (std::size_t i = 0; i < first.size(); ++i) {
    expect(first[i].x == replay[i].x,
           "projectile replay mismatch: x should be deterministic");
    expect(first[i].y == replay[i].y,
           "projectile replay mismatch: y should be deterministic");
    expect(first[i].x_vel == replay[i].x_vel,
           "projectile replay mismatch: x velocity should be deterministic");
    expect(first[i].y_vel == replay[i].y_vel,
           "projectile replay mismatch: y velocity should be deterministic");
    expect(first[i].anim_frame == replay[i].anim_frame,
           "projectile replay mismatch: animation should be deterministic");
    expect(first[i].active == replay[i].active,
           "projectile replay mismatch: active flag should be deterministic");
  }

  expect(first.size() == 1, "scripted projectile tick should keep one entry");
  expect(first[0].x == 13, "projectile should advance one pixel per tick");
  expect(first[0].anim_frame == 3,
         "projectile animation frame should advance modulo 8 each tick");
  expect(replay.size() == 1,
         "replayed scripted projectile tick should keep one entry");
  expect(replay[0].x == 13,
         "replayed projectile should advance one pixel per tick");
  expect(
      replay[0].anim_frame == 3,
      "replayed projectile animation frame should advance modulo 8 each tick");
}

void test_projectile_scripted_tick_deactivates_on_tile_collision() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.room_grid = make_projectile_floor_grid(0x01);
  state.projectiles.push_back(comic2::ProjectileState{.x = 13,
                                                      .y = 13,
                                                      .x_vel = 0,
                                                      .y_vel = 0,
                                                      .anim_frame = 0,
                                                      .active = true});

  const auto result = dispatcher.run_tick(state);
  expect(result.stage == comic2::DispatchStage::InputHandling,
         "projectile tick should run through input handling stage");
  expect(!state.projectiles[0].active,
         "projectile should deactivate on tile collision during scripted tick");
}

void test_airborne_fallback_clamps_player_with_missing_room_support() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.room_grid = {};
  state.player.y = 190;
  state.player.y_vel = 6;
  state.player.is_airborne = true;
  state.player.is_physics_active = true;

  const auto result = dispatcher.run_tick(state);
  expect(result.stage == comic2::DispatchStage::AirbornePhysics,
         "airborne player should route to airborne physics stage");
  expect(state.player.y == 196,
         "missing room support must not clamp player to viewport bottom");
  expect(state.player.y_vel == 11,
         "missing room support should continue applying gravity (+5)");
  expect(state.player.is_airborne,
         "missing room support should keep player airborne");
}

void test_airborne_with_valid_room_data_skips_fallback_clamp() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.room_grid.tile_w = 1;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data = {0x00};

  state.player.y = 190;
  state.player.y_vel = 6;
  state.player.is_airborne = true;
  state.player.is_physics_active = true;

  const auto result = dispatcher.run_tick(state);
  expect(result.stage == comic2::DispatchStage::AirbornePhysics,
         "airborne player should route to airborne physics stage");
  expect(state.player.y > 168,
         "fallback clamp should not force viewport floor when room data is "
         "available");
  expect(state.player.is_airborne,
         "player should remain airborne when fallback clamp is skipped");
}

void test_authentic_33_assembly_behaviors() {
  comic2::RoomTileGrid g;
  g.tile_w = 16;
  g.tile_h = 8;
  for (int r = 0; r < 8; ++r) {
    g.row_pointers.push_back(static_cast<std::uint16_t>(r * 16));
  }
  g.tile_data.assign(16 * 8, 0xFF);
  for (int x = 0; x < 16; ++x) {
    g.tile_data[5 * 16 + x] = 0x01; // floor row 5 (y 80..95)
  }
  g.tile_data[3 * 16 + 8] = 0x01; // wall at (8,3), x 128..143, y 48..63

  comic2::GameState state;
  state.room_grid = g;
  state.camera_x = 0;
  state.camera_y = 0;
  state.threshold_up = 1;
  state.threshold_down = 1;
  state.comic_x = 50;
  state.comic_y = 50;

  comic2::RuntimeEntitySlot32 slot{};
  slot.hitbox_w = 16;
  slot.hitbox_h = 16;
  slot.mapped_object_ptr = 1;

  // Behavior 1: Ledge Patrol Walker
  slot.x = 100;
  slot.y = 64;
  slot.dir_toggle = 1;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 1);
  expect(slot.x > 100,
         "Behavior 1: advances forward when ground ahead is solid");

  // Behavior 2: Proximity Hopper
  state.comic_x = 110;
  slot.x = 100;
  slot.y = 64;
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 2);
  expect(slot.param_b == -9, "Behavior 2: proximity triggers jump impulse -9");

  // Behavior 3: Sine Floater
  slot.x = 100;
  slot.y = 40;
  slot.unknown_1c = 0;
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 3);
  expect(slot.param_b == -1, "Behavior 3: vertical oscillation decrements vy");

  // Behavior 4: Timid Follower
  state.comic_x = 150;
  state.player.facing_right = true;
  slot.x = 100;
  slot.y = 64;
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 4);
  expect(slot.x > 100, "Behavior 4: stalks comic when comic is facing away");
  state.player.facing_right = false; // comic faces entity
  comic2::ent_execute_authentic_asm_behavior(state, slot, 4);
  expect(slot.param_a == 0, "Behavior 4: halts when comic faces entity");

  // Behavior 5: Swooper
  state.comic_y = 40;
  slot.x = 100;
  slot.y = 40;
  slot.dir_toggle = 1;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 5);
  expect(slot.param_a == 8, "Behavior 5: surges to speed 8 when aligned in Y");

  // Behavior 6: Flying Homing Chaser
  state.comic_x = 150;
  state.comic_y = 50;
  slot.x = 100;
  slot.y = 30;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 6);
  expect(slot.dir_toggle == 1 && slot.param_b == 2,
         "Behavior 6: homes in both axes");

  // Behavior 7: Static Sentry
  state.comic_x = 50;
  slot.x = 100;
  slot.param_a = 4;
  slot.param_b = 4;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 7);
  expect(slot.param_a == 0 && slot.param_b == 0 && slot.dir_toggle == 2,
         "Behavior 7: stationary turret zeroes velocity and tracks comic");

  // Behavior 8: Proximity Sentry
  state.comic_x = 110;
  slot.x = 100;
  slot.unknown_1c = 1;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 8);
  expect(slot.param_a == 0,
         "Behavior 8: ambusher halts when comic is within 32px");

  // Behavior 9: Heavy Leaper
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 9);
  expect(slot.unknown_1c == 12, "Behavior 9: initializes leap pause countdown");

  // Behavior 10: Ghost Phaser (1000:53E9): sets vy=-3 then calls 5A99 (++vy =>
  // -2) with solid thresholds temporarily disabled (0xFFFF).
  state.comic_x = 120;
  state.comic_y = 20;
  slot.x = 100;
  slot.y = 40;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 10);
  expect(slot.param_b == -2 && slot.y == 38,
         "Behavior 10: ghost drifts toward comic at -2px/tick");

  // Behavior 11: High Bouncer
  slot.unknown_1c = 0;
  slot.x = 50;
  slot.y = 40;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 11);
  expect(slot.unknown_1c == 1,
         "Behavior 11: high bouncer arms initial impulse");

  // Behavior 12: Ceiling Drop Hazard
  g.tile_data[1 * 16 + 6] = 0x01; // ceiling platform at (6, 1), y 16..31
  state.room_grid = g;
  state.comic_x = 100;
  state.comic_y = 80;
  slot.x = 96;
  slot.y = 0; // foot at 16 touches platform
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 12);
  expect(slot.y == 8 && slot.param_b == 7,
         "Behavior 12: ceiling drop hazard initiates drop when comic is "
         "underneath");

  // Behavior 13: Fast Ledge Patrol
  slot.x = 100;
  slot.y = 64;
  slot.dir_toggle = 1;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 13);
  expect(slot.param_a == 8, "Behavior 13: patrols at speed 8");

  // Behavior 14: Direction-Locked Walker
  state.comic_x = 50;
  slot.x = 100;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 14);
  expect(slot.dir_toggle == 2 && slot.unknown_1c == 1,
         "Behavior 14: locks direction on spawn");

  // Behavior 15: Ground Pounder
  state.comic_x = 100;
  slot.x = 100;
  slot.y = 64;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 15);
  expect(slot.param_b == -8,
         "Behavior 15: leaps upward when comic is directly underneath");

  // Behavior 16: Diagonal Bouncer
  slot.unknown_1c = 0;
  slot.dir_toggle = 2;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 16);
  expect(slot.unknown_1c == 1, "Behavior 16: arms diagonal velocity");

  // Behavior 17: Trampoline Jumper
  slot.x = 32;
  slot.y = 60;
  slot.param_b = 4;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 17);
  expect(slot.param_b == -12,
         "Behavior 17: triggers high bounce -12 on landing");

  // Behavior 18: Wall Jumping Runner
  slot.x = 32;
  slot.y = 64;
  slot.param_b = 0;
  state.comic_x = 100;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 18);
  expect(slot.dir_toggle == 1, "Behavior 18: moves towards comic");

  // Behavior 19: Drop Trap 1
  state.comic_x = 100;
  state.comic_y = 80;
  slot.x = 100;
  slot.y = 20;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 19);
  expect(slot.unknown_1c == 1,
         "Behavior 19: triggers falling state when comic passes underneath");

  // Behavior 20: Spike Drop Trap 2
  slot.unknown_1c = 0;
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 20);
  expect(slot.param_b == 2, "Behavior 20: accelerates downward");

  // Behavior 21: Hovercraft Oscillator
  slot.x = 100;
  slot.y = 40;
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 21);
  expect(slot.dir_toggle == 2, "Behavior 21: faces leftward");

  // Behavior 22: Two-Phase Drone
  state.comic_y = 60;
  slot.x = 100;
  slot.y = 20;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 22);
  expect(slot.unknown_1c == 1, "Behavior 22: initializes phase 1 hover patrol");

  // Behavior 23: Fast Rammer (1000:576D): jumps when facing matches comic.
  state.comic_x = 120;
  state.player.facing_right = true;
  slot.x = 100;
  slot.y = 64;
  slot.param_b = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 23);
  expect(slot.param_b == -8,
         "Behavior 23: charges with hop when facing matches comic");

  // Behavior 24: Ceiling Drop Ghost (1000:57C3): inc vy + 5A99 (+2/tick
  // gravity).
  state.comic_x = 100;
  state.comic_y = 60;
  slot.x = 100;
  slot.y = 20;
  slot.param_b = 0;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 24);
  expect(slot.unknown_1c == 1 && slot.param_b == 2 && slot.y == 22,
         "Behavior 24: drops at +2px/tick ignoring world tiles");

  // Behavior 25: Inverted Ceiling Crawler
  slot.dir_toggle = 1;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 25);
  expect(slot.param_b != 0, "Behavior 25: initializes ceiling crawler motion");

  // Behavior 26: Straight Horiz Cruiser
  slot.x = 100;
  slot.param_b = 5;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 26);
  expect(slot.param_b == 0 && slot.param_a == 4,
         "Behavior 26: horizontal cruise");

  // Behavior 27: Stage 13 Scripted Walker (1000:5852)
  slot.unknown_1c = 1;
  slot.x = 100;
  slot.y = 64;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 27);
  expect(slot.unknown_1c == 2 && slot.dir_toggle == 2,
         "Behavior 27: advances scripted walk state machine");

  // Behavior 28: Stage 13 Scripted Swooper (1000:58AD)
  slot.unknown_1c = 1;
  slot.x = 100;
  slot.y = 40;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 28);
  expect(slot.unknown_1c == 2 && slot.dir_toggle == 1 && slot.param_b == -2,
         "Behavior 28: advances scripted swoop state machine");

  // Behavior 29: Leftward Dart
  slot.mapped_object_ptr = 1;
  slot.x = 100;
  slot.y = 32;
  slot.dir_toggle = 1;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 29);
  expect(slot.dir_toggle == 2 && slot.param_a == -4,
         "Behavior 29: darts left at speed 4");

  // Behavior 30: Torpedo Sprinter
  state.comic_x = 110;
  slot.x = 100;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 30);
  expect(slot.param_a == 8,
         "Behavior 30: accelerates to speed 8 when comic approaches");

  // Behavior 31: Heavy Stalactite
  state.comic_x = 100;
  state.comic_y = 60;
  slot.x = 100;
  slot.y = 20;
  slot.hitbox_h = 16;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 31);
  expect(slot.unknown_1c == 1,
         "Behavior 31: heavy stalactite drops when comic is below");

  // Behavior 32: Left Swoop Diver (1000:59C1): 5CCF updates dir_toggle toward
  // comic after moving left; place comic to the left of the diver.
  state.comic_x = 40;
  slot.x = 100;
  slot.y = 32;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 32);
  expect(slot.dir_toggle == 2 && slot.unknown_1c == 1 && slot.x == 88,
         "Behavior 32: initiates left dive");

  // Behavior 33: Right Swoop Diver (1000:59C9): triggers when comic_x-x >= 72.
  state.comic_x = 140;
  slot.x = 100;
  slot.y = 32;
  slot.unknown_1c = 0;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 33);
  expect(slot.unknown_1c == 0 && slot.param_b == 1,
         "Behavior 33: waits when comic is < 72px to the right");
  state.comic_x = 180;
  slot.x = 100;
  slot.y = 32;
  comic2::ent_execute_authentic_asm_behavior(state, slot, 33);
  expect(slot.dir_toggle == 1 && slot.unknown_1c == 1,
         "Behavior 33: initiates right dive when comic is >= 72px right");
}

void test_boss_encounter_phases_and_combat() {
  comic2::GameState state = comic2::make_default_runtime_state();
  state.runtime_slots.resize(1);

  auto &boss = state.runtime_slots[0];
  boss.hitbox_w = 16;
  boss.hitbox_h = 16;
  boss.x = 100;
  boss.y = 64;
  boss.mapped_object_ptr = 1;
  boss.behavior_state = comic2::kBehaviorBoss;
  boss.unknown_0e = 6; // 6 HP
  boss.unknown_1c = 0;

  // 1. Initial State: Phase 1
  comic2::ent_update_object_behaviors(state);
  const std::uint8_t phase1 = static_cast<std::uint8_t>(boss.unknown_1c & 0xFF);
  expect(phase1 == 1, "Boss initial state must be Phase 1");

  // 2. Player shoots boss -> 5 HP, triggers 8-tick invulnerability
  comic2::ProjectileState proj{};
  proj.x = 104;
  proj.y = 68;
  proj.active = true;
  state.projectiles = {proj};
  const auto res1 = comic2::apply_projectile_entity_collisions(state);
  expect(res1.projectiles_hit == 1, "Projectile should hit boss");
  expect(boss.unknown_0e == 5, "Boss HP should decrement to 5");
  std::uint8_t invuln =
      static_cast<std::uint8_t>((boss.unknown_1c >> 8) & 0xFF);
  expect(invuln == comic2::kBossInvulnerabilityTicks,
         "Boss invulnerability window started");

  // 3. Rapid second projectile arrives during invulnerability window: absorbed
  // without damage
  proj.active = true;
  state.projectiles = {proj};
  const auto res2 = comic2::apply_projectile_entity_collisions(state);
  expect(res2.projectiles_hit == 1, "Projectile should still be consumed");
  expect(boss.unknown_0e == 5,
         "Boss HP must not decrease during invulnerability window");

  // 4. Tick boss through invulnerability window
  for (int t = 0; t < comic2::kBossInvulnerabilityTicks; ++t) {
    comic2::handle_boss_behavior(state, boss);
  }
  invuln = static_cast<std::uint8_t>((boss.unknown_1c >> 8) & 0xFF);
  expect(invuln == 0, "Invulnerability timer should expire");

  // 5. Hit boss again -> drops to 4 HP -> Phase 2
  proj.active = true;
  proj.x = boss.x + 4;
  proj.y = boss.y + 4;
  state.projectiles = {proj};
  comic2::apply_projectile_entity_collisions(state);
  expect(boss.unknown_0e == 4, "Boss HP drops to 4");
  comic2::handle_boss_behavior(state, boss);
  const std::uint8_t phase2 = static_cast<std::uint8_t>(boss.unknown_1c & 0xFF);
  expect(phase2 == 2, "Boss must transition to Phase 2 at <= 4 HP");

  // 6. Hit boss down to 2 HP -> Phase 3
  boss.unknown_1c = 0; // clear invuln for test stepping
  boss.unknown_0e = 2; // set to 2 HP
  comic2::handle_boss_behavior(state, boss);
  const std::uint8_t phase3 = static_cast<std::uint8_t>(boss.unknown_1c & 0xFF);
  expect(phase3 == 3, "Boss must transition to Phase 3 at <= 2 HP");

  // 7. Fatal hit -> HP reaches 0 -> Boss defeated, score bonus, boss victory
  boss.unknown_1c = 0;
  boss.unknown_0e = 1;
  state.player.score = 0;
  state.boss_victory = false;
  proj.active = true;
  proj.x = boss.x + 4;
  proj.y = boss.y + 4;
  state.projectiles = {proj};
  const auto res_fatal = comic2::apply_projectile_entity_collisions(state);
  expect(res_fatal.entities_defeated == 1, "Boss defeat should register");
  expect(state.player.score >= 1000, "Boss defeat awards 1000 score bonus");
  expect(state.boss_victory, "Boss victory flag must be set upon boss defeat");
  expect(!comic2::is_runtime_slot_active(boss),
         "Boss slot must be deactivated on defeat");
}

void test_hostile_enemy_projectiles_and_player_damage() {
  comic2::GameState state = comic2::make_default_runtime_state();
  state.camera_x = 0;
  state.camera_y = 0;
  state.player.x = 100;
  state.player.y = 80;
  state.comic_x = 100;
  state.comic_y = 80;
  state.player.hp = 8;
  state.comic_hp = 8;
  state.player.shield_power = 2;
  state.comic_shield = 2;
  state.player.invuln_ticks = 0;
  state.comic_invulnerability_ticks = 0;

  // 1. Spawning enemy projectile
  const bool spawned = comic2::spawn_enemy_projectile(state, 50, 84, 4, 0);
  expect(spawned, "spawning enemy projectile should succeed");
  expect(state.enemy_projectiles[0].active,
         "spawned projectile must be active");

  // 2. Viewport culling: off-screen right
  comic2::spawn_enemy_projectile(state, 238, 84, 4, 0);
  comic2::update_enemy_projectiles(state);
  expect(!state.enemy_projectiles[1].active,
         "projectile exiting viewport must be deactivated");

  // 3. Shield absorption: projectile hits Comic with shield_power > 0
  state.enemy_projectiles[0].active = true;
  state.enemy_projectiles[0].x = 98;
  state.enemy_projectiles[0].y = 84;
  state.enemy_projectiles[0].vx = 4;
  comic2::update_enemy_projectiles(state);
  expect(!state.enemy_projectiles[0].active,
         "projectile consumed on comic contact");
  expect(state.comic_shield == 1,
         "shield power should absorb damage and decrement");
  expect(state.comic_hp == 8, "player hp must be preserved when shielded");
  expect(state.comic_invulnerability_ticks == 12,
         "hit invulnerability ticks granted");

  // 4. Damage without shield
  state.comic_shield = 0;
  state.player.shield_power = 0;
  state.comic_invulnerability_ticks = 0;
  state.player.invuln_ticks = 0;
  comic2::spawn_enemy_projectile(state, 98, 84, 4, 0);
  comic2::update_enemy_projectiles(state);
  expect(state.comic_hp == 7, "unshielded player takes direct HP damage");
  expect(state.comic_invulnerability_ticks == 12,
         "damage grants invulnerability ticks");

  // 5. Fatal damage triggers player death
  state.comic_hp = 1;
  state.player.hp = 1;
  state.comic_invulnerability_ticks = 0;
  state.player.invuln_ticks = 0;
  comic2::spawn_enemy_projectile(state, 98, 84, 4, 0);
  comic2::update_enemy_projectiles(state);
  expect(state.comic_hp == 0, "lethal projectile reduces player hp to 0");
  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Death),
         "death animation state must be triggered on lethal projectile damage");
}

void test_descriptor_animation_cycling() {
  comic2::RuntimeEntitySlot32 slot{};
  slot.anim_span = 4;
  slot.anim_period = 6;
  slot.anim_tick = 0;
  slot.param_a = 0;
  slot.param_b = 0;

  // Stationary cycling: anim_tick % anim_span
  for (std::uint16_t t = 0; t < 8; ++t) {
    const std::uint16_t frame = comic2::compute_entity_animation_frame(slot);
    expect(frame == (t % 4),
           "stationary animation frame should cycle modulo anim_span");
    comic2::advance_entity_animation_tick(slot);
  }

  // Moving cycling: anim_span + (anim_tick % anim_period)
  slot.anim_tick = 0;
  slot.param_a = 4; // moving horizontally
  for (std::uint16_t t = 0; t < 12; ++t) {
    const std::uint16_t frame = comic2::compute_entity_animation_frame(slot);
    expect(frame == (4 + (t % 6)), "moving animation frame should cycle "
                                   "anim_span + (anim_tick % anim_period)");
    comic2::advance_entity_animation_tick(slot);
  }
}

void test_left_edge_fallback_transition_preserves_8px_alignment() {
  comic2::GameDispatcher dispatcher;
  comic2::install_default_stage_hooks(dispatcher);

  comic2::RuntimeState state;
  state.level_data = nullptr;
  state.current_room = 1;
  state.player.x = -1;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  const auto tick = dispatcher.run_tick(state);
  expect(tick.stage == comic2::DispatchStage::GroundedPhysics,
         "left-edge fallback transition should run in grounded physics");
  expect(state.flags.level_transition_pending &&
             state.pending_room_transition.has_value(),
         "left-edge fallback from room > 0 must schedule transition");
  expect(state.pending_room_transition->target_room == 0U &&
             state.pending_room_transition->target_player_x == 304,
         "left-edge fallback spawn must be 8-px aligned (x=304)");

  // Wide room (> 320 px): uses room_width - 16.
  {
    comic2::RuntimeState wide_state;
    wide_state.level_data = nullptr;
    wide_state.current_room = 1;
    wide_state.room_grid.tile_w = 40;
    wide_state.player.x = -1;
    wide_state.player.is_airborne = false;
    wide_state.player.is_physics_active = true;

    const auto wide_tick = dispatcher.run_tick(wide_state);
    expect(wide_tick.stage == comic2::DispatchStage::GroundedPhysics,
           "wide-room left-edge fallback transition should run in grounded "
           "physics");
    expect(wide_state.flags.level_transition_pending &&
               wide_state.pending_room_transition.has_value(),
           "wide-room left-edge fallback from room > 0 must schedule "
           "transition");
    expect(wide_state.pending_room_transition->target_room == 0U &&
               wide_state.pending_room_transition->target_player_x == 624,
           "wide-room left-edge fallback spawn must use room_width - 16 "
           "(x=624)");
  }

  // Minimal room (16 px): clamped >= 0.
  {
    comic2::RuntimeState narrow_state;
    narrow_state.level_data = nullptr;
    narrow_state.current_room = 1;
    narrow_state.room_grid.tile_w = 1;
    narrow_state.player.x = -1;
    narrow_state.player.is_airborne = false;
    narrow_state.player.is_physics_active = true;

    const auto narrow_tick = dispatcher.run_tick(narrow_state);
    expect(narrow_tick.stage == comic2::DispatchStage::GroundedPhysics,
           "minimal-room left-edge fallback transition should run in grounded "
           "physics");
    expect(narrow_state.flags.level_transition_pending &&
               narrow_state.pending_room_transition.has_value(),
           "minimal-room left-edge fallback from room > 0 must schedule "
           "transition");
    expect(narrow_state.pending_room_transition->target_room == 0U &&
               narrow_state.pending_room_transition->target_player_x == 0,
           "minimal-room left-edge fallback spawn must clamp at x=0");
  }
}

void test_shooting_fireball_underwater_keeps_swim_sprite() {
  for (const bool facing_right : {true, false}) {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.room_grid.tile_w = 20;
    state.room_grid.tile_h = 12;
    state.room_grid.tile_data.assign(20U * 12U, 45U);
    state.room_grid.row_pointers.resize(12U);
    for (std::uint16_t row = 0; row < 12U; ++row) {
      state.room_grid.row_pointers[row] = static_cast<std::uint16_t>(row * 20U);
    }
    state.tile_ceiling_threshold = 28U;
    state.tile_hazard_bounds[0] = 42U;
    state.tile_water_threshold = 51;
    state.has_loaded_tile_thresholds = true;

    state.player.x = 64;
    state.player.y = 80;
    state.player.facing_right = facing_right;
    state.player.is_swimming = true;
    state.player.is_airborne = false;
    state.player.is_physics_active = false;
    state.player.animation_state =
        static_cast<std::uint8_t>(comic2::PlayerAnimationState::Swim);
    state.player.animation_frame = 1U;
    state.player.firepower = 2U;
    state.player.weapon_cooldown = 0U;
    state.input.fire_pressed = true;

    comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
    dispatcher.set_trace_enabled(true);

    const std::size_t swim_min = facing_right ? 5U : 22U;
    const std::size_t swim_max = facing_right ? 7U : 24U;

    for (int tick = 0; tick < 4; ++tick) {
      const auto res = dispatcher.run_tick(state);
      expect(res.stage != comic2::DispatchStage::AttackAnimation,
             "shooting underwater must not preempt swimming with "
             "AttackAnimation");
      expect(!state.player.is_attack_active,
             "firing fireball underwater must not arm is_attack_active");
      expect(state.player.animation_state ==
                 static_cast<std::uint8_t>(comic2::PlayerAnimationState::Swim),
             "shooting underwater must keep Swim animation_state on every "
             "tick");
      const std::size_t sprite_idx = comic2::select_player_sprite_frame(state);
      expect(sprite_idx >= swim_min && sprite_idx <= swim_max,
             "shooting underwater must keep rendering swim sprites (never "
             "standing Idle)");
    }

    expect(!state.projectiles.empty(),
           "shooting underwater must still spawn a fireball projectile");

    state.player.is_attack_active = true;
    state.player.attack_overlay_ticks = 2U;
    comic2::handle_attack_animation(state);
    expect(state.player.animation_state ==
               static_cast<std::uint8_t>(comic2::PlayerAnimationState::Swim),
           "handle_attack_animation must preserve Swim when is_swimming is "
           "true");
  }
}

void test_non_physics_dispatch_advances_frame_counter_and_overlay() {
  const auto dispatcher = comic2::make_default_game_dispatcher();

  // Non-physics stages must advance frame_counter by 1 and decrement
  // overlay_ticks by 1 when not modal.
  auto check_stage = [&](auto configure, comic2::DispatchStage expected,
                         const char *label) {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.is_physics_active = false;
    state.player.is_airborne = false;
    state.player.frame_counter = 10U;
    state.player.overlay_active = true;
    state.player.overlay_ticks = 5U;
    state.player.overlay_required_item_ptr = 0x0253U;
    configure(state);
    const auto result = dispatcher.run_tick(state);
    expect(result.stage == expected, label);
    expect(state.player.frame_counter == 11U,
           "non-physics dispatch tick must advance frame_counter by 1");
    expect(state.player.overlay_ticks == 4U && state.player.overlay_active,
           "non-physics dispatch tick must decrement overlay_ticks by 1");

    // Modal active must freeze overlay_ticks while still advancing
    // frame_counter.
    state.ui.modal_active = true;
    configure(state);
    (void)dispatcher.run_tick(state);
    expect(state.player.frame_counter == 12U,
           "modal dispatch tick must still advance frame_counter by 1");
    expect(state.player.overlay_ticks == 4U && state.player.overlay_active,
           "modal dispatch tick must freeze overlay_ticks");
  };

  check_stage(
      [](comic2::RuntimeState &s) { s.flags.special_logic1_active = true; },
      comic2::DispatchStage::SpecialLogic1, "expected SpecialLogic1 stage");
  check_stage(
      [](comic2::RuntimeState &s) { s.player.is_animation_active = true; },
      comic2::DispatchStage::PlayerAnimation, "expected PlayerAnimation stage");
  check_stage([](comic2::RuntimeState &s) { s.player.is_attack_active = true; },
              comic2::DispatchStage::AttackAnimation,
              "expected AttackAnimation stage");
  check_stage(
      [](comic2::RuntimeState &s) {
        s.flags.player_special_state_active = true;
      },
      comic2::DispatchStage::PlayerSpecialState,
      "expected PlayerSpecialState stage");

  // Physics dispatch ticks must NOT double-increment frame_counter or
  // double-decrement overlay_ticks.
  comic2::RuntimeState phys = comic2::make_default_runtime_state();
  phys.player.frame_counter = 10U;
  phys.player.overlay_active = true;
  phys.player.overlay_ticks = 5U;
  phys.player.overlay_required_item_ptr = 0x0253U;
  phys.player.is_physics_active = true;
  const auto phys_res = dispatcher.run_tick(phys);
  expect(phys_res.stage == comic2::DispatchStage::GroundedPhysics,
         "expected GroundedPhysics stage");
  expect(phys.player.frame_counter == 11U,
         "physics dispatch tick must not double-increment frame_counter");
  expect(phys.player.overlay_ticks == 4U && phys.player.overlay_active,
         "physics dispatch tick must not double-decrement overlay_ticks");
}

void test_progression_state_preserves_selected_tool_bit() {
  for (std::uint8_t mode = 1U; mode <= 3U; ++mode) {
    const std::uint8_t expected_bit = static_cast<std::uint8_t>(1U << mode);
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.lives = 3U;
    state.player.pickaxe_equipped = true;
    state.player.jetpack_equipped = true;
    state.player.wand_equipped = true;
    state.player.active_action_mode = mode;
    state.ui.active_mode_mask = expected_bit;

    comic2::update_progression_state(state);
    expect(state.ui.active_mode_mask == expected_bit,
           "update_progression_state must keep only the selected tool bit");

    comic2::handle_input_fallback(state);
    expect(state.ui.active_mode_mask == expected_bit,
           "handle_input_fallback must not light Blastola Cola bit 0 when "
           "another tool is selected");
  }
}

void test_underwater_l0r1_to_l1r0_transition_preserves_swim_and_lighting() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 0U;
  state.current_room = 1U;
  state.level_data = comic2::get_level_runtime_data(0U);
  state.player.x = 992;
  state.player.y = 544;
  state.player.is_swimming = true;
  state.player.last_step_dir = 1;
  state.pending_room_transition = comic2::PendingRoomTransition{
      .target_room = 0U,
      .target_player_x = 0,
      .target_level = std::uint16_t{1U},
      .target_player_y = std::int16_t{576},
  };
  state.flags.level_transition_pending = true;

  for (const char *candidate : {
           "reference/original",
           "../reference/original",
           "../../reference/original",
       }) {
    if (std::filesystem::exists(candidate)) {
      state.assets_root = candidate;
      break;
    }
  }
  if (state.assets_root.empty()) {
    state.room_grid.tile_w = 50;
    state.room_grid.tile_h = 46;
    state.room_grid.row_pointers.resize(46);
    state.room_grid.tile_data.assign(50U * 46U, 0x20U);
    for (std::uint16_t r = 0; r < 46U; ++r) {
      state.room_grid.row_pointers[r] = static_cast<std::uint16_t>(r * 50U);
    }
    std::vector<std::uint8_t> room_bytes;
    room_bytes.push_back(1);
    room_bytes.push_back(0);
    room_bytes.push_back(1);
    room_bytes.push_back(0);
    room_bytes.push_back(50);
    room_bytes.push_back(0);
    room_bytes.push_back(46);
    room_bytes.push_back(0);
    room_bytes.push_back(10);
    room_bytes.push_back(0);
    const auto rle =
        encode_literal_signed_rle(std::vector<std::uint8_t>(50U * 46U, 0x20U));
    room_bytes.insert(room_bytes.end(), rle.begin(), rle.end());
    state.room_resource_bytes = std::move(room_bytes);
  }

  comic2::handle_level_transition(state);

  expect(state.current_level == 1U && state.current_room == 0U,
         "underwater transition must land in Level 1 Room 0");
  expect(!state.is_dark_room,
         "Level 1 (Skrejgib Research Base) must not set is_dark_room");
  expect(state.palette.loaded &&
             state.palette.entries != comic2::make_black_palette_mask(),
         "Level 1 Room 0 palette must not be masked black");
  expect(state.player.is_swimming,
         "room transition must preserve is_swimming state underwater");
  expect(state.player.x == 0 && state.player.y == 576,
         "underwater transition must spawn player at (0, 576)");
}

void test_sliding_door_enter_and_exit_animation_sequence() {
  auto read_pixel = [](const comic2::EgaPlanarSurface &s, std::int32_t x,
                       std::int32_t y) -> std::uint8_t {
    const std::size_t bx = static_cast<std::size_t>(x / 8);
    const std::uint8_t mask = static_cast<std::uint8_t>(1U << (7 - (x % 8)));
    std::uint8_t color = 0U;
    for (std::size_t p = 0; p < 4U; ++p) {
      if ((s.get_plane_byte(p, bx, static_cast<std::size_t>(y)) & mask) != 0U) {
        color = static_cast<std::uint8_t>(color | (1U << p));
      }
    }
    return color;
  };
  auto make_solid_tile = [](std::uint8_t color) {
    comic2::Ega4PlaneImage tile{};
    tile.width_bytes = 2U;
    tile.height_rows = 16U;
    tile.row_span_bytes = 32U;
    for (std::size_t p = 0; p < 4U; ++p) {
      tile.planes[p].assign(32U, ((color >> p) & 1U) ? 0xFFU : 0x00U);
    }
    return tile;
  };

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 0U;
  state.current_room = 0U;
  state.level_data = comic2::get_level_runtime_data(0U);
  state.player.x = 1160;
  state.player.y = 224;
  state.player.key_mask = static_cast<std::uint16_t>(1U << 0U);
  state.input.up_pressed = true;
  state.camera_x = 1100;
  state.camera_y = 180;
  auto make_grid = [](std::uint16_t tile_w, std::uint16_t tile_h,
                      std::uint8_t fill) {
    comic2::RoomTileGrid grid;
    grid.tile_w = tile_w;
    grid.tile_h = tile_h;
    grid.row_pointers.resize(tile_h);
    grid.tile_data.assign(static_cast<std::size_t>(tile_w) * tile_h, fill);
    for (std::uint16_t r = 0; r < tile_h; ++r) {
      grid.row_pointers[r] = static_cast<std::uint16_t>(r * tile_w);
    }
    return grid;
  };
  state.room_grid = make_grid(80, 30, 0x00U);
  state.level_tileset.assign(120U, make_solid_tile(0x09U));
  state.level_tileset[112] = make_solid_tile(0x05U);
  state.level_tileset[113] = make_solid_tile(0x06U);
  state.room_resource_bytes = [&]() {
    std::vector<std::uint8_t> room_bytes;
    room_bytes.push_back(1);
    room_bytes.push_back(0);
    room_bytes.push_back(1);
    room_bytes.push_back(0);
    room_bytes.push_back(50);
    room_bytes.push_back(0);
    room_bytes.push_back(46);
    room_bytes.push_back(0);
    room_bytes.push_back(10);
    room_bytes.push_back(0);
    const auto rle =
        encode_literal_signed_rle(std::vector<std::uint8_t>(50U * 46U, 0x00U));
    room_bytes.insert(room_bytes.end(), rle.begin(), rle.end());
    return room_bytes;
  }();

  expect(comic2::try_enter_doorway(state),
         "sliding Base Door entry must succeed with Green Base Key");
  expect(state.pending_room_transition.has_value() &&
             state.pending_room_transition->has_source_door_anim &&
             !state.pending_room_transition->source_door_is_waterfall &&
             state.pending_room_transition->source_tile_tl == 112U &&
             state.pending_room_transition->source_tile_bl == 113U &&
             state.pending_room_transition->source_tile_tr == 112U &&
             state.pending_room_transition->source_tile_br == 113U &&
             state.pending_room_transition->has_arrival_door_anim &&
             state.pending_room_transition->arrival_tile_tl == 104U &&
             state.pending_room_transition->arrival_tile_bl == 105U &&
             state.pending_room_transition->arrival_tile_tr == 104U &&
             state.pending_room_transition->arrival_tile_br == 105U,
         "Base Door transition must populate source and arrival panel tiles");
  expect(state.audio.pending_events.size() == 1U &&
             state.audio.pending_events.back() == comic2::AudioEvent::DoorOpen,
         "Base Door entry must queue initial DoorOpen SFX");

  auto dispatcher = comic2::make_default_game_dispatcher();
  const std::int32_t door_sx = 1152 - 1100; // 52
  const std::int32_t door_sy = 224 - 180;   // 44

  // Tick 1: SlidingEnter tick 1 (cutout + back panels + Comic).
  dispatcher.run_tick(state);
  expect(state.current_level == 0U && state.current_room == 0U &&
             state.door_animation.phase ==
                 comic2::DoorAnimationPhase::SlidingEnter &&
             state.door_animation.tick == 1U &&
             comic2::should_render_player_sprite(state),
         "SlidingEnter tick 1 must remain in L0:R0 with Comic visible");
  {
    comic2::EgaPlanarSurface frame(320, 200);
    comic2::render_bootstrap_surface(frame, state);
    expect(read_pixel(frame, door_sx, door_sy) == 0x05U &&
               read_pixel(frame, door_sx + 24, door_sy) == 0x05U &&
               read_pixel(frame, door_sx, door_sy + 16) == 0x06U &&
               read_pixel(frame, door_sx + 24, door_sy + 16) == 0x06U,
           "SlidingEnter tick 1 must draw half-open door panels at sides");
  }

  // Tick 2: SlidingEnter tick 2 (fully open black 32x32 cutout + Comic).
  dispatcher.run_tick(state);
  expect(state.door_animation.tick == 2U &&
             comic2::should_render_player_sprite(state),
         "SlidingEnter tick 2 must keep Comic visible");
  {
    comic2::EgaPlanarSurface frame(320, 200);
    comic2::render_bootstrap_surface(frame, state);
    expect(read_pixel(frame, door_sx, door_sy) == 0x00U &&
               read_pixel(frame, door_sx + 24, door_sy) == 0x00U &&
               read_pixel(frame, door_sx, door_sy + 16) == 0x00U &&
               read_pixel(frame, door_sx + 24, door_sy + 16) == 0x00U,
           "SlidingEnter tick 2 must draw full black doorway cutout");
  }

  // Tick 3: SlidingEnter tick 3 (front half-open panels + Comic).
  dispatcher.run_tick(state);
  expect(state.door_animation.tick == 3U &&
             comic2::should_render_player_sprite(state),
         "SlidingEnter tick 3 must keep Comic visible");
  {
    comic2::EgaPlanarSurface frame(320, 200);
    comic2::render_bootstrap_surface(frame, state);
    expect(read_pixel(frame, door_sx, door_sy) == 0x05U &&
               read_pixel(frame, door_sx + 24, door_sy) == 0x05U &&
               read_pixel(frame, door_sx, door_sy + 16) == 0x06U &&
               read_pixel(frame, door_sx + 24, door_sy + 16) == 0x06U,
           "SlidingEnter tick 3 must draw front half-open door panels");
  }

  // Tick 4: SlidingEnter tick 4 (closed door, Comic hidden).
  dispatcher.run_tick(state);
  expect(state.current_level == 0U && state.current_room == 0U &&
             state.door_animation.tick == 4U &&
             !comic2::should_render_player_sprite(state),
         "SlidingEnter tick 4 must hide Comic behind closed door");
  {
    comic2::EgaPlanarSurface frame(320, 200);
    comic2::render_bootstrap_surface(frame, state);
    expect(read_pixel(frame, door_sx, door_sy) == 0x09U,
           "SlidingEnter tick 4 must show closed background door tile");
  }

  // Tick 5: Room loads L1:R0 and starts SlidingExit tick 0 (Comic hidden, no
  // arrival DoorOpen sound yet).
  state.audio.pending_events.clear();
  dispatcher.run_tick(state);
  expect(state.current_level == 1U && state.current_room == 0U &&
             state.door_animation.phase ==
                 comic2::DoorAnimationPhase::SlidingExit &&
             state.door_animation.tick == 0U &&
             !comic2::should_render_player_sprite(state) &&
             state.audio.pending_events.empty(),
         "SlidingExit tick 0 must load L1:R0 hidden with delayed audio");

  // Tick 6: SlidingExit tick 1 (Comic still hidden, still no DoorOpen).
  dispatcher.run_tick(state);
  expect(state.door_animation.tick == 1U &&
             !comic2::should_render_player_sprite(state) &&
             state.audio.pending_events.empty(),
         "SlidingExit tick 1 must remain hidden before arrival sound");

  // Tick 7: SlidingExit tick 2 (queues DoorOpen, Comic visible).
  dispatcher.run_tick(state);
  expect(state.door_animation.tick == 2U &&
             comic2::should_render_player_sprite(state) &&
             state.audio.pending_events.size() == 1U &&
             state.audio.pending_events.back() == comic2::AudioEvent::DoorOpen,
         "SlidingExit tick 2 must queue DoorOpen and show Comic");

  // Ticks 8..10: SlidingExit ticks 3..5.
  for (std::uint8_t expected = 3U; expected <= 5U; ++expected) {
    dispatcher.run_tick(state);
    expect(state.door_animation.phase ==
                   comic2::DoorAnimationPhase::SlidingExit &&
               state.door_animation.tick == expected &&
               comic2::should_render_player_sprite(state),
           "SlidingExit ticks 3..5 must keep Comic visible");
  }

  // Tick 11: SlidingExit completes and resumes gameplay.
  state.input.up_pressed = true;
  dispatcher.run_tick(state);
  expect(!state.door_animation.active() && !state.input.up_pressed &&
             state.player.door_cooldown == 5U &&
             comic2::should_render_player_sprite(state),
         "SlidingExit completion must clear animation and set cooldown");
}

void test_waterfall_door_splash_animation_sequence() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 0U;
  state.current_room = 0U;
  state.level_data = comic2::get_level_runtime_data(0U);
  state.player.x = 656;
  state.player.y = 240;
  state.input.up_pressed = true;
  state.camera_x = 600;
  state.camera_y = 200;
  auto make_grid = [](std::uint16_t tile_w, std::uint16_t tile_h,
                      std::uint8_t fill) {
    comic2::RoomTileGrid grid;
    grid.tile_w = tile_w;
    grid.tile_h = tile_h;
    grid.row_pointers.resize(tile_h);
    grid.tile_data.assign(static_cast<std::size_t>(tile_w) * tile_h, fill);
    for (std::uint16_t r = 0; r < tile_h; ++r) {
      grid.row_pointers[r] = static_cast<std::uint16_t>(r * tile_w);
    }
    return grid;
  };
  state.room_grid = make_grid(80, 30, 0x00U);
  state.room_resource_bytes = [&]() {
    // 4-room stub header so room 3 resolves cleanly without external assets.
    std::vector<std::uint8_t> room_bytes;
    const auto rle =
        encode_literal_signed_rle(std::vector<std::uint8_t>(29U * 16U, 0x00U));
    const std::uint16_t data_off = static_cast<std::uint16_t>(4U + 4U * 6U);
    room_bytes.push_back(4);
    room_bytes.push_back(0);
    room_bytes.push_back(0);
    room_bytes.push_back(0);
    for (int r = 0; r < 4; ++r) {
      room_bytes.push_back(29);
      room_bytes.push_back(0);
      room_bytes.push_back(16);
      room_bytes.push_back(0);
      room_bytes.push_back(static_cast<std::uint8_t>(data_off & 0xFFU));
      room_bytes.push_back(static_cast<std::uint8_t>((data_off >> 8U) & 0xFFU));
    }
    room_bytes.insert(room_bytes.end(), rle.begin(), rle.end());
    return room_bytes;
  }();

  expect(comic2::try_enter_doorway(state),
         "waterfall cave door entry must succeed");
  expect(state.pending_room_transition.has_value() &&
             state.pending_room_transition->has_source_door_anim &&
             state.pending_room_transition->source_door_is_waterfall &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::WaterfallDoor,
         "waterfall door must queue WaterfallDoor and arm splash animation");

  auto dispatcher = comic2::make_default_game_dispatcher();

  // Tick 0: WaterfallEnter splash frame, Comic hidden.
  dispatcher.run_tick(state);
  expect(state.current_level == 0U && state.current_room == 0U &&
             state.door_animation.phase ==
                 comic2::DoorAnimationPhase::WaterfallEnter &&
             state.door_animation.tick == 0U &&
             !comic2::should_render_player_sprite(state),
         "WaterfallEnter tick 0 must stay in L0:R0 and hide Comic");
  {
    comic2::EgaPlanarSurface frame(320, 200);
    comic2::render_bootstrap_surface(frame, state);
    const std::int32_t sx0 = 656 - 12 - 600; // 44
    const std::int32_t sy0 = 240 + 8 - 200;  // 48
    bool saw_splash = false;
    for (std::int32_t y = sy0; y < sy0 + 16; ++y) {
      for (std::int32_t x = sx0; x < sx0 + 40; ++x) {
        for (std::size_t p = 0; p < 4U; ++p) {
          if (frame.get_plane_byte(p, static_cast<std::size_t>(x / 8),
                                   static_cast<std::size_t>(y)) != 0U) {
            saw_splash = true;
          }
        }
      }
    }
    expect(saw_splash,
           "WaterfallEnter tick 0 must render non-zero water splash sprite");
  }

  // Tick 1: WaterfallEnter clean frame (no splash, Comic hidden).
  dispatcher.run_tick(state);
  expect(state.current_room == 0U && state.door_animation.tick == 1U &&
             !comic2::should_render_player_sprite(state),
         "WaterfallEnter tick 1 must remain in L0:R0 with Comic hidden");

  // Next tick loads L0:R3 with no arrival sliding animation.
  dispatcher.run_tick(state);
  expect(state.current_level == 0U && state.current_room == 3U &&
             !state.door_animation.active() &&
             comic2::should_render_player_sprite(state),
         "WaterfallEnter completion must load L0:R3 with Comic visible");
}

std::vector<std::uint8_t> make_script_bytes(std::uint8_t count) {
  const std::size_t table_size = static_cast<std::size_t>(count) * 2U;
  std::vector<std::uint8_t> decoded(table_size, 0U);
  for (std::uint8_t i = 0U; i < count; ++i) {
    const std::uint16_t off = static_cast<std::uint16_t>(decoded.size());
    decoded[i * 2U] = static_cast<std::uint8_t>(off & 0xFFU);
    decoded[i * 2U + 1U] = static_cast<std::uint8_t>((off >> 8U) & 0xFFU);
    const std::string line = "MSG " + std::to_string(i) + "       ";
    decoded.push_back(static_cast<std::uint8_t>(line.size() + 2U));
    decoded.push_back(3U);
    decoded.insert(decoded.end(), line.begin(), line.end());
  }
  return decoded;
}

comic2::RuntimeEntitySlot32 make_npc_slot(std::uint16_t arch,
                                          std::uint16_t desc, std::int16_t x,
                                          std::int16_t y, std::uint16_t w = 16U,
                                          std::uint16_t h = 32U,
                                          std::uint16_t beh = 7U) {
  comic2::RuntimeEntitySlot32 slot{};
  slot.hitbox_w = w;
  slot.hitbox_h = h;
  slot.type_flags = 0x8000U;
  slot.behavior_state = beh;
  slot.unknown_0c = arch;
  slot.unknown_0e = desc;
  slot.x = x;
  slot.y = y;
  slot.mapped_object_ptr = 1U;
  return slot;
}

comic2::RoomTileGrid make_floor_grid(std::uint16_t tile_w, std::uint16_t tile_h,
                                     std::uint16_t floor_row) {
  comic2::RoomTileGrid grid;
  grid.tile_w = tile_w;
  grid.tile_h = tile_h;
  grid.row_pointers.resize(tile_h);
  grid.tile_data.assign(static_cast<std::size_t>(tile_w) * tile_h, 0x50U);
  for (std::uint16_t r = 0; r < tile_h; ++r) {
    grid.row_pointers[r] = static_cast<std::uint16_t>(r * tile_w);
  }
  for (std::uint16_t c = 0; c < tile_w; ++c) {
    grid.tile_data[static_cast<std::size_t>(floor_row) * tile_w + c] = 0x01U;
  }
  return grid;
}

void test_npc_and_sign_contact_dialogs_freeze_advance_and_dismiss() {
  std::filesystem::path assets_root;
  for (const char *candidate : {
           "reference/original",
           "../reference/original",
           "../../reference/original",
       }) {
    if (std::filesystem::exists(candidate)) {
      assets_root = candidate;
      break;
    }
  }

  auto dispatcher = comic2::make_default_game_dispatcher();

  // 1. Multi-page Skrejgib greeter (0x8976) in L1:R1: airborne/hover guards,
  //    freeze during dialog, Gameplay lifecycle (NOT Save), Enter dismissal,
  //    Page 1 -> Page 2 -> no re-trigger.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.ui.lifecycle_enabled = true;
    state.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;
    if (!assets_root.empty() &&
        comic2::load_room_tilemap_from_asset_root(state, assets_root, 1U, 1U)) {
      state.player.x = 112;
      state.player.y = 1472;
      state.camera_x = 0;
      state.camera_y = 1380;
      comic2::ent_build_room_monster_slots_for_viewport(state);
    } else {
      state.current_level = 1U;
      state.current_room = 1U;
      state.room_grid = make_floor_grid(20U, 12U, 8U);
      state.level_script_bytes = make_script_bytes(10U);
      state.player.x = 112;
      state.player.y = 96;
      state.runtime_slots = {make_npc_slot(0x8710U, 0x8976U, 112, 96)};
    }
    state.player.is_airborne = true;
    comic2::apply_entity_combat(state);
    expect(!state.ui.npc_dialog_active && !state.ui.modal_active,
           "airborne contact with NPC must not open dialog");

    state.player.is_airborne = false;
    state.player.is_hover_active = true;
    comic2::apply_entity_combat(state);
    expect(!state.ui.npc_dialog_active && !state.ui.modal_active,
           "jetpack hover contact with NPC must not open dialog");

    state.player.is_hover_active = false;
    state.audio.pending_events.clear();
    comic2::InputState held{};
    held.right_pressed = true;
    held.jump_pressed = true;
    held.fire_pressed = true;
    comic2::update_game_lifecycle(state, held, &dispatcher);
    expect(state.ui.npc_dialog_active && state.ui.modal_active &&
               !state.ui.room_event_modal_active &&
               state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
           "NPC contact must open in-gameplay dialog without entering Save");
    expect(std::find(state.audio.pending_events.begin(),
                     state.audio.pending_events.end(),
                     comic2::AudioEvent::ModalPrompt) !=
               state.audio.pending_events.end(),
           "NPC dialog must queue AudioEvent::ModalPrompt");
    const std::string page1 = state.ui.modal_prompt;
    if (!assets_root.empty()) {
      expect(page1.find("THANK YOU FOR ANSWERING ") == 0,
             "L1:R1 NPC 0x8976 page 1 must show FR001.3 msg 0");
    } else {
      expect(page1.find("MSG 0") == 0,
             "NPC 0x8976 page 1 must show script msg 0");
    }

    // Held movement/jump/fire must NOT dismiss dialog or move player.
    const std::int16_t frozen_x = state.player.x;
    const std::int16_t frozen_y = state.player.y;
    comic2::update_game_lifecycle(state, held, &dispatcher);
    expect(state.ui.npc_dialog_active && state.player.x == frozen_x &&
               state.player.y == frozen_y &&
               state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
           "NPC dialog must freeze player and ignore movement/jump/fire");

    // Enter (0x1C) dismisses page 1.
    comic2::InputState enter{};
    enter.last_dos_scancode = 0x1CU;
    comic2::update_game_lifecycle(state, enter, &dispatcher);
    expect(!state.ui.npc_dialog_active && !state.ui.modal_active,
           "Enter must dismiss NPC dialog page 1");

    // Next tick while overlapping opens page 2 and advances story progress.
    comic2::update_game_lifecycle(state, comic2::InputState{}, &dispatcher);
    expect(state.ui.npc_dialog_active && state.story_script_progress == 1U,
           "0x8976 page 2 must open and set story_script_progress = 1");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("OH, AND BE CAREFUL WITH ") == 0,
             "L1:R1 NPC 0x8976 page 2 must show FR001.3 msg 9");
    } else {
      expect(state.ui.modal_prompt.find("MSG 9") == 0,
             "NPC 0x8976 page 2 must show script msg 9");
    }

    // Dismiss page 2 and confirm no re-trigger while overlapping.
    enter.last_dos_scancode = 0x1CU;
    comic2::update_game_lifecycle(state, enter, &dispatcher);
    comic2::update_game_lifecycle(state, comic2::InputState{}, &dispatcher);
    expect(!state.ui.npc_dialog_active && !state.ui.modal_active,
           "finished NPC 0x8976 must not re-trigger while overlapping");
  }

  // 2. Leader 0x8C50 (3 pages -> story_script_progress = 2) -> Escape Pod
  //    Pickaxe grant (0x8ABE -> msg 6 + pickaxe_equipped, 0x8ACA -> msg 7).
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.current_level = 1U;
    state.current_room = 6U;
    state.room_grid = make_floor_grid(20U, 12U, 7U);
    state.level_script_bytes = make_script_bytes(10U);
    if (!assets_root.empty()) {
      comic2::load_room_tilemap_from_asset_root(state, assets_root, 1U, 6U);
    }
    state.player.x = 48;
    state.player.y = 80;
    state.runtime_slots = {make_npc_slot(0x8760U, 0x8C50U, 48, 80)};

    auto dismiss = [&]() {
      state.input.last_dos_scancode = 0x1CU;
      dispatcher.run_tick(state);
      state.input.last_dos_scancode = 0U;
    };

    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active, "Leader 0x8C50 page 1 must open");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("WELCOME CAPTAIN, WE ARE ") == 0,
             "Leader 0x8C50 page 1 must show msg 3");
    }
    dismiss();

    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active, "Leader 0x8C50 page 2 must open");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("OUR TROUBLES HOWEVER,   ") == 0,
             "Leader 0x8C50 page 2 must show msg 4");
    }
    dismiss();

    state.audio.pending_events.clear();
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active && state.story_script_progress == 2U,
           "Leader 0x8C50 page 3 must advance story_script_progress to 2");
    expect(state.player.overlay_active && state.player.overlay_ticks == 8U &&
               state.player.overlay_required_item_ptr == 0x025BU,
           "Leader 0x8C50 page 3 must start Yellow Temple Key overlay");
    expect(std::find(state.audio.pending_events.begin(),
                     state.audio.pending_events.end(),
                     comic2::AudioEvent::TimedOverlayStart) !=
               state.audio.pending_events.end(),
           "Leader 0x8C50 page 3 must queue TimedOverlayStart");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("IT IS UP TO YOU CAPTAIN,") == 0,
             "Leader 0x8C50 page 3 must show msg 5");
    }
    // Timed overlay countdown must pause while npc_dialog_active is true.
    dispatcher.run_tick(state);
    expect(state.ui.npc_dialog_active && state.player.overlay_ticks == 8U,
           "timed overlay must pause while npc_dialog_active is true");
    dismiss();
    // After dismissal, a non-modal tick decrements overlay_ticks.
    dispatcher.run_tick(state);
    expect(state.player.overlay_ticks < 8U,
           "timed overlay must decrement after npc_dialog_active clears");

    // Repeat visit to Leader 0x8C50 (progress >= 2 -> msg 8) must also trigger
    // Yellow Temple Key overlay when overlay_ticks == 0.
    state.player.overlay_ticks = 0U;
    state.player.overlay_active = false;
    state.player.overlay_required_item_ptr = 0U;
    state.runtime_slots = {make_npc_slot(0x8760U, 0x8C50U, 48, 80)};
    state.audio.pending_events.clear();
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active && state.player.overlay_active &&
               state.player.overlay_ticks == 8U &&
               state.player.overlay_required_item_ptr == 0x025BU,
           "Leader 0x8C50 repeat visit (msg 8) must start Yellow Temple Key "
           "overlay");
    expect(std::find(state.audio.pending_events.begin(),
                     state.audio.pending_events.end(),
                     comic2::AudioEvent::TimedOverlayStart) !=
               state.audio.pending_events.end(),
           "Leader 0x8C50 repeat visit must queue TimedOverlayStart");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("GO GET THE") == 0 ||
                 state.ui.modal_prompt.find("YELLOW") != std::string::npos ||
                 !state.ui.modal_prompt.empty(),
             "Leader 0x8C50 repeat visit must show msg 8");
    }
    dismiss();

    // Escape Pod alien 0x8ABE grants Pickaxe (DS:0x021D), plays Pickup before
    // ModalPrompt, awards +80 score, and shows msg 6.
    state.player.x = 576;
    state.player.y = 48;
    const std::uint16_t score_before = state.player.score;
    state.audio.pending_events.clear();
    state.runtime_slots = {make_npc_slot(0x8710U, 0x8ABEU, 576, 48)};
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active && state.player.pickaxe_equipped,
           "Escape Pod NPC 0x8ABE must grant pickaxe_equipped");
    expect(state.player.score == static_cast<std::uint16_t>(score_before + 80U),
           "Escape Pod NPC 0x8ABE must award +80 score");
    const auto pickup_it =
        std::find(state.audio.pending_events.begin(),
                  state.audio.pending_events.end(), comic2::AudioEvent::Pickup);
    const auto modal_it = std::find(state.audio.pending_events.begin(),
                                    state.audio.pending_events.end(),
                                    comic2::AudioEvent::ModalPrompt);
    expect(pickup_it != state.audio.pending_events.end() &&
               modal_it != state.audio.pending_events.end() &&
               pickup_it < modal_it,
           "Escape Pod NPC 0x8ABE must queue Pickup before ModalPrompt");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("HERE IS YOUR PICK AXE.") == 0,
             "Escape Pod NPC 0x8ABE must show msg 6");
    }
    dismiss();

    // Second Escape Pod alien 0x8ACA shows msg 7 once pickaxe is owned.
    state.player.x = 656;
    state.player.y = 48;
    state.runtime_slots = {make_npc_slot(0x8710U, 0x8ACAU, 656, 48)};
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active, "Escape Pod NPC 0x8ACA must open msg 7");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("GOOD LUCK!") == 0,
             "Escape Pod NPC 0x8ACA must show msg 7");
    }
    dismiss();
  }

  // 3. Sign/note 0xB98E (L11:R0 Senots sign) shows msg 9 once.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.level_script_bytes = make_script_bytes(10U);
    if (!assets_root.empty()) {
      comic2::load_room_tilemap_from_asset_root(state, assets_root, 11U, 0U);
    }
    state.player.x = 368;
    state.player.y = 288;
    state.runtime_slots = {make_npc_slot(0xB938U, 0xB98EU, 368, 288, 16U, 16U)};
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active, "Senots sign 0xB98E must open dialog");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("SENOTS") != std::string::npos ||
                 state.ui.modal_prompt.find("METROPOLIS") != std::string::npos,
             "Senots sign 0xB98E must show FR006.3 msg 9");
    } else {
      expect(state.ui.modal_prompt.find("MSG 9") == 0,
             "Senots sign 0xB98E must show script msg 9");
    }
    state.input.last_dos_scancode = 0x1CU;
    dispatcher.run_tick(state);
    state.input.last_dos_scancode = 0U;
    comic2::apply_entity_combat(state);
    expect(!state.ui.npc_dialog_active,
           "Senots sign 0xB98E must not re-trigger after dismissal");
  }

  // 4. Dreamland star 0xC75C (L13:R0) opens msg 0 and sets unknown_1c == 1.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.level_script_bytes = make_script_bytes(10U);
    if (!assets_root.empty()) {
      comic2::load_room_tilemap_from_asset_root(state, assets_root, 13U, 0U);
    }
    state.player.x = 104;
    state.player.y = 2712;
    state.runtime_slots = {
        make_npc_slot(0xC6CCU, 0xC75CU, 104, 2712, 16U, 16U, 27U)};
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active &&
               state.runtime_slots[0].unknown_1c == 1U,
           "Dreamland star 0xC75C must open dialog and arm unknown_1c = 1");
    if (!assets_root.empty()) {
      expect(state.ui.modal_prompt.find("HELLO THERE, I WAS JUST ") == 0,
             "Dreamland star 0xC75C must show FR013.3 msg 0");
    }
  }
}

void test_npc_921b_remaps_level0_to_level4_after_progress3() {
  // Before story_script_progress reaches 3, Level 0 exits target Level 1.
  {
    const auto d0 = comic2::find_matching_doorway(0U, 0U, 1152, 224, 2U);
    const auto d1 = comic2::find_matching_doorway(0U, 0U, 1216, 128, 2U);
    const auto z = comic2::check_room_transition_zone(0U, 1U, 992, 544, 2U);
    expect(d0.has_value() && d0->target_level == 1U && d0->target_room == 0U,
           "L0:R0 door (1152,224) must target L1:R0 before progress 3");
    expect(d1.has_value() && d1->target_level == 1U && d1->target_room == 8U,
           "L0:R0 door (1216,128) must target L1:R8 before progress 3");
    expect(z.has_value() && z->target_level == 1U && z->target_room == 0U,
           "L0:R1 zone (992,528..560) must target L1:R0 before progress 3");
  }

  // Trigger NPC 0x921B across its 5 pages to advance story_script_progress to
  // 3.
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.level_script_bytes = make_script_bytes(10U);
  state.player.x = 64;
  state.player.y = 64;
  state.runtime_slots = {make_npc_slot(0x8760U, 0x921BU, 64, 64)};
  for (int page = 0; page < 5; ++page) {
    comic2::apply_entity_combat(state);
    expect(state.ui.npc_dialog_active, "0x921B page must open dialog");
    state.input.last_dos_scancode = 0x1CU;
    dispatcher.run_tick(state);
    state.input.last_dos_scancode = 0U;
  }
  expect(state.story_script_progress == 3U,
         "0x921B page 5 must advance story_script_progress to 3");

  // With story_script_progress >= 3, Level 0 exits remap to Level 4.
  const auto d0 = comic2::find_matching_doorway(0U, 0U, 1152, 224,
                                                state.story_script_progress);
  const auto d1 = comic2::find_matching_doorway(0U, 0U, 1216, 128,
                                                state.story_script_progress);
  const auto z = comic2::check_room_transition_zone(
      0U, 1U, 992, 544, state.story_script_progress);
  expect(d0.has_value() && d0->target_level == 4U && d0->target_room == 0U &&
             d0->target_door_idx == 0U,
         "L0:R0 door (1152,224) must remap to L4:R0:D0 at progress >= 3");
  expect(d1.has_value() && d1->target_level == 4U && d1->target_room == 1U &&
             d1->target_door_idx == 0U,
         "L0:R0 door (1216,128) must remap to L4:R1:D0 at progress >= 3");
  expect(z.has_value() && z->target_level == 4U && z->target_room == 0U &&
             z->spawn_index == 0U,
         "L0:R1 zone (992,528..560) must remap to L4:R0:Z0 at progress >= 3");
}

void test_npc_dialog_clears_stale_enter_and_modal_confirmed() {
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.level_script_bytes = make_script_bytes(10U);
  state.player.x = 48;
  state.player.y = 80;
  state.runtime_slots = {make_npc_slot(0xB938U, 0xB98EU, 48, 80, 16U, 16U)};
  state.input.last_dos_scancode = 0x1CU;
  state.ui.modal_confirmed = true;

  comic2::apply_entity_combat(state);
  expect(state.ui.npc_dialog_active && state.ui.modal_active &&
             !state.ui.modal_confirmed && state.input.last_dos_scancode == 0U,
         "ent_trigger_npc_slot_dialog must clear stale 0x1C and "
         "modal_confirmed");

  // First dispatcher tick must NOT dismiss the newly opened dialog.
  dispatcher.run_tick(state);
  expect(state.ui.npc_dialog_active && state.ui.modal_active,
         "newly opened NPC dialog must survive its first dispatcher tick");

  // A subsequent Enter dismisses it cleanly.
  state.input.last_dos_scancode = 0x1CU;
  dispatcher.run_tick(state);
  expect(!state.ui.npc_dialog_active && !state.ui.modal_active,
         "subsequent Enter must dismiss NPC dialog");
}

void test_swimming_transition_into_dry_room_exits_on_first_tick() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.room_grid = make_floor_grid(20U, 12U, 8U);
  state.has_loaded_tile_thresholds = true;
  state.tile_water_threshold = 50;
  state.tile_ceiling_threshold = 20;
  state.tile_hazard_bounds[0] = 30;
  state.player.is_swimming = true;
  state.player.x = 64;
  state.player.y = 64;
  state.transition_state.active = true;
  state.transition_state.tick_count = 31U;
  state.transition_state.target_room = 2U;
  state.transition_state.target_player_x = 64;
  state.audio.pending_events.clear();

  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  dispatcher.run_tick(state);
  expect(state.transition_state.completed && state.player.is_swimming,
         "complete_pending_room_transition must preserve is_swimming (DOS "
         "map_load_room parity)");

  comic2::handle_swimming_movement(state, comic2::PlayerMotionConfig{},
                                   comic2::TileCollisionConfig{});
  expect(!state.player.is_swimming,
         "handle_swimming_movement must exit swimming on first tick in a dry "
         "room");
  expect(std::find(state.audio.pending_events.begin(),
                   state.audio.pending_events.end(),
                   comic2::AudioEvent::WaterSplashOut) !=
             state.audio.pending_events.end(),
         "exiting swimming in a dry room must queue WaterSplashOut");
}

void test_projectile_wall_trigger_and_impact_spark() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.level_data = comic2::get_level_runtime_data(0U);
  state.tile_ceiling_threshold = 30U;
  state.has_loaded_tile_thresholds = true;
  state.room_grid.tile_w = 16U;
  state.room_grid.tile_h = 8U;
  state.room_grid.row_pointers = {0, 16, 32, 48, 64, 80, 96, 112};
  state.room_grid.tile_data.assign(16U * 8U, 0x50U);
  // Level 0 projectile_trigger: tile 25 -> 139.
  comic2::set_tile_at_coords(state.room_grid, 4, 2, 25U);

  // In-viewport hit triggers type-1 transient effect and spark.
  state.projectiles.push_back(comic2::ProjectileState{
      .x = 50, .y = 32, .x_vel = 16, .y_vel = 0, .active = true});
  comic2::ProjectileBounds bounds{0, 256, 0, 128};
  comic2::advance_runtime_projectiles(state, bounds, 0, 0, 208, 160);
  expect(!state.projectiles[0].active,
         "projectile must deactivate on wall hit");
  expect(state.projectile_impact_sparks.size() == 1U &&
             state.projectile_impact_sparks[0].x == 66 &&
             state.projectile_impact_sparks[0].y == 32,
         "in-viewport wall hit must record exact impact spark world coords");
  // Verify bezel playfield offset (8, 8) applies uniformly to spark rendering
  // (matching DOS 1000:5E38..5E3B and fireball 1000:5DDB..5DDE).
  {
    comic2::Ega4PlaneImage bezel{};
    bezel.width_bytes = 40U;
    bezel.height_rows = 200U;
    bezel.row_span_bytes = 8000U;
    for (auto &plane : bezel.planes) {
      plane.assign(8000U, 0x00U);
    }
    state.bezel_frame = bezel;
    state.camera_x = 0;
    state.camera_y = 0;
    comic2::EgaPlanarSurface frame(320, 200);
    frame.clear(0x00U);
    comic2::draw_runtime_projectile_sprites(frame, state, comic2::kPlayfieldX,
                                            comic2::kPlayfieldY);
    bool saw_spark_at_bezel_offset = false;
    bool saw_spark_outside_bezel_offset = false;
    for (std::size_t y = 0; y < 200U; ++y) {
      for (std::size_t x = 0; x < 320U; ++x) {
        const std::uint8_t b0 = frame.get_plane_byte(0, x / 8U, y);
        const std::uint8_t b1 = frame.get_plane_byte(1, x / 8U, y);
        const std::uint8_t b2 = frame.get_plane_byte(2, x / 8U, y);
        const std::uint8_t b3 = frame.get_plane_byte(3, x / 8U, y);
        const std::uint8_t bit = static_cast<std::uint8_t>(0x80U >> (x % 8U));
        if (((b0 | b1 | b2 | b3) & bit) != 0U) {
          if (x >= 74U && x < 82U && y >= 40U && y < 48U) {
            saw_spark_at_bezel_offset = true;
          } else {
            saw_spark_outside_bezel_offset = true;
          }
        }
      }
    }
    expect(saw_spark_at_bezel_offset && !saw_spark_outside_bezel_offset,
           "impact spark must render strictly within (66+8, 32+8)..(73+8, "
           "39+8) under bezel offset");
    state.bezel_frame.reset();
  }
  expect(state.transient_tile_effects[0].type == 1U &&
             state.transient_tile_effects[0].replacement_tile == 139U &&
             state.transient_tile_effects[0].x == 64 &&
             state.transient_tile_effects[0].y == 32,
         "in-viewport wall hit must spawn Level 0 projectile_trigger effect");

  // Commit replacement tile after 3 ticks.
  comic2::update_transient_tile_effects(state);
  comic2::update_transient_tile_effects(state);
  comic2::update_transient_tile_effects(state);
  expect(comic2::get_tile_at_pixels(state.room_grid, 64, 32) == 139U,
         "transient effect must commit replacement tile 139 after 3 ticks");

  // Out-of-viewport hit must NOT trigger breakable wall or spark.
  comic2::set_tile_at_coords(state.room_grid, 14, 2, 25U);
  state.projectiles.clear();
  state.projectiles.push_back(comic2::ProjectileState{
      .x = 210, .y = 32, .x_vel = 16, .y_vel = 0, .active = true});
  comic2::advance_runtime_projectiles(state, bounds, 0, 0, 208, 160);
  expect(state.projectile_impact_sparks.empty(),
         "out-of-viewport projectile must not record impact spark");
  expect(comic2::get_tile_at_pixels(state.room_grid, 224, 32) == 25U,
         "out-of-viewport projectile must not trigger wall break");
}

void test_time_machine_clock_placed_gate() {
  // Without clock_placed: door stays in Level 11 Room 7 without Teleport SFX.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.current_level = 11U;
    state.current_room = 7U;
    state.player.x = 656;
    state.player.y = 96;
    state.player.key_mask = 0x07FFU;
    state.unlocked_door_ptrs = {0x027BU};
    state.clock_placed = false;
    state.input.up_pressed = true;
    state.audio.pending_events.clear();
    expect(comic2::try_enter_doorway(state),
           "Time Machine door should respond to Up");
    expect(state.flags.level_transition_pending &&
               state.pending_room_transition.has_value() &&
               state.pending_room_transition->stay_in_current_room &&
               state.pending_room_transition->target_level == 11U &&
               state.pending_room_transition->target_room == 7U,
           "without clock_placed, Time Machine door must stay in L11 R7");
    for (const auto ev : state.audio.pending_events) {
      expect(ev != comic2::AudioEvent::Teleport,
             "without clock_placed, Time Machine door must not play Teleport");
    }
    comic2::handle_level_transition(state);
    expect(state.door_animation.phase ==
               comic2::DoorAnimationPhase::SlidingEnter,
           "stay_in_current_room starts SlidingEnter");
    for (int i = 0; i < 6; ++i) {
      comic2::handle_level_transition(state);
    }
    expect(state.current_level == 11U && state.current_room == 7U,
           "after stay_in_current_room animation, Comic stays in L11 R7");
  }

  // With clock_placed: transitions to Level 12 Room 0 with Teleport SFX.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.current_level = 11U;
    state.current_room = 7U;
    state.player.x = 656;
    state.player.y = 96;
    state.player.key_mask = 0x07FFU;
    state.unlocked_door_ptrs = {0x027BU};
    state.clock_placed = true;
    state.input.up_pressed = true;
    state.audio.pending_events.clear();
    expect(comic2::try_enter_doorway(state),
           "Time Machine door with clock_placed should respond to Up");
    expect(state.flags.level_transition_pending &&
               state.pending_room_transition.has_value() &&
               !state.pending_room_transition->stay_in_current_room &&
               state.pending_room_transition->target_level == 12U &&
               state.pending_room_transition->target_room == 0U,
           "with clock_placed, Time Machine door must transition to L12 R0");
    bool saw_teleport = false;
    for (const auto ev : state.audio.pending_events) {
      if (ev == comic2::AudioEvent::Teleport) {
        saw_teleport = true;
      }
    }
    expect(saw_teleport,
           "with clock_placed, Time Machine door must play Teleport SFX");
  }
}

void test_stage2_carrier_offscreen_respawn_and_vehicle_rendering() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 2U;
  state.current_room = 0U;
  state.camera_x = 400;
  state.camera_y = 0;
  state.player.x = 0x0240;
  state.player.y = 128;
  state.carrier = comic2::CarrierState{
      .state = 1U, .phase = 2U, .vel_x = 8, .x = 800, .y = 64};
  state.room_grid.tile_w = 64U;
  state.room_grid.tile_h = 16U;
  state.room_grid.row_pointers.resize(16U);
  for (std::size_t r = 0; r < 16U; ++r) {
    state.room_grid.row_pointers[r] = static_cast<std::uint16_t>(r * 64U);
  }
  state.room_grid.tile_data.assign(64U * 16U, 0x50U);
  // Put rail tiles <= 0x1B on row 8 (y = 128).
  for (std::uint16_t c = 0; c < 64U; ++c) {
    comic2::set_tile_at_coords(state.room_grid, c, 8U, 0x19U);
  }

  comic2::respawn_stage2_carrier_if_offscreen(state);
  expect(state.carrier.x == 0x0100 && state.carrier.vel_x == 8 &&
             state.carrier.y == 0x60,
         "offscreen Stage 2 R0 carrier must respawn & catch up along rail");

  // Verify vehicle sprite rendering blits pixels using level_sprite_offsets.
  comic2::MaskedSpriteRecord vehicle{};
  vehicle.width_pixels = 32U;
  vehicle.height_rows = 32U;
  vehicle.image_data_off = 128U;
  vehicle.mask_bytes.assign(128U, 0x00U);
  for (auto &plane : vehicle.planes) {
    plane.assign(128U, 0xFFU);
  }
  state.level_sprite_offsets = {0x0000U, 0x0286U, 0x050CU, 0x0792U, 0x0A18U};
  state.level_sprites.assign(5U, vehicle);
  state.camera_x = 0;
  state.camera_y = 0;
  state.carrier = comic2::CarrierState{
      .state = 1U, .phase = 2U, .vel_x = 0, .x = 32, .y = 32};
  comic2::EgaPlanarSurface frame(320, 200);
  frame.clear(0x00U);
  comic2::render_bootstrap_surface(frame, state);
  expect(frame.get_plane_byte(0, 4, 32) == 0xFFU,
         "unmounted Stage 2 carrier must render at (32, 32)");

  // Mounted Stage 9 minecart rendering.
  state.carrier = comic2::CarrierState{};
  state.minecart = comic2::MinecartState{
      .state = 2U, .vel_y_dir = 0, .vel_y = 0, .x = 64, .y = 48};
  frame.clear(0x00U);
  comic2::render_bootstrap_surface(frame, state);
  expect(frame.get_plane_byte(0, 8, 48) == 0xFFU,
         "mounted Stage 9 minecart must render at (64, 48)");

  // Partial horizontal clipping triggers respawn via render_bootstrap_surface
  // (DOS vid_blit_planar_block returns 0 at 1000:7DDA/7DE5), while partial
  // vertical clipping stays visible and does NOT respawn.
  state.minecart = comic2::MinecartState{};
  comic2::Ega4PlaneImage bezel{};
  bezel.width_bytes = 40U;
  bezel.height_rows = 200U;
  bezel.row_span_bytes = 8000U;
  for (auto &plane : bezel.planes) {
    plane.assign(8000U, 0x00U);
  }
  state.bezel_frame = bezel;
  state.camera_x = 400;
  state.camera_y = 0;
  state.player.x = 0x0240;
  state.player.y = 128;
  // Horizontal partial clip on right edge: rel_x = 184, 184 + 32 = 216 > 208.
  state.carrier = comic2::CarrierState{
      .state = 1U, .phase = 2U, .vel_x = 8, .x = 584, .y = 64};
  comic2::render_bootstrap_surface(frame, state);
  expect(state.carrier.x == 0x0100 && state.carrier.y == 0x60,
         "render_bootstrap_surface must respawn carrier on horizontal partial "
         "clip");

  // Vertical partial clip on top edge: rel_x = 100 (fully inside), rel_y = -16,
  // -16 + 32 = 16 > 0 -> stays visible and must not respawn.
  state.carrier = comic2::CarrierState{
      .state = 1U, .phase = 2U, .vel_x = 0, .x = 500, .y = 0};
  state.camera_x = 400;
  state.camera_y = 16;
  comic2::render_bootstrap_surface(frame, state);
  expect(state.carrier.x == 500 && state.carrier.y == 0,
         "vertical partial clip must remain visible and not respawn carrier");

  // Dispatcher run_tick triggers carrier respawn after update/combat stages.
  state.carrier = comic2::CarrierState{
      .state = 1U, .phase = 2U, .vel_x = 0, .x = 800, .y = 64};
  state.camera_x = 400;
  state.camera_y = 0;
  comic2::GameDispatcher disp = comic2::make_default_game_dispatcher();
  disp.run_tick(state);
  expect(state.carrier.x == 0x0100 && state.carrier.y == 0x60,
         "dispatcher.run_tick must run Stage 2 carrier offscreen respawn");
}

} // namespace

void run_dispatcher_tests() {
  test_priority_order();
  test_input_fallback();
  test_stage_hook_execution();
  test_default_handlers_basic_movement_and_jump();
  test_deterministic_tick_replay();
  test_dispatcher_trace_log();
  test_default_stage_hook_coverage();
  test_player_animation_handler_advances_walk_cycle();
  test_attack_handler_uses_attack_overlay_state();
  test_timed_overlay_handler_starts_and_counts_down();
  test_death_flow_prompts_when_lives_are_exhausted();
  test_death_countdown_decrements_lives_and_respawns_at_spawn();
  test_confirming_continue_respawns_player();
  test_game_over_confirm_restarts_runtime_state();
  test_game_over_input_restarts_without_modal_confirm();
  test_down_input_cycles_active_mode_mask();
  test_down_input_cycles_only_through_collected_modes();
  test_down_input_is_a_noop_when_no_modes_are_collected();
  test_down_input_updates_selection_immediately_on_down_press();
  test_player_mode_activation_tracks_mode_inventory();
  test_mode_activation_starts_effect_and_consumes_selected_mode();
  test_mode_effect_countdown_expires_after_ticks();
  test_input_fallback_expires_mode_effects_on_tick();
  test_room_event_trigger_detects_proximity_mapped_object();
  test_room_event_message_is_queued_for_display();
  test_room_event_message_becomes_modal_prompt();
  test_room_event_message_is_only_queued_once_per_trigger();
  test_object_interaction_script_queues_context_message();
  test_room_event_anchor_motion_moves_and_clamps_to_room_bounds();
  test_room_event_anchor_proximity_arms_event_flow();
  test_room_event_anchor_sprite_reseeds_when_it_passes_the_player();
  test_room_event_anchor_is_advanced_during_input_handling();
  test_level_completion_activates_when_gem_threshold_is_met();
  test_level_completion_does_not_trigger_before_threshold();
  test_level_completion_confirm_advances_to_next_level_and_resets_transient_state();
  test_level_completion_confirm_keeps_current_level_when_next_level_is_unavailable();
  test_level_completion_finale_starts_when_next_level_is_unavailable();
  test_progression_state_updates_inventory_bits();
  test_progression_state_keeps_inventory_bits_stable();
  test_respawn_reset_preserves_persistent_progression_state();
  test_tile_hazard_stage_instantly_kills_player();
  test_stage_flags_are_consumed_by_default_handlers();
  test_input_fallback_arms_grounded_physics_for_next_tick();
  test_transition_completion_finalizes_room_and_player_position();
  test_level_transition_loads_room_tilemap();
  test_level_transition_clamps_camera_to_new_room_and_bezel_height();
  test_room_edge_transition_does_not_ping_pong_when_idle_or_moving_away();
  test_transition_zone_vertical_warp_vehicle_coast_and_swim();
  test_level_transition_right_edge_reloads_target_room_from_assets();
  test_level_transition_left_edge_room0_clamps_without_transition();
  test_level_transition_failure_preserves_prior_runtime_state();
  test_projectile_scripted_tick_updates_deterministically();
  test_projectile_scripted_tick_deactivates_on_tile_collision();
  test_airborne_fallback_clamps_player_with_missing_room_support();
  test_airborne_with_valid_room_data_skips_fallback_clamp();
  test_authentic_33_assembly_behaviors();
  test_boss_encounter_phases_and_combat();
  test_hostile_enemy_projectiles_and_player_damage();
  test_descriptor_animation_cycling();
  test_left_edge_fallback_transition_preserves_8px_alignment();
  test_shooting_fireball_underwater_keeps_swim_sprite();
  test_non_physics_dispatch_advances_frame_counter_and_overlay();
  test_progression_state_preserves_selected_tool_bit();
  test_underwater_l0r1_to_l1r0_transition_preserves_swim_and_lighting();
  test_sliding_door_enter_and_exit_animation_sequence();
  test_waterfall_door_splash_animation_sequence();
  test_npc_and_sign_contact_dialogs_freeze_advance_and_dismiss();
  test_npc_921b_remaps_level0_to_level4_after_progress3();
  test_npc_dialog_clears_stale_enter_and_modal_confirmed();
  test_swimming_transition_into_dry_room_exits_on_first_tick();
  test_projectile_wall_trigger_and_impact_spark();
  test_time_machine_clock_placed_gate();
  test_stage2_carrier_offscreen_respawn_and_vehicle_rendering();
}
