#include <stdexcept>
#include <vector>

#include "comic2/entity_physics.hpp"
#include "comic2/level_data.hpp"
#include "comic2/room_loader.hpp"

namespace {

void expect(bool c, const char *m) {
  if (!c) {
    throw std::runtime_error(m);
  }
}

// 16x8 tile room; row 5 (y 80..95) is a solid floor (id 1), rest 0xFF open.
comic2::RoomTileGrid make_grid() {
  comic2::RoomTileGrid g;
  g.tile_w = 16;
  g.tile_h = 8;
  for (int r = 0; r < 8; ++r) {
    g.row_pointers.push_back(static_cast<std::uint16_t>(r * 16));
  }
  g.tile_data.assign(16 * 8, 0xFF);
  for (int x = 0; x < 16; ++x) {
    g.tile_data[5 * 16 + x] = 0x01;
  }
  g.tile_data[3 * 16 + 8] = 0x01; // wall block at tile (8,3)
  return g;
}

comic2::EntityPhysicsContext make_ctx(const comic2::RoomTileGrid &g) {
  comic2::EntityPhysicsContext c;
  c.grid = &g;
  c.threshold_up = 1;
  c.threshold_down = 1;
  return c;
}

void test_decode_level_script() {
  const std::vector<std::uint8_t> short_payload(4, 0x25);
  expect(!comic2::decode_level_script(short_payload).has_value(),
         "short payload must return nullopt");

  const std::vector<std::uint8_t> long_payload(
      comic2::kLevelScriptBlockSize + 1, 0x25);
  expect(!comic2::decode_level_script(long_payload).has_value(),
         "overlong payload must return nullopt");

  std::vector<std::uint8_t> enc(comic2::kLevelScriptBlockSize, 0x25);
  enc[0] = 0x25;
  enc[1] = 0x24;
  enc[2] = 0x00;
  enc[3] = 0x25 ^ 0x7F;

  const auto dec = comic2::decode_level_script(enc);
  expect(dec.has_value(), "valid 0xC00 payload must decode");
  expect(dec->size() == comic2::kLevelScriptBlockSize && (*dec)[0] == 0 &&
             (*dec)[1] == 1 && (*dec)[2] == 0x25 && (*dec)[3] == 0x7F,
         "xor25 decode mismatch");
  const auto off = comic2::level_script_offset(*dec, 0);
  expect(off && *off == 0x0100, "script offset mismatch");
  expect(!comic2::level_script_offset(*dec, comic2::kLevelScriptBlockSize / 2),
         "offset oob should be nullopt");
}

void test_gravity_lands_and_snaps() {
  const auto g = make_grid();
  const auto ctx = make_ctx(g);
  comic2::RuntimeEntitySlot32 s{};
  s.hitbox_w = 16;
  s.hitbox_h = 16;
  s.x = 32;
  s.y = 40;
  bool landed = false;
  for (int i = 0; i < 20 && !landed; ++i) {
    landed = comic2::ent_apply_gravity_and_move_y(ctx, s);
  }
  expect(landed, "entity should land on floor");
  expect(s.y == 64 && s.param_b == 0, "entity should snap on top of floor");
}

void test_move_x_bounces_off_wall() {
  const auto g = make_grid();
  const auto ctx = make_ctx(g);
  comic2::RuntimeEntitySlot32 s{};
  s.hitbox_w = 16;
  s.hitbox_h = 16;
  s.x = 100;
  s.y = 48; // probe row = (48+16-8)/16 = 3
  s.dir_toggle = 1;
  bool bounced = false;
  for (int i = 0; i < 10 && !bounced; ++i) {
    bounced = comic2::ent_move_x_and_bounce(ctx, s, 2);
  }
  expect(bounced, "should bounce off wall");
  expect(s.dir_toggle == 2, "direction should flip");
  expect(s.param_a == -2, "param_a should be negated");
  // Now moving left: deterministic retreat.
  const auto x0 = s.x;
  expect(!comic2::ent_move_x_and_bounce(ctx, s, 2), "leftward move ok");
  expect(s.x == x0 - 2, "leftward move distance");
}

void test_move_y_bounce_reflects_velocity() {
  const auto g = make_grid();
  auto ctx = make_ctx(g);
  comic2::RuntimeEntitySlot32 s{};
  s.hitbox_w = 16;
  s.hitbox_h = 16;
  s.x = 32;
  s.y = 60;
  s.param_b = 8;
  expect(comic2::ent_move_y_and_bounce(ctx, s), "floor bounce expected");
  expect(s.param_b == -8 && s.y == 64, "reflected velocity and snapped y");
  expect(!comic2::ent_move_y_and_bounce(ctx, s), "upward move free");
  expect(s.y == 56, "upward move applied");
}

void test_move_y_threshold_range_fallback() {
  const auto g = make_grid();
  auto ctx = make_ctx(g);
  // Grid row 5 is tile 0x01.
  // With hitbox_h = 16, y = 60 + 4 puts foot at 64 + 16 = 80 (start of row 5).
  comic2::RuntimeEntitySlot32 s{};
  s.hitbox_w = 16;
  s.hitbox_h = 16;
  s.x = 32;

  // Case 1: explicit threshold_range (0) overrides threshold_up (5).
  // Foot tile is 1. Since 1 <= 0 is false, no bounce occurs.
  ctx.threshold_up = 5;
  ctx.threshold_range = 0;
  s.y = 60;
  s.param_b = 4;
  expect(!comic2::ent_move_y_and_bounce(ctx, s),
         "explicit threshold_range 0 should not bounce on tile 1");
  expect(s.y == 64 && s.param_b == 4, "movement applied without bounce");

  // Case 2: threshold_range == -1 falls back to threshold_up (5).
  // Foot tile is 1. Since 1 <= 5 is true, floor bounce occurs.
  ctx.threshold_range = -1;
  s.y = 60;
  s.param_b = 4;
  expect(comic2::ent_move_y_and_bounce(ctx, s),
         "threshold_range == -1 fallback to threshold_up 5 must bounce");
  expect(s.y == 64 && s.param_b == -4, "bounced with reflected velocity");
}

void test_ent_probe_x_viewport_edges() {
  const auto g = make_grid();
  auto ctx = make_ctx(g);
  comic2::RuntimeEntitySlot32 s{};
  s.hitbox_w = 16;
  s.hitbox_h = 16;
  s.y = 16; // probe_y = 16 + 16 - 8 = 24 (row 1, open tile 0xFF)
  ctx.threshold_up = 1;
  ctx.camera_x = 0;

  // Off-screen left: pixel_x < camera_x
  expect(comic2::ent_probe_x_collision_strict(ctx, s, -1),
         "left of camera_x must report blocked");
  expect(comic2::ent_probe_x_collision_strict(ctx, s, -10),
         "far left of camera_x must report blocked");

  // In-viewport left boundary: pixel_x == camera_x
  expect(!comic2::ent_probe_x_collision_strict(ctx, s, 0),
         "left viewport edge inside open tile must not be blocked");

  // In-viewport right boundary: camera_x + kEntityViewportWidth - 1
  const auto right_edge =
      static_cast<std::int16_t>(comic2::kEntityViewportWidth - 1);
  expect(!comic2::ent_probe_x_collision_strict(ctx, s, right_edge),
         "right viewport edge inside open tile must not be blocked");

  // Off-screen right: pixel_x >= camera_x + kEntityViewportWidth
  expect(comic2::ent_probe_x_collision_strict(ctx, s,
                                              comic2::kEntityViewportWidth),
         "right of viewport must report blocked");
  expect(
      comic2::ent_probe_x_collision_strict(
          ctx, s, static_cast<std::int16_t>(comic2::kEntityViewportWidth + 10)),
      "far right of viewport must report blocked");

  // Shifted camera test
  ctx.camera_x = 100;
  expect(comic2::ent_probe_x_collision_strict(ctx, s, 99),
         "left of shifted camera must report blocked");
  expect(!comic2::ent_probe_x_collision_strict(ctx, s, 100),
         "left edge of shifted camera must not be blocked");
  expect(comic2::ent_probe_x_collision_strict(
             ctx, s,
             static_cast<std::int16_t>(100 + comic2::kEntityViewportWidth)),
         "right of shifted camera viewport must report blocked");
}

void test_tile_trigger_range() {
  const std::vector<std::uint8_t> b = {0x10, 0x12, 7, 8, 9, 0xAA};
  const auto r = comic2::parse_tile_trigger_range(b);
  expect(r && r->values.size() == 3, "range parse");
  expect(comic2::evaluate_tile_trigger(*r, 0x11) == 8, "in-range lookup");
  expect(!comic2::evaluate_tile_trigger(*r, 0x0F), "below range");
  expect(!comic2::evaluate_tile_trigger(*r, 0x13), "above range");
  const std::vector<std::uint8_t> bad = {0x10, 0x20, 1};
  expect(!comic2::parse_tile_trigger_range(bad), "truncated range rejected");
}

void test_extracted_level_data() {
  const auto *lvl0 = comic2::get_level_runtime_data(0);
  expect(lvl0 != nullptr, "lvl0 data exists");
  expect(lvl0->room_count == 8, "lvl0 has 8 rooms");
  expect(lvl0->touch_trigger.min_tile == 0x1A, "lvl0 touch trigger min");
  expect(lvl0->touch_trigger.max_tile == 0x1C, "lvl0 touch trigger max");
  expect(lvl0->touch_trigger.values.size() == 3,
         "lvl0 touch trigger values count");
  expect(lvl0->touch_trigger.values[0] == 57, "lvl0 touch trigger val 0");
  expect(lvl0->touch_trigger.values[1] == 80, "lvl0 touch trigger val 1");
  expect(lvl0->touch_trigger.values[2] == 139, "lvl0 touch trigger val 2");

  // Room 0 transition zones test
  expect(lvl0->transition_zones.size() == 8,
         "lvl0 transition zones room count");
  expect(lvl0->transition_zones[0].size() == 4,
         "room 0 has 4 transition zones");
  expect(lvl0->transition_zones[0][0].x == 0, "zone 0 x coordinate");
  expect(lvl0->transition_zones[0][0].y_min == 0, "zone 0 y_min");
  expect(lvl0->transition_zones[0][0].y_max == 16, "zone 0 y_max");
  expect(lvl0->transition_zones[0][0].target_room == 1, "zone 0 target room");

  // Trigger evaluation
  auto trig_res = comic2::evaluate_tile_trigger(lvl0->touch_trigger, 0x1B);
  expect(trig_res.has_value() && *trig_res == 80, "eval touch trigger 0x1B");

  // Check transition zone query - interior hit & exterior miss
  auto hit_zone = comic2::check_room_transition_zone(0, 0, 0, 10);
  expect(hit_zone.has_value(), "transition zone hit at (0, 10)");
  expect(hit_zone->target_room == 1 && hit_zone->spawn_index == 0,
         "transition zone target room and spawn index");

  auto miss_zone = comic2::check_room_transition_zone(0, 0, 0, 30);
  expect(!miss_zone.has_value(), "transition zone miss at (0, 30)");

  // Transition zone inclusive y_min / y_max boundary checks
  auto hit_ymin = comic2::check_room_transition_zone(0, 0, 0, 0);
  expect(hit_ymin.has_value() && hit_ymin->target_room == 1,
         "transition zone hit at y_min (0, 0)");

  auto hit_ymax = comic2::check_room_transition_zone(0, 0, 0, 16);
  expect(hit_ymax.has_value() && hit_ymax->target_room == 1,
         "transition zone hit at y_max (0, 16)");

  auto miss_below_ymin = comic2::check_room_transition_zone(0, 0, 0, -1);
  expect(!miss_below_ymin.has_value(),
         "transition zone miss below y_min (0, -1)");

  auto miss_above_ymax = comic2::check_room_transition_zone(0, 0, 0, 17);
  expect(!miss_above_ymax.has_value(),
         "transition zone miss above y_max (0, 17)");

  auto miss_wrong_x = comic2::check_room_transition_zone(0, 0, 1, 10);
  expect(!miss_wrong_x.has_value(), "transition zone miss wrong x (1, 10)");

  // Level 14 check
  const auto *lvl14 = comic2::get_level_runtime_data(14);
  expect(lvl14 != nullptr, "lvl14 data exists");
  expect(lvl14->room_count == 12, "lvl14 has 12 rooms");

  // Out-of-range level checks
  expect(comic2::get_level_runtime_data(15) == nullptr,
         "get_level_runtime_data(15) must return nullptr");
  expect(comic2::get_level_runtime_data(999) == nullptr,
         "get_level_runtime_data(999) must return nullptr");

  // Out-of-range level / room queries in check_room_transition_zone
  expect(!comic2::check_room_transition_zone(15, 0, 0, 10).has_value(),
         "transition zone query for out-of-range level 15 returns nullopt");
  expect(!comic2::check_room_transition_zone(0, 8, 0, 10).has_value(),
         "transition zone query for out-of-range room 8 returns nullopt");
}

void test_authentic_physics_probe_helpers() {
  const auto g = make_grid();
  comic2::GameState state;
  state.room_grid = g;
  state.camera_x = 0;
  state.camera_y = 0;
  state.threshold_up = 1;
  state.threshold_down = 1;

  // 1. ent_probe_tile_above_threshold
  expect(comic2::ent_probe_tile_above_threshold(state, -1, 10, 1),
         "negative x must return true");
  expect(comic2::ent_probe_tile_above_threshold(state, 10, -1, 1),
         "negative y must return true");
  // In grid row 5, tile is 0x01. If threshold is 1, tile_id (1) > thresh (1) is
  // false.
  expect(!comic2::ent_probe_tile_above_threshold(state, 16, 80, 1),
         "tile <= threshold must return false");
  // If threshold is 0, tile_id (1) > thresh (0) is true.
  expect(comic2::ent_probe_tile_above_threshold(state, 16, 80, 0),
         "tile > threshold must return true");

  // 2. ent_probe_tile_range_in_viewport
  state.camera_x = 50;
  expect(comic2::ent_probe_tile_range_in_viewport(state, 49, 10, 16, 1),
         "pixel_x < camera_x must report blocked");
  expect(comic2::ent_probe_tile_range_in_viewport(state, 50 + 240, 10, 16, 1),
         "pixel_x >= camera_x + 240 must report blocked");
  state.camera_x = 0;
  // Open tile area: (row 1, y 16..31) is open (0xFF). With threshold 1, 0xFF >
  // 1 so not solid (false).
  expect(!comic2::ent_probe_tile_range_in_viewport(state, 32, 16, 16, 1),
         "open viewport region must not report solid");
  // Solid floor tile area: row 5 (y 80..95) is 0x01. With threshold 1, 1 <= 1
  // so solid (true).
  expect(comic2::ent_probe_tile_range_in_viewport(state, 32, 70, 20, 1),
         "span hitting floor tile must report solid");

  // 3. ent_probe_x_collision_range
  comic2::RuntimeEntitySlot32 slot{};
  slot.hitbox_w = 16;
  slot.hitbox_h = 16;
  slot.x = 100;
  slot.y = 48; // Wall is at col 8 (x 128..143, y 48..63)
  slot.dir_toggle = 1;
  expect(!comic2::ent_probe_x_collision_range(state, slot, 2),
         "moving right in open air should not collide");
  // Probe with delta_x that reaches x = 128
  expect(comic2::ent_probe_x_collision_range(state, slot, 28),
         "probing into wall block must report collision");

  // 4. ent_move_x_with_range_probe_and_bounce
  slot.x = 100;
  slot.y = 48;
  slot.dir_toggle = 1;
  const bool bounced_x =
      comic2::ent_move_x_with_range_probe_and_bounce(state, slot, 2);
  expect(!bounced_x && slot.x == 102, "unobstructed move x advances slot");
  slot.x = 126; // Next step with dx 2 hits 128
  const bool hit_x =
      comic2::ent_move_x_with_range_probe_and_bounce(state, slot, 2);
  expect(hit_x, "hitting wall block must bounce");
  expect(slot.dir_toggle == 2, "bounce must invert dir_toggle");
  expect(slot.param_a == -2, "bounce must negate param_a");

  // 5. ent_move_y_with_probe_and_bounce
  slot.x = 32;
  slot.y = 40;
  slot.param_b = 4;
  const bool move_y_ok = comic2::ent_move_y_with_probe_and_bounce(state, slot);
  expect(!move_y_ok && slot.y == 44, "unobstructed falling advances y");
  slot.y = 60; // Foot at 60 + 16 + 4 = 80 (hits row 5 floor)
  slot.param_b = 4;
  const bool hit_y = comic2::ent_move_y_with_probe_and_bounce(state, slot);
  expect(hit_y, "floor collision must bounce");
  expect(slot.y == 60 && slot.param_b == -4,
         "1000:5B7B bounce negates velocity without snapping y");

  // 6. ent_set_horizontal_chase_direction_to_comic
  state.comic_x = 80;
  slot.x = 100;
  comic2::ent_set_horizontal_chase_direction_to_comic(state, slot);
  expect(slot.dir_toggle == 2, "comic to left must set dir_toggle = 2");
  state.comic_x = 120;
  comic2::ent_set_horizontal_chase_direction_to_comic(state, slot);
  expect(slot.dir_toggle == 1, "comic to right must set dir_toggle = 1");
}

void test_monster_bouncer_subtypes_7b_to_7f() {
  auto make_bouncer = [](std::uint8_t subtype, std::int16_t x, std::int16_t y,
                         std::int16_t param_a, std::int16_t param_b,
                         std::uint16_t dir) {
    comic2::RuntimeEntitySlot32 slot{};
    slot.hitbox_w = 16;
    slot.hitbox_h = 16;
    slot.type_flags = static_cast<std::uint16_t>(subtype) << 8U;
    slot.behavior_state = comic2::kBehaviorBounce;
    slot.x = x;
    slot.y = y;
    slot.param_a = param_a;
    slot.param_b = param_b;
    slot.dir_toggle = dir;
    slot.mapped_object_ptr = 1;
    return slot;
  };

  // 0x7F grounded -> airborne with x_vel=param_a, y_vel=-8, zero HP damage.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 100;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7FU, 100, 110, 4, 0, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.hp == 12 && state.player.is_airborne &&
               state.player.x_vel == 4 && state.player.y_vel == -8,
           "0x7F bouncer grounded must launch y_vel=-8, x_vel=param_a, no dmg");
  }

  // 0x7E dir_toggle 2 -> x_vel=-8, y_vel=-12.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 100;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7EU, 100, 110, 0, 0, 2));
    comic2::apply_entity_combat(state);
    expect(state.player.hp == 12 && state.player.x_vel == -8 &&
               state.player.y_vel == -12,
           "0x7E bouncer dir=2 must set x_vel=-8, y_vel=-12");
  }

  // 0x7D requires slot.y - player.y > 6; aligns player.x = slot.x (8-px grid).
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 96;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7DU, 104, 110, 0, -14, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.hp == 12 && state.player.x == 104 &&
               state.player.y_vel == -14 && state.player.x_vel == 0,
           "0x7D bouncer with dy > 6 must snap x=slot.x and set y_vel=param_b");
  }

  // 0x7D with unaligned 1-px entity slot.x must floor-snap player.x to 8-px
  // grid.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 96;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7DU, 107, 110, 0, -14, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.x == 104,
           "0x7D bouncer with unaligned slot.x=107 must floor-snap player.x "
           "to 104");
  }

  // 0x7D with room_grid loaded must clamp to room_w - 16 and floor-snap.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.room_grid.tile_w = 64U;
    state.room_grid.tile_h = 16U;
    state.room_grid.row_pointers.resize(16U);
    state.room_grid.tile_data.assign(64U * 16U, 0x50U);
    for (std::uint16_t r = 0; r < 16U; ++r) {
      state.room_grid.row_pointers[r] = static_cast<std::uint16_t>(r * 64U);
    }
    state.player.x = 1008;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7DU, 1019, 110, 0, -14, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.x == 1008,
           "0x7D bouncer near right room edge must clamp to room_w - 16 and "
           "preserve 8-px grid");
  }

  // 0x7D with negative slot.x must clamp player.x to 0.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 0;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7DU, -3, 110, 0, -14, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.x == 0,
           "0x7D bouncer with negative slot.x must clamp player.x to 0");
  }

  // 0x7C no-op bounce, no damage.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 100;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7CU, 100, 110, 0, 0, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.hp == 12 && !state.player.is_airborne,
           "0x7C subtype must deal no damage and leave velocity untouched");
  }

  // 0x7B toggles dir_toggle 1 <-> 2 and launches y_vel=-3.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 100;
    state.player.y = 100;
    state.player.hp = 12;
    state.runtime_slots.push_back(make_bouncer(0x7BU, 100, 110, 0, 0, 1));
    comic2::apply_entity_combat(state);
    expect(state.player.hp == 12 && state.player.x_vel == 8 &&
               state.player.y_vel == -3 &&
               state.runtime_slots[0].dir_toggle == 2U,
           "0x7B bouncer must toggle dir 1->2 and set x_vel=8, y_vel=-3");
  }
}

