#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "comic2/audio.hpp"
#include "comic2/bootstrap.hpp"
#include "comic2/cheats.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/dispatcher.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/game_state.hpp"
#include "comic2/level_data.hpp"
#include "comic2/persistence.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"
#include "comic2/ui.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

std::filesystem::path find_reference_original_dir() {
  const std::vector<std::filesystem::path> candidates = {
      "reference/original",
      "../reference/original",
      "../../reference/original",
  };
  const auto it = std::find_if(
      candidates.begin(), candidates.end(), [](const std::filesystem::path &p) {
        return std::filesystem::exists(p / "GAME.000") &&
               std::filesystem::exists(p / "FR000.1");
      });
  return it != candidates.end() ? *it : std::filesystem::path{};
}

bool region_has_nonzero_pixel(const comic2::EgaPlanarSurface &surface,
                              std::size_t x, std::size_t y, std::size_t w,
                              std::size_t h) {
  const std::size_t byte_x0 = x / 8U;
  const std::size_t byte_x1 = (x + w + 7U) / 8U;
  for (std::size_t row = y; row < y + h && row < surface.height_rows(); ++row) {
    for (std::size_t bx = byte_x0;
         bx < byte_x1 && bx < surface.row_stride_bytes(); ++bx) {
      for (std::size_t p = 0; p < 4U; ++p) {
        if (surface.get_plane_byte(p, bx, row) != 0U) {
          return true;
        }
      }
    }
  }
  return false;
}

bool has_audio_event(const comic2::RuntimeState &state,
                     comic2::AudioEvent event) {
  return std::find(state.audio.pending_events.begin(),
                   state.audio.pending_events.end(),
                   event) != state.audio.pending_events.end();
}

comic2::RoomTileGrid make_solid_room_grid(std::uint16_t w, std::uint16_t h,
                                          std::uint8_t tile_id) {
  comic2::RoomTileGrid grid;
  grid.tile_w = w;
  grid.tile_h = h;
  grid.row_pointers.resize(h);
  grid.tile_data.assign(static_cast<std::size_t>(w) * h, tile_id);
  for (std::uint16_t r = 0; r < h; ++r) {
    grid.row_pointers[r] = static_cast<std::uint16_t>(r * w);
  }
  return grid;
}

void test_all_250_items_match_reference_game000() {
  const auto &items = comic2::default_world_collectibles();
  expect(items.size() == 250U, "must contain exactly 250 world collectibles");

  std::size_t hidden_count = 0U;
  std::set<std::uint16_t> sprite_offsets;
  for (const auto &it : items) {
    expect(it.level < 15U, "every initial item level must be in 0..14");
    if ((it.flags & comic2::kCollectibleHiddenFlag) != 0U) {
      ++hidden_count;
    }
    sprite_offsets.insert(it.sprite_offset);
    expect(!comic2::collectible_item_name(it.sprite_offset).empty(),
           "every item sprite offset must have a name");
    const auto *spr = comic2::find_collectible_item_sprite(it.sprite_offset);
    expect(spr != nullptr && spr->width_pixels == 16U &&
               spr->height_rows == 16U && spr->mask_bytes.size() == 32U,
           "every item sprite must decode as 16x16 masked sprite");
  }
  expect(hidden_count == 123U, "DOS table has 123 hidden items");
  expect(sprite_offsets.size() == 35U,
         "DOS table has 35 distinct initial item sprites");

  // Verify the 6 extra/transformed/HUD sprites also decode cleanly.
  constexpr std::array<std::uint16_t, 6> kExtraSprites = {
      0x9EAAU, 0xB094U, 0xB1E0U, 0xB66AU, 0xB7B6U, 0xA334U,
  };
  for (const std::uint16_t off : kExtraSprites) {
    expect(!comic2::collectible_item_name(off).empty(),
           "extra sprite offset must have a name");
    const auto *spr = comic2::find_collectible_item_sprite(off);
    expect(spr != nullptr && spr->width_pixels == 16U &&
               spr->height_rows == 16U && spr->mask_bytes.size() == 32U,
           "extra item sprite must decode as 16x16 masked sprite");
  }

  const auto orig_dir = find_reference_original_dir();
  if (orig_dir.empty()) {
    std::cerr << "Skipping GAME.000 byte comparison: reference/original "
                 "assets absent.\n";
    return;
  }
  const auto game0 = comic2::load_file_bytes(orig_dir / "GAME.000");
  expect(game0.has_value() && game0->size() >= 3000U,
         "reference/original/GAME.000 must be readable");
  expect(std::memcmp(items.data(), game0->data(), 3000U) == 0,
         "default_world_collectibles() must match GAME.000[:3000] verbatim");
}

void test_pickup_handlers_0_through_9() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 0U;
  state.current_room = 0U;
  state.player.x = 100;
  state.player.y = 100;
  state.player.gems = 0U;
  state.player.firepower = 1U;
  state.player.fuel = 20U;
  state.player.lives = 3U;
  state.player.score = 0U;
  state.player.shield_meter_subbars = 6U;
  state.player.shield_fill_countdown = 0U;

  auto place_and_collect = [&](std::size_t rec_idx, std::uint16_t flags,
                               std::uint16_t spr) {
    state.world_items[rec_idx] = comic2::CollectibleItem12{
        .level = 0U,
        .room = 0U,
        .x = 100,
        .y = 100,
        .sprite_offset = spr,
        .flags = flags,
    };
    state.room_items = {comic2::ActiveRoomCollectible{
        .x = 100,
        .y = 100,
        .record_index = static_cast<std::uint16_t>(rec_idx),
        .sprite_offset = spr,
    }};
    state.audio.pending_events.clear();
    comic2::update_room_collectibles(state);
  };

  // 0x01 Jetpack
  place_and_collect(0U, 0x0001U, 0x9F50U);
  expect(state.player.jetpack_equipped && state.player.score == 80U,
         "handler 0x01 must unlock Jetpack and add 80 score");

  // 0x02 Wand
  place_and_collect(1U, 0x0002U, 0x9FF6U);
  expect(state.player.wand_equipped && state.player.score == 160U,
         "handler 0x02 must unlock Wand and add 80 score");

  // 0x03 Blastola Cola (cap 6)
  state.player.firepower = 5U;
  place_and_collect(2U, 0x0003U, 0xA09CU);
  expect(state.player.firepower == 6U && state.player.score == 170U,
         "handler 0x03 must increment firepower to 6 and add 10 score");
  place_and_collect(3U, 0x0003U, 0xA09CU);
  expect(state.player.firepower == 6U,
         "handler 0x03 must cap firepower at 6 per DOS 1000:4637");

  // 0x04 / 0x05 / 0x06 Gems + 100 wrap -> Extra Life
  place_and_collect(4U, 0x0004U, 0x9C12U);
  expect(state.player.gems == 1U, "handler 0x04 must add 1 gem");
  place_and_collect(5U, 0x0005U, 0x9CB8U);
  expect(state.player.gems == 6U, "handler 0x05 must add 5 gems");
  state.player.gems = 95U;
  place_and_collect(6U, 0x0006U, 0x9D5EU);
  expect(state.player.gems == 5U && state.player.lives == 4U &&
             has_audio_event(state, comic2::AudioEvent::ExtraLife),
         "handler 0x06 must add 10 gems, wrap at 100, and award extra life");

  // 0x07 Extra Life (cap 99; score includes +10 from capped Blastola Cola and
  // +10 from Large Gem = 190 + 50 = 240)
  place_and_collect(7U, 0x0007U, 0x9E04U);
  expect(state.player.lives == 5U && state.player.score == 240U,
         "handler 0x07 must grant extra life and +50 score");

  // 0x08 Fuel Pack (normal + full overflow to inventory)
  place_and_collect(8U, 0x0008U, 0xAABEU);
  expect(state.player.fuel == 45U, "handler 0x08 must add 25 fuel");
  state.player.fuel = 99U;
  place_and_collect(9U, 0x0008U, 0xAABEU);
  expect(state.inventory_slots[0] == 9 &&
             state.world_items[9].level == comic2::kCollectibleLevelCollected,
         "handler 0x08 with full fuel must overflow into inventory slot");

  // 0x09 Shield Refill (normal + full overflow to inventory)
  place_and_collect(10U, 0x0009U, 0xA28EU);
  expect(state.player.shield_fill_countdown == 12U,
         "handler 0x09 must start 12-tick shield refill");
  place_and_collect(11U, 0x0009U, 0xA28EU);
  expect(state.inventory_slots[1] == 11,
         "handler 0x09 with full shield must overflow into inventory slot");
}

