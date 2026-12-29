#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "comic2/collectibles.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/game_state.hpp"
#include "comic2/persistence.hpp"
#include "comic2/resource_loader.hpp"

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
  const auto it = std::find_if(candidates.begin(), candidates.end(),
                               [](const std::filesystem::path &p) {
                                 return std::filesystem::exists(p / "GAME.000");
                               });
  if (it != candidates.end()) {
    return *it;
  }
  return {};
}

void test_reference_original_game000_roundtrip() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto path = dir / "GAME.000";
  const auto bytes = comic2::load_file_bytes(path);
  expect(bytes.has_value(), "GAME.000 must exist in reference/original");
  expect(bytes->size() == comic2::kDosSavegameSize,
         "GAME.000 must be exactly 3,127 bytes");

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::savegame_read_snapshot(state, *bytes);

  expect(state.player.x == 568, "GAME.000 spawn X should equal 568");
  expect(state.player.y == 80, "GAME.000 spawn Y should equal 80");
  expect(state.player.facing_right == true,
         "GAME.000 facing right should be true");
  expect(state.player.firepower == 0, "GAME.000 firepower should equal 0");
  expect(state.player.boots_equipped == false,
         "GAME.000 boots should be unequipped");
  expect(state.player.score == 0, "GAME.000 score should equal 0");
  expect(state.player.gems == 0, "GAME.000 gems should equal 0");
  expect(state.current_level == 0, "GAME.000 level should equal 0");
  expect(state.mapped_objects.size() == 250,
         "GAME.000 must have 250 mapped objects");

  // Roundtrip save
  std::vector<std::uint8_t> saved_bytes;
  comic2::savegame_write_snapshot(state, saved_bytes);

  expect(saved_bytes.size() == comic2::kDosSavegameSize,
         "Saved GAME.000 must be exactly 3,127 bytes");
  expect(saved_bytes == *bytes,
         "Saved GAME.000 must match original DOS file byte-for-byte");
}

void test_reference_original_game_slots_roundtrip() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  for (const std::string filename : {"GAME.001", "GAME.002", "GAME.003"}) {
    const auto path = dir / filename;
    const auto bytes = comic2::load_file_bytes(path);
    if (!bytes.has_value()) {
      continue;
    }
    expect(bytes->size() == comic2::kDosSavegameSize,
           "Game slot file must be exactly 3,127 bytes");

    comic2::RuntimeState state = comic2::make_default_runtime_state();
    comic2::savegame_read_snapshot(state, *bytes);

    if (filename == "GAME.003") {
      expect(!state.player.facing_right,
             "GAME.003 facing right should be false");
      expect(state.player.firepower == 1, "GAME.003 firepower should be 1");
      expect(state.player.boots_equipped == true,
             "GAME.003 boots should be equipped");
      expect(state.progression.boots_acquired == true,
             "GAME.003 boots progression acquired");
      expect(state.current_level == 0 && state.current_room == 0,
             "GAME.003 level/room (DS:0x0214/0x0216) should be 0/0");
      expect(state.story_script_progress == 2,
             "GAME.003 story_script_progress (DS:0x0220) should be 2");
      expect(state.player.score == 1280, "GAME.003 score should equal 1280");
    }

    std::vector<std::uint8_t> saved_bytes;
    comic2::savegame_write_snapshot(state, saved_bytes);

    expect(saved_bytes.size() == comic2::kDosSavegameSize,
           "Saved slot must be exactly 3,127 bytes");
    expect(saved_bytes == *bytes,
           "Saved slot must match original DOS file byte-for-byte");
  }
}

