#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

#include "comic2/bootstrap.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/dispatcher.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/level_data.hpp"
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
  expect(state.audio.pending_events.size() == 1U &&
             state.audio.pending_events[0] == comic2::AudioEvent::Jump,
         "jump start must queue AudioEvent::Jump");

  // Tick 2: Jump released -> truncates jc=0, y = 119 (9 px peak), y_vel = +3,
  // with NO JumpTruncate sound (DOS 1000:2a2c is silent).
  state.input.jump_pressed = false;
  comic2::apply_airborne_physics_tick(state, dos_motion, collision);
  expect(state.player.y == 119 && state.player.y_vel == 3 &&
             state.player.jump_counter == 0,
         "short hop tick 2 peak mismatch");
  expect(state.audio.pending_events.size() == 1U &&
             state.audio.pending_events[0] == comic2::AudioEvent::Jump,
         "releasing Jump early must not queue AudioEvent::JumpTruncate");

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
  // platform) and queues JumpTruncate (DOS 1000:2495).
  comic2::apply_grounded_physics_tick(state, dos_motion, collision);
  expect(state.player.is_airborne && state.player.y == 37 &&
             state.player.drop_through_ticks == 1,
         "drop-through tick 1 should bypass one-way platform");
  expect(state.audio.pending_events.size() == 1U &&
             state.audio.pending_events[0] == comic2::AudioEvent::JumpTruncate,
         "Down+Jump drop-through must queue AudioEvent::JumpTruncate");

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

  static_assert(comic2::kDefaultWeaponCooldownTicks == 0,
                "authentic DOS firing has no 20-tick cooldown");
  expect(comic2::try_player_fire_projectile(state),
         "player should successfully fire with firepower=1 and meter>0");
  expect(state.projectiles.size() == 1 && state.projectiles[0].active,
         "projectile should be spawned and active");
  expect(state.player.weapon_cooldown == 0,
         "firing should not impose a multi-tick weapon cooldown");
  expect(!comic2::try_player_fire_projectile(state),
         "second shot blocked while firepower=1 fireball is still active");

  // 1. Leaving the viewport immediately frees the slot on the next tick.
  const comic2::ProjectileBounds bounds{
      .min_x = 0, .max_x = 1000, .min_y = -1000, .max_y = 1000};
  state.projectiles[0].x = 200; // viewport [0, 208): 200 + 16 = 216 > 208 - 8
  comic2::advance_runtime_projectiles(state, bounds, 0, -1000, 208, 2000);
  expect(!state.projectiles[0].active,
         "projectile leaving viewport must deactivate immediately");
  expect(comic2::try_player_fire_projectile(state),
         "player can immediately fire again as soon as fireball leaves screen");

  // 2. Contacting an enemy immediately frees the slot on the next tick.
  state.runtime_slots.resize(1);
  state.runtime_slots[0].x = state.projectiles.back().x;
  state.runtime_slots[0].y = state.projectiles.back().y;
  state.runtime_slots[0].hitbox_w = 16;
  state.runtime_slots[0].hitbox_h = 16;
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = 0;
  state.runtime_slots[0].unknown_0e = 2;
  const auto combat_res = comic2::apply_projectile_entity_collisions(state);
  expect(combat_res.projectiles_hit == 1U && !state.projectiles.back().active,
         "projectile contacting enemy must deactivate");
  expect(comic2::try_player_fire_projectile(state),
         "player can immediately fire again after fireball hits an enemy");

  // 3. Firepower=2 allows 2 concurrent shots, at most 1 per dispatcher tick.
  comic2::RuntimeState multi = comic2::make_default_runtime_state();
  multi.player.x = 64;
  multi.player.y = 80;
  multi.player.firepower = 2;
  multi.player.fireball_meter_counter = 23;
  multi.input.fire_pressed = true;
  auto dispatcher = comic2::make_default_game_dispatcher();
  dispatcher.run_tick(multi);
  expect(multi.projectiles.size() == 1U && multi.projectiles[0].active,
         "one dispatcher tick must fire only 1 projectile even at firepower=2");
  dispatcher.run_tick(multi);
  expect(multi.projectiles.size() == 2U && multi.projectiles[1].active,
         "second consecutive tick fires second concurrent fireball");
  dispatcher.run_tick(multi);
  expect(multi.projectiles.size() == 2U,
         "third tick blocked while both firepower=2 fireballs remain active");

  // 4. Empty fireball_meter_counter blocks firing until recharged (> 0).
  comic2::RuntimeState empty_meter = comic2::make_default_runtime_state();
  empty_meter.player.firepower = 2;
  empty_meter.player.fireball_meter_counter = 0;
  expect(!comic2::try_player_fire_projectile(empty_meter),
         "firing must be blocked when fireball_meter_counter is 0");
  empty_meter.player.fireball_meter_counter = 1;
  expect(comic2::try_player_fire_projectile(empty_meter),
         "firing must succeed once fireball_meter_counter > 0");
}

