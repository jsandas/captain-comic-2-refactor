#include <algorithm>
#include <stdexcept>
#include <vector>

#include "comic2/player_controller.hpp"
#include "comic2/projectiles.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

comic2::RoomTileGrid make_grid(std::uint16_t tile_w, std::uint16_t tile_h,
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

comic2::RoomTileGrid make_arena_floor_grid(std::uint16_t floor_row = 10) {
  auto grid = make_grid(20, 12, 0x50);
  for (std::uint16_t c = 0; c < grid.tile_w; ++c) {
    comic2::set_tile_at_coords(grid, c, floor_row, 0x02);
  }
  return grid;
}

void test_apply_input_tick_moves_right_and_turns_in_place() {
  comic2::RuntimeState state;
  state.player.facing_right = true;
  state.input.right_pressed = true;

  comic2::apply_input_tick(state, comic2::PlayerMotionConfig{});

  expect(state.player.x == 8, "right input should move x by 8 px");
  expect(state.player.x_vel == 5,
         "right input should set horizontal momentum x_vel to +5");

  // Pressing left while facing right performs a 1-tick turn-in-place.
  state.input.right_pressed = false;
  state.input.left_pressed = true;
  comic2::apply_input_tick(state, comic2::PlayerMotionConfig{});
  expect(!state.player.facing_right,
         "left input while facing right should flip facing_right");
  expect(state.player.x == 8,
         "1-tick turn-in-place must not move x on the turn tick");
  expect(state.player.x_vel == -5,
         "turn-in-place should leave x_vel = -5 for running jump carry");

  // Next tick steps left by 8 px.
  comic2::apply_input_tick(state, comic2::PlayerMotionConfig{});
  expect(state.player.x == 0, "second left tick should step -8 px");
}

void test_lateral_wall_collision_stops_step_and_clears_x_vel() {
  comic2::RuntimeState state;
  state.room_grid = make_arena_floor_grid(4);
  state.tile_ceiling_threshold = 0x10;
  state.tile_hazard_bounds[0] = 0x20;
  state.has_loaded_tile_thresholds = true;
  // Solid wall at col 3, row 2 (x = 48, y = 32 -> covers y+13=45).
  comic2::set_tile_at_coords(state.room_grid, 3, 2, 0x05);
  state.player.x = 32;
  state.player.y = 32; // feet on row 4 (32+32=64)
  state.player.facing_right = true;
  state.input.right_pressed = true;

  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.x == 32,
         "wall at x=48 must block right step from x=32 (right edge 55)");
  expect(state.player.x_vel == 0, "wall collision must clear x_vel to 0");
}

void test_apply_input_tick_same_tick_jump_initiation() {
  comic2::RuntimeState state;
  state.player.y = 100;
  state.input.jump_pressed = true;
  state.player.jump_counter = 5;

  comic2::apply_input_tick(state, comic2::PlayerMotionConfig{});

  expect(state.player.y == 93,
         "DOS jump must apply -7 displacement on the initiation tick");
  expect(state.player.y_vel == -2,
         "DOS jump tick 1 post-gravity y_vel must be -2 (-7 + 5)");
  expect(state.player.jump_counter == 4,
         "jump tick 1 should consume 1 jump counter unit");
  expect(state.player.is_physics_active, "jump input should activate physics");
  expect(state.player.is_airborne, "jump input should enter airborne state");
}

void test_apply_physics_tick_lands_on_ground() {
  comic2::RuntimeState state;
  state.room_grid = make_arena_floor_grid(2); // floor at y = 32
  state.player.x = 0;
  state.player.y = 0;
  state.player.y_vel = 2;
  state.player.is_airborne = true;
  state.player.is_physics_active = true;

  comic2::apply_physics_tick(state, comic2::PlayerMotionConfig{},
                             comic2::TileCollisionConfig{});

  expect(state.player.y == 0,
         "physics tick should snap player to floor tile top (y=0)");
  expect(state.player.y_vel == 0,
         "physics tick should zero vertical velocity on ground");
  expect(!state.player.is_airborne,
         "physics tick should clear airborne on ground contact");
  expect(!state.player.is_physics_active,
         "physics tick should clear physics active on ground contact");
}