void test_savegame_mutation_roundtrip() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 320;
  state.player.y = 128;
  state.player.x_vel = 12;
  state.player.y_vel = -8;
  state.player.facing_right = false;
  state.player.is_swimming = true;
  state.selected_teleporter_world = 4U;
  state.player.firepower = 3;
  state.player.pickaxe_equipped = true;
  state.player.jetpack_equipped = true;
  state.player.wand_equipped = true;
  state.player.fuel = 47U;
  state.player.gems = 18U;
  state.player.pickaxe_crystal_count = 3U;
  state.stage_boss_alive[2] = 0U;
  state.stage_boss_alive[14] = 0U;
  state.unlocked_door_ptrs = {0x0253U, 0x027BU};
  expect(comic2::grant_world_collectible_to_inventory(state, 38U) &&
             comic2::grant_world_collectible_to_inventory(state, 91U) &&
             comic2::grant_world_collectible_to_inventory(state, 93U) &&
             comic2::grant_world_collectible_to_inventory(state, 100U) &&
             comic2::grant_world_collectible_to_inventory(state, 110U),
         "granting authentic keys & corkscrew must succeed");
  state.clock_placed = true;
  state.current_level = 1;
  state.current_room = 3;
  state.story_script_progress = 4;

  std::vector<std::uint8_t> bytes;
  comic2::savegame_write_snapshot(state, bytes);
  expect(bytes.size() == comic2::kDosSavegameSize,
         "savegame_write_snapshot should emit 3,127 bytes");
  expect(bytes[comic2::kDosMappedObjectsBytes + 18U] == 7U &&
             bytes[comic2::kDosMappedObjectsBytes + 19U] == 4U,
         "DS:0x0222 fuel must be stored as unpacked BCD (47 -> 0x0407)");
  expect(bytes[comic2::kDosMappedObjectsBytes + 20U] == 8U &&
             bytes[comic2::kDosMappedObjectsBytes + 21U] == 1U,
         "DS:0x0224 gems must be stored as unpacked BCD (18 -> 0x0108)");
  expect(bytes[comic2::kDosMappedObjectsBytes + 23U] == 0x50U &&
             bytes[comic2::kDosMappedObjectsBytes + 24U] == 0x01U,
         "DS:0x0227 magic must always be 0x0150");

  comic2::RuntimeState loaded = comic2::make_default_runtime_state();
  expect(comic2::savegame_read_snapshot(loaded, bytes),
         "valid 0x0150 savegame must load");

  expect(loaded.player.x == 320, "mutated x should roundtrip");
  expect(loaded.player.y == 128, "mutated y should roundtrip");
  expect(loaded.player.x_vel == 0, "loaded x_vel should reset to 0");
  expect(loaded.player.y_vel == 0, "loaded y_vel should reset to 0");
  expect(loaded.story_script_progress == 4,
         "mutated story_script_progress should roundtrip");
  expect(loaded.player.facing_right == false,
         "mutated facing direction should roundtrip");
  expect(loaded.player.is_swimming == true,
         "DS:0x0219 is_swimming should roundtrip");
  expect(loaded.selected_teleporter_world == 4U,
         "DS:0x021A selected_teleporter_world should roundtrip");
  expect(loaded.player.firepower == 3, "mutated firepower should roundtrip");
  expect(loaded.player.pickaxe_equipped == true,
         "DS:0x021D pickaxe_equipped should roundtrip");
  expect(loaded.player.jetpack_equipped == true,
         "DS:0x021E jetpack_equipped should roundtrip");
  expect(loaded.player.wand_equipped == true, "mutated wand should roundtrip");
  expect(loaded.progression.wand_acquired == true,
         "mutated wand progression should roundtrip");
  expect(loaded.player.corkscrew_equipped == true,
         "corkscrew should reconstruct from world_items");
  expect(loaded.player.key_count == 4, "mutated key count should roundtrip");
  expect(loaded.progression.keys_collected == 4,
         "mutated keys progression should roundtrip");
  expect(loaded.clock_placed == true,
         "mutated clock_placed (tail +17) should roundtrip");
  expect(loaded.player.fuel == 47U, "BCD fuel (DS:0x0222) should roundtrip");
  expect(loaded.player.gems == 18U, "BCD gems (DS:0x0224) should roundtrip");
  expect(loaded.player.pickaxe_crystal_count == 3U,
         "DS:0x0226 crystals shattered should roundtrip");
  expect(loaded.stage_boss_alive[2] == 0U &&
             loaded.stage_boss_alive[14] == 0U &&
             loaded.stage_boss_alive[0] == 1U,
         "DS:0x0229..0x0237 boss-alive flags should roundtrip");
  expect(loaded.unlocked_door_ptrs.size() == 2U &&
             loaded.unlocked_door_ptrs[0] == 0x0253U &&
             loaded.unlocked_door_ptrs[1] == 0x027BU,
         "DS:0x0253..0x028E unlocked doors should roundtrip");
  expect(loaded.current_level == 1, "mutated level should roundtrip");
  expect(loaded.current_room == 3, "mutated room should roundtrip");

  // Reject bad magic (DS:0x0227 != 0x0150)
  bytes[comic2::kDosMappedObjectsBytes + 23U] = 0x10U;
  comic2::RuntimeState bad_magic = comic2::make_default_runtime_state();
  expect(!comic2::savegame_read_snapshot(bad_magic, bytes),
         "savegame_read_snapshot must reject invalid magic != 0x0150");
}