void test_water_entry_swimming_buoyancy_dive_and_exit() {
  comic2::RuntimeState state;
  // Level 0 thresholds: wall <= 28, floor <= 42, water (42, 51].
  state.room_grid = make_grid(30, 12, 0x50);
  state.tile_ceiling_threshold = 28;
  state.tile_hazard_bounds[0] = 42;
  state.tile_water_threshold = 51;
  state.has_loaded_tile_thresholds = true;
  // Water pool at rows 6..9 (y=96..159), solid seabed at row 10 (y=160).
  for (std::uint16_t r = 6; r <= 9; ++r) {
    for (std::uint16_t c = 4; c <= 14; ++c) {
      comic2::set_tile_at_coords(state.room_grid, c, r, 45);
    }
  }
  for (std::uint16_t c = 0; c < state.room_grid.tile_w; ++c) {
    comic2::set_tile_at_coords(state.room_grid, c, 10, 10);
  }

  // Grounded walk into water at (x=64, y=65) -> probe (72, 96) hits water 45.
  state.player.x = 64;
  state.player.y = 65;
  state.player.active_action_mode = comic2::kActionModeWand;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.is_swimming,
         "water tile at (x+8, y+31) must enter swimming mode");
  expect(state.player.x == 56 && state.player.y == 81,
         "water entry must shift hitbox from 16x32 to 32x16 (x-8, y+16)");
  expect(state.player.splash_overlay.timer == 2U,
         "water entry must arm 2-tick splash overlay");
  expect(state.player.active_action_mode == comic2::kActionModeBlaster,
         "water entry must reset active tool to Blaster (0)");
  expect(!state.audio.pending_events.empty() &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::WaterSplashIn,
         "water entry must queue AudioEvent::WaterSplashIn");

  // Splash timer decrements 2 -> 1 -> 0 across ticks; Dive (+7 cap +4) & Swim.
  // Tick 1: y_vel=0 -> buoyancy(-5, cap -4) -> -4, dive(+7) -> +3.
  // Tick 2: y_vel=+3 -> buoyancy(-5) -> -2, dive(+7) -> +5 -> capped +4.
  state.input.down_pressed = true;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.splash_overlay.timer == 1U,
         "splash timer must decrement to 1 on next tick");
  expect(state.player.y_vel == 3,
         "first dive tick from y_vel=0 must yield -4 + 7 = +3");
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.splash_overlay.timer == 0U && state.player.y_vel == 4,
         "second dive tick must clamp y_vel to +4 and finish splash timer");

  // Horizontal 32-px swimming right and camera deadzone 0x60.
  state.input.down_pressed = false;
  state.input.right_pressed = true;
  state.player.x = 112;
  state.camera_x = 16;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.x == 120 && state.camera_x == 24,
         "swimming right past rel_x > 0x60 (120 - 16 = 104 > 96) scrolls "
         "camera by +8");

  // Surface float and Space jump-out exit.
  state.input.right_pressed = false;
  state.input.jump_pressed = true;
  state.player.y = 92; // (x+16, y) = (136, 92) is open 0x50 above water
  state.player.y_vel = 0;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(!state.player.is_swimming && state.player.is_airborne,
         "pressing Jump at water surface must exit swimming into airborne");
  expect(state.player.x == 128 && state.player.y == 76,
         "water exit must restore 16x32 hitbox (x+8, y-16 from 92 -> 76)");
  expect(state.player.jump_counter == state.player.jump_counter_max,
         "Jump water exit must arm jump_counter = jump_counter_max");
  expect(!state.audio.pending_events.empty() &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::WaterSplashOut,
         "Jump water exit must queue AudioEvent::WaterSplashOut");

  // Non-jump surface exit must also queue WaterSplashOut (DOS 1000:2e96).
  state.audio.pending_events.clear();
  comic2::handle_water_exit(state, /*with_jump=*/false);
  expect(state.audio.pending_events.size() == 1U &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::WaterSplashOut,
         "Surface water exit must queue AudioEvent::WaterSplashOut");
}

void test_four_tool_cycling_and_jetpack_hover_mode() {
  static_assert(true, "");
  expect(comic2::encode_fuel_bcd(25) == 0x0205U &&
             comic2::decode_fuel_bcd(0x0205U) == 25U,
         "BCD fuel encode/decode must represent 25 as 0x0205");
  expect(comic2::decrement_fuel_bcd(0x0200U) == 0x0109U,
         "BCD decrement must borrow tens digit (0x0200 -> 0x0109)");

  comic2::RuntimeState state;
  state.room_grid = make_arena_floor_grid(10);
  state.player.x = 64;
  state.player.y = 128;
  state.player.fuel = 25;
  state.player.wand_equipped = true;
  state.player.jetpack_equipped = true;
  state.player.pickaxe_equipped = true;

  expect(comic2::cycle_player_action_mode(state, 1) &&
             state.player.active_action_mode == comic2::kActionModePickaxe,
         "cycle +1 from Blaster selects Pickaxe");
  expect(comic2::cycle_player_action_mode(state, 1) &&
             state.player.active_action_mode == comic2::kActionModeJetpack &&
             state.player.is_hover_active,
         "cycle +1 from Pickaxe selects Jetpack and activates hover");

  // Thrust with Up/Fire: -2/tick, gravity +1, BCD fuel drain every 4th frame.
  state.player.frame_counter = 3U; // next prologue -> 4 ((4 & 3) == 0)
  state.input.up_pressed = true;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(state.player.fuel == 24U,
         "jetpack fuel must decrement on (frame_counter & 3) == 0");
  expect(state.player.y == 126 && state.player.y_vel == -1,
         "jetpack thrust (-2) moves y by -2 and gravity (+1) leaves y_vel=-1");
  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Hover),
         "hover mode must set animation_state == Hover");

  // Stage 14 locks out Jetpack and drops into airborne physics.
  state.current_level = 14U;
  state.input.up_pressed = false;
  comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(!state.player.is_hover_active && state.player.is_airborne,
         "Stage 14 must force Jetpack exit into airborne physics");
}

