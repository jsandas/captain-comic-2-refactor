#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "comic2/bootstrap.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/game_state.hpp"
#include "comic2/oracle.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

comic2::RoomTileGrid make_oracle_grid(std::uint16_t tile_w,
                                      std::uint16_t tile_h,
                                      std::uint8_t fill_tile = 0x50) {
  comic2::RoomTileGrid grid;
  grid.tile_w = tile_w;
  grid.tile_h = tile_h;
  grid.row_pointers.resize(tile_h);
  grid.tile_data.assign(static_cast<std::size_t>(tile_w) * tile_h, fill_tile);
  for (std::uint16_t r = 0; r < tile_h; ++r) {
    grid.row_pointers[r] = static_cast<std::uint16_t>(r * tile_w);
  }
  return grid;
}

comic2::RuntimeState make_oracle_arena(std::uint16_t tile_w = 30,
                                       std::uint16_t tile_h = 12,
                                       std::uint16_t floor_row = 10) {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.room_grid = make_oracle_grid(tile_w, tile_h, 0x50);
  state.tile_ceiling_threshold = 28;
  state.tile_hazard_bounds[0] = 42;
  state.tile_water_threshold = 51;
  state.has_loaded_tile_thresholds = true;
  for (std::uint16_t c = 0; c < tile_w; ++c) {
    comic2::set_tile_at_coords(state.room_grid, c, floor_row, 10);
  }
  state.player.x = 48;
  state.player.y = static_cast<std::int16_t>(floor_row * 16 - 32);
  state.player.facing_right = true;
  state.player.is_airborne = false;
  state.player.is_physics_active = false;
  state.player.jump_counter = 5;
  state.player.jump_counter_max = 5;
  state.camera_x = 0;
  state.camera_y = 0;
  return state;
}

void assert_exact_oracle_trace(comic2::RuntimeState &state,
                               const comic2::GameDispatcher &dispatcher,
                               const std::vector<comic2::InputState> &inputs,
                               const std::string &expected_log,
                               const char *scenario_name) {
  const auto actual =
      comic2::capture_runtime_snapshots(state, dispatcher, inputs);
  const auto expected = comic2::parse_replay_log(expected_log);
  comic2::ReplayComparisonOptions strict{};
  strict.position_tolerance_px = 0;
  strict.timing_tolerance_ticks = 0;
  strict.check_camera = true;
  strict.check_modes = true;
  const auto res = comic2::compare_snapshot_sequences(actual, expected, strict);
  if (!res.matches) {
    std::string msg = std::string(scenario_name) + ": ";
    if (!res.differences.empty()) {
      msg += res.differences.front();
    }
    throw std::runtime_error(msg);
  }
}