void test_reference_original_frcfg_roundtrip() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto path = dir / "FR.CFG";
  const auto bytes = comic2::load_file_bytes(path);
  expect(bytes.has_value(), "FR.CFG must exist in reference/original");
  expect(bytes->size() == comic2::kDosConfigSize,
         "FR.CFG must be exactly 102 bytes");

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::cfg_load_options_or_defaults(state, *bytes);

  std::vector<std::uint8_t> saved_bytes;
  comic2::cfg_save_options(state, saved_bytes);

  expect(saved_bytes.size() == comic2::kDosConfigSize,
         "Saved FR.CFG must be exactly 102 bytes");
  expect(saved_bytes == *bytes,
         "Saved FR.CFG must match original DOS file byte-for-byte");
}

void test_config_player_profiles_roundtrip() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.dos_config.player_count = 3;
  state.dos_config.player_names[0] = "COMIC";
  state.dos_config.player_names[1] = "CAPTAIN";
  state.dos_config.player_names[2] = "HERO";

  std::vector<std::uint8_t> bytes;
  comic2::cfg_save_options(state, bytes);
  expect(bytes.size() == comic2::kDosConfigSize,
         "config should serialize to 102 bytes");

  comic2::RuntimeState loaded = comic2::make_default_runtime_state();
  comic2::cfg_load_options_or_defaults(loaded, bytes);

  expect(loaded.dos_config.player_count == 3, "player_count should roundtrip");
  expect(loaded.dos_config.player_names[0] == "COMIC",
         "player 0 name should roundtrip");
  expect(loaded.dos_config.player_names[1] == "CAPTAIN",
         "player 1 name should roundtrip");
  expect(loaded.dos_config.player_names[2] == "HERO",
         "player 2 name should roundtrip");
}

void test_reference_original_keys_def_roundtrip() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto path = dir / "KEYS.DEF";
  const auto bytes = comic2::load_file_bytes(path);
  expect(bytes.has_value(), "KEYS.DEF must exist in reference/original");
  expect(bytes->size() == comic2::kDosKeyBindingsSize,
         "KEYS.DEF must be exactly 6 bytes");

  comic2::DosKeyBindings keys{};
  comic2::keys_load_or_defaults(keys, *bytes);

  expect(keys.left == (*bytes)[0],
         "KEYS.DEF Left scancode should match byte 0");
  expect(keys.right == (*bytes)[1],
         "KEYS.DEF Right scancode should match byte 1");

  std::vector<std::uint8_t> saved_bytes;
  comic2::keys_save(keys, saved_bytes);

  expect(saved_bytes.size() == comic2::kDosKeyBindingsSize,
         "Saved KEYS.DEF must be exactly 6 bytes");
  expect(saved_bytes == *bytes,
         "Saved KEYS.DEF must match original DOS file byte-for-byte");
}