void test_inventory_item_pickup_full_and_special_hooks() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 64;
  state.player.y = 64;
  state.player.score = 0U;

  // Pick up Corkscrew (#110, 0xA502, flags 0x0880 -> +80 score + corkscrew
  // flag)
  state.current_level = 6U;
  state.current_room = 1U;
  comic2::build_room_collectibles(state);
  const auto &cork = state.world_items[110];
  state.camera_x = cork.x;
  state.camera_y = cork.y;
  state.player.x = cork.x;
  state.player.y = cork.y;
  comic2::update_room_collectibles(state);
  expect(state.player.corkscrew_equipped && state.player.score == 80U &&
             state.inventory_slots[0] == 110 &&
             state.world_items[110].flags == 0x0080U,
         "Corkscrew pickup must set flag, add 80 score, clear hi byte, and "
         "store in inventory slot 0");

  // Pick up Green Base Key (#38, 0xA64E -> key_mask bit 0)
  state.current_level = 1U;
  state.current_room = 0U;
  comic2::build_room_collectibles(state);
  state.camera_x = 0;
  state.camera_y = 0;
  state.player.x = state.world_items[38].x;
  state.player.y = state.world_items[38].y;
  comic2::update_room_collectibles(state);
  expect((state.player.key_mask & 0x0001U) != 0U &&
             state.inventory_slots[1] == 38,
         "Green Base Key pickup must set key_mask bit 0");

  // Power Crystal outside L5 R3 sets teleport_on_land = true
  state.current_level = 10U;
  state.current_room = 5U;
  state.camera_x = 160;
  state.camera_y = 0;
  state.player.teleport_on_land = false;
  state.world_items[175].flags = 0x0880U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 200, .y = 100, .record_index = 175U, .sprite_offset = 0xAFEEU}};
  state.player.x = 200;
  state.player.y = 100;
  comic2::update_room_collectibles(state);
  expect(state.player.teleport_on_land,
         "Power Crystal outside L5 R3 must set teleport_on_land");

  // Power Crystal inside L5 R3 must NOT set teleport_on_land
  state.current_level = 5U;
  state.current_room = 3U;
  state.player.teleport_on_land = false;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 200, .y = 100, .record_index = 175U, .sprite_offset = 0xAFEEU}};
  state.world_items[175].level = 5U;
  state.world_items[175].room = 3U;
  comic2::update_room_collectibles(state);
  expect(!state.player.teleport_on_land,
         "Power Crystal inside L5 R3 must not set teleport_on_land");

  // Infinite Fuel Pack (#211, 0xB710) sets fuel = 99 and infinite fuel flag
  state.player.fuel = 10U;
  state.world_items[211].flags = 0x0680U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 240, .y = 120, .record_index = 211U, .sprite_offset = 0xB710U}};
  state.player.x = 240;
  state.player.y = 120;
  comic2::update_room_collectibles(state);
  expect(state.player.fuel == 99U && state.player.jetpack_infinite_fuel,
         "Infinite Fuel Pack must set fuel=99 and jetpack_infinite_fuel");

  // Fill remaining inventory slots -> next inventory pickup plays InventoryFull
  state.inventory_slots.fill(0);
  state.audio.pending_events.clear();
  state.camera_x = 200;
  state.camera_y = 0;
  state.world_items[48].level = 1U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 300, .y = 120, .record_index = 48U, .sprite_offset = 0xA8CCU}};
  state.player.x = 300;
  state.player.y = 120;
  comic2::update_room_collectibles(state);
  expect(has_audio_event(state, comic2::AudioEvent::InventoryFull) &&
             state.room_items[0].x == 300,
         "full 13-slot inventory must play InventoryFull and keep item");
}

void test_hidden_item_reveal_on_tile_break() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 0U;
  state.current_room = 0U;
  state.room_grid = make_solid_room_grid(20U, 15U, 0x00U);
  state.tile_ceiling_threshold = 10U;
  state.tile_hazard_bounds[0] = 30U;
  state.has_loaded_tile_thresholds = true;
  state.level_data = comic2::get_level_runtime_data(0U);

  // Use a real hidden item from Level 0 Room 0 (#0: Blastola Cola @ 544,32).
  // Place a breakable solid tile matching Level 0 projectile_trigger at (32,
  // 32) that transforms into an open tile (> tile_ceiling_threshold).
  const auto *lvl0 = state.level_data;
  if (lvl0 == nullptr || lvl0->projectile_trigger.values.empty()) {
    throw std::runtime_error("Level 0 projectile trigger must be loaded");
  }
  std::uint8_t breakable = 0U;
  std::uint16_t effective_threshold = state.tile_ceiling_threshold;
  for (std::uint16_t t = lvl0->projectile_trigger.min_tile;
       t <= lvl0->projectile_trigger.max_tile; ++t) {
    const auto rep = comic2::evaluate_tile_trigger(
        lvl0->projectile_trigger, static_cast<std::uint8_t>(t));
    if (rep.has_value() && *rep > effective_threshold &&
        t <= effective_threshold) {
      breakable = static_cast<std::uint8_t>(t);
      break;
    }
  }
  if (breakable == 0U) {
    // Fallback if Level 0's trigger range sits above threshold 10.
    breakable = lvl0->projectile_trigger.min_tile;
    const auto rep =
        comic2::evaluate_tile_trigger(lvl0->projectile_trigger, breakable);
    expect(rep.has_value(), "Level 0 min projectile trigger must map");
    effective_threshold = static_cast<std::uint16_t>(
        *rep > 0U ? static_cast<std::uint16_t>(*rep - 1U) : 0U);
  }
  state.tile_ceiling_threshold = effective_threshold;
  expect(breakable > 0U, "must find a breakable solid tile in Level 0");
  comic2::set_tile_at_pixels(state.room_grid, 32, 32, breakable);

  state.world_items[0].x = 32;
  state.world_items[0].y = 32;
  state.world_items[0].flags = 0x8003U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 32,
      .y = 32,
      .record_index = comic2::kCollectibleHiddenFlag,
      .sprite_offset = 0xA09CU,
  }};

  // Hidden item cannot be picked up or rendered before reveal.
  state.player.x = 32;
  state.player.y = 32;
  comic2::update_room_collectibles(state);
  expect((state.room_items[0].record_index & comic2::kCollectibleHiddenFlag) !=
                 0U &&
             state.room_items[0].x == 32,
         "hidden item must not be collected before tile break");

  comic2::EgaPlanarSurface before(320U, 200U);
  before.clear(0U);
  comic2::draw_room_collectible_sprites(before, state, 0, 0);
  expect(!region_has_nonzero_pixel(before, 32U, 32U, 16U, 16U),
         "hidden item must not render before reveal");

  // Break the tile via floor/trigger probe (trigger_arm = 1) -> reveals item.
  const auto hit = comic2::check_floor_collision(
      state, 36, 36, static_cast<std::int16_t>(state.tile_ceiling_threshold),
      /*trigger_arm=*/1U);
  expect(hit.hit && (state.room_items[0].record_index &
                     comic2::kCollectibleHiddenFlag) == 0U,
         "breaking solid tile into open tile must reveal hidden item");

  comic2::EgaPlanarSurface after(320U, 200U);
  after.clear(0U);
  comic2::draw_room_collectible_sprites(after, state, 0, 0);
  expect(region_has_nonzero_pixel(after, 32U, 32U, 16U, 16U),
         "revealed item must render onto surface");

  comic2::update_room_collectibles(state);
  expect(state.room_items[0].x == -1 &&
             state.world_items[0].level == comic2::kCollectibleLevelCollected,
         "revealed item must be collectible");
}