void run_dos_trace_parity_scenarios() {
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();

  // 1. Standing jump (51 px peak on tick 6, land on tick 11).
  {
    auto state = make_oracle_arena(30, 12, 10); // y0 = 128
    std::vector<comic2::InputState> inputs(11);
    for (auto &in : inputs) {
      in.jump_pressed = true;
    }
    const std::string log = "tick=0 x=48 y=121 x_vel=0 y_vel=-2 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=1 x=48 y=112 x_vel=0 y_vel=-4 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=2 x=48 y=101 x_vel=0 y_vel=-6 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=3 x=48 y=88 x_vel=0 y_vel=-8 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=4 x=48 y=80 x_vel=0 y_vel=-3 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=5 x=48 y=77 x_vel=0 y_vel=2 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=6 x=48 y=79 x_vel=0 y_vel=7 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=7 x=48 y=86 x_vel=0 y_vel=12 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=8 x=48 y=98 x_vel=0 y_vel=17 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=9 x=48 y=115 x_vel=0 y_vel=22 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=10 x=48 y=128 x_vel=0 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=0\n";
    assert_exact_oracle_trace(state, dispatcher, inputs, log,
                              "Oracle Scenario 1: Standing jump");
  }

  // 2. Running jump (1-tick run + 40 px coast & horizontal camera deadzone).
  {
    auto state = make_oracle_arena(30, 12, 10);
    state.player.x = 104;
    state.camera_x = 0;
    std::vector<comic2::InputState> inputs(6);
    inputs[0].right_pressed = true; // x -> 112, x_vel = 5
    inputs[1].jump_pressed = true;  // jump with x_vel=5 -> x=120, scroll_x=8
    inputs[2].jump_pressed = true;  // coast x_vel=4 -> x=128, scroll_x=16
    inputs[3].jump_pressed = true;  // coast x_vel=3 -> x=136
    inputs[4].jump_pressed = true;  // coast x_vel=2 -> x=144
    inputs[5].jump_pressed = true;  // coast x_vel=1 -> x=152
    const std::string log = "tick=0 x=112 y=128 x_vel=5 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=0\n"
                            "tick=1 x=120 y=121 x_vel=4 y_vel=-2 scroll_x=8 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=2 x=128 y=112 x_vel=3 y_vel=-4 scroll_x=16 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=3 x=136 y=101 x_vel=2 y_vel=-6 scroll_x=24 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=4 x=144 y=88 x_vel=1 y_vel=-8 scroll_x=32 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=5 x=152 y=80 x_vel=0 y_vel=-3 scroll_x=40 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n";
    assert_exact_oracle_trace(state, dispatcher, inputs, log,
                              "Oracle Scenario 2: Running jump coast & scroll");
  }

  // 3. Drop-through (Down+Jump through one-way platform row 6 onto floor 10).
  {
    auto state = make_oracle_arena(30, 12, 10);
    for (std::uint16_t c = 0; c < 30; ++c) {
      comic2::set_tile_at_coords(state.room_grid, c, 6,
                                 35); // one-way 28<35<=42
    }
    state.player.x = 48;
    state.player.y = 64; // standing on row 6 (y=96)
    std::vector<comic2::InputState> inputs(5);
    inputs[0].down_pressed = true;
    inputs[0].jump_pressed = true;
    const std::string log = "tick=0 x=48 y=69 x_vel=0 y_vel=10 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=1 x=48 y=79 x_vel=0 y_vel=15 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=2 x=48 y=94 x_vel=0 y_vel=20 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=3 x=48 y=114 x_vel=0 y_vel=23 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=4 x=48 y=128 x_vel=0 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=0\n";
    assert_exact_oracle_trace(
        state, dispatcher, inputs, log,
        "Oracle Scenario 3: Drop-through one-way platform");
  }

  // 4. Ceiling bonk ((y & 0xFFF0) + 10 snap).
  {
    auto state = make_oracle_arena(30, 12, 10);
    for (std::uint16_t c = 0; c < 30; ++c) {
      comic2::set_tile_at_coords(state.room_grid, c, 6,
                                 10); // solid at y=96..111
    }
    state.player.x = 48;
    state.player.y = 128;
    std::vector<comic2::InputState> inputs(3);
    inputs[0].jump_pressed = true;
    inputs[1].jump_pressed = true;
    inputs[2].jump_pressed = true;
    const std::string log = "tick=0 x=48 y=121 x_vel=0 y_vel=-2 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=1 x=48 y=112 x_vel=0 y_vel=-4 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n"
                            "tick=2 x=48 y=106 x_vel=0 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n";
    assert_exact_oracle_trace(state, dispatcher, inputs, log,
                              "Oracle Scenario 4: Ceiling bonk");
  }

  // 5. Wall collision + 1-tick turn-in-place.
  {
    auto state = make_oracle_arena(30, 12, 10);
    comic2::set_tile_at_coords(state.room_grid, 5, 9, 10); // wall at x=80
    comic2::set_tile_at_coords(state.room_grid, 5, 8, 10);
    state.player.x = 48;
    state.player.y = 128;
    std::vector<comic2::InputState> inputs(4);
    inputs[0].right_pressed = true; // x -> 56
    inputs[1].right_pressed =
        true; // x -> 64 (right edge 79, adjacent to wall 80)
    inputs[2].right_pressed = true; // blocked at x=64, x_vel -> 0
    inputs[3].left_pressed = true;  // 1-tick turn-in-place, facing=0, x_vel=-5
    const std::string log = "tick=0 x=56 y=128 x_vel=5 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=0\n"
                            "tick=1 x=64 y=128 x_vel=5 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=0\n"
                            "tick=2 x=64 y=128 x_vel=0 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=0\n"
                            "tick=3 x=64 y=128 x_vel=-5 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=0 swim=0 hover=0\n";
    assert_exact_oracle_trace(state, dispatcher, inputs, log,
                              "Oracle Scenario 5: Wall collision & turn");
  }

  // 6. Swimming (water entry, buoyancy, dive, swim-up, surface float,
  // jump-out).
  {
    auto state = make_oracle_arena(30, 12, 10);
    for (std::uint16_t r = 6; r <= 9; ++r) {
      for (std::uint16_t c = 4; c <= 14; ++c) {
        comic2::set_tile_at_coords(state.room_grid, c, r, 45);
      }
    }
    state.player.x = 80;
    state.player.y = 65; // probe (88, 96) is water 45
    std::vector<comic2::InputState> inputs(4);
    inputs[1].down_pressed = true; // dive (+7 -> cap +4)
    inputs[2].up_pressed = true;   // swim up -2 + y_vel(+4)
    inputs[3].jump_pressed = true; // surface float + Jump exit
    const std::string log = "tick=0 x=72 y=81 x_vel=0 y_vel=0 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=1 hover=0\n"
                            "tick=1 x=72 y=92 x_vel=0 y_vel=3 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=1 hover=0\n"
                            "tick=2 x=72 y=92 x_vel=0 y_vel=-2 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=1 hover=0\n"
                            "tick=3 x=80 y=76 x_vel=0 y_vel=-4 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n";
    assert_exact_oracle_trace(state, dispatcher, inputs, log,
                              "Oracle Scenario 6: Swimming & water exit");
  }

  // 7. Jetpack flight (hover entry, thrust, gravity, fuel drain, empty
  // drop-out).
  {
    auto state = make_oracle_arena(30, 12, 10);
    state.player.x = 64;
    state.player.y = 128;
    state.player.fuel = 1;
    state.player.frame_counter =
        2; // tick 0->fc 3 (no drain), tick 1->fc 4 (drain 1->0)
    state.player.jetpack_equipped = true;
    comic2::cycle_player_action_mode(state,
                                     2); // jump straight to Jetpack mode 2
    std::vector<comic2::InputState> inputs(3);
    inputs[0].up_pressed = true;
    inputs[1].up_pressed = true;
    inputs[2].up_pressed = false; // fuel==0 drops out to airborne
    const std::string log = "tick=0 x=64 y=126 x_vel=0 y_vel=-1 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=1\n"
                            "tick=1 x=64 y=123 x_vel=0 y_vel=-2 scroll_x=0 "
                            "scroll_y=0 grounded=1 facing=1 swim=0 hover=1\n"
                            "tick=2 x=64 y=121 x_vel=0 y_vel=3 scroll_x=0 "
                            "scroll_y=0 grounded=0 facing=1 swim=0 hover=0\n";
    assert_exact_oracle_trace(
        state, dispatcher, inputs, log,
        "Oracle Scenario 7: Jetpack flight & fuel drop-out");
  }

  // Real Level 0 Room 0 verification if reference/original assets exist.
  const std::filesystem::path asset_root = "reference/original";
  if (std::filesystem::exists(asset_root / "FR000.0")) {
    comic2::RuntimeState real_state = comic2::make_default_runtime_state();
    const bool loaded = comic2::load_room_tilemap_from_asset_root(
        real_state, asset_root, 0U, 0U);
    expect(loaded, "oracle real-asset load of Level 0 Room 0 must succeed");
    expect(real_state.tile_ceiling_threshold == 28 &&
               real_state.tile_hazard_bounds[0] == 42 &&
               real_state.tile_water_threshold == 51,
           "Level 0 thresholds must match 28 / 42 / 51");
    real_state.player.x = 568;
    real_state.player.y = 80;
    real_state.player.is_airborne = false;
    real_state.player.is_physics_active = false;
    real_state.player.jump_counter = 5;
    comic2::camera_update_x_follow_comic_clamped(
        real_state, comic2::kPlayfieldWidth,
        static_cast<std::int32_t>(real_state.room_grid.tile_w) * 16,
        comic2::kCameraCenterOffsetX);
    comic2::camera_update_y_follow_comic_clamped(
        real_state, comic2::kPlayfieldHeight,
        static_cast<std::int32_t>(real_state.room_grid.tile_h) * 16,
        comic2::kCameraCenterOffsetY);
    std::vector<comic2::InputState> real_inputs(11);
    for (auto &in : real_inputs) {
      in.jump_pressed = true;
    }
    const auto real_snaps =
        comic2::capture_runtime_snapshots(real_state, dispatcher, real_inputs);
    expect(real_snaps[5].player_y == 29,
           "Level 0 Room 0 standing jump peak must reach y=80-51=29");
  }
}