void test_keys_def_defaults_and_customization() {
  comic2::DosKeyBindings keys{};
  comic2::keys_load_or_defaults(keys, {});

  expect(keys.left == 0x4B, "default Left should be 0x4B (Left arrow)");
  expect(keys.right == 0x4D, "default Right should be 0x4D (Right arrow)");
  expect(keys.up == 0x48, "default Up should be 0x48 (Up arrow)");
  expect(keys.down == 0x50, "default Down should be 0x50 (Down arrow)");
  expect(keys.jump == 0x39, "default Jump should be 0x39 (Space)");
  expect(keys.fire == 0x52, "default Fire should be 0x52 (Ins/R)");

  keys.left = 0x1E;  // 'A'
  keys.right = 0x20; // 'D'
  keys.up = 0x11;    // 'W'
  keys.down = 0x1F;  // 'S'
  keys.jump = 0x39;  // Space
  keys.fire = 0x2A;  // Left Shift

  std::vector<std::uint8_t> bytes;
  comic2::keys_save(keys, bytes);
  expect(bytes.size() == 6, "keys_save should produce 6 bytes");

  comic2::DosKeyBindings loaded_keys{};
  comic2::keys_load_or_defaults(loaded_keys, bytes);

  expect(loaded_keys == keys, "custom keys should roundtrip exactly");
}

void test_disk_file_io_helpers() {
  const auto temp_dir = std::filesystem::temp_directory_path();
  const auto save_path = temp_dir / "test_comic2_game.000";
  const auto cfg_path = temp_dir / "test_comic2_fr.cfg";
  const auto keys_path = temp_dir / "test_comic2_keys.def";

  // 1. Savegame file I/O
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 448;
  state.player.y = 120;
  state.player.fuel = 77U;

  expect(comic2::savegame_write_snapshot_file(state, save_path),
         "savegame_write_snapshot_file should succeed");
  expect(std::filesystem::file_size(save_path) == comic2::kDosSavegameSize,
         "savegame file on disk must be 3,127 bytes");

  comic2::RuntimeState loaded_state = comic2::make_default_runtime_state();
  expect(comic2::savegame_read_snapshot_file(loaded_state, save_path),
         "savegame_read_snapshot_file should succeed");
  expect(loaded_state.player.x == 448, "file-loaded X should match");
  expect(loaded_state.player.fuel == 77U, "file-loaded fuel should match");

  // 2. Config file I/O
  state.dos_config.player_count = 1;
  state.dos_config.player_names[0] = "CHAMPION";
  expect(comic2::cfg_save_options_file(state, cfg_path),
         "cfg_save_options_file should succeed");
  expect(std::filesystem::file_size(cfg_path) == comic2::kDosConfigSize,
         "config file on disk must be 102 bytes");

  comic2::RuntimeState loaded_cfg_state = comic2::make_default_runtime_state();
  expect(comic2::cfg_load_options_file(loaded_cfg_state, cfg_path),
         "cfg_load_options_file should succeed");
  expect(loaded_cfg_state.dos_config.player_names[0] == "CHAMPION",
         "file-loaded player name should match");

  // 3. Keys file I/O
  comic2::DosKeyBindings keys{};
  keys.left = 0x1E;
  keys.right = 0x20;
  expect(comic2::keys_save_file(keys, keys_path),
         "keys_save_file should succeed");
  expect(std::filesystem::file_size(keys_path) == comic2::kDosKeyBindingsSize,
         "keys file on disk must be 6 bytes");

  comic2::DosKeyBindings loaded_keys{};
  expect(comic2::keys_load_file(loaded_keys, keys_path),
         "keys_load_file should succeed");
  expect(loaded_keys.left == 0x1E, "file-loaded left key should match");
  expect(loaded_keys.right == 0x20, "file-loaded right key should match");

  // Cleanup
  std::filesystem::remove(save_path);
  std::filesystem::remove(cfg_path);
  std::filesystem::remove(keys_path);
}