void test_boss_defeat_unhides_negative_y_crystal() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 8U;
  state.current_room = 3U;
  state.stage_boss_alive[8] = 1U;
  comic2::build_room_collectibles(state);

  const auto find_rec =
      [&](std::uint16_t idx) -> comic2::ActiveRoomCollectible * {
    const auto it =
        std::find_if(state.room_items.begin(), state.room_items.end(),
                     [idx](const comic2::ActiveRoomCollectible &item) {
                       return (item.record_index & 0x7FFFU) == idx;
                     });
    return it != state.room_items.end() ? &(*it) : nullptr;
  };
  auto *crystal = find_rec(148U);
  expect(crystal != nullptr && crystal->y == -208,
         "L8 R3 crystal #148 must start hidden at y=-208");

  comic2::ent_normalize_runtime_y_magnitudes(state);
  expect(crystal->y == 208 && state.world_items[148].y == -208,
         "boss defeat normalization must flip active room_items crystal to "
         "y=+208 without mutating persistent world_items");

  // Raw save bytes must also remain untouched by room-item unhide.
  state.savegame_mapped_objects_raw.assign(comic2::kDosMappedObjectsBytes, 0U);
  std::memcpy(state.savegame_mapped_objects_raw.data(),
              state.world_items.data(), comic2::kDosMappedObjectsBytes);
  const auto raw_before = state.savegame_mapped_objects_raw;

  // L9 R2 (#164, y=-176): build_room_collectibles must NOT auto-unhide even
  // when stage_boss_alive[9] == 0; boss routine 1000:49CE unhides room_items.
  state.current_level = 9U;
  state.current_room = 2U;
  state.stage_boss_alive[9] = 0U;
  comic2::build_room_collectibles(state);
  auto *ice_crystal = find_rec(164U);
  expect(ice_crystal != nullptr && ice_crystal->y == -176,
         "build_room_collectibles must not auto-unhide L9 R2 crystal #164");
  comic2::ent_build_room_monster_slots_for_viewport(state);
  ice_crystal = find_rec(164U);
  expect(ice_crystal != nullptr && ice_crystal->y == 176 &&
             state.world_items[164].y == -176 &&
             state.savegame_mapped_objects_raw == raw_before,
         "ent_build_room_monster_slots_for_viewport must unhide active "
         "room_items crystal without mutating world_items or raw save bytes");
}

void test_wand_transforms_room_collectibles() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  // Broken Lantern #73 (0xA142) -> Jumping Boots (0xB094)
  state.current_level = 2U;
  state.current_room = 0U;
  state.world_items[73].flags = 0x0080U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 80, .y = 96, .record_index = 73U, .sprite_offset = 0xA142U}};
  expect(comic2::try_transform_room_collectible(state, 80, 96),
         "Wand must transform Broken Lantern room item");
  expect(state.room_items[0].sprite_offset == 0xB094U &&
             state.world_items[73].sprite_offset == 0xB094U,
         "Broken Lantern must transform to Jumping Boots 0xB094");

  state.player.x = 80;
  state.player.y = 96;
  comic2::update_room_collectibles(state);
  expect(state.player.boots_equipped && state.player.jump_counter_max == 6U,
         "picking up transformed Jumping Boots must equip boots (+1 jump)");

  // Snowman Head #157 (0xB286) -> Key Card (0xB1E0, key bit 5)
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 120, .y = 96, .record_index = 157U, .sprite_offset = 0xB286U}};
  expect(comic2::try_transform_room_collectible(state, 120, 96) &&
             state.room_items[0].sprite_offset == 0xB1E0U,
         "Snowman Head must transform to Key Card 0xB1E0");
  state.player.x = 120;
  state.player.y = 96;
  comic2::update_room_collectibles(state);
  expect((state.player.key_mask & (1U << 5U)) != 0U,
         "picking up transformed Key Card must set key_mask bit 5");

  // Vial #210 (0xB5C4) -> Red Crystal Chamber Key (0xB66A, key bit 8)
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 160, .y = 96, .record_index = 210U, .sprite_offset = 0xB5C4U}};
  expect(comic2::try_transform_room_collectible(state, 160, 96) &&
             state.room_items[0].sprite_offset == 0xB66AU,
         "Vial must transform to Red Crystal Chamber Key 0xB66A");
  state.player.x = 160;
  state.player.y = 96;
  comic2::update_room_collectibles(state);
  expect((state.player.key_mask & (1U << 8U)) != 0U,
         "picking up transformed Red Key must set key_mask bit 8");
}

void test_inventory_bar_drop_cooldown_and_clock_event() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 11U;
  state.current_room = 7U;
  state.player.x = 0x250;
  state.player.y = 0x50;
  state.player.is_airborne = false;
  state.player.is_swimming = false;
  state.player.is_hover_active = false;
  state.inventory_slots[1] = 172; // Clock 0xB3D2
  state.world_items[172].level = comic2::kCollectibleLevelCollected;
  state.world_items[172].sprite_offset = 0xB3D2U;
  state.world_items[172].flags = 0x0080U;

  // Open inventory bar, step cursor to slot 1, and drop Clock at L11 R7
  // (0x250,0x50).
  state.input.inventory_pressed = true;
  expect(comic2::try_open_inventory_bar(state) && state.ui.inventory_bar_active,
         "inventory_pressed must open inventory bar");

  state.input.right_pressed = true;
  comic2::step_inventory_bar(state);
  state.input.right_pressed = false;
  expect(state.ui.inventory_cursor == 1U, "right arrow must advance cursor");

  state.input.fire_pressed = true;
  comic2::step_inventory_bar(state);
  expect(!state.ui.inventory_bar_active && state.inventory_slots[1] == -1 &&
             state.clock_placed && state.ui.npc_dialog_active &&
             has_audio_event(state, comic2::AudioEvent::SpecialRoomItem),
         "dropping Clock at L11 R7 (0x250,0x50) must set clock_placed, SFX, "
         "and dialog");
  expect(state.dropped_item_timer == comic2::kDroppedItemCooldownTicks &&
             state.room_items.size() == 1U && state.room_items[0].x == -1,
         "dropped item must start 20-tick cooldown hidden at x=-1");

  // Dismiss modal and step 20 ticks -> item reappears at player.x.
  state.ui.npc_dialog_active = false;
  state.ui.modal_active = false;
  for (int i = 0; i < 20; ++i) {
    comic2::step_dropped_item_cooldown(state);
  }
  expect(state.dropped_item_timer == 0U && state.room_items[0].x == 0x250 &&
             state.room_items[0].y == 0x60,
         "after 20 ticks dropped item must become visible and collectible");

  // Re-pick up Clock -> clears clock_placed and plays SpecialEvent.
  state.camera_x = 0x200;
  state.camera_y = 0;
  state.player.y = 0x60;
  state.audio.pending_events.clear();
  comic2::update_room_collectibles(state);
  expect(!state.clock_placed && state.ui.npc_dialog_active &&
             has_audio_event(state, comic2::AudioEvent::SpecialEvent),
         "re-picking up Clock must clear clock_placed and trigger dialog");
}