void test_doorways_wand_and_pickaxe_3_tick_locks() {
  // 1. Doorways: Level 0 Room 0 door[0] at (656, 240) -> Lvl 0 Rm 3.
  comic2::RuntimeState door_state;
  door_state.current_level = 0U;
  door_state.current_room = 0U;
  door_state.room_grid = make_grid(80, 30, 0x50);
  for (std::uint16_t c = 0; c < 80; ++c) {
    comic2::set_tile_at_coords(door_state.room_grid, c, 17, 0x02);
  }
  door_state.player.x = 656;
  door_state.player.y = 240;
  door_state.input.up_pressed = true;
  comic2::apply_grounded_physics_tick(door_state, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(door_state.flags.level_transition_pending &&
             door_state.pending_room_transition.has_value(),
         "Up at doorway must queue pending room transition");
  expect(door_state.pending_room_transition->target_room == 3U &&
             door_state.player.door_cooldown == 5U &&
             !door_state.pending_room_transition->play_level_start_audio,
         "Level 0 Rm 0 door[0] must target Room 3, set door_cooldown = 5, "
         "and suppress LevelStart audio");
  expect(door_state.audio.pending_events.size() == 1U &&
             door_state.audio.pending_events.front() ==
                 comic2::AudioEvent::WaterfallDoor,
         "Level 0 Rm 0 waterfall cave door (anim_type == 0) must queue "
         "AudioEvent::WaterfallDoor");

  // Locked doorway requires key_count > 0.
  comic2::RuntimeState locked;
  locked.current_level = 0U;
  locked.current_room = 0U;
  locked.player.x = 1152;
  locked.player.y = 224;
  locked.input.up_pressed = true;
  expect(!comic2::try_enter_doorway(locked) && locked.player.overlay_active &&
             locked.player.overlay_ticks == 8U &&
             locked.player.overlay_required_item_ptr == 0x0253U,
         "locked doorway without key must block entry and record Green Base "
         "Key lock ptr (0x0253) for 8 ticks");
  expect(locked.audio.pending_events.size() == 1U &&
             locked.audio.pending_events.front() ==
                 comic2::AudioEvent::TimedOverlayStart,
         "locked doorway without key must queue TimedOverlayStart sound");
  expect(!comic2::try_enter_doorway(locked) &&
             locked.audio.pending_events.size() == 1U,
         "repeating Up on same locked door while overlay is active must not "
         "enqueue duplicate TimedOverlayStart sound");

  // Unconditional ent_destroy guard (1000:3610..3615): pressing a DIFFERENT
  // locked door while [0x91e] != 0 must be completely ignored (no sound, no
  // sprite replacement, no countdown reset).
  locked.current_room = 1U;
  locked.player.x = 80;
  locked.player.y = 64;
  locked.player.overlay_ticks = 4U;
  expect(!comic2::try_enter_doorway(locked) &&
             locked.player.overlay_ticks == 4U &&
             locked.player.overlay_required_item_ptr == 0x0253U &&
             locked.audio.pending_events.size() == 1U,
         "different locked door while overlay countdown is active must not "
         "replace sprite, reset ticks, or replay sound");

  // Mode-2 blocked hint while overlay countdown is active is also ignored.
  locked.player.active_action_mode = comic2::kActionModeJetpack;
  locked.player.fuel = 0U;
  locked.input.up_pressed = true;
  comic2::apply_grounded_physics_tick(locked, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(locked.player.overlay_ticks == 3U &&
             locked.player.overlay_required_item_ptr == 0x0253U &&
             locked.audio.pending_events.size() == 1U,
         "mode-2 blocked hint must not replace active door key overlay or "
         "replay sound");
  locked.player.active_action_mode = comic2::kActionModeBlaster;
  locked.player.fuel = 25U;

  // Restore Room 0 locked door and step remaining 3 ticks to expiry.
  locked.current_room = 0U;
  locked.player.x = 1152;
  locked.player.y = 224;
  locked.input.up_pressed = false;
  for (int i = 0; i < 3; ++i) {
    comic2::apply_grounded_physics_tick(locked, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
  }
  expect(!locked.player.overlay_active && locked.player.overlay_ticks == 0U &&
             locked.player.overlay_required_item_ptr == 0U,
         "key thought overlay must expire and clear lock ptr after countdown");

  // A different locked doorway records its own required key lock ptr.
  comic2::RuntimeState temple_locked;
  temple_locked.current_level = 0U;
  temple_locked.current_room = 1U;
  temple_locked.player.x = 80;
  temple_locked.player.y = 64;
  temple_locked.input.up_pressed = true;
  expect(!comic2::try_enter_doorway(temple_locked) &&
             temple_locked.player.overlay_active &&
             temple_locked.player.overlay_ticks == 8U &&
             temple_locked.player.overlay_required_item_ptr == 0x025BU,
         "Level 0 Rm 1 locked doorway without key must record Yellow Temple "
         "Key lock ptr (0x025B)");

  // Verify end-of-tick countdown + odd-frame blink parity matches DOS
  // 1000:2953..297c across both starting parities.
  auto run_parity_case = [](std::uint8_t start_fc, int expected_visible,
                            const char *label) {
    comic2::RuntimeState s;
    s.current_level = 0U;
    s.current_room = 0U;
    s.player.x = 1152;
    s.player.y = 224;
    s.player.frame_counter = start_fc;
    s.input.up_pressed = true;
    int visible_frames = 0;
    for (int tick = 0; tick < 8; ++tick) {
      if (tick == 1) {
        s.input.up_pressed = false;
      }
      comic2::apply_grounded_physics_tick(s, comic2::PlayerMotionConfig{},
                                          comic2::TileCollisionConfig{});
      if (tick == 0) {
        expect(s.player.overlay_ticks == 7U,
               "end-of-tick decrement must leave overlay_ticks == 7 after "
               "trigger frame");
      }
      if (comic2::should_render_timed_overlay(s)) {
        ++visible_frames;
      }
    }
    expect(visible_frames == expected_visible && !s.player.overlay_active &&
               s.player.overlay_ticks == 0U &&
               s.player.overlay_required_item_ptr == 0U,
           label);
  };
  // start_fc=0 -> tick 0 prologue makes fc=1 (odd): visible on ticks 0,2,4,6
  run_parity_case(0U, 4,
                  "odd trigger frame must show 4 visible blink frames and "
                  "expire on tick 7");
  // start_fc=1 -> tick 0 prologue makes fc=2 (even): visible on ticks 1,3,5
  run_parity_case(1U, 3,
                  "even trigger frame must show 3 visible blink frames and "
                  "expire on tick 7");

  locked.input.up_pressed = true;
  locked.player.key_mask = static_cast<std::uint16_t>(1U << 0U);
  expect(comic2::try_enter_doorway(locked) &&
             locked.flags.level_transition_pending &&
             !locked.pending_room_transition->play_level_start_audio &&
             locked.audio.pending_events.back() == comic2::AudioEvent::DoorOpen,
         "locked doorway with key must queue DoorOpen, suppress "
         "LevelStart, and enter");

  // Holding a WRONG specific key in key_mask must block entry and display the
  // required key overlay instead of unlocking.
  comic2::RuntimeState wrong_key;
  wrong_key.current_level = 0U;
  wrong_key.current_room = 0U;
  wrong_key.player.x = 1152;
  wrong_key.player.y = 224;
  wrong_key.player.key_count = 1U;
  wrong_key.player.key_mask =
      static_cast<std::uint16_t>(1U << 1U); // Blue Mines
  wrong_key.input.up_pressed = true;
  expect(!comic2::try_enter_doorway(wrong_key) &&
             wrong_key.unlocked_door_ptrs.empty() &&
             wrong_key.player.overlay_active &&
             wrong_key.player.overlay_required_item_ptr == 0x0253U &&
             wrong_key.audio.pending_events.size() == 1U &&
             wrong_key.audio.pending_events.front() ==
                 comic2::AudioEvent::TimedOverlayStart,
         "wrong key in key_mask must block locked doorway and show required "
         "key overlay");

  // Holding the MATCHING specific key (bit 0 Green Base Key) unlocks 0x0253
  // without decrementing key_count, and leaves paired lock 0x0257 unlockable.
  wrong_key.player.key_mask = static_cast<std::uint16_t>(1U << 0U);
  wrong_key.player.overlay_ticks = 0U;
  wrong_key.player.overlay_active = false;
  wrong_key.player.overlay_required_item_ptr = 0U;
  wrong_key.audio.pending_events.clear();
  expect(comic2::try_enter_doorway(wrong_key) &&
             wrong_key.player.key_count == 1U &&
             wrong_key.flags.level_transition_pending &&
             !wrong_key.pending_room_transition->play_level_start_audio &&
             wrong_key.audio.pending_events.back() ==
                 comic2::AudioEvent::DoorOpen,
         "matching key in key_mask must unlock doorway without decrementing "
         "key_count");
  wrong_key.player.door_cooldown = 0U;
  wrong_key.flags.level_transition_pending = false;
  wrong_key.pending_room_transition.reset();
  wrong_key.player.x = 1216;
  wrong_key.player.y = 128; // L0 R0 D4 (0x0257, paired Green Base Key door)
  wrong_key.input.up_pressed = true;
  expect(comic2::try_enter_doorway(wrong_key) &&
             wrong_key.player.key_count == 1U &&
             wrong_key.flags.level_transition_pending,
         "paired door sharing the same key must still unlock via key_mask");

  // Prohibited door (L14 R6 D1, DS:0x0287) stays blocked even with keys held.
  comic2::RuntimeState prohibited;
  prohibited.current_level = 14U;
  prohibited.current_room = 6U;
  prohibited.player.x = 864;
  prohibited.player.y = 464;
  prohibited.player.key_count = 11U;
  prohibited.player.key_mask = 0x07FFU;
  prohibited.input.up_pressed = true;
  expect(!comic2::try_enter_doorway(prohibited) &&
             prohibited.player.overlay_active &&
             prohibited.player.overlay_required_item_ptr == 0x0287U,
         "prohibited door (0x0287) must stay blocked even with all keys in "
         "key_mask");

  // Instant/portal doorway (L0 R2 D0, anim_type == 0xFF) queues LevelStart.
  comic2::RuntimeState portal;
  portal.current_level = 0U;
  portal.current_room = 2U;
  portal.player.x = 48;
  portal.player.y = 112;
  portal.input.up_pressed = true;
  expect(comic2::try_enter_doorway(portal) &&
             portal.pending_room_transition.has_value() &&
             !portal.pending_room_transition->play_level_start_audio &&
             portal.audio.pending_events.size() == 1U &&
             portal.audio.pending_events.front() ==
                 comic2::AudioEvent::LevelStart,
         "portal doorway (anim_type == 0xFF) must queue LevelStart and "
         "suppress duplicate transition audio");

  // Respawn doorway (L10 R0 D0, target_level == 0xFFFF, anim_type == 0xFF)
  // queues LevelStart first (1000:213F), then runs the blocking 24-frame
  // TeleportBeamIn sequence (0x9764 at tick 10) at Level 5 Room 3 (0x28, 0x60)
  // facing right, setting pedestal_suppress on completion (1000:21C0..21EF).
  comic2::RuntimeState respawn_door;
  respawn_door.current_level = 10U;
  respawn_door.current_room = 0U;
  respawn_door.player.x = 32;
  respawn_door.player.y = 112;
  respawn_door.player.facing_right = false;
  if (const auto d = comic2::get_room_doorway_by_index(10U, 0U, 0U)) {
    respawn_door.player.x = d->x;
    respawn_door.player.y = d->y;
  }
  respawn_door.input.up_pressed = true;
  expect(
      comic2::try_enter_doorway(respawn_door) &&
          respawn_door.pending_room_transition.has_value() &&
          !respawn_door.pending_room_transition->play_level_start_audio &&
          respawn_door.pending_room_transition->has_arrival_teleport_beam_in &&
          respawn_door.audio.pending_events.size() == 1U &&
          respawn_door.audio.pending_events.front() ==
              comic2::AudioEvent::LevelStart,
      "respawn doorway (target_level == 0xFFFF, anim_type == 0xFF) must "
      "queue LevelStart and request arrival TeleportBeamIn");
  respawn_door.audio.pending_events.clear();
  comic2::handle_level_transition(respawn_door);
  expect(respawn_door.door_animation.phase ==
                 comic2::DoorAnimationPhase::TeleportBeamIn &&
             respawn_door.current_level == 5U &&
             respawn_door.current_room == 3U && respawn_door.player.x == 0x28 &&
             respawn_door.player.y == 0x60 &&
             respawn_door.player.facing_right &&
             !respawn_door.player.pedestal_suppress,
         "0xFFFF doorway must load L5 R3 (0x28, 0x60) facing right and start "
         "TeleportBeamIn");
  for (int t = 1; t <= 10; ++t) {
    comic2::handle_level_transition(respawn_door);
  }
  expect(std::find(respawn_door.audio.pending_events.begin(),
                   respawn_door.audio.pending_events.end(),
                   comic2::AudioEvent::TeleportBeamIn) !=
             respawn_door.audio.pending_events.end(),
         "TeleportBeamIn must queue AudioEvent::TeleportBeamIn at tick 10");
  for (int t = 11; t <= 24; ++t) {
    comic2::handle_level_transition(respawn_door);
  }
  expect(respawn_door.door_animation.phase ==
                 comic2::DoorAnimationPhase::None &&
             respawn_door.player.pedestal_suppress &&
             !respawn_door.player.is_airborne &&
             !respawn_door.player.is_physics_active &&
             !respawn_door.player.teleport_on_land,
         "TeleportBeamIn completion must set pedestal_suppress and clear "
         "airborne/physics/teleport_on_land");

  // 1b. Level 11 Room 7 Time Machine door (SI == 0xB8A4, x=656, y=96,
  //     required_item_ptr=0x027B -> key index 7) queues DoorOpen + Teleport.
  comic2::RuntimeState time_machine_door;
  time_machine_door.current_level = 11U;
  time_machine_door.current_room = 7U;
  time_machine_door.player.x = 656;
  time_machine_door.player.y = 96;
  time_machine_door.player.key_mask = static_cast<std::uint16_t>(1U << 7U);
  time_machine_door.clock_placed = true;
  time_machine_door.input.up_pressed = true;
  expect(comic2::try_enter_doorway(time_machine_door) &&
             time_machine_door.pending_room_transition.has_value() &&
             time_machine_door.pending_room_transition->target_level == 12U,
         "L11:R7 Time Machine door must transition to Level 12");
  expect(std::find(time_machine_door.audio.pending_events.begin(),
                   time_machine_door.audio.pending_events.end(),
                   comic2::AudioEvent::DoorOpen) !=
             time_machine_door.audio.pending_events.end(),
         "L11:R7 Time Machine door must queue DoorOpen");
  expect(std::find(time_machine_door.audio.pending_events.begin(),
                   time_machine_door.audio.pending_events.end(),
                   comic2::AudioEvent::Teleport) !=
             time_machine_door.audio.pending_events.end(),
         "L11:R7 Time Machine door (SI == 0xB8A4) must queue Teleport SFX");

  // 2. Mode 1 (Pickaxe, DS:0x021D -> 1000:30c6) 3-tick lock + transient tile
  // swap (Level 0 touch 26 -> 57).
  comic2::RuntimeState wand;
  wand.level_data = comic2::get_level_runtime_data(0U);
  wand.room_grid = make_grid(16, 12, 0x50);
  for (std::uint16_t c = 0; c < 16; ++c) {
    comic2::set_tile_at_coords(wand.room_grid, c, 10, 0x02);
  }
  comic2::set_tile_at_coords(wand.room_grid, 5, 8, 26); // x=80, y=128
  wand.player.x = 64;
  wand.player.y = 128;
  wand.player.facing_right = true;
  wand.player.pickaxe_equipped = true;
  wand.player.active_action_mode = comic2::kActionModePickaxe;
  wand.input.fire_pressed = true;
  comic2::apply_input_tick(wand, comic2::PlayerMotionConfig{},
                           comic2::TileCollisionConfig{});
  expect(wand.player.wand_action_active && wand.player.action_lock_ticks == 3U,
         "Fire in Mode 1 (Pickaxe) must arm 3-tick crate-break lock");

  wand.input.fire_pressed = false;
  for (int i = 0; i < 4; ++i) {
    comic2::apply_grounded_physics_tick(wand, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
  }
  expect(!wand.player.wand_action_active,
         "Mode 1 lock must complete and release player");
  const auto transformed = comic2::get_tile_at_pixels(wand.room_grid, 80, 128);
  expect(transformed.has_value() && *transformed == 57U,
         "Mode 1 transient slot must commit tile 26 -> 57 after 3 ticks");
  expect(std::find(wand.audio.pending_events.begin(),
                   wand.audio.pending_events.end(),
                   comic2::AudioEvent::TransientBreak) !=
             wand.audio.pending_events.end(),
         "Mode 1 (Pickaxe) breaking chest tile 26 must queue TransientBreak");

  // 2b. Jumping onto top of a Level 0 chest tile (26) must land safely
  // without breaking the chest or playing TransientBreak.
  comic2::RuntimeState land_chest;
  land_chest.level_data = comic2::get_level_runtime_data(0U);
  land_chest.has_loaded_tile_thresholds = true;
  land_chest.tile_ceiling_threshold = 28;
  land_chest.tile_hazard_bounds[0] = 42;
  land_chest.tile_water_threshold = 51;
  land_chest.room_grid = make_grid(16, 12, 0x50);
  comic2::set_tile_at_coords(land_chest.room_grid, 4, 10, 26); // x=64, y=160
  land_chest.player.x = 64;
  land_chest.player.y = 128; // feet at y=160
  land_chest.player.y_vel = 4;
  land_chest.player.prev_y_vel = 4;
  land_chest.player.is_airborne = true;
  land_chest.player.is_physics_active = true;
  land_chest.player.can_land_on_platform = true;
  comic2::apply_airborne_physics_tick(land_chest, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(!land_chest.player.is_airborne,
         "player must land solidly on top of chest tile 26");
  expect(*comic2::get_tile_at_pixels(land_chest.room_grid, 64, 160) == 26U,
         "landing on top of chest tile 26 must NOT break or remove it");
  expect(std::find(land_chest.audio.pending_events.begin(),
                   land_chest.audio.pending_events.end(),
                   comic2::AudioEvent::TransientBreak) ==
             land_chest.audio.pending_events.end(),
         "landing on top of chest tile 26 must NOT queue TransientBreak");

  // 2c. Jumping up into a Level 0 hidden block (140) reveals tile 24, spawns
  // a type=1 transient puff, and queues TransientBreak.
  comic2::RuntimeState bump_hidden;
  bump_hidden.level_data = comic2::get_level_runtime_data(0U);
  bump_hidden.has_loaded_tile_thresholds = true;
  bump_hidden.tile_ceiling_threshold = 28;
  bump_hidden.tile_hazard_bounds[0] = 42;
  bump_hidden.tile_water_threshold = 51;
  bump_hidden.room_grid = make_grid(16, 12, 0x50);
  comic2::set_tile_at_coords(bump_hidden.room_grid, 4, 6, 140); // x=64, y=96
  bump_hidden.player.x = 64;
  bump_hidden.player.y = 104;
  bump_hidden.player.y_vel = -8;
  bump_hidden.player.prev_y_vel = -8;
  bump_hidden.player.is_airborne = true;
  bump_hidden.player.is_physics_active = true;
  comic2::apply_airborne_physics_tick(bump_hidden, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(*comic2::get_tile_at_pixels(bump_hidden.room_grid, 64, 96) == 24U,
         "bumping hidden block 140 from below must reveal tile 24");
  expect(
      bump_hidden.transient_tile_effects[0].type == 1U &&
          bump_hidden.transient_tile_effects[0].x == 64 &&
          bump_hidden.transient_tile_effects[0].y == 96,
      "bumping hidden block 140 must spawn type=1 transient puff at (64,96)");
  expect(std::find(bump_hidden.audio.pending_events.begin(),
                   bump_hidden.audio.pending_events.end(),
                   comic2::AudioEvent::TransientBreak) !=
             bump_hidden.audio.pending_events.end(),
         "bumping hidden block 140 must queue TransientBreak SFX");

  // 3. Mode 3 (Wand, DS:0x021F -> 1000:3468) 3-tick lock & 11-entry object
  // transformation table.
  comic2::RuntimeState pick;
  pick.room_grid = make_arena_floor_grid(10);
  pick.player.x = 64;
  pick.player.y = 128;
  pick.player.facing_right = true;
  pick.player.wand_equipped = true;
  pick.player.active_action_mode = comic2::kActionModeWand;
  pick.mapped_objects.push_back(comic2::MappedObject12{
      .room_x = 0,
      .room_y = 0,
      .descriptor_ptr = 0x9D5EU,
      .state_flags = 0x0001U,
      .world_x = 80,
      .world_y = 144,
  });
  pick.input.fire_pressed = true;
  comic2::apply_input_tick(pick, comic2::PlayerMotionConfig{},
                           comic2::TileCollisionConfig{});
  pick.input.fire_pressed = false;
  comic2::apply_grounded_physics_tick(pick, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  comic2::apply_grounded_physics_tick(pick, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(pick.mapped_objects[0].descriptor_ptr == 0xA28EU &&
             pick.mapped_objects[0].state_flags == 0x0009U,
         "pickaxe lock tick 1 must transform 0x9D5E -> 0xA28E/0x0009");
}

void test_stage9_ice_stage2_carrier_and_stage9_minecart() {
  // 1. Stage 9 Ice floor slide & halved jump.
  comic2::RuntimeState ice;
  ice.current_level = 9U;
  ice.tile_ceiling_threshold = 10;
  ice.tile_hazard_bounds[0] = 30;
  ice.has_loaded_tile_thresholds = true;
  ice.room_grid = make_grid(20, 12, 0x50);
  for (std::uint16_t c = 0; c < 20; ++c) {
    comic2::set_tile_at_coords(ice.room_grid, c, 10, 0x1C); // Ice tile 0x1C
  }
  ice.player.x = 32;
  ice.player.y = 128;
  ice.player.last_step_dir = 1;
  comic2::apply_grounded_physics_tick(ice, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(ice.player.on_ice && ice.player.x == 40,
         "Stage 9 ice floor must slide +8 px even without input");
  expect(ice.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle),
         "Stage 9 ice slide must preserve pre-slide animation_state");

  // Halved jump on ice: 5 -> (5 >> 1) + 1 = 3, first airborne tick -> 2.
  ice.input.jump_pressed = true;
  comic2::apply_grounded_physics_tick(ice, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(ice.player.jump_counter == 2U,
         "jump initiated on Stage 9 ice must halve jump_counter (5 -> 3 -> 2)");

  // Ice cleats disable Stage 9 ice slide.
  ice.player.is_airborne = false;
  ice.player.is_physics_active = false;
  ice.player.y_vel = 0;
  ice.player.y = 128;
  ice.player.x = 40;
  ice.input.jump_pressed = false;
  ice.player.ice_cleats_equipped = true;
  comic2::apply_grounded_physics_tick(ice, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(!ice.player.on_ice && ice.player.x == 40,
         "ice_cleats_equipped must disable Stage 9 ice sliding");

  // 2. Stage 2 Carrier catch, flat/slope ride, and jump dismount.
  comic2::RuntimeState carrier_state;
  carrier_state.current_level = 2U;
  carrier_state.room_grid = make_grid(30, 12, 0x50);
  for (std::uint16_t c = 0; c < 30; ++c) {
    comic2::set_tile_at_coords(carrier_state.room_grid, c, 8, 0x19);
  }
  carrier_state.carrier = {
      .state = 1U, .phase = 2U, .vel_x = 0, .x = 64, .y = 96};
  carrier_state.player.x = 64;
  carrier_state.player.y = 88;
  carrier_state.player.y_vel = 8;
  carrier_state.player.is_airborne = true;
  carrier_state.player.is_physics_active = true;
  comic2::apply_airborne_physics_tick(carrier_state,
                                      comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(carrier_state.carrier.state == 2U && !carrier_state.player.is_airborne,
         "falling onto Stage 2 carrier must catch and mount it");

  // Jump dismount carries x_vel = +5.
  carrier_state.input.jump_pressed = true;
  comic2::apply_grounded_physics_tick(carrier_state,
                                      comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(carrier_state.carrier.state == 1U &&
             carrier_state.player.is_airborne &&
             carrier_state.player.x_vel >= 4,
         "Jump on mounted Stage 2 carrier must dismount with x_vel = +5");

  // 3. Stage 9 Minecart proximity mount, rail step, jump ramp, and crash.
  comic2::RuntimeState cart;
  cart.current_level = 9U;
  cart.tile_ceiling_threshold = 10;
  cart.tile_hazard_bounds[0] = 30;
  cart.has_loaded_tile_thresholds = true;
  cart.room_grid = make_grid(30, 12, 0x50);
  for (std::uint16_t c = 0; c < 30; ++c) {
    comic2::set_tile_at_coords(cart.room_grid, c, 8, 0x05); // solid track floor
  }
  comic2::set_tile_at_coords(cart.room_grid, 8, 7, 0x20); // ramp at x=128
  comic2::set_tile_at_coords(cart.room_grid, 9, 8, 0x16); // hazard at x=144
  cart.minecart = {.state = 1U, .vel_y_dir = 0, .vel_y = 0, .x = 96, .y = 96};
  cart.player.x = 104; // within [0, 0x18] of cart.x
  cart.player.y = 96;
  comic2::apply_grounded_physics_tick(cart, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(cart.minecart.state == 2U && cart.minecart.x == 104 &&
             cart.player.x == 112,
         "proximity mount must latch minecart.state=2 and advance +8 px");

  // Next step reaches ramp 0x20 at probe_x = 112 + 16 = 128.
  comic2::apply_grounded_physics_tick(cart, comic2::PlayerMotionConfig{},
                                      comic2::TileCollisionConfig{});
  expect(cart.minecart.vel_y == -16,
         "minecart ramp tile 0x20 must launch cart with vel_y = -16");
}

void test_walking_over_one_tile_solid_block_gap_falls_after_enemy_hits() {
  // Mirror Level 0 Room 0 row 14 (y=224): cols 32..34 solid (#), col 35 open
  // air (.), cols 36..38 solid (#), with catch floor below at row 17.
  auto make_gap_state = []() {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.tile_ceiling_threshold = 28;
    state.tile_hazard_bounds[0] = 42;
    state.tile_water_threshold = 51;
    state.has_loaded_tile_thresholds = true;
    state.room_grid = make_grid(48, 20, 57);
    for (std::uint16_t c :
         {std::uint16_t{32}, std::uint16_t{33}, std::uint16_t{34},
          std::uint16_t{36}, std::uint16_t{37}, std::uint16_t{38}}) {
      comic2::set_tile_at_coords(state.room_grid, c, 14, 15);
    }
    for (std::uint16_t c = 0; c < state.room_grid.tile_w; ++c) {
      comic2::set_tile_at_coords(state.room_grid, c, 17, 40);
    }
    state.player.y = 192;
    state.player.hp = 12;
    state.player.is_airborne = false;
    state.player.is_physics_active = true;
    return state;
  };

  // Walking right after multiple enemy contact hits must keep x 8-px aligned
  // and fall cleanly through the 1-tile gap at x = 560 (col 35).
  {
    comic2::RuntimeState right = make_gap_state();
    right.player.x = 528;
    right.player.facing_right = true;
    right.runtime_slots.resize(1);
    right.runtime_slots[0].mapped_object_ptr = 1;
    right.runtime_slots[0].behavior_state = 0x0000;
    right.runtime_slots[0].hitbox_w = 16;
    right.runtime_slots[0].hitbox_h = 16;
    for (int hit = 0; hit < 2; ++hit) {
      right.runtime_slots[0].x = right.player.x;
      right.runtime_slots[0].y = right.player.y;
      right.player.invuln_ticks = 0;
      comic2::apply_entity_combat(right);
      expect(
          (right.player.x % 8) == 0 && right.player.y == 192,
          "enemy contact hits must preserve 8-px horizontal alignment and y");
    }

    right.runtime_slots.clear();
    right.input.right_pressed = true;
    for (int t = 0; t < 10 && !right.player.is_airborne; ++t) {
      comic2::apply_grounded_physics_tick(right, comic2::PlayerMotionConfig{},
                                          comic2::TileCollisionConfig{});
    }
    expect(right.player.is_airborne && right.player.x == 560,
           "walking right across ###.### must become airborne over 1-tile gap "
           "x=560");
    for (int t = 0; t < 5; ++t) {
      comic2::apply_airborne_physics_tick(right, comic2::PlayerMotionConfig{},
                                          comic2::TileCollisionConfig{});
    }
    expect(right.player.y > 192,
           "walking right across ###.### must fall through the 1-tile gap");
  }

  // Walking left across ###.### must likewise become airborne and fall at
  // x=560.
  {
    comic2::RuntimeState left = make_gap_state();
    left.player.x = 608;
    left.player.facing_right = false;
    left.input.left_pressed = true;
    for (int t = 0; t < 10 && !left.player.is_airborne; ++t) {
      comic2::apply_grounded_physics_tick(left, comic2::PlayerMotionConfig{},
                                          comic2::TileCollisionConfig{});
    }
    expect(left.player.is_airborne && left.player.x == 560,
           "walking left across ###.### must become airborne over 1-tile gap "
           "x=560");
    for (int t = 0; t < 5; ++t) {
      comic2::apply_airborne_physics_tick(left, comic2::PlayerMotionConfig{},
                                          comic2::TileCollisionConfig{});
    }
    expect(left.player.y > 192,
           "walking left across ###.### must fall through the 1-tile gap");
  }
}

void test_align_player_x_to_grid_and_bouncer_gap_walk() {
  // Direct tests for align_player_x_to_grid.
  expect(comic2::align_player_x_to_grid(-1) == 0,
         "align_player_x_to_grid must clamp negative x to 0");
  expect(comic2::align_player_x_to_grid(0) == 0,
         "align_player_x_to_grid must preserve 0");
  expect(comic2::align_player_x_to_grid(107) == 104,
         "align_player_x_to_grid must floor-snap unaligned x to 8-px grid");
  expect(comic2::align_player_x_to_grid(104) == 104,
         "align_player_x_to_grid must preserve aligned x");
  expect(comic2::align_player_x_to_grid(
             std::numeric_limits<std::int16_t>::max()) == 32760,
         "align_player_x_to_grid must cap INT16_MAX to 32760");

  const comic2::RoomTileGrid bounded_grid = make_grid(64, 16, 57);
  expect(comic2::align_player_x_to_grid(1015, &bounded_grid) == 1008,
         "align_player_x_to_grid with room_grid must clamp to room_w - 16 and "
         "floor-snap");

  // Hitting a 0x7D bouncer at an unaligned 1-px slot.x (539 -> 536), landing,
  // and walking right across a 1-tile gap at x=560 must still fall.
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.tile_ceiling_threshold = 28;
  state.tile_hazard_bounds[0] = 42;
  state.tile_water_threshold = 51;
  state.has_loaded_tile_thresholds = true;
  state.room_grid = make_grid(48, 20, 57);
  for (std::uint16_t c :
       {std::uint16_t{32}, std::uint16_t{33}, std::uint16_t{34},
        std::uint16_t{36}, std::uint16_t{37}, std::uint16_t{38}}) {
    comic2::set_tile_at_coords(state.room_grid, c, 14, 15);
  }
  for (std::uint16_t c = 0; c < state.room_grid.tile_w; ++c) {
    comic2::set_tile_at_coords(state.room_grid, c, 17, 40);
  }
  state.player.x = 528;
  state.player.y = 192;
  state.player.hp = 12;
  state.player.facing_right = true;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  comic2::RuntimeEntitySlot32 bouncer{};
  bouncer.mapped_object_ptr = 1;
  bouncer.behavior_state = comic2::kBehaviorBounce;
  bouncer.type_flags = static_cast<std::uint16_t>(0x7DU) << 8U;
  bouncer.x = 539;
  bouncer.y = 200;
  bouncer.hitbox_w = 16;
  bouncer.hitbox_h = 16;
  bouncer.param_b = -1;
  state.runtime_slots.push_back(bouncer);

  comic2::apply_entity_combat(state);
  expect(state.player.x == 536 && state.player.is_airborne,
         "0x7D bouncer contact must floor-snap unaligned slot.x (539 -> 536)");

  state.runtime_slots.clear();
  for (int t = 0; t < 10 && state.player.is_airborne; ++t) {
    comic2::apply_airborne_physics_tick(state, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
  }
  expect(!state.player.is_airborne && state.player.y == 192 &&
             state.player.x == 536,
         "player must land back on solid floor at aligned x=536");

  state.input.right_pressed = true;
  for (int t = 0; t < 10 && !state.player.is_airborne; ++t) {
    comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
  }
  expect(state.player.is_airborne && state.player.x == 560,
         "walking right after 0x7D bouncer must become airborne over 1-tile "
         "gap x=560");
  for (int t = 0; t < 5; ++t) {
    comic2::apply_airborne_physics_tick(state, comic2::PlayerMotionConfig{},
                                        comic2::TileCollisionConfig{});
  }
  expect(state.player.y > 192,
         "walking right after 0x7D bouncer must fall through the 1-tile gap");
}

void test_teleport_on_land_runs_beam_out_and_beam_in() {
  comic2::RuntimeState s = comic2::make_default_runtime_state();
  s.current_level = 10U;
  s.current_room = 0U;
  s.player.x = 32;
  s.player.y = 64;
  s.player.facing_right = false;
  s.player.teleport_on_land = true;
  s.room_grid = make_grid(12, 10, 0x50);
  for (std::uint16_t c = 0; c < 12; ++c) {
    comic2::set_tile_at_coords(s.room_grid, c, 6, 0x05);
  }
  s.audio.pending_events.clear();

  comic2::apply_grounded_physics_tick(s,
                                      comic2::make_original_dos_motion_config(),
                                      comic2::TileCollisionConfig{});
  expect(s.flags.level_transition_pending &&
             s.pending_room_transition.has_value() &&
             s.pending_room_transition->has_source_teleport_beam_out &&
             s.pending_room_transition->has_arrival_teleport_beam_in &&
             !s.player.teleport_on_land && s.player.facing_right,
         "teleport_on_land must schedule beam-out -> L5 R3 -> beam-in");
  expect(std::find(s.audio.pending_events.begin(), s.audio.pending_events.end(),
                   comic2::AudioEvent::Teleport) ==
             s.audio.pending_events.end(),
         "teleport_on_land must not queue AudioEvent::Teleport (0x9834)");

  // Start TeleportBeamOut (20 frames, 0x97CC at tick 10).
  comic2::handle_level_transition(s);
  expect(s.door_animation.phase == comic2::DoorAnimationPhase::TeleportBeamOut,
         "teleport_on_land must enter TeleportBeamOut");
  for (int t = 1; t <= 10; ++t) {
    comic2::handle_level_transition(s);
  }
  expect(std::find(s.audio.pending_events.begin(), s.audio.pending_events.end(),
                   comic2::AudioEvent::TeleportBeamOut) !=
             s.audio.pending_events.end(),
         "teleport_on_land must queue TeleportBeamOut at tick 10");
  for (int t = 11; t <= 20; ++t) {
    comic2::handle_level_transition(s);
  }
  expect(s.door_animation.phase == comic2::DoorAnimationPhase::TeleportBeamIn &&
             s.current_level == 5U && s.current_room == 3U &&
             s.player.x == 0x28 && s.player.y == 0x60 && s.player.facing_right,
         "after 20-frame TeleportBeamOut, must arrive L5 R3 and start "
         "TeleportBeamIn");
  for (int t = 1; t <= 10; ++t) {
    comic2::handle_level_transition(s);
  }
  expect(std::find(s.audio.pending_events.begin(), s.audio.pending_events.end(),
                   comic2::AudioEvent::TeleportBeamIn) !=
             s.audio.pending_events.end(),
         "teleport_on_land must queue TeleportBeamIn at arrival tick 10");
  for (int t = 11; t <= 24; ++t) {
    comic2::handle_level_transition(s);
  }
  expect(s.door_animation.phase == comic2::DoorAnimationPhase::None &&
             s.player.pedestal_suppress && !s.player.is_airborne &&
             !s.player.teleport_on_land,
         "after 24-frame TeleportBeamIn, pedestal_suppress must be set");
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
  test_water_entry_swimming_buoyancy_dive_and_exit();
  test_four_tool_cycling_and_jetpack_hover_mode();
  test_doorways_wand_and_pickaxe_3_tick_locks();
  test_stage9_ice_stage2_carrier_and_stage9_minecart();
  test_walking_over_one_tile_solid_block_gap_falls_after_enemy_hits();
  test_align_player_x_to_grid_and_bouncer_gap_walk();
  test_teleport_on_land_runs_beam_out_and_beam_in();
}