void test_config_roundtrip_preserves_settings() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.music_volume = 0x05;
  state.ui.sfx_volume = 0x07;
  state.ui.display_scale = 0x02;
  state.dos_config.player_count = 2;
  state.dos_config.player_awards[0] = 3;
  state.dos_config.player_awards[1] = 6;

  std::vector<std::uint8_t> bytes;
  comic2::cfg_save_options(state, bytes);
  expect(bytes.size() == comic2::kDosConfigSize,
         "config save should write 102 bytes");
  expect(bytes[82 + 4 * 2] == 3 && bytes[82 + 4 * 2 + 1] == 0 &&
             bytes[82 + 5 * 2] == 6 && bytes[82 + 5 * 2 + 1] == 0,
         "FR.CFG must never overwrite records[4..5] with volume/display_scale");

  comic2::RuntimeState loaded = comic2::make_default_runtime_state();
  comic2::cfg_load_options_or_defaults(loaded, bytes);
  expect(loaded.dos_config.player_awards[0] == 3 &&
             loaded.dos_config.player_awards[1] == 6,
         "FR.CFG player awards should roundtrip cleanly");
  expect(loaded.ui.music_volume == 0x04 && loaded.ui.sfx_volume == 0x04 &&
             loaded.ui.display_scale == 0x01,
         "FR.CFG must keep host audio/scale defaults separate from DOS awards");
}

void test_snapshot_roundtrip_preserves_state() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.fuel = 34;
  state.player.gems = 7;
  state.player.firepower = 3;
  state.selected_teleporter_world = 2;
  state.current_level = 2;
  state.current_room = 4;

  std::vector<std::uint8_t> bytes;
  comic2::savegame_write_snapshot(state, bytes);
  expect(!bytes.empty(), "snapshot writer should emit data");

  comic2::RuntimeState loaded = comic2::make_default_runtime_state();
  expect(comic2::savegame_read_snapshot(loaded, bytes),
         "snapshot reader should succeed");
  expect(loaded.current_level == 2, "level should roundtrip");
  expect(loaded.current_room == 4, "room should roundtrip");
  expect(loaded.player.fuel == 34, "fuel should roundtrip");
  expect(loaded.player.gems == 7, "gems should roundtrip");
  expect(loaded.player.firepower == 3, "firepower should roundtrip");
  expect(loaded.selected_teleporter_world == 2,
         "selected_teleporter_world should roundtrip");
}

void test_config_loader_stops_at_truncated_payload() {
  const std::vector<std::uint8_t> bytes{0x01, 0x05, 0x07};

  comic2::RuntimeState loaded = comic2::make_default_runtime_state();
  comic2::cfg_load_options_or_defaults(loaded, bytes);
  expect(loaded.ui.music_volume == 0x05, "music volume should load from bytes");
  expect(loaded.ui.sfx_volume == 0x07, "sfx volume should load from bytes");
  expect(loaded.ui.display_scale == 0x01,
         "display scale should remain default for truncated payload");
}

void test_savegame_slots_000_to_005_and_high_score_awards_roundtrip() {
  const auto temp_dir =
      std::filesystem::temp_directory_path() / "test_comic2_all_save_slots";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);

  for (std::size_t slot = 0; slot <= 5U; ++slot) {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = static_cast<std::int16_t>(96 + slot * 32);
    state.player.y = static_cast<std::int16_t>(64 + slot * 8);
    state.player.fuel = static_cast<std::uint8_t>(20 + slot * 10);
    state.player.pickaxe_equipped = (slot % 2 == 0);
    state.player.jetpack_equipped = (slot >= 1U);
    state.player.wand_equipped = (slot >= 3U);
    state.current_level = static_cast<std::uint16_t>(slot);
    state.current_room = static_cast<std::uint16_t>(slot % 3U);

    expect(comic2::savegame_write_slot_file(state, temp_dir, slot),
           "savegame_write_slot_file must succeed for GAME.000..005");
    const auto expected_file = temp_dir / comic2::savegame_slot_filename(slot);
    expect(std::filesystem::exists(expected_file),
           "GAME.000..005 slot file must exist on disk");

    comic2::RuntimeState loaded = comic2::make_default_runtime_state();
    expect(comic2::savegame_read_slot_file(loaded, temp_dir, slot),
           "savegame_read_slot_file must succeed for GAME.000..005");
    expect(
        loaded.player.x == state.player.x &&
            loaded.player.y == state.player.y &&
            loaded.player.fuel == state.player.fuel &&
            loaded.player.pickaxe_equipped == state.player.pickaxe_equipped &&
            loaded.player.jetpack_equipped == state.player.jetpack_equipped &&
            loaded.player.wand_equipped == state.player.wand_equipped &&
            loaded.current_level == state.current_level &&
            loaded.current_room == state.current_room,
        "GAME.000..005 slot roundtrip must preserve all player and "
        "equipment fields");
  }

  // Verify FR.CFG player_awards (ds_high_scores_buffer records[4..8]) roundtrip
  comic2::RuntimeState cfg_state = comic2::make_default_runtime_state();
  cfg_state.dos_config.player_count = 2;
  cfg_state.dos_config.player_names[0] = "COMIC";
  cfg_state.dos_config.player_names[1] = "HERO";
  cfg_state.dos_config.player_awards[0] = 14;
  cfg_state.dos_config.player_awards[1] = 9;
  expect(comic2::cfg_save_options_file(cfg_state, temp_dir / "FR.CFG"),
         "cfg_save_options_file with awards must succeed");

  comic2::RuntimeState loaded_cfg = comic2::make_default_runtime_state();
  expect(comic2::cfg_load_options_file(loaded_cfg, temp_dir / "FR.CFG"),
         "cfg_load_options_file with awards must succeed");
  expect(loaded_cfg.dos_config.player_awards[0] == 14 &&
             loaded_cfg.dos_config.player_awards[1] == 9,
         "FR.CFG player_awards must roundtrip through records[4..8]");

  std::filesystem::remove_all(temp_dir);
}