void test_collectibles_render_in_viewport_and_hud_and_live_loop() {
  const auto orig_dir = find_reference_original_dir();
  if (orig_dir.empty()) {
    std::cerr << "Skipping live-loop collectibles test: reference/original "
                 "assets absent.\n";
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.assets_root = orig_dir;
  state.bezel_frame = comic2::load_frpak_fullscreen(orig_dir / "FRPAK.001");
  expect(comic2::load_room_tilemap_from_asset_root(state, orig_dir, 0U, 0U),
         "L0 R0 must load from reference/original");
  expect(state.room_items.size() == 7U,
         "L0 R0 must populate all 7 authentic CS:0x0AF0 items");

  // Visible Blastola Cola (#5) at (1088, 240).
  state.camera_x = 1000;
  state.camera_y = 180;
  comic2::EgaPlanarSurface frame(320U, 200U);
  frame.clear(0U);
  comic2::draw_room_collectible_sprites(frame, state, comic2::kPlayfieldX,
                                        comic2::kPlayfieldY);
  const std::size_t sx =
      static_cast<std::size_t>(1088 - state.camera_x + comic2::kPlayfieldX);
  const std::size_t sy =
      static_cast<std::size_t>(240 - state.camera_y + comic2::kPlayfieldY);
  expect(region_has_nonzero_pixel(frame, sx, sy, 16U, 16U),
         "visible Blastola Cola #5 must render onto playfield surface");

  // Drive live dispatcher tick with Comic overlapping Blastola Cola #5.
  auto dispatcher = comic2::make_default_game_dispatcher();
  state.player.x = 1088;
  state.player.y = 240;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;
  state.player.firepower = 1U;
  dispatcher.run_tick(state);
  expect(state.player.firepower == 2U &&
             state.world_items[5].level == comic2::kCollectibleLevelCollected,
         "live dispatcher tick must collect Blastola Cola #5");

  // Persist across save/load roundtrip.
  std::vector<std::uint8_t> saved;
  state.inventory_slots[0] = 38; // Green Base Key
  state.world_items[38].level = comic2::kCollectibleLevelCollected;
  comic2::savegame_write_snapshot(state, saved);
  comic2::RuntimeState reloaded = comic2::make_default_runtime_state();
  comic2::savegame_read_snapshot(reloaded, saved);
  expect(reloaded.world_items[5].level == comic2::kCollectibleLevelCollected &&
             reloaded.inventory_slots[0] == 38 &&
             (reloaded.player.key_mask & 0x0001U) != 0U,
         "collected item state and inventory_slots must survive save/load");

  // HUD inventory bar renders real sprite icon + selector box at y=0xB1.
  reloaded.bezel_frame = state.bezel_frame;
  reloaded.ui.inventory_bar_active = true;
  reloaded.ui.inventory_cursor = 0U;
  comic2::EgaPlanarSurface hud(320U, 200U);
  hud.clear(0U);
  comic2::hud_render_overlay(hud, reloaded);
  expect(region_has_nonzero_pixel(hud, 8U, 0xB1U, 16U, 16U),
         "HUD slot 0 at y=0xB1 must render inventory item & selector box");
}

void test_legacy_all_zero_savegame_restores_world_collectibles() {
  // Unconditional synthetic legacy savegame (all 3,000 item bytes zeroed).
  std::vector<std::uint8_t> legacy(comic2::kDosSavegameSize, 0U);
  legacy[comic2::kDosMappedObjectsBytes + 23U] = 0x50U;
  legacy[comic2::kDosMappedObjectsBytes + 24U] = 0x01U;
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  expect(comic2::savegame_read_snapshot(state, legacy),
         "all-zero legacy savegame with valid 0x0150 magic must load");
  expect(state.world_items == comic2::default_world_collectibles(),
         "all-zero legacy savegame must seed canonical world_items");
  expect(state.savegame_mapped_objects_raw.size() >=
             comic2::kDosMappedObjectsBytes,
         "loading legacy save must populate raw item buffer");
  expect(std::all_of(state.savegame_mapped_objects_raw.begin(),
                     state.savegame_mapped_objects_raw.begin() + 3000,
                     [](std::uint8_t b) { return b == 0U; }),
         "loading legacy save must preserve raw bytes for roundtrip");

  const auto orig_dir = find_reference_original_dir();
  if (orig_dir.empty()) {
    std::cerr << "Skipping GAME.001 legacy live-asset test: "
                 "reference/original assets absent.\n";
    return;
  }

  comic2::RuntimeState s = comic2::make_default_runtime_state();
  s.assets_root = orig_dir;
  s.bezel_frame = comic2::load_frpak_fullscreen(orig_dir / "FRPAK.001");
  expect(comic2::savegame_read_snapshot_file(s, orig_dir / "GAME.001"),
         "loading reference GAME.001 must succeed");
  expect(s.world_items == comic2::default_world_collectibles(),
         "GAME.001 with all-zero items must restore canonical world_items");

  // L0 R0 must populate and render visible Blastola Cola #5 at (1088, 240).
  expect(comic2::load_room_tilemap_from_asset_root(s, orig_dir, 0U, 0U),
         "L0 R0 must load after GAME.001");
  expect(s.room_items.size() == 7U, "L0 R0 must populate all 7 room items");
  s.camera_x = 1000;
  s.camera_y = 180;
  comic2::EgaPlanarSurface l0_frame(320U, 200U);
  l0_frame.clear(0U);
  comic2::draw_room_collectible_sprites(l0_frame, s, comic2::kPlayfieldX,
                                        comic2::kPlayfieldY);
  expect(
      region_has_nonzero_pixel(
          l0_frame, static_cast<std::size_t>(1088 - 1000 + comic2::kPlayfieldX),
          static_cast<std::size_t>(240 - 180 + comic2::kPlayfieldY), 16U, 16U),
      "Blastola Cola #5 must render after loading legacy GAME.001");

  // L1 R0 must populate and render Green Base Key #38 (32,64) and Shield #71
  // (32,160). Use camera_y=32 so both fit inside the 160px playfield.
  expect(comic2::load_room_tilemap_from_asset_root(s, orig_dir, 1U, 0U),
         "L1 R0 must load after GAME.001");
  expect(s.room_items.size() == 2U, "L1 R0 must populate 2 room items");
  s.camera_x = 0;
  s.camera_y = 32;
  comic2::EgaPlanarSurface l1_frame(320U, 200U);
  l1_frame.clear(0U);
  comic2::draw_room_collectible_sprites(l1_frame, s, comic2::kPlayfieldX,
                                        comic2::kPlayfieldY);
  expect(region_has_nonzero_pixel(
             l1_frame, static_cast<std::size_t>(32 + comic2::kPlayfieldX),
             static_cast<std::size_t>(64 - 32 + comic2::kPlayfieldY), 16U, 16U),
         "Green Base Key #38 must render at (32, 64) in L1 R0");
  expect(region_has_nonzero_pixel(
             l1_frame, static_cast<std::size_t>(32 + comic2::kPlayfieldX),
             static_cast<std::size_t>(160 - 32 + comic2::kPlayfieldY), 16U,
             16U),
         "Shield #71 must render at (32, 160) in L1 R0");

  // Collecting an item must hydrate savegame_mapped_objects_raw so save/load
  // preserves the full 250-item table and collection status.
  s.player.x = 32;
  s.player.y = 64;
  comic2::update_room_collectibles(s);
  expect(s.world_items[38].level == comic2::kCollectibleLevelCollected &&
             (s.player.key_mask & 0x0001U) != 0U,
         "Green Base Key #38 must be collectible");
  std::vector<std::uint8_t> upgraded;
  comic2::savegame_write_snapshot(s, upgraded);
  comic2::RuntimeState reloaded = comic2::make_default_runtime_state();
  comic2::savegame_read_snapshot(reloaded, upgraded);
  expect(reloaded.world_items[38].level == comic2::kCollectibleLevelCollected &&
             reloaded.world_items[5].sprite_offset == 0xA09CU &&
             (reloaded.player.key_mask & 0x0001U) != 0U,
         "upgraded legacy save must preserve collected key and intact world "
         "items");
}

void test_pickaxe_breaks_l0_r0_base_door_chest_and_reveals_shield() {
  const auto orig_dir = find_reference_original_dir();
  if (orig_dir.empty()) {
    std::cerr << "Skipping Pickaxe L0 R0 chest test: reference/original "
                 "assets absent.\n";
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.assets_root = orig_dir;
  state.bezel_frame = comic2::load_frpak_fullscreen(orig_dir / "FRPAK.001");
  expect(comic2::load_room_tilemap_from_asset_root(state, orig_dir, 0U, 0U),
         "L0 R0 must load from reference/original");

  const auto tile_before =
      comic2::get_tile_at_pixels(state.room_grid, 1056, 240);
  expect(tile_before.has_value() && *tile_before == 27U,
         "L0 R0 base-door chest tile at (1056,240) must start as tile 27");

  const auto find_shield = [&]() -> const comic2::ActiveRoomCollectible * {
    const auto it =
        std::find_if(state.room_items.begin(), state.room_items.end(),
                     [](const comic2::ActiveRoomCollectible &item) {
                       return (item.record_index & 0x7FFFU) == 3U;
                     });
    return it != state.room_items.end() ? &(*it) : nullptr;
  };
  const auto *shield = find_shield();
  expect(shield != nullptr && shield->x == 1056 && shield->y == 240 &&
             (shield->record_index & comic2::kCollectibleHiddenFlag) != 0U,
         "Shield #3 must start hidden inside chest at (1056, 240)");

  auto dispatcher = comic2::make_default_game_dispatcher();
  state.player.x = 1040;
  state.player.y = 224;
  state.player.facing_right = true;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;
  state.player.pickaxe_equipped = true;
  state.player.active_action_mode = comic2::kActionModePickaxe;
  state.player.shield_meter_subbars = 6U;
  state.player.shield_fill_countdown = 0U;

  // Swing pickaxe (fire pressed tick 0, released for 5 ticks to finish lock
  // and commit the transient tile break).
  state.input.fire_pressed = true;
  dispatcher.run_tick(state);
  state.input.fire_pressed = false;
  for (int i = 0; i < 5; ++i) {
    dispatcher.run_tick(state);
  }

  const auto tile_after =
      comic2::get_tile_at_pixels(state.room_grid, 1056, 240);
  expect(tile_after.has_value() && *tile_after == 80U,
         "Pickaxe must break chest tile (1056,240) from 27 to 80");
  shield = find_shield();
  expect(shield != nullptr &&
             (shield->record_index & comic2::kCollectibleHiddenFlag) == 0U,
         "breaking L0 R0 chest must clear hidden flag on Shield #3");

  state.camera_x = 1000;
  state.camera_y = 180;
  comic2::EgaPlanarSurface frame(320U, 200U);
  frame.clear(0U);
  comic2::draw_room_collectible_sprites(frame, state, comic2::kPlayfieldX,
                                        comic2::kPlayfieldY);
  expect(region_has_nonzero_pixel(
             frame, static_cast<std::size_t>(1056 - 1000 + comic2::kPlayfieldX),
             static_cast<std::size_t>(240 - 180 + comic2::kPlayfieldY), 16U,
             16U),
         "revealed Shield #3 must render onto playfield surface");

  // Step onto (1056, 240) and confirm pickup.
  state.player.x = 1056;
  state.player.y = 240;
  comic2::update_room_collectibles(state);
  expect(state.world_items[3].level == comic2::kCollectibleLevelCollected &&
             state.player.shield_fill_countdown == 12U,
         "stepping onto revealed Shield #3 must collect it");
}

void test_cheat_granted_key_persists_in_hud_when_picking_up_and_dropping_world_shield() {
  auto read_slot_bytes = [](const comic2::EgaPlanarSurface &surf,
                            std::size_t slot) {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(128U);
    const std::size_t x_byte = (8U + slot * 16U) / 8U;
    for (std::size_t p = 0; p < 4U; ++p) {
      for (std::size_t r = 0; r < 16U; ++r) {
        bytes.push_back(surf.get_plane_byte(p, x_byte, 0xB1U + r));
        bytes.push_back(surf.get_plane_byte(p, x_byte + 1U, 0xB1U + r));
      }
    }
    return bytes;
  };

  auto make_bezel = []() {
    comic2::Ega4PlaneImage bezel;
    bezel.width_bytes = 40;
    bezel.height_rows = 200;
    bezel.row_span_bytes = 8000;
    for (auto &plane : bezel.planes) {
      plane.assign(8000U, 0x00U);
    }
    return bezel;
  };

  // Exact user scenario:
  // 1. Start with --debug and grant Green Base Key (index 0, rec #38, 0xA64E).
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.cheats.debug_enabled = true;
  state.bezel_frame = make_bezel();
  expect(comic2::apply_cheat_command(
             state,
             comic2::CheatCommand::grant_item(comic2::CheatItemKind::Key, 0U)),
         "Grant Green Base Key must succeed");
  expect(state.inventory_slots[0] == 38 &&
             state.world_items[38].level == comic2::kCollectibleLevelCollected,
         "Granted Green Base Key must populate inventory_slots[0]");

  comic2::EgaPlanarSurface hud1(320U, 200U);
  hud1.clear(0x00U);
  comic2::hud_render_overlay(hud1, state);
  const auto key_bytes = read_slot_bytes(hud1, 0U);
  expect(region_has_nonzero_pixel(hud1, 8U, 0xB1U, 16U, 16U) &&
             !region_has_nonzero_pixel(hud1, 24U, 0xB1U, 16U, 16U),
         "After grant, HUD slot 0 must show Green Base Key and slot 1 empty");

  // 2. Pick up Shield #71 in L1 R0 with full shield -> overflows to slot 1.
  state.current_level = 1U;
  state.current_room = 0U;
  state.player.shield_meter_subbars = 12U;
  state.player.shield_fill_countdown = 0U;
  comic2::build_room_collectibles(state);
  expect(std::none_of(state.room_items.begin(), state.room_items.end(),
                      [](const comic2::ActiveRoomCollectible &it) {
                        return (it.record_index & 0x7FFFU) == 38U && it.x >= 0;
                      }),
         "Granted Green Base Key #38 must not respawn on L1 R0 floor");
  state.camera_x = 0;
  state.camera_y = 32;
  state.player.x = 32;
  state.player.y = 160;
  comic2::update_room_collectibles(state);
  expect(state.inventory_slots[0] == 38 && state.inventory_slots[1] == 71,
         "Extra Shield #71 must occupy slot 1 alongside Green Base Key #38");

  comic2::EgaPlanarSurface hud2(320U, 200U);
  hud2.clear(0x00U);
  comic2::hud_render_overlay(hud2, state);
  expect(read_slot_bytes(hud2, 0U) == key_bytes &&
             region_has_nonzero_pixel(hud2, 24U, 0xB1U, 16U, 16U) &&
             read_slot_bytes(hud2, 1U) != key_bytes,
         "HUD must keep Green Base Key in slot 0 and draw Shield in slot 1");

  // 3. Drop Shield #71 from slot 1 -> Green Base Key stays visible in slot 0.
  state.ui.inventory_bar_active = true;
  state.ui.inventory_cursor = 1U;
  state.input.fire_pressed = true;
  comic2::step_inventory_bar(state);
  expect(state.inventory_slots[0] == 38 && state.inventory_slots[1] == -1,
         "Dropping Shield #71 must leave Green Base Key in slot 0");

  comic2::EgaPlanarSurface hud3(320U, 200U);
  hud3.clear(0x00U);
  comic2::hud_render_overlay(hud3, state);
  expect(read_slot_bytes(hud3, 0U) == key_bytes &&
             !region_has_nonzero_pixel(hud3, 24U, 0xB1U, 16U, 16U),
         "After dropping Shield #71, slot 0 stays Green Base Key and slot 1 "
         "empty");

  // 4. Defense-in-depth: flag-only item (corkscrew_equipped without
  // inventory_slots entry) still renders alongside a picked-up world item.
  comic2::RuntimeState merged = comic2::make_default_runtime_state();
  merged.bezel_frame = make_bezel();
  merged.player.corkscrew_equipped = true;
  merged.inventory_slots[0] = 71;
  comic2::EgaPlanarSurface hud4(320U, 200U);
  hud4.clear(0x00U);
  comic2::hud_render_overlay(hud4, merged);
  expect(region_has_nonzero_pixel(hud4, 8U, 0xB1U, 16U, 16U) &&
             region_has_nonzero_pixel(hud4, 24U, 0xB1U, 16U, 16U) &&
             read_slot_bytes(hud4, 0U) != read_slot_bytes(hud4, 1U),
         "HUD must merge flag-only equipment into empty slots alongside world "
         "inventory items");
}

void test_drop_preserves_flags_orders_world_update_and_consumes_fire() {
  // 1. Dropping Jumping Boots (#73) and Green Base Key (#38) preserves flags.
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 1U;
  state.current_room = 0U;
  state.player.x = 128;
  state.player.y = 96;
  state.world_items[73].level = comic2::kCollectibleLevelCollected;
  state.world_items[73].sprite_offset = 0xB094U;
  state.player.boots_equipped = true;
  state.player.jump_counter_max = 6U;
  state.inventory_slots[0] = 73;

  state.world_items[38].level = comic2::kCollectibleLevelCollected;
  state.player.key_mask = 0x0001U;
  state.player.key_count = 1U;
  state.inventory_slots[1] = 38;

  state.ui.inventory_bar_active = true;
  state.ui.inventory_cursor = 0U;
  state.input.fire_pressed = true;
  comic2::step_inventory_bar(state);
  expect(!state.ui.inventory_bar_active && !state.input.fire_pressed &&
             state.inventory_slots[0] == -1 && state.player.boots_equipped &&
             state.player.jump_counter_max == 6U,
         "dropping Jumping Boots must not clear boots flag or jump_max");

  state.ui.inventory_bar_active = true;
  state.ui.inventory_cursor = 1U;
  state.input.fire_pressed = true;
  comic2::step_inventory_bar(state);
  expect(!state.ui.inventory_bar_active && !state.input.fire_pressed &&
             state.inventory_slots[1] == -1 &&
             (state.player.key_mask & 0x0001U) != 0U &&
             state.player.key_count == 1U,
         "dropping Green Base Key must not clear key_mask or key_count");

  // 2. Empty slot drop closes bar and clears fire_pressed.
  state.ui.inventory_bar_active = true;
  state.ui.inventory_cursor = 2U;
  state.input.fire_pressed = true;
  comic2::step_inventory_bar(state);
  expect(!state.ui.inventory_bar_active && !state.input.fire_pressed,
         "dropping empty slot must close bar and consume fire_pressed");

  // 3. Room-full cap (50 active room_items) still updates world_items record
  // before returning, leaves inventory slot intact, closes bar, clears fire.
  comic2::RuntimeState full = comic2::make_default_runtime_state();
  full.current_level = 3U;
  full.current_room = 2U;
  full.player.x = 64;
  full.player.y = 80;
  full.room_items.resize(comic2::kMaxRoomCollectibles);
  for (std::size_t i = 0; i < comic2::kMaxRoomCollectibles; ++i) {
    full.room_items[i].x = static_cast<std::int16_t>(i * 8);
    full.room_items[i].y = 16;
  }
  full.inventory_slots[0] = 110;
  full.world_items[110].level = comic2::kCollectibleLevelCollected;
  full.ui.inventory_bar_active = true;
  full.ui.inventory_cursor = 0U;
  full.input.fire_pressed = true;
  full.audio.pending_events.clear();
  comic2::step_inventory_bar(full);
  expect(full.world_items[110].level == 3U &&
             full.world_items[110].room == 2U &&
             full.world_items[110].x == 64 && full.world_items[110].y == 96,
         "room-full drop must still update world_items before capacity check");
  expect(full.inventory_slots[0] == 110 && !full.ui.inventory_bar_active &&
             !full.input.fire_pressed && full.dropped_item_timer == 0U &&
             full.audio.pending_events.empty(),
         "room-full drop must keep inventory slot, close bar, clear fire, and "
         "skip cooldown/SFX");
}

void test_broken_lantern_record73_does_not_grant_lantern() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.camera_x = 0;
  state.camera_y = 0;
  state.player.x = 80;
  state.player.y = 96;
  // Record 73 still has Broken Lantern sprite 0xA142.
  state.world_items[73].flags = 0x0580U;
  state.world_items[73].sprite_offset = 0xA142U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 80, .y = 96, .record_index = 73U, .sprite_offset = 0xA142U}};
  comic2::update_room_collectibles(state);
  expect(!state.player.lantern_equipped &&
             !state.progression.lantern_acquired &&
             !state.player.boots_equipped,
         "Broken Lantern #73 (0xA142) must not grant lantern or boots");

  // Real Lantern (#171, 0xA1E8) grants lantern equipment.
  state.world_items[171].flags = 0x0580U;
  state.world_items[171].sprite_offset = 0xA1E8U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 80, .y = 96, .record_index = 171U, .sprite_offset = 0xA1E8U}};
  comic2::update_room_collectibles(state);
  expect(state.player.lantern_equipped && state.progression.lantern_acquired &&
             !state.player.boots_equipped,
         "Lantern #171 (0xA1E8) must grant lantern equipment");

  // Transformed #73 (0xB094) grants boots without touching lantern.
  state.player.lantern_equipped = false;
  state.progression.lantern_acquired = false;
  state.world_items[73].level = 2U;
  state.world_items[73].sprite_offset = 0xB094U;
  state.world_items[73].flags = 0x0080U;
  state.room_items = {comic2::ActiveRoomCollectible{
      .x = 80, .y = 96, .record_index = 73U, .sprite_offset = 0xB094U}};
  comic2::update_room_collectibles(state);
  expect(state.player.boots_equipped && state.player.jump_counter_max == 6U &&
             !state.player.lantern_equipped &&
             !state.progression.lantern_acquired,
         "Jumping Boots #73 (0xB094) must grant boots without lantern");
}