void test_tall_probe_and_water_range_and_fixed_ai_behaviors() {
  // 1. Tall monster (hitbox_h = 24) blocked by upper-row wall (1000:5C27).
  {
    auto g = make_grid();
    g.tile_data[3 * 16 + 8] = 0xFF; // clear lower row
    g.tile_data[2 * 16 + 8] = 0x01; // block ONLY upper row (y 32..47)
    auto ctx = make_ctx(g);
    comic2::RuntimeEntitySlot32 s{};
    s.hitbox_w = 16;
    s.hitbox_h = 24;
    s.x = 112;
    s.y = 32; // lower probe_y = 32+24-8 = 48 (row 3 open); upper = 32 (row 2
              // solid)
    expect(comic2::ent_probe_x_collision_strict(ctx, s, 128),
           "tall monster must be blocked by upper-body wall tile (5BF7)");
    s.hitbox_h = 16;
    s.y = 40; // single probe at y=48 (row 3 open)
    expect(!comic2::ent_probe_x_collision_strict(ctx, s, 128),
           "short monster should only probe lower row");
  }

  // 2. Water-range bounds (threshold_range) in 5C3E and 5B7B/5CA1.
  {
    auto g = make_grid();
    g.tile_data[3 * 16 + 8] = 0x10; // above threshold_range (0x08)
    g.tile_data[5 * 16 + 2] = 0x10; // floor above threshold_range
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.room_grid = g;
    state.grid = &state.room_grid;
    state.threshold_up = 1;
    state.threshold_down = 1;
    state.threshold_range = 8;
    state.camera_x = 0;
    state.camera_y = 0;
    comic2::RuntimeEntitySlot32 s{};
    s.hitbox_w = 16;
    s.hitbox_h = 16;
    s.x = 112;
    s.y = 48;
    expect(comic2::ent_probe_x_collision_range(state, s, 8),
           "5C3E must treat tiles > threshold_range as solid");
    s.x = 32;
    s.y = 64;
    s.param_b = 4;
    expect(comic2::ent_move_y_with_probe_and_bounce(state, s) &&
               s.param_b == -4 && s.y == 64,
           "5B7B/5CA1 must bounce off tiles > threshold_range without snap");
  }

  // 3. 1000:5CCF returns abs(dx) and sets dir_toggle = 2 when slot.x ==
  // comic_x.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.comic_x = 100;
    comic2::RuntimeEntitySlot32 s{};
    s.x = 100;
    expect(comic2::ent_set_horizontal_chase_direction_to_comic(state, s) == 0 &&
               s.dir_toggle == 2U,
           "5CCF must return 0 and face left when slot.x == comic_x");
  }

  // 4. Fixed AI handlers: Beh 6 turn-only tick, Beh 21 edge push & vy clamp,
  //    Beh 22 phase 1->2 transition.
  {
    auto g = make_grid();
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.room_grid = g;
    state.grid = &state.room_grid;
    state.threshold_up = 1;
    state.threshold_down = 1;
    state.camera_x = 0;
    state.camera_y = 0;

    // Beh 6 turn-only tick
    comic2::RuntimeEntitySlot32 b6{};
    b6.hitbox_w = 16;
    b6.hitbox_h = 16;
    b6.x = 100;
    b6.y = 40;
    b6.dir_toggle = 1; // facing right while comic is left
    state.comic_x = 60;
    state.comic_y = 40;
    comic2::ent_execute_authentic_asm_behavior(state, b6, 6);
    expect(b6.dir_toggle == 2U && b6.x == 100,
           "Beh 6 must only turn without moving X when facing changes");

    // Beh 21: clamp param_b >= 2 down to 1 when not blocked.
    comic2::RuntimeEntitySlot32 b21{};
    b21.hitbox_w = 16;
    b21.hitbox_h = 16;
    b21.x = 100;
    b21.y = 40;
    b21.param_b = 5;
    comic2::ent_execute_authentic_asm_behavior(state, b21, 21);
    expect(b21.param_b == 2,
           "Beh 21 clamps param_b>=2 to 1 before 5A99 increments to 2");

    // Beh 22: Phase 1 -> 2 when comic is opposite original dir and >= 32px.
    comic2::RuntimeEntitySlot32 b22{};
    b22.hitbox_w = 16;
    b22.hitbox_h = 16;
    b22.x = 100;
    b22.y = 40;
    b22.dir_toggle = 1;
    b22.unknown_1c = 1;
    state.comic_x = 40;
    state.comic_y = 64;
    comic2::ent_execute_authentic_asm_behavior(state, b22, 22);
    expect(b22.unknown_1c == 2U && b22.dir_toggle == 1U,
           "Beh 22 must enter phase 2 while preserving orig_dir");
  }
}

} // namespace

void run_entity_physics_tests() {
  test_decode_level_script();
  test_tile_trigger_range();
  test_extracted_level_data();
  test_gravity_lands_and_snaps();
  test_move_x_bounces_off_wall();
  test_ent_probe_x_viewport_edges();
  test_move_y_bounce_reflects_velocity();
  test_move_y_threshold_range_fallback();
  test_authentic_physics_probe_helpers();
  test_monster_bouncer_subtypes_7b_to_7f();
  test_tall_probe_and_water_range_and_fixed_ai_behaviors();
}