void test_savegame_read_snapshot_floor_snaps_unaligned_x() {
  struct Case {
    std::int16_t raw_x;
    std::int16_t expected_x;
  };
  const std::vector<Case> cases = {
      {727, 720},
      {1015, 1008},
      {-5, 0},
      {568, 568},
  };

  for (const auto &c : cases) {
    comic2::RuntimeState saved = comic2::make_default_runtime_state();
    saved.player.x = c.raw_x;
    saved.player.y = 80;

    std::vector<std::uint8_t> bytes;
    comic2::savegame_write_snapshot(saved, bytes);

    comic2::RuntimeState loaded = comic2::make_default_runtime_state();
    comic2::savegame_read_snapshot(loaded, bytes);
    expect(loaded.player.x == c.expected_x,
           "savegame_read_snapshot must floor-snap player.x to 8-px grid");
  }
}

void test_clock_placed_and_key_count_independent_and_canonical_world_items() {
  // 1. All 4 combinations of (clock_placed, key_count) must remain independent.
  struct Combo {
    bool clock_placed = false;
    std::vector<std::size_t> key_recs;
  };
  const std::vector<Combo> combos = {
      {false, {}},
      {false, {38U}},
      {true, {}},
      {true, {38U, 91U, 100U}},
  };
  for (const auto &c : combos) {
    comic2::RuntimeState saved = comic2::make_default_runtime_state();
    saved.clock_placed = c.clock_placed;
    for (std::size_t rec : c.key_recs) {
      expect(comic2::grant_world_collectible_to_inventory(saved, rec),
             "granting key record must succeed");
    }
    comic2::sync_collected_world_item_flags(saved);

    std::vector<std::uint8_t> bytes;
    comic2::savegame_write_snapshot(saved, bytes);
    expect(bytes[comic2::kDosMappedObjectsBytes + 17U] ==
               (c.clock_placed ? 1U : 0U),
           "tail +17 must encode strictly the 0/1 clock_placed byte");

    comic2::RuntimeState dirty = comic2::make_default_runtime_state();
    dirty.player.key_count = 9U;
    dirty.player.key_mask = 0x07FFU;
    dirty.progression.keys_collected = 9U;
    dirty.player.pinwheel_equipped = true;
    dirty.player.ice_cleats_equipped = true;
    dirty.player.jetpack_infinite_fuel = true;
    dirty.clock_placed = !c.clock_placed;
    comic2::savegame_read_snapshot(dirty, bytes);

    const auto expected_keys = static_cast<std::uint8_t>(c.key_recs.size());
    expect(dirty.clock_placed == c.clock_placed,
           "clock_placed must roundtrip independently of key_count");
    expect(dirty.player.key_count == expected_keys &&
               dirty.progression.keys_collected == expected_keys,
           "key_count must reconstruct from world_items without tail +17");
    expect(!dirty.player.pinwheel_equipped &&
               !dirty.player.ice_cleats_equipped &&
               !dirty.player.jetpack_infinite_fuel,
           "loading save must reset stale collectible-derived flags");
  }

  // 2. All-zero legacy savegame populates mapped_objects with zeros; mutating
  // world_items without reloading a room must NOT be overwritten on save.
  {
    std::vector<std::uint8_t> legacy(comic2::kDosSavegameSize, 0U);
    legacy[comic2::kDosMappedObjectsBytes + 23U] = 0x50U;
    legacy[comic2::kDosMappedObjectsBytes + 24U] = 0x01U;
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    expect(comic2::savegame_read_snapshot(state, legacy),
           "legacy savegame with valid 0x0150 magic must load");
    expect(state.mapped_objects.size() == 250U,
           "legacy load populates mapped_objects");
    state.world_items[5].level = comic2::kCollectibleLevelCollected;
    state.world_items[5].flags = 0x0003U;

    std::vector<std::uint8_t> saved_bytes;
    comic2::savegame_write_snapshot(state, saved_bytes);

    comic2::RuntimeState reloaded = comic2::make_default_runtime_state();
    comic2::savegame_read_snapshot(reloaded, saved_bytes);
    expect(reloaded.world_items[5].level ==
                   comic2::kCollectibleLevelCollected &&
               reloaded.world_items[5].flags == 0x0003U &&
               reloaded.world_items[38].sprite_offset == 0xA64EU,
           "stale all-zero mapped_objects must not overwrite world_items");
  }

  // 3. Non-zero savegame load followed by world_items mutation must not be
  // clobbered by stale mapped_objects on save.
  {
    comic2::RuntimeState initial = comic2::make_default_runtime_state();
    std::vector<std::uint8_t> initial_bytes;
    comic2::savegame_write_snapshot(initial, initial_bytes);

    comic2::RuntimeState loaded = comic2::make_default_runtime_state();
    comic2::savegame_read_snapshot(loaded, initial_bytes);
    expect(loaded.mapped_objects.size() == 250U,
           "non-zero load populates mapped_objects");
    loaded.world_items[110].level = comic2::kCollectibleLevelCollected;
    loaded.world_items[110].flags = 0x0080U;

    std::vector<std::uint8_t> resaved_bytes;
    comic2::savegame_write_snapshot(loaded, resaved_bytes);

    comic2::RuntimeState reloaded = comic2::make_default_runtime_state();
    comic2::savegame_read_snapshot(reloaded, resaved_bytes);
    expect(reloaded.world_items[110].level ==
                   comic2::kCollectibleLevelCollected &&
               reloaded.player.corkscrew_equipped,
           "stale load-time mapped_objects must not overwrite mutated "
           "world_items");
  }
}

} // namespace