void test_stage14_crystal_shatter_effects_signed_guard_and_victory() {
  // 1. Negative signed story_script_progress (0xFF, 0x80) and <5 must NOT
  // shatter crystals.
  for (std::uint8_t prog : {std::uint8_t{0x00U}, std::uint8_t{0x04U},
                            std::uint8_t{0x80U}, std::uint8_t{0xFFU}}) {
    comic2::RuntimeState s = comic2::make_default_runtime_state();
    s.story_script_progress = prog;
    expect(!comic2::is_crystal_shatter_unlocked(s),
           "crystal shatter must require signed story_script_progress >= 5");
    s.room_items = {comic2::ActiveRoomCollectible{
        .x = 96, .y = 112, .record_index = 148U, .sprite_offset = 0xAFEEU}};
    comic2::try_transform_room_collectible(s, 96, 112);
    expect(s.world_items[148].level != comic2::kCollectibleLevelDestroyed &&
               s.player.pickaxe_crystal_count == 0U,
           "crystal must not shatter when signed progress < 5");
  }

  // 2. Room-item shatter path at story_script_progress == 5.
  comic2::RuntimeState s = comic2::make_default_runtime_state();
  s.story_script_progress = 5U;
  s.player.pickaxe_action_active = true;
  s.player.action_lock_ticks = 1U;
  s.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::Pickaxe);
  s.room_items = {comic2::ActiveRoomCollectible{
      .x = 96, .y = 112, .record_index = 148U, .sprite_offset = 0xAFEEU}};
  s.audio.pending_events.clear();
  expect(comic2::try_transform_room_collectible(s, 96, 112),
         "shattering room crystal must match");
  expect(
      s.world_items[148].level == comic2::kCollectibleLevelDestroyed &&
          s.room_items[0].x == -1 && s.crystal_shatter_effect.active &&
          s.crystal_shatter_effect.x == 96 &&
          s.crystal_shatter_effect.y == 96 &&
          s.crystal_shatter_effect.frame == 0U &&
          s.screen_shake_ticks == 0x14U && !s.player.pickaxe_action_active &&
          s.player.animation_state ==
              static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle) &&
          s.player.pickaxe_crystal_count == 1U &&
          has_audio_event(s, comic2::AudioEvent::CrystalShatter) &&
          !has_audio_event(s, comic2::AudioEvent::EnemyDefeat),
      "room crystal shatter must match DOS 3591..35DB state/FX/audio");

  // Advance 7 ticks -> shatter FX ends while screen_shake_ticks stays 0x14
  // until after the blocking 7-frame shatter loop finishes; advance 20 more ->
  // shake reaches 0.
  for (int i = 0; i < 6; ++i) {
    comic2::step_crystal_shatter_and_screen_shake(s);
    expect(s.crystal_shatter_effect.active && s.screen_shake_ticks == 0x14U,
           "shatter FX must remain active for 7 frames before shake ticks");
  }
  comic2::step_crystal_shatter_and_screen_shake(s);
  expect(!s.crystal_shatter_effect.active && s.screen_shake_ticks == 0x14U,
         "shatter FX must deactivate on frame 7 without pre-consuming shake");
  for (int i = 0; i < 20; ++i) {
    comic2::step_crystal_shatter_and_screen_shake(s);
  }
  expect(s.screen_shake_ticks == 0U,
         "screen_shake_ticks must count down 0x14 ticks after shatter ends");

  // 2b. Dispatcher blocking check: trigger crystal shatter inside run_tick and
  // verify frame 0 is preserved on the trigger tick, gameplay stays frozen for
  // frames 1..6, and resumes after tick 7.
  {
    comic2::RuntimeState d = comic2::make_default_runtime_state();
    d.story_script_progress = 5U;
    d.current_level = 14U;
    d.current_room = 0U;
    d.player.x = 80;
    d.player.y = 96;
    d.player.facing_right = true;
    d.player.is_physics_active = true;
    d.room_items = {comic2::ActiveRoomCollectible{
        .x = 96, .y = 112, .record_index = 148U, .sprite_offset = 0xAFEEU}};
    d.room_grid.tile_w = 16U;
    d.room_grid.tile_h = 12U;
    d.room_grid.row_pointers = {0,  16,  32,  48,  64,  80,
                                96, 112, 128, 144, 160, 176};
    d.room_grid.tile_data.assign(16U * 12U, 0x50U);
    for (std::uint16_t c = 0; c < 16U; ++c) {
      comic2::set_tile_at_coords(d.room_grid, c, 8U, 0x05U);
    }
    comic2::GameDispatcher disp;
    bool triggered = false;
    disp.set_grounded_physics_hook([&triggered](comic2::RuntimeState &st) {
      if (!triggered) {
        triggered = true;
        comic2::trigger_crystal_shatter(st, 96, 112);
      }
    });
    disp.run_tick(d);
    expect(d.crystal_shatter_effect.active &&
               d.crystal_shatter_effect.frame == 0U &&
               d.screen_shake_ticks == 0x14U,
           "dispatcher must preserve shatter frame 0 on trigger tick");
    for (std::uint8_t f = 1U; f < 7U; ++f) {
      d.input.right_pressed = true;
      disp.run_tick(d);
      expect(d.crystal_shatter_effect.active &&
                 d.crystal_shatter_effect.frame == f && d.player.x == 80 &&
                 d.screen_shake_ticks == 0x14U,
             "dispatcher must block gameplay across shatter frames 1..6");
    }
    // Tick 7 deactivates shatter and lets gameplay + shake proceed.
    disp.run_tick(d);
    expect(!d.crystal_shatter_effect.active && d.screen_shake_ticks == 0x13U,
           "tick after shatter frame 6 must end shatter and start shake");
  }

  // 3. Mapped-object crystal shatter path via step_pickaxe_action_lock reaches
  // 6th crystal -> launches finale cutscene -> synchronous L0 R7 epilogue.
  s.player.pickaxe_crystal_count = 5U;
  s.player.x = 80;
  s.player.y = 96;
  s.player.x_vel = 4;
  s.player.y_vel = -3;
  s.player.active_action_mode = 3U;
  s.player.overlay_ticks = 5U;
  s.player.overlay_active = true;
  s.player.fireball_meter_counter = 20U;
  s.player.shield_meter_subbars = 12U;
  s.player.fuel = 10U;
  s.player.action_dir = 1U;
  s.player.pickaxe_action_active = true;
  s.player.action_lock_ticks = 2U;
  s.projectiles.push_back(
      comic2::ProjectileState{.x = 16, .y = 16, .active = true});
  s.transient_tile_effects[0].type = 1U;
  s.room_items.clear();
  s.mapped_objects.push_back(comic2::MappedObject12{
      .room_x = 0U,
      .room_y = 0U,
      .descriptor_ptr = 0xAFEEU,
      .state_flags = 0U,
      .world_x = 96U,
      .world_y = 112U,
  });
  s.audio.pending_events.clear();
  comic2::step_pickaxe_action_lock(s);
  expect(s.mapped_objects[0].room_x == comic2::kCollectibleLevelDestroyed &&
             (s.mapped_objects[0].state_flags &
              comic2::kCollectibleHiddenFlag) != 0U &&
             s.player.pickaxe_crystal_count == 6U && s.finale_cutscene.active &&
             !s.boss_victory && !s.level_complete &&
             s.crystal_shatter_effect.active &&
             has_audio_event(s, comic2::AudioEvent::CrystalShatter),
         "mapped-object 6th crystal shatter must launch DOS finale cutscene");

  // Run shatter (6 remaining steps) then first finale frame -> beam_y_offset
  // must start at 0xC0 with x_jitter == 4 (DOS 1000:40A2..40C4).
  for (int i = 0; i < 6; ++i) {
    comic2::step_finale_cutscene(s);
    expect(s.crystal_shatter_effect.active && !s.finale_cutscene.started,
           "shatter must run all 7 frames before finale frame 0");
  }
  comic2::step_finale_cutscene(s);
  expect(!s.crystal_shatter_effect.active && s.finale_cutscene.started &&
             s.finale_cutscene.phase == 0U && s.finale_cutscene.frame == 0U &&
             s.finale_cutscene.beam_y_offset == 0xC0 &&
             s.finale_cutscene.x_jitter == 4,
         "finale phase 0 frame 0 must render at beam_y_offset=0xC0 jitter=4");

  // Verify phase 1 (0x50..0x00) preserves frame parity into phase 2.
  bool saw_phase1 = false;
  bool saw_phase2 = false;
  for (int i = 0; i < 200 && s.finale_cutscene.active; ++i) {
    const std::uint16_t prev_frame = s.finale_cutscene.frame;
    const std::uint8_t prev_phase = s.finale_cutscene.phase;
    comic2::step_finale_cutscene(s);
    if (s.finale_cutscene.phase == 1U) {
      saw_phase1 = true;
    }
    if (prev_phase == 1U && s.finale_cutscene.phase == 2U) {
      saw_phase2 = true;
      expect(s.finale_cutscene.frame ==
                 static_cast<std::uint16_t>(prev_frame + 1U),
             "finale phase 1 -> 2 must preserve frame parity");
    }
  }
  expect(saw_phase1 && saw_phase2, "finale must pass through phases 1 and 2");
  expect(!s.finale_cutscene.active && s.story_script_progress == 6U &&
             !s.flags.level_transition_pending &&
             !s.pending_room_transition.has_value() && s.current_level == 0U &&
             s.current_room == 7U && s.player.x == 0xA0 && s.player.y == 0x00 &&
             s.player.active_action_mode == 0U &&
             s.player.shield_fill_countdown == 12U &&
             s.player.fireball_meter_counter == 0U &&
             s.player.shield_meter_subbars == 0U && s.player.fuel >= 25U &&
             s.player.x_vel == 0 && s.player.y_vel == 0 &&
             !s.player.is_airborne && s.player.overlay_ticks == 0U &&
             s.screen_shake_ticks == 0U && s.projectiles.empty() &&
             s.transient_tile_effects[0].type == 0U,
         "6th crystal finale must synchronously execute spr_animate_player "
         "reset into L0 R7 (0xA0, 0x00) with progress=6");
}