void test_running_jump_carries_x_vel_and_coasts_40px() {
  comic2::RuntimeState state;
  state.room_grid = make_arena_floor_grid(10);
  state.player.x = 64;
  state.player.y = 128;
  state.player.facing_right = true;
  state.player.jump_counter = 5;

  // Walk 1 tick right so x_vel = +5.
  state.input.right_pressed = true;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.x == 72 && state.player.x_vel == 5,
         "grounded walk should set x=72 and x_vel=5");

  // Release Right and press Jump on next tick: running jump carries x_vel=+5!
  state.input.right_pressed = false;
  state.input.jump_pressed = true;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.x == 80 && state.player.x_vel == 4,
         "running jump tick 1 should step +8 px and decay x_vel to 4");

  for (int expected_vel = 3; expected_vel >= 0; --expected_vel) {
    comic2::apply_airborne_physics_tick(state, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
    expect(state.player.x_vel == expected_vel,
           "running jump coast should decay x_vel by 1 each tick");
  }
  expect(state.player.x == 72 + 40,
         "running jump coast (x_vel=5..1) must travel exactly 40 px");

  // Standing jump: pressing Right in air sets x_vel=1 -> steps +8 and clears to
  // 0.
  comic2::RuntimeState standing;
  standing.room_grid = make_arena_floor_grid(10);
  standing.player.x = 64;
  standing.player.y = 128;
  standing.player.jump_counter = 5;
  standing.input.jump_pressed = true;
  standing.input.right_pressed = true;
  comic2::apply_grounded_physics_tick(standing, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(standing.player.x == 72 && standing.player.x_vel == 0,
         "standing jump with right held should step +8 and decay x_vel to 0");
}

void test_dos_full_jump_trajectory_without_and_with_boots() {
  const auto dos_motion = comic2::make_original_dos_motion_config();
  const comic2::TileCollisionConfig collision{.floor_tile_threshold = 2};

  // 1. No boots (jc=5): Δy = -7, -16, -27, -40, -48, -51 (peak), lands tick 11.
  comic2::RuntimeState no_boots;
  no_boots.room_grid = make_arena_floor_grid(10);
  no_boots.player.x = 64;
  no_boots.player.y = 128; // y0 = 128
  no_boots.player.jump_counter = 5;
  no_boots.input.jump_pressed = true;

  const std::vector<std::int16_t> expected_y_no_boots = {
      121, 112, 101, 88, 80, 77, 79, 86, 98, 115, 128};
  const std::vector<std::int16_t> expected_vy_no_boots = {-2, -4, -6, -8, -3, 2,
                                                          7,  12, 17, 22, 0};

  std::int16_t min_y_no_boots = no_boots.player.y;
  for (std::size_t tick = 0; tick < expected_y_no_boots.size(); ++tick) {
    comic2::apply_physics_tick(no_boots, dos_motion, collision);
    expect(no_boots.player.y == expected_y_no_boots[tick],
           "no-boots DOS jump trajectory y mismatch");
    expect(no_boots.player.y_vel == expected_vy_no_boots[tick],
           "no-boots DOS jump trajectory y_vel mismatch");
    min_y_no_boots = std::min(min_y_no_boots, no_boots.player.y);
  }
  expect(!no_boots.player.is_airborne, "no-boots jump must land on tick 11");
  expect(128 - min_y_no_boots == 51,
         "no-boots jump peak must be 51 px (3.19 tiles)");

  // 2. With boots (jc=6, impulse still -7): peak -70 px on tick 7, lands
  // tick 13.
  comic2::RuntimeState boots;
  boots.room_grid = make_arena_floor_grid(10);
  boots.player.x = 64;
  boots.player.y = 128;
  boots.player.boots_equipped = true;
  boots.input.jump_pressed = false;
  comic2::apply_grounded_physics_tick(boots, dos_motion, collision);
  expect(boots.player.jump_counter == 6 && boots.player.jump_counter_max == 6,
         "boots replenishment must set jump_counter to 6");
  expect(comic2::get_effective_motion_config(boots, dos_motion).jump_impulse ==
             -7,
         "boots must NOT alter -7 jump impulse");

  boots.input.jump_pressed = true;
  const std::vector<std::int16_t> expected_y_boots = {
      121, 112, 101, 88, 73, 63, 58, 58, 63, 73, 88, 108, 128};
  std::int16_t min_y_boots = boots.player.y;
  for (std::size_t tick = 0; tick < expected_y_boots.size(); ++tick) {
    comic2::apply_physics_tick(boots, dos_motion, collision);
    expect(boots.player.y == expected_y_boots[tick],
           "boots DOS jump trajectory y mismatch");
    min_y_boots = std::min(min_y_boots, boots.player.y);
  }
  expect(!boots.player.is_airborne, "boots jump must land on tick 13");
  expect(128 - min_y_boots == 70,
         "boots jump peak must be 70 px (4.375 tiles)");
}

void test_dos_short_hop_peak_9px_and_anti_tunneling_landing() {
  const auto dos_motion = comic2::make_original_dos_motion_config();
  const comic2::TileCollisionConfig collision{.floor_tile_threshold = 2};

  comic2::RuntimeState state;
  state.room_grid = make_arena_floor_grid(10);
  state.player.x = 64;
  state.player.y = 128;
  state.player.jump_counter = 5;

  // Tick 1: Jump pressed -> y = 121, y_vel = -2, jc = 4.
  state.input.jump_pressed = true;
  comic2::apply_grounded_physics_tick(state, dos_motion, collision);
  expect(state.player.y == 121 && state.player.y_vel == -2 &&
             state.player.jump_counter == 4,
         "short hop tick 1 mismatch");

  // Tick 2: Jump released -> truncates jc=0, y = 119 (9 px peak), y_vel = +3.
  state.input.jump_pressed = false;
  comic2::apply_airborne_physics_tick(state, dos_motion, collision);
  expect(state.player.y == 119 && state.player.y_vel == 3 &&
             state.player.jump_counter == 0,
         "short hop tick 2 peak mismatch");

  // Tick 3: y advances to 122; +40 probe hits floor at 160 -> lands at 128.
  comic2::apply_airborne_physics_tick(state, dos_motion, collision);
  expect(!state.player.is_airborne && state.player.y == 128 &&
             state.player.y_vel == 0,
         "short hop tick 3 must land via +40 anti-tunneling probe");

  // Terminal-velocity anti-tunneling across a 1-tile-thick floor (row 10 only).
  comic2::RuntimeState fast_fall;
  fast_fall.room_grid = make_arena_floor_grid(10);
  fast_fall.player.x = 64;
  fast_fall.player.y = 100; // +23 = 123; +32=155 (air), +40=163 (row 10 hit!)
  fast_fall.player.y_vel = 23;
  fast_fall.player.is_airborne = true;
  fast_fall.player.is_physics_active = true;
  comic2::apply_airborne_physics_tick(fast_fall, dos_motion, collision);
  expect(!fast_fall.player.is_airborne && fast_fall.player.y == 128,
         "terminal-velocity fall must not tunnel through 1-tile floor");
}

void test_ledge_walk_off_clamps_x_vel_to_1() {
  comic2::RuntimeState state;
  state.room_grid = make_grid(6, 6, 0x50);
  // Floor on col 0..1 at row 2 (y=32), gap at col 2..5.
  comic2::set_tile_at_coords(state.room_grid, 0, 2, 0x02);
  comic2::set_tile_at_coords(state.room_grid, 1, 2, 0x02);
  // Start at x=24 (supported by col 1); stepping right to x=32 leaves support.
  state.player.x = 24;
  state.player.y = 0; // feet at y=32
  state.player.facing_right = true;
  state.input.right_pressed = true;

  const comic2::TileCollisionConfig collision{.floor_tile_threshold = 2};
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      collision);

  expect(state.player.x == 32, "should step right past ledge to x=32");
  expect(state.player.is_airborne, "walking off ledge should start falling");
  expect(state.player.y_vel == 5, "ledge walk-off y_vel must start at +5");
  expect(state.player.jump_counter == 0,
         "ledge walk-off must clear jump_counter to 0");
  expect(state.player.x_vel == 1,
         "ledge walk-off must clamp x_vel from 5 to 1 (1 tick / 8 px carry)");
}