void run_persistence_tests() {
  test_reference_original_game000_roundtrip();
  test_reference_original_game_slots_roundtrip();
  test_savegame_mutation_roundtrip();
  test_reference_original_frcfg_roundtrip();
  test_config_player_profiles_roundtrip();
  test_reference_original_keys_def_roundtrip();
  test_keys_def_defaults_and_customization();
  test_disk_file_io_helpers();
  test_config_roundtrip_preserves_settings();
  test_snapshot_roundtrip_preserves_state();
  test_config_loader_stops_at_truncated_payload();
  test_savegame_slots_000_to_005_and_high_score_awards_roundtrip();
  test_savegame_read_snapshot_floor_snaps_unaligned_x();
  test_clock_placed_and_key_count_independent_and_canonical_world_items();

  // Unlocked doors must persist across level entry transitions.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.unlocked_door_ptrs = {0x0253U, 0x027BU};
    comic2::PendingRoomTransition pending{.target_room = 0U,
                                          .target_player_x = 0,
                                          .target_level = std::uint16_t{1U}};
    state.pending_room_transition = pending;
    state.flags.level_transition_pending = true;
    comic2::handle_level_transition(state);
    expect(state.unlocked_door_ptrs.size() == 2U,
           "unlocked_door_ptrs must persist across level transitions");
  }
}
