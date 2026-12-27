#include "comic2/collectibles.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "collectibles_data.hpp"
#include "comic2/audio.hpp"
#include "comic2/game_state.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/tile_collision.hpp"

namespace comic2 {
namespace {

struct DecodedItemSpriteEntry {
  std::uint16_t sprite_offset = 0;
  MaskedSpriteRecord sprite{};
};

struct PickaxeTransformRule {
  std::uint16_t src_desc;
  std::uint16_t dst_desc;
  std::uint16_t dst_flags;
};

// Authentic 11-entry Wand/Pickaxe transformation table from unpacked.exe
// (DS:0x0946..0x0987, used at 1000:3519).
constexpr std::array<PickaxeTransformRule, 11> kPickaxeTransformTable = {{
    {0x9D5EU, 0xA28EU, 0x0009U}, // Large Gem -> Shield
    {0x9CB8U, 0x9C12U, 0x0004U}, // Medium Gem -> Small Gem
    {0xA142U, 0xB094U, 0x0080U}, // Broken Lantern -> Jumping Boots
    {0xADFCU, 0xAFEEU, 0x0080U}, // Crystal Ball -> Power Crystal
    {0xAEA2U, 0x9D5EU, 0x0006U}, // Necklace -> Large Gem
    {0xAF48U, 0x9D5EU, 0x0006U}, // Mirror -> Large Gem
    {0xB286U, 0xB1E0U, 0x0080U}, // Snowman Head -> Key Card
    {0xA1E8U, 0x9CB8U, 0x0005U}, // Lantern -> Medium Gem
    {0xAA18U, 0x9E04U, 0x0007U}, // Tuning Fork -> Extra Life
    {0xB5C4U, 0xB66AU, 0x0080U}, // Vial -> Red Crystal Chamber Key
    {0xB85CU, 0xAFEEU, 0x0080U}, // Trophy -> Power Crystal
}};

struct KeyRecordBinding {
  std::size_t rec_idx;
  std::uint16_t required_sprite_offset;
  std::uint8_t key_bit;
};

// Authentic 11 key record bindings from DS:0x0253..0x028B.
constexpr std::array<KeyRecordBinding, 11> kKeyRecordBindings = {{
    {38U, 0xA64EU, 0U},   // Green Base Key
    {91U, 0xAB64U, 1U},   // Blue Mines Key
    {93U, 0xACB0U, 2U},   // Green Skull Key
    {100U, 0xAC0AU, 3U},  // Yellow Temple Key
    {111U, 0xAD56U, 4U},  // Red Castle Key
    {157U, 0xB1E0U, 5U},  // Key Card (transformed from 0xB286)
    {163U, 0xB32CU, 6U},  // White Snow Key
    {191U, 0xB478U, 7U},  // Yellow Time Machine Key
    {210U, 0xB66AU, 8U},  // Red Crystal Chamber Key (transformed from 0xB5C4)
    {207U, 0xB51EU, 9U},  // Teddy Bear
    {221U, 0xB902U, 10U}, // Blue Team Key
}};

constexpr std::uint16_t kSpritePowerCrystal = 0xAFEEU;
constexpr std::uint16_t kSpriteClock = 0xB3D2U;
constexpr std::uint16_t kSpriteInfiniteFuelPack = 0xB710U;
constexpr std::uint16_t kSpriteBrokenLantern = 0xA142U;
constexpr std::uint16_t kSpriteJumpingBoots = 0xB094U;
constexpr std::uint16_t kSpriteLantern = 0xA1E8U;

constexpr std::uint8_t kDosScancodeEsc = 0x01U;

const std::vector<DecodedItemSpriteEntry> &decoded_item_sprite_table() {
  static const std::vector<DecodedItemSpriteEntry> kTable = []() {
    std::vector<DecodedItemSpriteEntry> table;
    table.reserve(detail::kAuthenticItemSpriteRecords.size());
    for (const auto &raw_rec : detail::kAuthenticItemSpriteRecords) {
      auto decoded = decode_masked_sprite_sheet(
          std::span<const std::uint8_t>(raw_rec.raw_bytes));
      if (decoded.has_value() && !decoded->empty()) {
        table.push_back(DecodedItemSpriteEntry{
            .sprite_offset = raw_rec.sprite_offset,
            .sprite = std::move((*decoded)[0]),
        });
      }
    }
    std::sort(
        table.begin(), table.end(),
        [](const DecodedItemSpriteEntry &a, const DecodedItemSpriteEntry &b) {
          return a.sprite_offset < b.sprite_offset;
        });
    return table;
  }();
  return kTable;
}

std::uint8_t popcount_u16(std::uint16_t mask) noexcept {
  std::uint8_t count = 0U;
  for (std::uint16_t bits = mask; bits != 0U;
       bits = static_cast<std::uint16_t>(bits & (bits - 1U))) {
    ++count;
  }
  return count;
}

void sync_world_item_to_raw_save_bytes(RuntimeState &state,
                                       std::size_t rec_idx) {
  constexpr std::size_t kRawTableBytes = kCollectibleItemCount * 12U;
  if (rec_idx >= kCollectibleItemCount ||
      state.savegame_mapped_objects_raw.size() < kRawTableBytes) {
    return;
  }
  const bool raw_all_zero =
      std::all_of(state.savegame_mapped_objects_raw.begin(),
                  state.savegame_mapped_objects_raw.begin() + kRawTableBytes,
                  [](std::uint8_t b) { return b == 0U; });
  if (raw_all_zero) {
    // First mutation on a legacy all-zero savegame: hydrate the full
    // 250-item table so subsequent saves persist valid item state.
    std::memcpy(state.savegame_mapped_objects_raw.data(),
                state.world_items.data(), kRawTableBytes);
    return;
  }
  std::memcpy(state.savegame_mapped_objects_raw.data() + rec_idx * 12U,
              &state.world_items[rec_idx], 12U);
}

void add_score_points(PlayerState &player, std::uint32_t delta) noexcept {
  const std::uint32_t combined =
      static_cast<std::uint32_t>(player.score) + delta;
  player.score = static_cast<std::uint16_t>(combined & 0xFFFFU);
  if (combined > 0xFFFFU) {
    player.score_high = static_cast<std::uint16_t>(
        player.score_high + static_cast<std::uint16_t>(combined >> 16U));
  }
}

void award_extra_life(RuntimeState &state) {
  // 1000:45A6..45D5: play DS:0x9904 (ExtraLife), increment BCD lives max 99.
  queue_audio_event(state, AudioEvent::ExtraLife);
  if (state.player.lives < 99U) {
    ++state.player.lives;
  }
}

void add_gems_and_wrap(RuntimeState &state, std::uint8_t delta) {
  // 1000:469F..46E5: add gems; every 100 wraps and awards an extra life.
  std::uint16_t total = static_cast<std::uint16_t>(state.player.gems) + delta;
  while (total >= 100U) {
    total = static_cast<std::uint16_t>(total - 100U);
    award_extra_life(state);
  }
  state.player.gems = static_cast<std::uint8_t>(total);
}

void open_clock_modal(RuntimeState &state, const char *text,
                      std::vector<std::string> lines, std::uint8_t width_cells,
                      std::uint8_t height_cells) {
  state.ui.modal_active = true;
  state.ui.npc_dialog_active = true;
  state.ui.modal_confirmed = false;
  state.input.last_dos_scancode = 0U;
  state.ui.modal_prompt = text;
  state.ui.modal_lines = std::move(lines);
  state.ui.modal_width_cells = width_cells;
  state.ui.modal_height_cells = height_cells;
  state.ui.modal_game_over = false;
  state.ui.level_complete_modal = false;
  state.ui.room_event_modal_active = false;
}

void apply_world_item_flag_effect(RuntimeState &state, std::size_t rec_idx,
                                  bool held) {
  if (rec_idx >= kCollectibleItemCount) {
    return;
  }
  const std::uint16_t sprite_offset = state.world_items[rec_idx].sprite_offset;

  // Update only the flag(s) bound to rec_idx so cheat-granted flags on other
  // items are never clobbered.
  if (rec_idx == 73U) {
    if (sprite_offset == kSpriteJumpingBoots) {
      state.player.boots_equipped = held;
      state.player.jump_counter_max = held ? 6U : 5U;
      if (held) {
        state.progression.boots_acquired = true;
      }
    } else if (sprite_offset == kSpriteBrokenLantern) {
      state.player.lantern_equipped = held;
      if (held) {
        state.progression.lantern_acquired = true;
      }
    }
    return;
  }

  if (rec_idx == 171U) {
    if (sprite_offset == kSpriteLantern) {
      state.player.lantern_equipped = held;
      if (held) {
        state.progression.lantern_acquired = true;
      }
    }
    return;
  }

  if (rec_idx == 110U) {
    state.player.corkscrew_equipped = held;
    if (held) {
      state.progression.corkscrew_acquired = true;
    }
    return;
  }

  if (rec_idx == 161U) {
    state.player.pinwheel_equipped = held;
    return;
  }

  if (rec_idx == 168U) {
    state.player.ice_cleats_equipped = held;
    return;
  }

  if (rec_idx == 211U) {
    state.player.jetpack_infinite_fuel = held;
    return;
  }

  const auto binding_it =
      std::find_if(kKeyRecordBindings.begin(), kKeyRecordBindings.end(),
                   [rec_idx, sprite_offset](const KeyRecordBinding &binding) {
                     return binding.rec_idx == rec_idx &&
                            binding.required_sprite_offset == sprite_offset;
                   });
  if (binding_it != kKeyRecordBindings.end()) {
    const std::uint16_t bit =
        static_cast<std::uint16_t>(1U << binding_it->key_bit);
    if (held) {
      state.player.key_mask =
          static_cast<std::uint16_t>(state.player.key_mask | bit);
      const std::uint8_t pop = popcount_u16(state.player.key_mask);
      state.player.key_count = std::max(state.player.key_count, pop);
    } else {
      state.player.key_mask =
          static_cast<std::uint16_t>(state.player.key_mask & ~bit);
      state.player.key_count = popcount_u16(state.player.key_mask);
    }
    state.progression.keys_collected = state.player.key_count;
    return;
  }
}

bool execute_pickup_handler(RuntimeState &state, std::uint16_t handler_id) {
  // Jump table CS:0x4367 (1000:459B..46E5). Returns true when carry flag is
  // set (item overflows into the 13-slot bottom inventory bar).
  switch (handler_id) {
  case 0x00U: // 1000:4655: no-op
    return false;
  case 0x01U: // 1000:4657: Jetpack
    state.player.jetpack_equipped = true;
    add_score_points(state.player, 80U);
    return false;
  case 0x02U: // 1000:467B: Wand
    state.player.wand_equipped = true;
    state.progression.wand_acquired = true;
    add_score_points(state.player, 80U);
    return false;
  case 0x03U: // 1000:462F: Blastola Cola (cap 6 in DOS)
    if (state.player.firepower < 6U) {
      ++state.player.firepower;
    }
    add_score_points(state.player, 10U);
    return false;
  case 0x04U: // 1000:469F: Small Gem (+1)
    add_gems_and_wrap(state, 1U);
    return false;
  case 0x05U: // 1000:46A8: Medium Gem (+5)
    add_gems_and_wrap(state, 5U);
    return false;
  case 0x06U: // 1000:46B2: Large Gem (+10, +10 score)
    add_score_points(state.player, 10U);
    add_gems_and_wrap(state, 10U);
    return false;
  case 0x07U: // 1000:459B: Extra Life (+50 score)
    award_extra_life(state);
    add_score_points(state.player, 50U);
    return false;
  case 0x08U: // 1000:45D6: Fuel Pack (+25, max 99; carry if already full)
    if (state.player.fuel >= 99U) {
      return true;
    }
    state.player.fuel = static_cast<std::uint8_t>(std::min<std::uint16_t>(
        static_cast<std::uint16_t>(state.player.fuel) + 25U, 99U));
    if (state.player.active_action_mode == kActionModeJetpack) {
      state.player.is_hover_active = true;
    }
    return false;
  case 0x09U: // 1000:4615: Shield Refill (carry if already full)
    if (static_cast<std::uint16_t>(state.player.shield_meter_subbars) +
            static_cast<std::uint16_t>(state.player.shield_fill_countdown) >=
        12U) {
      return true;
    }
    state.player.shield_fill_countdown = 12U;
    add_score_points(state.player, 10U);
    return false;
  default:
    return false;
  }
}

void drop_inventory_slot(RuntimeState &state, std::size_t cursor) {
  // 1000:4783..486F: drop item at inventory_slots[cursor] below player feet.
  if (cursor >= kInventorySlotCount) {
    return;
  }
  const std::int16_t rec_idx_signed = state.inventory_slots[cursor];
  if (rec_idx_signed < 0 ||
      static_cast<std::size_t>(rec_idx_signed) >= kCollectibleItemCount) {
    state.ui.inventory_bar_active = false;
    return;
  }
  const std::size_t rec_idx = static_cast<std::size_t>(rec_idx_signed);

  // Find a reusable slot (x == -1) or append up to 50 entries
  // (1000:47FB..4819).
  std::size_t slot_idx = state.room_items.size();
  for (std::size_t i = 0; i < state.room_items.size(); ++i) {
    if (state.room_items[i].x < 0) {
      slot_idx = i;
      break;
    }
  }
  if (slot_idx == state.room_items.size()) {
    if (state.room_items.size() >= kMaxRoomCollectibles) {
      return;
    }
    state.room_items.push_back(ActiveRoomCollectible{});
  }

  auto &rec = state.world_items[rec_idx];
  // 1000:479A..47DA: Clock placed at Level 11 Room 7 (0x250, 0x50).
  if (rec.sprite_offset == kSpriteClock && state.current_level == 11U &&
      state.current_room == 7U && state.player.x == 0x250 &&
      state.player.y == 0x50) {
    state.clock_placed = true;
    queue_audio_event(state, AudioEvent::SpecialRoomItem);
    open_clock_modal(
        state, "YOU HEAR A STANGE WHIRLING NOISE AS YOU SET THE CLOCK DOWN.",
        {"YOU HEAR A STANGE", "WHIRLING NOISE AS", "YOU SET THE CLOCK",
         "DOWN."},
        20U, 6U);
  }

  const std::int16_t drop_x = state.player.x;
  const std::int16_t drop_y = static_cast<std::int16_t>(state.player.y + 16);
  rec.level = state.current_level;
  rec.room = state.current_room;
  rec.x = drop_x;
  rec.y = drop_y;

  auto &active = state.room_items[slot_idx];
  active.x = -1; // Hidden until 20-tick cooldown ends (blinks every other tick)
  active.y = drop_y;
  active.record_index = static_cast<std::uint16_t>(rec_idx);
  active.sprite_offset = rec.sprite_offset;

  state.inventory_slots[cursor] = -1;
  state.dropped_item_timer = kDroppedItemCooldownTicks;
  state.dropped_item_x = drop_x;
  state.dropped_item_room_slot = static_cast<std::uint16_t>(slot_idx);

  apply_world_item_flag_effect(state, rec_idx, false);
  sync_world_item_to_raw_save_bytes(state, rec_idx);

  queue_audio_event(state, AudioEvent::ItemActivate);
  state.ui.inventory_bar_active = false;
  state.input.fire_pressed = false;
}

} // namespace

const std::array<CollectibleItem12, kCollectibleItemCount> &
default_world_collectibles() noexcept {
  return detail::kAuthenticWorldCollectibles;
}

std::string_view collectible_item_name(std::uint16_t sprite_offset) noexcept {
  switch (sprite_offset) {
  case 0x9C12U:
    return "Small Gem (+1)";
  case 0x9CB8U:
    return "Medium Gem (+5)";
  case 0x9D5EU:
    return "Large Gem (+10)";
  case 0x9E04U:
    return "Extra Life";
  case 0x9EAAU:
    return "Pickaxe";
  case 0x9F50U:
    return "Jetpack";
  case 0x9FF6U:
    return "Wand";
  case 0xA09CU:
    return "Blastola Cola";
  case 0xA142U:
    return "Broken Lantern";
  case 0xA1E8U:
    return "Lantern";
  case 0xA28EU:
    return "Shield";
  case 0xA334U:
    return "Inventory Selector Box";
  case 0xA502U:
    return "Corkscrew";
  case 0xA5A8U:
    return "Pinwheel";
  case 0xA64EU:
    return "Green Base Key";
  case 0xA8CCU:
    return "Hammer";
  case 0xA972U:
    return "Screwdriver";
  case 0xAA18U:
    return "Tuning Fork";
  case 0xAABEU:
    return "Fuel Pack";
  case 0xAB64U:
    return "Blue Mines Key";
  case 0xAC0AU:
    return "Yellow Temple Key";
  case 0xACB0U:
    return "Green Skull Key";
  case 0xAD56U:
    return "Red Castle Key";
  case 0xADFCU:
    return "Crystal Ball";
  case 0xAEA2U:
    return "Necklace";
  case 0xAF48U:
    return "Mirror";
  case 0xAFEEU:
    return "Power Crystal";
  case 0xB094U:
    return "Jumping Boots";
  case 0xB13AU:
    return "Snow Boots";
  case 0xB1E0U:
    return "Key Card";
  case 0xB286U:
    return "Snowman Head";
  case 0xB32CU:
    return "White Snow Key";
  case 0xB3D2U:
    return "Clock";
  case 0xB478U:
    return "Yellow Time Machine Key";
  case 0xB51EU:
    return "Teddy Bear";
  case 0xB5C4U:
    return "Vial";
  case 0xB66AU:
    return "Red Crystal Chamber Key";
  case 0xB710U:
    return "Infinite Fuel Pack";
  case 0xB7B6U:
    return "Prohibited";
  case 0xB85CU:
    return "Trophy";
  case 0xB902U:
    return "Blue Team Key";
  default:
    return "";
  }
}

const MaskedSpriteRecord *
find_collectible_item_sprite(std::uint16_t sprite_offset) {
  const auto &table = decoded_item_sprite_table();
  const auto it = std::lower_bound(
      table.begin(), table.end(), sprite_offset,
      [](const DecodedItemSpriteEntry &entry, std::uint16_t key) {
        return entry.sprite_offset < key;
      });
  if (it != table.end() && it->sprite_offset == sprite_offset) {
    return &it->sprite;
  }
  return nullptr;
}

void reset_world_collectibles(RuntimeState &state) {
  state.world_items = detail::kAuthenticWorldCollectibles;
  state.room_items.clear();
  state.inventory_slots.fill(-1);
  state.clock_placed = false;
  state.dropped_item_timer = 0U;
  state.dropped_item_x = 0;
  state.dropped_item_room_slot = 0xFFFFU;
  state.ui.inventory_bar_active = false;
  state.ui.inventory_cursor = 0U;
}

void build_room_collectibles(RuntimeState &state) {
  // 1000:1AC2..1B15 (map_spawn_room_entities item scan over CS:0x0AF0).
  state.room_items.clear();
  state.dropped_item_timer = 0U;
  state.dropped_item_x = 0;
  state.dropped_item_room_slot = 0xFFFFU;

  for (std::size_t i = 0; i < state.world_items.size() &&
                          state.room_items.size() < kMaxRoomCollectibles;
       ++i) {
    const auto &item = state.world_items[i];
    if (item.level == state.current_level && item.room == state.current_room) {
      state.room_items.push_back(ActiveRoomCollectible{
          .x = item.x,
          .y = item.y,
          .record_index = static_cast<std::uint16_t>(
              i | (item.flags & kCollectibleHiddenFlag)),
          .sprite_offset = item.sprite_offset,
      });
    }
  }

  if (state.current_level < state.stage_boss_alive.size() &&
      state.stage_boss_alive[state.current_level] == 0U) {
    unhide_boss_room_collectibles(state);
  }
}

void reveal_room_collectibles_at(RuntimeState &state, std::int16_t x,
                                 std::int16_t y) {
  // 1000:4579..459A: clear bit 15 on active room items matching (x, y).
  for (auto &item : state.room_items) {
    if (item.x == x && item.y == y) {
      item.record_index =
          static_cast<std::uint16_t>(item.record_index & 0x7FFFU);
    }
  }
}

void unhide_boss_room_collectibles(RuntimeState &state) {
  // 1000:48D4..48EC: convert negative Y boss reward items to positive Y.
  for (auto &item : state.room_items) {
    if (item.y < 0) {
      item.y = static_cast<std::int16_t>(-item.y);
    }
  }
  for (std::size_t i = 0; i < state.world_items.size(); ++i) {
    auto &rec = state.world_items[i];
    if (rec.level == state.current_level && rec.room == state.current_room &&
        rec.y < 0) {
      rec.y = static_cast<std::int16_t>(-rec.y);
      sync_world_item_to_raw_save_bytes(state, i);
    }
  }
}

void sync_collected_world_item_flags(RuntimeState &state) {
  for (std::size_t i = 0; i < state.world_items.size(); ++i) {
    if (state.world_items[i].level == kCollectibleLevelCollected) {
      apply_world_item_flag_effect(state, i, true);
    }
  }
}

bool grant_world_collectible_to_inventory(
    RuntimeState &state, std::size_t rec_idx,
    std::uint16_t override_sprite_offset) {
  if (rec_idx >= kCollectibleItemCount) {
    return false;
  }
  auto &rec = state.world_items[rec_idx];
  if (override_sprite_offset != 0U) {
    rec.sprite_offset = override_sprite_offset;
  }
  rec.level = kCollectibleLevelCollected;
  rec.flags = static_cast<std::uint16_t>(rec.flags & 0x00FFU);

  for (auto &item : state.room_items) {
    if ((item.record_index & 0x7FFFU) == rec_idx) {
      item.x = -1;
      if (override_sprite_offset != 0U) {
        item.sprite_offset = override_sprite_offset;
      }
    }
  }
  sync_world_item_to_raw_save_bytes(state, rec_idx);

  const std::int16_t slot_val = static_cast<std::int16_t>(rec_idx);
  if (std::find(state.inventory_slots.begin(), state.inventory_slots.end(),
                slot_val) != state.inventory_slots.end()) {
    return true;
  }
  const auto free_it =
      std::find(state.inventory_slots.begin(), state.inventory_slots.end(),
                static_cast<std::int16_t>(-1));
  if (free_it == state.inventory_slots.end()) {
    return false;
  }
  *free_it = slot_val;
  return true;
}

void update_room_collectibles(RuntimeState &state) {
  // 1000:437B..451B: check overlap of player against visible room_items.
  if (state.room_items.empty() || state.player.death_freeze_ticks != 0U) {
    return;
  }

  const std::int16_t pw = state.player.is_swimming ? 31 : 15;
  const std::int16_t ph = state.player.is_swimming ? 15 : 31;

  for (auto &item : state.room_items) {
    if (item.x < 0 || item.y < 0 ||
        (item.record_index & kCollectibleHiddenFlag) != 0U) {
      continue;
    }

    const bool overlaps =
        (item.x + 15 >= state.player.x) && (item.x - pw <= state.player.x) &&
        (item.y + 15 >= state.player.y) && (item.y - ph <= state.player.y);
    if (!overlaps) {
      continue;
    }

    const std::size_t rec_idx =
        static_cast<std::size_t>(item.record_index & 0x7FFFU);
    if (rec_idx >= kCollectibleItemCount) {
      continue;
    }

    queue_audio_event(state, AudioEvent::Pickup);

    auto &rec = state.world_items[rec_idx];
    const std::uint16_t handler_id =
        static_cast<std::uint16_t>(rec.flags & 0x7FFFU);
    bool go_to_inventory = (handler_id >= 0x80U);

    if (!go_to_inventory) {
      go_to_inventory = execute_pickup_handler(state, handler_id);
      if (!go_to_inventory) {
        item.x = -1;
        rec.level = kCollectibleLevelCollected;
        rec.flags = static_cast<std::uint16_t>(rec.flags & 0x7FFFU);
        sync_world_item_to_raw_save_bytes(state, rec_idx);
        continue;
      }
    }

    // Inventory item path (1000:4468..451A).
    const auto free_it =
        std::find(state.inventory_slots.begin(), state.inventory_slots.end(),
                  static_cast<std::int16_t>(-1));
    if (free_it == state.inventory_slots.end()) {
      queue_audio_event(state, AudioEvent::InventoryFull);
      continue;
    }

    item.x = -1;
    rec.level = kCollectibleLevelCollected;
    rec.flags = static_cast<std::uint16_t>(rec.flags & 0x7FFFU);
    *free_it = static_cast<std::int16_t>(rec_idx);

    if (item.sprite_offset == kSpritePowerCrystal) {
      if (!(state.current_level == 5U && state.current_room == 3U)) {
        state.player.teleport_on_land = true;
      }
    } else if (item.sprite_offset == kSpriteInfiniteFuelPack) {
      state.player.fuel = 99U;
    } else if (item.sprite_offset == kSpriteClock && state.clock_placed) {
      state.clock_placed = false;
      queue_audio_event(state, AudioEvent::SpecialEvent);
      open_clock_modal(
          state, "THE STANGE WHIRLING NOISE STOPS AS YOU PICKUP THE CLOCK.",
          {"THE STANGE WHIRLING", "NOISE STOPS AS YOU", "PICKUP THE CLOCK."},
          22U, 5U);
    }

    const std::uint16_t score_tens =
        static_cast<std::uint16_t>((rec.flags >> 8U) & 0xFFU);
    rec.flags = static_cast<std::uint16_t>(rec.flags & 0x00FFU);
    if (score_tens > 0U) {
      add_score_points(state.player,
                       static_cast<std::uint32_t>(score_tens) * 10U);
    }

    apply_world_item_flag_effect(state, rec_idx, true);
    sync_world_item_to_raw_save_bytes(state, rec_idx);
  }
}

bool try_transform_room_collectible(RuntimeState &state, std::int16_t tx,
                                    std::int16_t ty) {
  // 1000:34C6..35CF: Wand transformation / Stage 14 crystal shatter.
  for (auto &item : state.room_items) {
    if (item.x < 0 || (item.record_index & kCollectibleHiddenFlag) != 0U) {
      continue;
    }
    if (item.x != tx || item.y != ty) {
      continue;
    }

    const std::size_t rec_idx =
        static_cast<std::size_t>(item.record_index & 0x7FFFU);
    if (rec_idx >= kCollectibleItemCount) {
      return false;
    }
    auto &rec = state.world_items[rec_idx];

    if (item.sprite_offset == kSpritePowerCrystal &&
        state.story_script_progress >= 5U) {
      rec.level = kCollectibleLevelDestroyed;
      item.x = -1;
      sync_world_item_to_raw_save_bytes(state, rec_idx);
      state.player.pickaxe_action_active = false;
      state.player.animation_state =
          static_cast<std::uint8_t>(PlayerAnimationState::Idle);
      ++state.player.pickaxe_crystal_count;
      queue_audio_event(state, AudioEvent::EnemyDefeat);
      if (state.player.pickaxe_crystal_count >= 6U) {
        state.boss_victory = true;
        state.level_complete = true;
        state.ui.level_complete_modal = true;
      }
      return true;
    }

    const auto rule_it = std::find_if(
        kPickaxeTransformTable.begin(), kPickaxeTransformTable.end(),
        [&item](const PickaxeTransformRule &rule) {
          return item.sprite_offset == rule.src_desc;
        });
    if (rule_it != kPickaxeTransformTable.end()) {
      item.sprite_offset = rule_it->dst_desc;
      rec.sprite_offset = rule_it->dst_desc;
      rec.flags = rule_it->dst_flags;
      sync_world_item_to_raw_save_bytes(state, rec_idx);
      allocate_transient_tile_effect(state, /*type=*/2U, 0U, tx, ty);
      queue_audio_event(state, AudioEvent::EnemyDefeat);
    }
    return true;
  }
  return false;
}

bool try_open_inventory_bar(RuntimeState &state) {
  if (!state.input.inventory_pressed) {
    return false;
  }
  state.input.inventory_pressed = false;

  if (state.dropped_item_timer != 0U || state.player.is_airborne ||
      state.player.is_swimming || state.player.is_hover_active ||
      state.ui.modal_active) {
    return false;
  }

  state.ui.inventory_bar_active = true;
  state.input.left_pressed = false;
  state.input.right_pressed = false;
  state.input.fire_pressed = false;
  return true;
}

void step_inventory_bar(RuntimeState &state) {
  if (!state.ui.inventory_bar_active) {
    return;
  }

  if (state.input.inventory_pressed ||
      state.input.last_dos_scancode == kDosScancodeEsc) {
    state.ui.inventory_bar_active = false;
    state.input.inventory_pressed = false;
    state.input.last_dos_scancode = 0U;
    return;
  }

  if (state.input.left_pressed && state.ui.inventory_cursor > 0U) {
    --state.ui.inventory_cursor;
  }
  if (state.input.right_pressed &&
      state.ui.inventory_cursor + 1U < kInventorySlotCount) {
    ++state.ui.inventory_cursor;
  }

  if (state.input.fire_pressed) {
    drop_inventory_slot(state, state.ui.inventory_cursor);
  }
}

void step_dropped_item_cooldown(RuntimeState &state) {
  // 1000:292B..2951: count down 20-tick drop cooldown and restore item X.
  if (state.dropped_item_timer == 0U) {
    return;
  }
  --state.dropped_item_timer;
  if (state.dropped_item_timer == 0U) {
    if (state.dropped_item_room_slot < state.room_items.size()) {
      state.room_items[state.dropped_item_room_slot].x = state.dropped_item_x;
    }
    state.dropped_item_room_slot = 0xFFFFU;
  }
}

} // namespace comic2