void test_down_jump_drop_through_and_one_way_platform_latch() {
  comic2::RuntimeState state;
  state.room_grid = make_grid(6, 10, 0x50);
  state.tile_ceiling_threshold = 10; // solid wall/floor <= 10
  state.tile_hazard_bounds[0] = 20;  // one-way platform in (10, 20]
  state.has_loaded_tile_thresholds = true;

  // One-way platform at row 4 (y=64), solid floor at row 8 (y=128).
  for (std::uint16_t c = 0; c < 6; ++c) {
    comic2::set_tile_at_coords(state.room_grid, c, 4, 15);
    comic2::set_tile_at_coords(state.room_grid, c, 8, 5);
  }
  state.player.x = 16;
  state.player.y = 32; // standing on row 4 (32+32=64)
  state.player.jump_counter = 5;
  state.input.down_pressed = true;
  state.input.jump_pressed = true;

  const auto dos_motion = comic2::make_original_dos_motion_config();
  const comic2::TileCollisionConfig collision{};

  // Tick 1: Down+Jump initiates drop-through (drops past row 4 one-way
  // platform).
  comic2::apply_grounded_physics_tick(state, dos_motion, collision);
  expect(state.player.is_airborne && state.player.y == 37 &&
             state.player.drop_through_ticks == 1,
         "drop-through tick 1 should bypass one-way platform");

  state.input.down_pressed = false;
  state.input.jump_pressed = false;
  for (int i = 0; i < 6 && state.player.is_airborne; ++i) {
    comic2::apply_airborne_physics_tick(state, dos_motion, collision);
  }
  expect(!state.player.is_airborne && state.player.y == 96,
         "drop-through must land on solid floor at row 8 (y=96)");

  // Cannot drop through solid floor (tile 5 <= ds:0x0292 = 10).
  state.player.jump_counter = 5;
  state.input.down_pressed = true;
  state.input.jump_pressed = true;
  comic2::apply_grounded_physics_tick(state, dos_motion, collision);
  expect(!state.player.is_airborne && state.player.y == 96,
         "Down+Jump must NOT drop through solid floor <= ds:0x0292");

  // Rising/apex loc_2b4c latch: rising into a one-way platform sets
  // can_land_on_platform=false while feet overlap row 4, then true once clear.
  comic2::RuntimeState riser;
  riser.room_grid = state.room_grid;
  riser.tile_ceiling_threshold = 10;
  riser.tile_hazard_bounds[0] = 20;
  riser.has_loaded_tile_thresholds = true;
  riser.player.x = 16;
  riser.player.y = 40; // rising: 40 - 6 = 34 -> 34+32=66 (inside row 4!)
  riser.player.y_vel = -6;
  riser.player.is_airborne = true;
  riser.player.is_physics_active = true;
  comic2::apply_airborne_physics_tick(riser, dos_motion, collision);
  expect(!riser.player.can_land_on_platform,
         "overlapping one-way platform while rising must clear "
         "can_land_on_platform");

  riser.player.y = 20; // clear above row 4 (20-6+32=46 < 64)
  riser.player.y_vel = -6;
  comic2::apply_airborne_physics_tick(riser, dos_motion, collision);
  expect(riser.player.can_land_on_platform,
         "clearing one-way platform must restore can_land_on_platform");
}