void test_level5_crystal_progression_gate() {
  comic2::RuntimeState s = comic2::make_default_runtime_state();
  s.story_script_progress = 4U;

  // All 6 crystal records from CS:0x10B4..0x1558.
  constexpr std::array<std::size_t, 6> kCrystals = {123U, 148U, 164U,
                                                    175U, 214U, 222U};
  for (std::size_t i = 0; i < 5U; ++i) {
    s.world_items[kCrystals[i]].level = comic2::kCollectibleLevelCollected;
  }
  expect(!comic2::update_level5_crystal_progression(s, 5U) &&
             s.story_script_progress == 4U,
         "5/6 crystals must not advance story_script_progress to 5");

  // 6th crystal placed in Level 5 (level == 5U) passes
  // check_word_is_ffff_or_0005.
  s.world_items[kCrystals[5]].level = 5U;
  expect(!comic2::update_level5_crystal_progression(s, 4U) &&
             s.story_script_progress == 4U,
         "entering non-Level-5 must not advance story_script_progress");
  expect(comic2::update_level5_crystal_progression(s, 5U) &&
             s.story_script_progress == 5U,
         "entering Level 5 with 6/6 crystals must set story_script_progress=5");

  // Progress 6 must never downgrade back to 5.
  s.story_script_progress = 6U;
  expect(!comic2::update_level5_crystal_progression(s, 5U) &&
             s.story_script_progress == 6U,
         "story_script_progress=6 must not downgrade on Level 5 entry");

  // Intra-level Level 5 room transition must NOT invoke
  // update_level5_crystal_progression (DOS 1000:1B8D..1B93: [0x6FA] != AX).
  {
    comic2::RuntimeState intra = comic2::make_default_runtime_state();
    intra.story_script_progress = 4U;
    for (std::size_t idx : kCrystals) {
      intra.world_items[idx].level = comic2::kCollectibleLevelCollected;
    }
    intra.current_level = 5U;
    intra.current_room = 0U;
    intra.pending_room_transition = comic2::PendingRoomTransition{
        .target_room = 1U,
        .target_player_x = 32,
        .target_level = std::uint16_t{5U},
    };
    intra.flags.level_transition_pending = true;
    comic2::handle_level_transition(intra);
    expect(intra.story_script_progress == 4U,
           "intra-level L5 R0 -> L5 R1 must not advance progress to 5");

    // Inter-level L4 -> L5 transition MUST advance progress to 5.
    intra.current_level = 4U;
    intra.current_room = 0U;
    intra.transition_state = comic2::RoomTransitionState{};
    intra.pending_room_transition = comic2::PendingRoomTransition{
        .target_room = 0U,
        .target_player_x = 32,
        .target_level = std::uint16_t{5U},
    };
    intra.flags.level_transition_pending = true;
    comic2::handle_level_transition(intra);
    expect(intra.story_script_progress == 5U,
           "inter-level L4 -> L5 transition must advance progress to 5");
  }

  // Verify Stage 5 Room 0 doorway #2 (CS:0x93DD) patch.
  const auto d4 = comic2::find_matching_doorway(5U, 0U, 1936, 64, 4U);
  const auto d5 = comic2::find_matching_doorway(5U, 0U, 1936, 64, 5U);
  expect(d4.has_value() && d4->target_level == 0U,
         "L5 R0 door #2 must target Level 0 when progress < 5");
  expect(d5.has_value() && d5->target_level == 0xFFFFU,
         "L5 R0 door #2 must patch to 0xFFFF when progress >= 5");
}