void run_oracle_tests() {
  const std::string log =
      "tick=0 x=10 y=20 x_vel=1 y_vel=0 grounded=1 facing=1 hp=12\n"
      "tick=1 x=11 y=20 x_vel=1 y_vel=0 grounded=1 facing=1 hp=12\n";

  const auto parsed = comic2::parse_replay_log(log);
  expect(parsed.size() == 2, "oracle parser should read both snapshots");
  expect(parsed[0].player_x == 10, "oracle parser should capture player x");
  expect(parsed[1].player_y == 20, "oracle parser should capture player y");

  std::vector<comic2::InputState> inputs(2);
  inputs[0].right_pressed = true;
  inputs[1].right_pressed = true;

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  const auto captured =
      comic2::capture_runtime_snapshots(state, dispatcher, inputs);
  expect(captured.size() == 2, "snapshot capture should preserve input count");
  expect(captured[0].player_x >= 64,
         "captured snapshot should include starting x");

  comic2::ReplayComparisonOptions options{};
  options.position_tolerance_px = 1;
  options.timing_tolerance_ticks = 1;
  const auto compare =
      comic2::compare_snapshot_sequences(captured, parsed, options);
  expect(compare.matches || compare.differences.size() <= 2,
         "comparison should tolerate small timing drift");

  comic2::ReplayComparisonResult exact_compare =
      comic2::compare_snapshot_sequences(captured, captured, options);
  expect(exact_compare.matches, "matching snapshots should compare cleanly");

  run_dos_trace_parity_scenarios();
}

} // namespace

void run_oracle_test_suite() { run_oracle_tests(); }