void test_ceiling_bonk_and_animation_frame_cadence() {
  comic2::RuntimeState state;
  state.room_grid = make_grid(4, 6, 0x50);
  state.tile_ceiling_threshold = 10;
  state.tile_hazard_bounds[0] = 20;
  state.has_loaded_tile_thresholds = true;
  comic2::set_tile_at_coords(state.room_grid, 1, 1,
                             5); // ceiling row 1 (y=16..31)
  state.player.x = 16;
  state.player.y = 32;
  state.player.y_vel =
      -7; // moves to 25 (in row 1!), post-gravity y_vel = -2 <= 0
  state.player.is_airborne = true;
  state.player.is_physics_active = true;

  comic2::apply_airborne_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.y == 26,
         "ceiling bonk must snap y to (y & 0xFFF0) + 10 (16 + 10 = 26)");
  expect(state.player.y_vel == 0, "ceiling bonk must zero y_vel");

  // Every tick advances animation_frame 1 -> 2 -> 3 -> 1.
  comic2::RuntimeState anim;
  anim.room_grid = make_arena_floor_grid(5);
  anim.player.x = 16;
  anim.player.y = 48;
  anim.input.right_pressed = true;
  const std::uint8_t expected_frames[] = {1, 2, 3, 1, 2};
  for (std::uint8_t expected : expected_frames) {
    comic2::apply_grounded_physics_tick(anim, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
    expect(anim.player.animation_frame == expected,
           "animation_frame must cycle 1 -> 2 -> 3 -> 1 every tick");
  }
}