void test_immediate_reveal_on_tile_effect_allocation() {
  comic2::RuntimeState s = comic2::make_default_runtime_state();
  s.tile_ceiling_threshold = 10U;
  s.has_loaded_tile_thresholds = true;
  s.room_items = {comic2::ActiveRoomCollectible{
      .x = 64,
      .y = 48,
      .record_index = comic2::kCollectibleHiddenFlag,
      .sprite_offset = 0xA09CU,
  }};

  // Below/equal threshold does NOT reveal.
  expect(comic2::allocate_transient_tile_effect(s, 1U, 10U, 64, 48),
         "allocating effect <= threshold should succeed");
  expect((s.room_items[0].record_index & comic2::kCollectibleHiddenFlag) != 0U,
         "replacement <= wall_threshold must not reveal hidden item");

  // Above threshold reveals IMMEDIATELY on frame 0.
  s.transient_tile_effects = {};
  expect(comic2::allocate_transient_tile_effect(s, 1U, 11U, 64, 48),
         "allocating effect > threshold should succeed");
  expect((s.room_items[0].record_index & comic2::kCollectibleHiddenFlag) == 0U,
         "replacement > wall_threshold must reveal immediately at allocation");

  // Full effect slots do NOT reveal.
  s.room_items[0].record_index |= comic2::kCollectibleHiddenFlag;
  for (auto &slot : s.transient_tile_effects) {
    slot.type = 2U;
    slot.x = 999;
    slot.y = 999;
  }
  expect(!comic2::allocate_transient_tile_effect(s, 1U, 11U, 64, 48),
         "full transient effect table must refuse allocation");
  expect((s.room_items[0].record_index & comic2::kCollectibleHiddenFlag) != 0U,
         "failed allocation must not reveal hidden item");
}

