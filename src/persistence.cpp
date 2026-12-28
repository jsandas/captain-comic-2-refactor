#include "comic2/persistence.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

#include "comic2/collectibles.hpp"
#include "comic2/resource_loader.hpp"

namespace comic2 {
namespace {

constexpr std::array<std::uint16_t, 10> kDefaultDosConfigRecords = {
    0x021B, 0x6965, 0x023B, 0x3FAD, 0x0000,
    0x0000, 0x0000, 0x0000, 0x0000, 0x37BD,
};

// Default 127-byte savegame tail from original reference GAME.000
// (DS:0x210..0x28E)
const std::array<std::uint8_t, 127> kDefaultDosSavegameTail = {
    0x38, 0x02, 0x50, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xb8, 0x0c, 0x4e, 0xa6, 0xb8,
    0x0c, 0x4e, 0xa6, 0xa0, 0x0f, 0x0a, 0xac, 0x4c, 0x0f, 0xb0, 0xac, 0x34,
    0x0f, 0x64, 0xab, 0x34, 0x0f, 0x64, 0xab, 0x4c, 0x0f, 0xb0, 0xac, 0x24,
    0x10, 0x56, 0xad, 0x4c, 0x12, 0xe0, 0xb1, 0x94, 0x12, 0x2c, 0xb3, 0xe4,
    0x13, 0x78, 0xb4, 0xc8, 0x14, 0x6a, 0xb6, 0xa4, 0x14, 0x1e, 0xb5, 0x4c,
    0x15, 0xb6, 0xb7, 0x4c, 0x15, 0x02, 0xb9,
};

void write_u16_at(std::vector<std::uint8_t> &bytes, std::size_t offset,
                  std::uint16_t value) {
  if (offset + 2 <= bytes.size()) {
    bytes[offset] = static_cast<std::uint8_t>(value & 0xFF);
    bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
  }
}

void write_i16_at(std::vector<std::uint8_t> &bytes, std::size_t offset,
                  std::int16_t value) {
  write_u16_at(bytes, offset, static_cast<std::uint16_t>(value));
}

std::uint16_t read_u16_at(const std::vector<std::uint8_t> &bytes,
                          std::size_t offset) {
  if (offset + 2 > bytes.size()) {
    return 0;
  }
  return static_cast<std::uint16_t>(bytes[offset]) |
         (static_cast<std::uint16_t>(bytes[offset + 1]) << 8);
}

std::int16_t read_i16_at(const std::vector<std::uint8_t> &bytes,
                         std::size_t offset) {
  return static_cast<std::int16_t>(read_u16_at(bytes, offset));
}

std::uint16_t read_u16_stream(const std::vector<std::uint8_t> &bytes,
                              std::size_t &offset) {
  const auto val = read_u16_at(bytes, offset);
  offset += 2;
  return val;
}

std::uint16_t encode_unpacked_bcd_u16(std::uint8_t val) {
  const std::uint8_t clamped = std::min<std::uint8_t>(val, 99U);
  const std::uint8_t tens = static_cast<std::uint8_t>(clamped / 10U);
  const std::uint8_t ones = static_cast<std::uint8_t>(clamped % 10U);
  return static_cast<std::uint16_t>((static_cast<std::uint16_t>(tens) << 8U) |
                                    ones);
}

std::uint8_t decode_unpacked_bcd_u16(std::uint16_t bcd) {
  const std::uint16_t tens = static_cast<std::uint16_t>((bcd >> 8U) & 0xFFU);
  const std::uint16_t ones = static_cast<std::uint16_t>(bcd & 0xFFU);
  return static_cast<std::uint8_t>(
      std::min<std::uint16_t>(tens * 10U + ones, 99U));
}

} // namespace

bool save_file_bytes(const std::filesystem::path &path,
                     const std::vector<std::uint8_t> &bytes) {
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    return false;
  }
  if (!bytes.empty()) {
    out.write(reinterpret_cast<const char *>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
  }
  return out.good();
}

void keys_load_or_defaults(DosKeyBindings &keys,
                           const std::vector<std::uint8_t> &bytes) {
  if (bytes.size() >= kDosKeyBindingsSize) {
    keys.left = bytes[0];
    keys.right = bytes[1];
    keys.up = bytes[2];
    keys.down = bytes[3];
    keys.jump = bytes[4];
    keys.fire = bytes[5];
  } else {
    keys.left = 0x4B;  // Left arrow
    keys.right = 0x4D; // Right arrow
    keys.up = 0x48;    // Up arrow
    keys.down = 0x50;  // Down arrow
    keys.jump = 0x39;  // Space bar
    keys.fire = 0x52;  // 'R' / Ins / trigger
  }
}

void keys_save(const DosKeyBindings &keys, std::vector<std::uint8_t> &bytes) {
  bytes = {keys.left, keys.right, keys.up, keys.down, keys.jump, keys.fire};
}

bool keys_load_file(DosKeyBindings &keys, const std::filesystem::path &path) {
  const auto loaded = load_file_bytes(path);
  if (!loaded.has_value()) {
    keys_load_or_defaults(keys, {});
    return false;
  }
  keys_load_or_defaults(keys, *loaded);
  return true;
}

bool keys_save_file(const DosKeyBindings &keys,
                    const std::filesystem::path &path) {
  std::vector<std::uint8_t> bytes;
  keys_save(keys, bytes);
  return save_file_bytes(path, bytes);
}

void cfg_load_options_or_defaults(RuntimeState &state,
                                  const std::vector<std::uint8_t> &bytes) {
  if (bytes.empty()) {
    state.ui.music_volume = 0x04;
    state.ui.sfx_volume = 0x04;
    state.ui.display_scale = 0x01;
    state.dos_config = DosConfig{};
    state.dos_config.records = kDefaultDosConfigRecords;
    return;
  }

  if (bytes.size() >= kDosConfigSize) {
    std::size_t offset = 0;
    state.dos_config.player_count = read_u16_stream(bytes, offset);

    for (std::size_t slot = 0; slot < 5; ++slot) {
      std::string name;
      name.reserve(16);
      for (std::size_t i = 0; i < 16 && offset < bytes.size(); ++i) {
        const std::uint8_t ch = bytes[offset++];
        if (ch != 0) {
          name.push_back(static_cast<char>(ch));
        }
      }
      while (!name.empty() && name.back() == ' ') {
        name.pop_back();
      }
      state.dos_config.player_names[slot] = name;
    }

    for (std::size_t i = 0; i < 10; ++i) {
      state.dos_config.records[i] = read_u16_stream(bytes, offset);
    }

    for (std::size_t slot = 0; slot < 5; ++slot) {
      state.dos_config.player_awards[slot] = state.dos_config.records[4 + slot];
    }

    // DOS FR.CFG (DS:0x9C94..0x9CF9) stores only player names and awards;
    // records[4..5] are Slot 0 & Slot 1 medal counts, never host audio/scale.
    state.ui.music_volume = 0x04;
    state.ui.sfx_volume = 0x04;
    state.ui.display_scale = 0x01;
    return;
  }

  // Legacy/provisional format check
  std::size_t offset = 0;
  const std::uint8_t version = bytes[offset++];
  (void)version;

  if (offset < bytes.size()) {
    state.ui.music_volume = bytes[offset++];
  }
  if (offset < bytes.size()) {
    state.ui.sfx_volume = bytes[offset++];
  }
  if (offset < bytes.size()) {
    state.ui.display_scale = bytes[offset++];
  }
}

void cfg_save_options(const RuntimeState &state,
                      std::vector<std::uint8_t> &bytes) {
  bytes.assign(kDosConfigSize, 0);

  write_u16_at(bytes, 0, state.dos_config.player_count);

  for (std::size_t slot = 0; slot < 5; ++slot) {
    const std::size_t slot_offset = 2 + slot * 16;
    const auto &name = state.dos_config.player_names[slot];
    const std::size_t copy_len = std::min<std::size_t>(name.size(), 15);
    for (std::size_t i = 0; i < copy_len; ++i) {
      bytes[slot_offset + i] = static_cast<std::uint8_t>(name[i]);
    }
  }

  const bool records_all_zero = std::all_of(
      state.dos_config.records.begin(), state.dos_config.records.end(),
      [](std::uint16_t v) { return v == 0; });

  const auto &source_records =
      records_all_zero ? kDefaultDosConfigRecords : state.dos_config.records;

  for (std::size_t i = 0; i < 10; ++i) {
    write_u16_at(bytes, 82 + i * 2, source_records[i]);
  }

  const bool has_any_player_data =
      state.dos_config.player_count != 0 ||
      std::any_of(state.dos_config.player_names.begin(),
                  state.dos_config.player_names.end(),
                  [](const std::string &n) { return !n.empty(); }) ||
      std::any_of(state.dos_config.player_awards.begin(),
                  state.dos_config.player_awards.end(),
                  [](std::uint16_t a) { return a != 0; });

  for (std::size_t slot = 0; slot < 5; ++slot) {
    if (state.dos_config.player_awards[slot] != 0) {
      write_u16_at(bytes, 82 + (4 + slot) * 2,
                   state.dos_config.player_awards[slot]);
    } else if (!state.dos_config.player_names[slot].empty()) {
      write_u16_at(bytes, 82 + (4 + slot) * 2,
                   state.dos_config.records[4 + slot]);
    } else if (has_any_player_data) {
      write_u16_at(bytes, 82 + (4 + slot) * 2, 0U);
    }
  }
}

bool cfg_load_options_file(RuntimeState &state,
                           const std::filesystem::path &path) {
  const auto loaded = load_file_bytes(path);
  if (!loaded.has_value()) {
    cfg_load_options_or_defaults(state, {});
    return false;
  }
  cfg_load_options_or_defaults(state, *loaded);
  return true;
}

bool cfg_save_options_file(const RuntimeState &state,
                           const std::filesystem::path &path) {
  std::vector<std::uint8_t> bytes;
  cfg_save_options(state, bytes);
  return save_file_bytes(path, bytes);
}

bool savegame_read_snapshot(RuntimeState &state,
                            const std::vector<std::uint8_t> &bytes) {
  if (bytes.empty()) {
    return false;
  }

  if (bytes.size() >= kDosSavegameSize) {
    const std::size_t tail = kDosMappedObjectsBytes;
    // DOS 1000:639F..63AA -> 1000:0202..0212: strict savegame magic validation
    // (DS:0x0227 == 0x0150). Intentional host-API deviation: returns false
    // instead of calling sys_fatal_error and terminating the process.
    if (read_u16_at(bytes, tail + 23) != kDosSavegameMagicDefault) {
      return false;
    }

    // 1. First 3000 bytes: 250 mapped object / collectible item records
    state.savegame_mapped_objects_raw.assign(
        bytes.begin(), bytes.begin() + kDosMappedObjectsBytes);
    state.mapped_objects.resize(kDosMappedObjectsCount);
    std::memcpy(state.mapped_objects.data(), bytes.data(),
                kDosMappedObjectsBytes);
    static_assert(sizeof(state.world_items) == kDosMappedObjectsBytes);
    const bool all_zero_items =
        std::all_of(bytes.begin(), bytes.begin() + kDosMappedObjectsBytes,
                    [](std::uint8_t b) { return b == 0U; });
    if (all_zero_items) {
      // Legacy savegames written before collectibles (e.g. GAME.001) have all
      // 3,000 item bytes zeroed; seed world_items from the canonical table
      // while leaving savegame_mapped_objects_raw verbatim for roundtrips.
      state.world_items = default_world_collectibles();
    } else {
      std::memcpy(state.world_items.data(), bytes.data(),
                  kDosMappedObjectsBytes);
    }

    // 2. Trailing 127 bytes: authentic DOS DS:0x0210..0x028E layout
    state.savegame_tail_bytes.assign(bytes.begin() + kDosMappedObjectsBytes,
                                     bytes.begin() + kDosMappedObjectsBytes +
                                         kDosSavegameTailBytes);

    // Preserve DOS 8-pixel horizontal alignment invariant (1000:25ec test word
    // [0x6c6], 0x8; 1000:3004 test CX, 0x0c) for every save-load path.
    state.player.x = align_player_x_to_grid(read_i16_at(bytes, tail + 0));
    state.player.y = read_i16_at(bytes, tail + 2);
    // DS:0x0214 = saved level, DS:0x0216 = saved room (1000:1761..1764).
    state.current_level = read_u16_at(bytes, tail + 4);
    state.current_room = read_u16_at(bytes, tail + 6);
    state.player.x_vel = 0;
    state.player.y_vel = 0;

    // DS:0x0218 = facing (1=right, 2=left); DS:0x0219 = is_swimming ([0x89D]).
    const auto facing_byte = bytes[tail + 8];
    state.player.facing_right = (facing_byte != 2U);
    state.player.is_swimming = (bytes[tail + 9] != 0U);

    // DS:0x021A = selected teleporter world (0..5, 1000:2261, 1000:6729).
    state.selected_teleporter_world =
        std::min<std::uint16_t>(read_u16_at(bytes, tail + 10), 5U);

    // DS:0x021C = firepower; DS:0x021D = Pickaxe; DS:0x021E = Jetpack;
    // DS:0x021F = Wand (1000:32AD..32C4).
    state.player.firepower = bytes[tail + 12];
    state.player.pickaxe_equipped = (bytes[tail + 13] != 0U);
    state.player.jetpack_equipped = (bytes[tail + 14] != 0U);
    state.player.wand_equipped = (bytes[tail + 15] != 0U);
    state.progression.wand_acquired = state.player.wand_equipped;

    // DS:0x0220 = quest/story progress byte (0xFF = new game -> 0; 0..6 =
    // story milestones at 1000:1768..1788, 1000:2311..2318, 1000:694f..6aeb).
    const auto progress_byte = bytes[tail + 16];
    state.story_script_progress = (progress_byte == 0xFFU) ? 0U : progress_byte;

    // DS:0x0221 is strictly the 0/1 clock_placed flag.
    state.clock_placed = (bytes[tail + 17] == 1U);

    // DS:0x0222 = Jetpack fuel (unpacked 2-byte BCD);
    // DS:0x0224 = Row-1 HUD gems counter (unpacked 2-byte BCD);
    // DS:0x0226 = Stage 14 crystals shattered count (1000:35C9).
    state.player.fuel = decode_unpacked_bcd_u16(read_u16_at(bytes, tail + 18));
    state.player.gems = decode_unpacked_bcd_u16(read_u16_at(bytes, tail + 20));
    state.player.pickaxe_crystal_count = bytes[tail + 22];

    // DS:0x0229..0x0237: 15 per-level boss-alive flags.
    for (std::size_t i = 0; i < state.stage_boss_alive.size(); ++i) {
      state.stage_boss_alive[i] = bytes[tail + 25U + i];
    }

    // Reset ALL collectible-derived runtime flags before syncing so loading
    // into a dirty RuntimeState never leaks stale flags.
    state.player.boots_equipped = false;
    state.progression.boots_acquired = false;
    state.player.jump_counter_max = 5U;
    state.player.corkscrew_equipped = false;
    state.progression.corkscrew_acquired = false;
    state.player.lantern_equipped = false;
    state.progression.lantern_acquired = false;
    state.player.key_mask = 0U;
    state.player.key_count = 0U;
    state.progression.keys_collected = 0U;
    state.player.pinwheel_equipped = false;
    state.player.ice_cleats_equipped = false;
    state.player.jetpack_infinite_fuel = false;

    // DS:0x0239..0x0252 (tail + 0x29..0x42): 13 bottom inventory slots.
    for (std::size_t slot = 0; slot < state.inventory_slots.size(); ++slot) {
      state.inventory_slots[slot] =
          read_i16_at(bytes, tail + 0x29U + slot * 2U);
    }
    sync_collected_world_item_flags(state);

    // DS:0x0253..0x028E (tail + 67..126): 15 x 4B door lock records. A zeroed
    // first word marks the door unlocked (1000:2531).
    state.unlocked_door_ptrs.clear();
    for (std::size_t i = 0; i < 15U; ++i) {
      if (read_u16_at(bytes, tail + 67U + i * 4U) == 0U) {
        state.unlocked_door_ptrs.push_back(
            static_cast<std::uint16_t>(0x0253U + i * 4U));
      }
    }
    return true;
  }

  // Legacy snapshot parsing fallback
  std::size_t offset = 0;
  const auto version = bytes[offset++];
  (void)version;

  state.current_level = read_u16_stream(bytes, offset);
  state.current_room = read_u16_stream(bytes, offset);

  if (offset + 2 > bytes.size()) {
    return true;
  }
  const auto score_lo = bytes[offset++];
  const auto score_hi = bytes[offset++];
  state.player.score = static_cast<std::uint16_t>(
      score_lo | (static_cast<std::uint16_t>(score_hi) << 8));

  if (offset < bytes.size()) {
    state.player.gems = bytes[offset++];
  } else {
    return true;
  }
  if (offset < bytes.size()) {
    state.player.lives = bytes[offset++];
  } else {
    return true;
  }
  if (offset < bytes.size()) {
    state.player.hp = bytes[offset++];
  } else {
    return true;
  }
  if (offset < bytes.size()) {
    state.ui.menu_state = static_cast<MenuState>(bytes[offset++]);
  }
  return true;
}

void savegame_write_snapshot(const RuntimeState &state,
                             std::vector<std::uint8_t> &bytes) {
  bytes.assign(kDosSavegameSize, 0);

  // 1. Populate 3,000 bytes of canonical world collectible items (CS:0x0AF0).
  // Never overlay state.mapped_objects here: room loads overwrite it and
  // collectible mutations update world_items, not mapped_objects. Preserve an
  // untouched all-zero legacy savegame verbatim until world_items diverges.
  const bool preserve_untouched_legacy_zero =
      state.savegame_mapped_objects_raw.size() == kDosMappedObjectsBytes &&
      std::all_of(state.savegame_mapped_objects_raw.begin(),
                  state.savegame_mapped_objects_raw.end(),
                  [](std::uint8_t b) { return b == 0U; }) &&
      state.world_items == default_world_collectibles();
  if (preserve_untouched_legacy_zero) {
    std::fill_n(bytes.begin(), kDosMappedObjectsBytes, std::uint8_t{0U});
  } else {
    std::memcpy(bytes.data(), state.world_items.data(), kDosMappedObjectsBytes);
  }

  // 2. Populate 127 bytes of tail state
  const std::size_t tail = kDosMappedObjectsBytes;
  if (state.savegame_tail_bytes.size() == kDosSavegameTailBytes) {
    std::memcpy(bytes.data() + tail, state.savegame_tail_bytes.data(),
                kDosSavegameTailBytes);
  } else {
    std::memcpy(bytes.data() + tail, kDefaultDosSavegameTail.data(),
                kDosSavegameTailBytes);
  }

  // 3. Overlay active runtime state fields using exact DOS DS:0x0210..0x028E
  // layout.
  write_i16_at(bytes, tail + 0, state.player.x);
  write_i16_at(bytes, tail + 2, state.player.y);
  write_u16_at(bytes, tail + 4, state.current_level);
  write_u16_at(bytes, tail + 6, state.current_room);
  bytes[tail + 8] = state.player.facing_right ? 1U : 2U;
  bytes[tail + 9] = state.player.is_swimming ? 1U : 0U;
  write_u16_at(bytes, tail + 10,
               std::min<std::uint16_t>(state.selected_teleporter_world, 5U));

  bytes[tail + 12] = state.player.firepower;
  bytes[tail + 13] = state.player.pickaxe_equipped ? 1U : 0U;
  bytes[tail + 14] = state.player.jetpack_equipped ? 1U : 0U;
  bytes[tail + 15] = state.player.wand_equipped ? 1U : 0U;

  if (state.story_script_progress == 0U &&
      (!state.savegame_tail_bytes.empty()
           ? state.savegame_tail_bytes[16] == 0xFFU
           : true)) {
    bytes[tail + 16] = 0xFFU;
  } else {
    bytes[tail + 16] = state.story_script_progress;
  }
  bytes[tail + 17] = state.clock_placed ? 1U : 0U;
  write_u16_at(bytes, tail + 18, encode_unpacked_bcd_u16(state.player.fuel));
  write_u16_at(bytes, tail + 20, encode_unpacked_bcd_u16(state.player.gems));
  bytes[tail + 22] = state.player.pickaxe_crystal_count;
  write_u16_at(bytes, tail + 23, kDosSavegameMagicDefault);

  // DS:0x0229..0x0237: 15 per-level boss-alive flags.
  for (std::size_t i = 0; i < state.stage_boss_alive.size(); ++i) {
    bytes[tail + 25U + i] = state.stage_boss_alive[i];
  }

  // DS:0x0239..0x0252: 13 bottom inventory slots.
  for (std::size_t slot = 0; slot < state.inventory_slots.size(); ++slot) {
    write_i16_at(bytes, tail + 0x29U + slot * 2U, state.inventory_slots[slot]);
  }

  // DS:0x0253..0x028E: 15 x 4B door lock records.
  for (std::size_t i = 0; i < 15U; ++i) {
    const std::uint16_t door_ptr = static_cast<std::uint16_t>(0x0253U + i * 4U);
    const bool unlocked = std::find(state.unlocked_door_ptrs.begin(),
                                    state.unlocked_door_ptrs.end(),
                                    door_ptr) != state.unlocked_door_ptrs.end();
    if (unlocked) {
      write_u16_at(bytes, tail + 67U + i * 4U, 0U);
    } else {
      bytes[tail + 67U + i * 4U] = kDefaultDosSavegameTail[67U + i * 4U];
      bytes[tail + 67U + i * 4U + 1U] =
          kDefaultDosSavegameTail[67U + i * 4U + 1U];
    }
    bytes[tail + 67U + i * 4U + 2U] =
        kDefaultDosSavegameTail[67U + i * 4U + 2U];
    bytes[tail + 67U + i * 4U + 3U] =
        kDefaultDosSavegameTail[67U + i * 4U + 3U];
  }
}

std::string savegame_slot_filename(std::size_t slot_index) {
  const std::size_t clamped = std::min<std::size_t>(slot_index, 5U);
  std::string name = "GAME.000";
  name.back() = static_cast<char>('0' + clamped);
  return name;
}

bool savegame_read_snapshot_file(RuntimeState &state,
                                 const std::filesystem::path &path) {
  const auto loaded = load_file_bytes(path);
  if (!loaded.has_value()) {
    return false;
  }
  return savegame_read_snapshot(state, *loaded);
}

bool savegame_write_snapshot_file(const RuntimeState &state,
                                  const std::filesystem::path &path) {
  std::vector<std::uint8_t> bytes;
  savegame_write_snapshot(state, bytes);
  return save_file_bytes(path, bytes);
}

bool savegame_write_slot_file(const RuntimeState &state,
                              const std::filesystem::path &dir,
                              std::size_t slot_index) {
  if (dir.empty()) {
    return false;
  }
  return savegame_write_snapshot_file(state,
                                      dir / savegame_slot_filename(slot_index));
}

bool savegame_read_slot_file(RuntimeState &state,
                             const std::filesystem::path &dir,
                             std::size_t slot_index) {
  if (dir.empty()) {
    return false;
  }
  return savegame_read_snapshot_file(state,
                                     dir / savegame_slot_filename(slot_index));
}

} // namespace comic2