void test_verified_dos_motion_constants_and_feet_probe() {
  static_assert(comic2::kOriginalDosWalkStep == 8, "DOS walk step must be 8");
  static_assert(comic2::kOriginalDosJumpImpulse == -7,
                "DOS jump impulse must be -7");
  static_assert(comic2::kOriginalDosAirDriftStep == 1,
                "DOS air drift step must be 1");
  static_assert(comic2::kOriginalDosMaxAirDrift == 5,
                "DOS max air drift bound must be 5");
  static_assert(comic2::kOriginalDosGravityPerTick == 5,
                "DOS gravity per tick must be 5");
  static_assert(comic2::kOriginalDosMaxFallSpeed == 23,
                "DOS max fall speed must be 23");
  static_assert(comic2::kOriginalDosFallStartVelocity == 5,
                "DOS fall start velocity must be 5");
  static_assert(comic2::kOriginalDosFeetProbeOffsetY == 13,
                "DOS feet probe offset Y must be 13");
  static_assert(comic2::kOriginalDosDefaultJumpTicks == 5,
                "DOS default jump ticks must be 5");

  comic2::RuntimeState state;
  state.room_grid = make_arena_floor_grid(1); // solid at row 1 (y=16)
  const comic2::TileCollisionConfig collision{.ceiling_tile_threshold = 2};
  expect(!comic2::player_check_jump_tile_collision(state, 0, 2, collision),
         "feet probe at y=2 (probe 15) must not hit row 1");
  expect(comic2::player_check_jump_tile_collision(state, 0, 3, collision),
         "feet probe at y=3 (probe 16) must hit row 1");
}

void test_firepower_cooldown_and_projectile_spawning() {
  comic2::RuntimeState state;
  state.player.x = 100;
  state.player.y = 80;
  state.player.facing_right = true;
  state.player.firepower = 1;
  state.player.weapon_cooldown = 0;

  expect(comic2::try_player_fire_projectile(state),
         "player should successfully fire with cooldown=0 and firepower=1");
  expect(state.projectiles.size() == 1 && state.projectiles[0].active,
         "projectile should be spawned and active");
  expect(state.player.weapon_cooldown == comic2::kDefaultWeaponCooldownTicks,
         "firing should set weapon cooldown to 20 ticks");
  expect(!comic2::try_player_fire_projectile(state),
         "firing should be rejected while cooldown is active");

  const comic2::ProjectileBounds bounds{
      .min_x = 0, .max_x = 1000, .min_y = -1000, .max_y = 1000};
  for (int i = 0; i < comic2::kDefaultWeaponCooldownTicks; ++i) {
    comic2::advance_runtime_projectiles(state, bounds, 0, -1000, 1000, 2000);
  }
  expect(state.player.weapon_cooldown == 0, "cooldown should reach 0");
  expect(!comic2::try_player_fire_projectile(state),
         "firing blocked when active projectile count equals firepower");

  state.player.firepower = 2;
  expect(comic2::try_player_fire_projectile(state),
         "upgrading firepower to 2 permits second concurrent shot");
}

} // namespace

void run_player_controller_tests() {
  test_apply_input_tick_moves_right_and_turns_in_place();
  test_lateral_wall_collision_stops_step_and_clears_x_vel();
  test_apply_input_tick_same_tick_jump_initiation();
  test_apply_physics_tick_lands_on_ground();
  test_running_jump_carries_x_vel_and_coasts_40px();
  test_dos_full_jump_trajectory_without_and_with_boots();
  test_dos_short_hop_peak_9px_and_anti_tunneling_landing();
  test_ledge_walk_off_clamps_x_vel_to_1();
  test_down_jump_drop_through_and_one_way_platform_latch();
  test_ceiling_bonk_and_animation_frame_cadence();
  test_verified_dos_motion_constants_and_feet_probe();
  test_firepower_cooldown_and_projectile_spawning();
}