void test_pickup_camera_bounds_cull() {
  struct BoundaryCase {
    std::int16_t item_x;
    std::int16_t item_y;
    bool should_collect;
  };
  constexpr std::int32_t kCamX = 100;
  constexpr std::int32_t kCamY = 80;
  const std::vector<BoundaryCase> cases = {
      {99, 100, false},  // cam_x - 1
      {100, 100, true},  // cam_x
      {292, 100, true},  // cam_x + 0xC0
      {293, 100, false}, // cam_x + 0xC0 + 1
      {150, 64, false},  // cam_y - 0x10
      {150, 65, true},   // cam_y - 0x0F
      {150, 239, true},  // cam_y + 0x9F
      {150, 240, false}, // cam_y + 0x9F + 1
  };
  for (const auto &c : cases) {
    comic2::RuntimeState s = comic2::make_default_runtime_state();
    s.camera_x = kCamX;
    s.camera_y = kCamY;
    s.player.x = c.item_x;
    s.player.y = c.item_y;
    s.world_items[0].flags = 0x0004U; // Small Gem
    s.room_items = {comic2::ActiveRoomCollectible{.x = c.item_x,
                                                  .y = c.item_y,
                                                  .record_index = 0U,
                                                  .sprite_offset = 0x9C12U}};
    comic2::update_room_collectibles(s);
    const bool collected = (s.room_items[0].x == -1);
    expect(collected == c.should_collect,
           "pickup camera window cull must match DOS 4384..43B5");
  }
}

void test_inventory_bar_dos_open_and_exit_gating() {
  // 1. dropped_item_timer != 0 rejects WITHOUT consuming input.
  comic2::RuntimeState s = comic2::make_default_runtime_state();
  s.dropped_item_timer = 5U;
  s.input.inventory_pressed = true;
  s.input.last_dos_scancode = 0x47U;
  expect(!comic2::try_open_inventory_bar(s) && !s.ui.inventory_bar_active &&
             s.input.inventory_pressed && s.input.last_dos_scancode == 0x47U,
         "dropped_item_timer != 0 must not open bar or consume scancode");

  // 2. is_airborne (DS:0x0897) rejects AFTER consuming input.
  s.dropped_item_timer = 0U;
  s.player.is_airborne = true;
  expect(!comic2::try_open_inventory_bar(s) && !s.ui.inventory_bar_active &&
             !s.input.inventory_pressed && s.input.last_dos_scancode == 0U,
         "is_airborne must consume inventory input and block opening");

  // 3. Swimming/hover/modal do NOT block opening when timer==0 & !airborne.
  s.player.is_airborne = false;
  s.player.is_swimming = true;
  s.player.is_hover_active = true;
  s.ui.modal_active = true;
  s.input.last_dos_scancode = 0x47U;
  expect(comic2::try_open_inventory_bar(s) && s.ui.inventory_bar_active &&
             s.input.last_dos_scancode == 0U,
         "swimming/hover/modal must not block inventory bar open");

  // 4. ESC does NOT close selector bar; bound inventory scancode (0x47) does.
  s.input.last_dos_scancode = 0x01U;
  comic2::step_inventory_bar(s);
  expect(s.ui.inventory_bar_active,
         "ESC must not exit DOS inventory selector bar");

  s.input.last_dos_scancode = 0x47U;
  comic2::step_inventory_bar(s);
  expect(!s.ui.inventory_bar_active && s.input.last_dos_scancode == 0U,
         "bound inventory scancode 0x47 must exit selector bar");
}

} // namespace

void run_collectibles_tests() {
  test_all_250_items_match_reference_game000();
  test_pickup_handlers_0_through_9();
  test_inventory_item_pickup_full_and_special_hooks();
  test_hidden_item_reveal_on_tile_break();
  test_boss_defeat_unhides_negative_y_crystal();
  test_wand_transforms_room_collectibles();
  test_inventory_bar_drop_cooldown_and_clock_event();
  test_collectibles_render_in_viewport_and_hud_and_live_loop();
  test_legacy_all_zero_savegame_restores_world_collectibles();
  test_pickaxe_breaks_l0_r0_base_door_chest_and_reveals_shield();
  test_cheat_granted_key_persists_in_hud_when_picking_up_and_dropping_world_shield();
  test_drop_preserves_flags_orders_world_update_and_consumes_fire();
  test_broken_lantern_record73_does_not_grant_lantern();
  test_stage14_crystal_shatter_effects_signed_guard_and_victory();
  test_level5_crystal_progression_gate();
  test_immediate_reveal_on_tile_effect_allocation();
  test_pickup_camera_bounds_cull();
  test_inventory_bar_dos_open_and_exit_gating();
}
