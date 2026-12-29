#include "comic2/room_loader.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "comic2/collectibles.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/resource_loader.hpp"

namespace comic2 {

namespace {

constexpr std::size_t kRoomRowPointerMapOffset = 0x2A0;
constexpr std::size_t kRoomTableOffset = 0x04;
constexpr std::size_t kRoomEntrySize = 6;
constexpr std::uint16_t kSentinelEntry = 0xFFFFu;
constexpr std::size_t kMappedObjectCountOffset = 0x2B0;
constexpr std::size_t kMappedObjectTableOffset = 0x2B2;
constexpr std::size_t kMappedObjectRecordSize = 12;

std::uint16_t read_u16(std::span<const std::uint8_t> bytes, std::size_t off) {
  return static_cast<std::uint16_t>(bytes[off] | (bytes[off + 1] << 8));
}

void populate_room_monsters_from_level_data(RuntimeState &state) {
  state.room_monsters.clear();
  if (state.level_data == nullptr ||
      state.current_room >= state.level_data->active_enemies.size()) {
    return;
  }
  const auto &enemies = state.level_data->active_enemies[state.current_room];
  state.room_monsters.reserve(enemies.size());
  for (const auto &enemy : enemies) {
    RoomMonsterDescriptor desc{};
    desc.orig_x = enemy.x;
    desc.orig_y = enemy.y;
    desc.archetype_ptr = enemy.flags;
    desc.state_word = enemy.sprite_index;
    desc.cur_x = enemy.x;
    desc.cur_y = enemy.y;
    desc.desc_addr = enemy.desc_addr;
    state.room_monsters.push_back(desc);
  }
}

void hydrate_entity_runtime_for_room(RuntimeState &state) {
  state.active_entities.clear();
  state.runtime_slots.clear();
  state.activation_state = EntityActivationState{};

  if (!state.mapped_objects.empty()) {
    ent_build_room_entity_list(state.mapped_objects, state.current_room,
                               state.current_level, state.active_entities,
                               state.activation_state);
  }

  if (!state.room_monsters.empty()) {
    ent_build_room_monster_slots_for_viewport(state);
    return;
  }

  if (state.mapped_objects.empty()) {
    return;
  }

  const EntityViewportBounds viewport{};
  ent_build_runtime_slots_for_viewport(
      state.active_entities, state.mapped_objects, state.runtime_slots,
      viewport, state.activation_state, state.activation_toggle);
}

bool is_room_payload_candidate_name(std::string name) {
  std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
    return static_cast<char>(std::toupper(c));
  });

  if (name.size() != 7 || name.rfind("FR", 0) != 0 || name[5] != '.') {
    return false;
  }

  const bool room_index_is_digits =
      std::isdigit(static_cast<unsigned char>(name[2])) != 0 &&
      std::isdigit(static_cast<unsigned char>(name[3])) != 0 &&
      std::isdigit(static_cast<unsigned char>(name[4])) != 0;
  const bool variant_is_digit =
      std::isdigit(static_cast<unsigned char>(name[6])) != 0;
  return room_index_is_digits && variant_is_digit;
}

std::vector<std::filesystem::path>
discover_room_payload_candidates(const std::filesystem::path &root) {
  std::vector<std::filesystem::path> candidates;

  std::error_code ec;
  if (!std::filesystem::exists(root, ec) ||
      !std::filesystem::is_directory(root, ec)) {
    return candidates;
  }

  for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end;
       it.increment(ec)) {
    const auto &entry = *it;
    if (!entry.is_regular_file(ec) || ec) {
      ec.clear();
      continue;
    }

    const std::string name = entry.path().filename().string();
    if (is_room_payload_candidate_name(name)) {
      candidates.push_back(entry.path());
    }
  }

  std::sort(candidates.begin(), candidates.end());
  return candidates;
}

bool try_load_level_tileset_for_root(RuntimeState &state,
                                     const std::filesystem::path &root,
                                     std::uint16_t level) {
  const auto tuple = resolve_level_resource_tuple(level, root);
  if (!tuple.has_value()) {
    return false;
  }

  const auto tileset_path = root / tuple->tileset_filename;
  const auto bytes = load_file_bytes(tileset_path);
  if (!bytes.has_value()) {
    return false;
  }

  const auto decoded = decode_level_tileset(*bytes);
  if (!decoded.has_value()) {
    return false;
  }

  state.level_tileset = decoded->tiles;
  state.tile_hazard_bounds = decoded->hazard_bounds;
  state.tile_ceiling_threshold = decoded->ceiling_threshold;
  state.tile_water_threshold =
      static_cast<std::int16_t>(decoded->hazard_bounds[1]);
  state.has_loaded_tile_thresholds = true;

  state.level_sprites.clear();
  state.level_sprite_offsets.clear();
  if (!tuple->sprite_sheet_filename.empty()) {
    const auto sprite_path = root / tuple->sprite_sheet_filename;
    if (const auto sprite_bytes = load_file_bytes(sprite_path);
        sprite_bytes.has_value()) {
      std::vector<std::uint16_t> offsets;
      if (const auto decoded_sprites = decode_masked_sprite_sheet_with_offsets(
              std::span<const std::uint8_t>(*sprite_bytes), offsets);
          decoded_sprites.has_value() && !decoded_sprites->empty()) {
        state.level_sprites = *decoded_sprites;
        state.level_sprite_offsets = std::move(offsets);
      }
    }
  }

  state.level_script_bytes.clear();
  if (!tuple->script_filename.empty()) {
    const auto script_path = root / tuple->script_filename;
    if (const auto script_bytes = load_file_bytes(script_path);
        script_bytes.has_value()) {
      if (const auto decoded_script = decode_level_script_payload(
              std::span<const std::uint8_t>(*script_bytes));
          decoded_script.has_value()) {
        state.level_script_bytes = *decoded_script;
      }
    }
  }

  return true;
}

} // namespace

std::optional<RoomTableHeader>
parse_room_table_header(std::span<const std::uint8_t> bytes) {
  if (bytes.size() < 4) {
    return std::nullopt;
  }

  const std::uint16_t room_count = read_u16(bytes, 0);
  if (room_count == 0) {
    return std::nullopt;
  }

  RoomTableHeader header{};
  header.room_count = room_count;
  header.level_id = static_cast<std::uint16_t>(
      bytes[2] | (static_cast<std::uint16_t>(bytes[3]) << 8));
  return header;
}

std::optional<RoomLoadSpec>
resolve_room_load_spec(const std::filesystem::path &source_path,
                       std::span<const std::uint8_t> bytes, std::uint16_t level,
                       std::uint16_t room, ResourceAssetKind asset_kind) {
  if (bytes.size() < kRoomTableOffset + kRoomEntrySize) {
    return std::nullopt;
  }

  std::optional<RoomTableHeader> room_header = parse_room_table_header(bytes);
  const std::uint16_t file_level = static_cast<std::uint16_t>(
      bytes[2] | (static_cast<std::uint16_t>(bytes[3]) << 8));

  if (room_header.has_value()) {
    if (room_header->room_count == 0) {
      return std::nullopt;
    }
    if (room >= room_header->room_count) {
      return std::nullopt;
    }
    if (room_header->level_id != 0 && room_header->level_id != level) {
      return std::nullopt;
    }
  } else if (file_level != level && file_level != 0) {
    return std::nullopt;
  }

  const std::size_t room_entry_offset =
      kRoomTableOffset + static_cast<std::size_t>(room) * kRoomEntrySize;
  if (room_entry_offset > bytes.size() - kRoomEntrySize) {
    return std::nullopt;
  }

  const std::optional<FrdataRoomEntry> room_entry =
      decode_frdata_room_entry(bytes, room_entry_offset);
  if (!room_entry.has_value() || room_entry->tile_w == 0 ||
      room_entry->tile_h == 0 || room_entry->tile_w == kSentinelEntry ||
      room_entry->tile_h == kSentinelEntry ||
      room_entry->rle_data_off == kSentinelEntry) {
    return std::nullopt;
  }

  RoomLoadSpec spec;
  spec.source_path = source_path;
  spec.level = level;
  spec.room = room;
  spec.room_count = room_header.has_value() ? room_header->room_count : 0;
  spec.level_id = room_header.has_value() ? room_header->level_id : file_level;
  spec.asset_kind = asset_kind;
  spec.table_offset = kRoomTableOffset;
  spec.room_entry_offset = room_entry_offset;
  spec.resource_offset =
      asset_kind == ResourceAssetKind::RoomTable
          ? room_entry_offset
          : static_cast<std::size_t>(room_entry->rle_data_off);
  spec.room_entry = *room_entry;

  if (asset_kind == ResourceAssetKind::RoomPayload &&
      spec.resource_offset >= bytes.size()) {
    return std::nullopt;
  }

  return spec;
}

std::optional<FrdataRoomEntry>
decode_frdata_room_entry(std::span<const std::uint8_t> bytes,
                         std::size_t offset) {
  constexpr std::size_t kFrdataRoomEntrySize = 6;

  if (bytes.size() < kFrdataRoomEntrySize ||
      offset > bytes.size() - kFrdataRoomEntrySize) {
    return std::nullopt;
  }

  FrdataRoomEntry entry;
  entry.tile_w =
      static_cast<std::uint16_t>(bytes[offset] | (bytes[offset + 1] << 8));
  entry.tile_h =
      static_cast<std::uint16_t>(bytes[offset + 2] | (bytes[offset + 3] << 8));
  entry.rle_data_off =
      static_cast<std::uint16_t>(bytes[offset + 4] | (bytes[offset + 5] << 8));
  return entry;
}

std::optional<std::vector<std::uint16_t>>
build_room_row_pointer_table(std::span<const std::uint8_t> decoded_room_bytes,
                             std::uint16_t tile_h) {
  const std::size_t table_size = static_cast<std::size_t>(tile_h) * 2;
  if (kRoomRowPointerMapOffset > decoded_room_bytes.size() ||
      decoded_room_bytes.size() - kRoomRowPointerMapOffset < table_size) {
    return std::nullopt;
  }

  std::vector<std::uint16_t> row_pointers(tile_h, 0);
  for (std::uint16_t y = 0; y < tile_h; ++y) {
    const std::size_t off =
        kRoomRowPointerMapOffset + static_cast<std::size_t>(y) * 2;
    row_pointers[y] = static_cast<std::uint16_t>(
        decoded_room_bytes[off] | (decoded_room_bytes[off + 1] << 8));
  }
  return row_pointers;
}

std::optional<std::vector<std::uint8_t>>
extract_room_tile_data(std::span<const std::uint8_t> decoded_room_bytes,
                       std::uint16_t tile_w, std::uint16_t tile_h) {
  const std::size_t tile_count =
      static_cast<std::size_t>(tile_w) * static_cast<std::size_t>(tile_h);
  if (tile_count == 0 || tile_count > decoded_room_bytes.size()) {
    return std::nullopt;
  }

  return std::vector<std::uint8_t>(decoded_room_bytes.begin(),
                                   decoded_room_bytes.begin() +
                                       static_cast<std::ptrdiff_t>(tile_count));
}

bool validate_room_tile_indices_for_tileset(
    std::span<const std::uint8_t> room_tile_data,
    std::size_t tileset_tile_count) {
  if (tileset_tile_count == 0) {
    return true;
  }

  return std::all_of(room_tile_data.begin(), room_tile_data.end(),
                     [tileset_tile_count](std::uint8_t tile_index) {
                       return static_cast<std::size_t>(tile_index) <
                              tileset_tile_count;
                     });
}

std::optional<std::vector<MappedObject12>>
decode_room_mapped_objects(std::span<const std::uint8_t> decoded_room_bytes) {
  if (decoded_room_bytes.size() < kMappedObjectCountOffset + 2) {
    return std::vector<MappedObject12>{};
  }

  const std::uint16_t count =
      read_u16(decoded_room_bytes, kMappedObjectCountOffset);
  if (count == 0 || count == kSentinelEntry) {
    return std::vector<MappedObject12>{};
  }

  const std::size_t needed_size =
      kMappedObjectTableOffset +
      static_cast<std::size_t>(count) * kMappedObjectRecordSize;
  if (needed_size > decoded_room_bytes.size()) {
    return std::nullopt;
  }

  std::vector<MappedObject12> mapped_objects;
  mapped_objects.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    const std::size_t off =
        kMappedObjectTableOffset + i * kMappedObjectRecordSize;

    MappedObject12 obj{};
    obj.room_x = read_u16(decoded_room_bytes, off + 0);
    obj.room_y = read_u16(decoded_room_bytes, off + 2);
    obj.descriptor_ptr = read_u16(decoded_room_bytes, off + 4);
    obj.state_flags = read_u16(decoded_room_bytes, off + 6);
    obj.world_x = read_u16(decoded_room_bytes, off + 8);
    obj.world_y = read_u16(decoded_room_bytes, off + 10);

    if (obj.room_x == kSentinelEntry && obj.room_y == kSentinelEntry &&
        obj.descriptor_ptr == kSentinelEntry &&
        obj.state_flags == kSentinelEntry && obj.world_x == kSentinelEntry &&
        obj.world_y == kSentinelEntry) {
      continue;
    }

    mapped_objects.push_back(obj);
  }

  return mapped_objects;
}

std::vector<std::uint16_t>
build_linear_row_pointer_table(std::uint16_t tile_w, std::uint16_t tile_h) {
  std::vector<std::uint16_t> row_pointers(tile_h, 0);
  for (std::uint16_t y = 0; y < tile_h; ++y) {
    row_pointers[y] = static_cast<std::uint16_t>(
        static_cast<std::size_t>(y) * static_cast<std::size_t>(tile_w));
  }
  return row_pointers;
}

std::vector<MappedObject12>
build_mapped_objects_from_level_data(const LevelRuntimeData *level_data,
                                     std::uint16_t level, std::uint16_t room) {
  (void)level_data;
  (void)level;
  (void)room;
  // All 250 authentic collectible items from CS:0x0AF0 live in
  // state.world_items / state.room_items (built by build_room_collectibles).
  // Enemies (List C) live in state.room_monsters; doorways (List A) are NOT
  // entities.
  return {};
}

void load_room_effect_script_and_trigger_ranges(
    RuntimeState &state, bool allow_fallback_anchor = true) {
  state.room_event_anchor = RoomEventAnchorState{};
  state.room_event_script = RoomEventScriptState{};

  state.room_event_script.loaded =
      !state.room_resource_bytes.empty() || !state.level_script_bytes.empty();
  state.room_event_script.raw_script_bytes = state.room_resource_bytes;
  state.room_event_script.raw_trigger_bytes = state.room_resource_bytes;
  state.room_event_script.decoded_script_bytes = state.level_script_bytes;

  if (!allow_fallback_anchor || state.mapped_objects.empty()) {
    return;
  }

  const auto event_object =
      std::find_if(state.mapped_objects.begin(), state.mapped_objects.end(),
                   [](const MappedObject12 &object) {
                     return (object.state_flags & 0x0001U) != 0U;
                   });

  const MappedObject12 &anchor_source =
      event_object != state.mapped_objects.end() ? *event_object
                                                 : state.mapped_objects.front();

  state.room_event_anchor.active = true;
  state.room_event_anchor.x = static_cast<std::int16_t>(anchor_source.world_x);
  state.room_event_anchor.y = static_cast<std::int16_t>(anchor_source.world_y);
  state.room_event_anchor.descriptor_ptr = anchor_source.descriptor_ptr;
  state.room_event_anchor.velocity_x =
      static_cast<std::int16_t>((state.current_room % 2U) == 0U ? 1 : -1);
  state.room_event_anchor.velocity_y =
      static_cast<std::int16_t>((state.current_level % 2U) == 0U ? 1 : -1);
}

bool load_room_tilemap_from_resource_buffer(RuntimeState &state,
                                            std::span<const std::uint8_t> bytes,
                                            std::uint16_t level,
                                            std::uint16_t room) {
  const std::optional<RoomLoadSpec> spec = resolve_room_load_spec(
      {}, bytes, level, room, ResourceAssetKind::RoomPayload);
  if (!spec.has_value()) {
    return false;
  }

  SignedRleResult decoded;
  try {
    decoded = decode_signed_rle(bytes.subspan(spec->resource_offset));
  } catch (...) {
    return false;
  }
  const std::size_t tile_count =
      static_cast<std::size_t>(spec->room_entry.tile_w) *
      static_cast<std::size_t>(spec->room_entry.tile_h);
  const bool has_embedded_metadata = decoded.bytes.size() > tile_count;
  const std::optional<std::vector<std::uint16_t>> row_pointers =
      has_embedded_metadata
          ? build_room_row_pointer_table(decoded.bytes, spec->room_entry.tile_h)
          : std::optional<std::vector<std::uint16_t>>(
                build_linear_row_pointer_table(spec->room_entry.tile_w,
                                               spec->room_entry.tile_h));
  if (!row_pointers.has_value()) {
    return false;
  }

  const auto room_tile_data = extract_room_tile_data(
      decoded.bytes, spec->room_entry.tile_w, spec->room_entry.tile_h);
  if (!room_tile_data.has_value()) {
    return false;
  }
  if (!validate_room_tile_indices_for_tileset(*room_tile_data,
                                              state.level_tileset.size())) {
    return false;
  }

  // DOS 1000:1B8D..1B93: only run map_parse_room_header (6-crystal L5 check)
  // when [0x6FA] != AX (the level actually changes).
  const bool level_changed = (state.current_level != level);
  state.current_level = level;
  state.current_room = room;
  if (level_changed) {
    update_level5_crystal_progression(state, level);
  }
  state.projectiles.clear();
  state.projectile_impact_sparks.clear();
  state.level_data = get_level_runtime_data(level);
  state.room_entry = spec->room_entry;
  state.room_grid.tile_w = spec->room_entry.tile_w;
  state.room_grid.tile_h = spec->room_entry.tile_h;
  state.room_grid.row_pointers = *row_pointers;
  state.room_grid.tile_data = *room_tile_data;
  std::vector<std::uint8_t> resource_bytes(bytes.begin(), bytes.end());
  state.room_resource_bytes = std::move(resource_bytes);

  if (has_embedded_metadata) {
    const auto mapped_objects = decode_room_mapped_objects(decoded.bytes);
    state.mapped_objects =
        mapped_objects.value_or(std::vector<MappedObject12>{});
    state.room_monsters.clear();
  } else {
    state.mapped_objects =
        build_mapped_objects_from_level_data(state.level_data, level, room);
    populate_room_monsters_from_level_data(state);
  }
  build_room_collectibles(state);
  hydrate_entity_runtime_for_room(state);
  load_room_effect_script_and_trigger_ranges(state, has_embedded_metadata);
  init_room_vehicles(state);

  return true;
}

bool load_room_tilemap_from_resource_file(
    RuntimeState &state, const std::filesystem::path &source_path,
    std::span<const std::uint8_t> bytes, std::uint16_t level,
    std::uint16_t room) {
  const std::optional<RoomLoadSpec> spec = resolve_room_load_spec(
      source_path, bytes, level, room, ResourceAssetKind::RoomPayload);
  if (!spec.has_value()) {
    return false;
  }

  SignedRleResult decoded;
  try {
    decoded = decode_signed_rle(bytes.subspan(spec->resource_offset));
  } catch (...) {
    return false;
  }
  const std::size_t tile_count =
      static_cast<std::size_t>(spec->room_entry.tile_w) *
      static_cast<std::size_t>(spec->room_entry.tile_h);
  const bool has_embedded_metadata = decoded.bytes.size() > tile_count;
  const std::optional<std::vector<std::uint16_t>> row_pointers =
      has_embedded_metadata
          ? build_room_row_pointer_table(decoded.bytes, spec->room_entry.tile_h)
          : std::optional<std::vector<std::uint16_t>>(
                build_linear_row_pointer_table(spec->room_entry.tile_w,
                                               spec->room_entry.tile_h));
  if (!row_pointers.has_value()) {
    return false;
  }

  const auto room_tile_data = extract_room_tile_data(
      decoded.bytes, spec->room_entry.tile_w, spec->room_entry.tile_h);
  if (!room_tile_data.has_value()) {
    return false;
  }
  if (!validate_room_tile_indices_for_tileset(*room_tile_data,
                                              state.level_tileset.size())) {
    return false;
  }

  // DOS 1000:1B8D..1B93: only run map_parse_room_header (6-crystal L5 check)
  // when [0x6FA] != AX (the level actually changes).
  const bool level_changed = (state.current_level != level);
  state.current_level = level;
  state.current_room = room;
  if (level_changed) {
    update_level5_crystal_progression(state, level);
  }
  state.projectiles.clear();
  state.projectile_impact_sparks.clear();
  state.level_data = get_level_runtime_data(level);
  state.room_entry = spec->room_entry;
  state.room_grid.tile_w = spec->room_entry.tile_w;
  state.room_grid.tile_h = spec->room_entry.tile_h;
  state.room_grid.row_pointers = *row_pointers;
  state.room_grid.tile_data = *room_tile_data;
  std::vector<std::uint8_t> resource_bytes(bytes.begin(), bytes.end());
  state.room_resource_bytes = std::move(resource_bytes);

  if (has_embedded_metadata) {
    const auto mapped_objects = decode_room_mapped_objects(decoded.bytes);
    state.mapped_objects =
        mapped_objects.value_or(std::vector<MappedObject12>{});
    state.room_monsters.clear();
  } else {
    state.mapped_objects =
        build_mapped_objects_from_level_data(state.level_data, level, room);
    populate_room_monsters_from_level_data(state);
  }
  build_room_collectibles(state);
  hydrate_entity_runtime_for_room(state);
  load_room_effect_script_and_trigger_ranges(state, has_embedded_metadata);
  init_room_vehicles(state);

  return true;
}

bool try_load_room_payload_from_file(RuntimeState &state,
                                     const std::filesystem::path &source_path,
                                     std::uint16_t level, std::uint16_t room) {
  const auto bytes = load_file_bytes(source_path);
  if (!bytes.has_value()) {
    return false;
  }

  RuntimeState candidate_state = state;
  if (load_room_tilemap_from_resource_file(candidate_state, source_path, *bytes,
                                           level, room)) {
    candidate_state.room_resource_bytes = *bytes;
    state = std::move(candidate_state);
    return true;
  }
  return false;
}

bool load_room_tilemap_from_asset_root(RuntimeState &state,
                                       const std::filesystem::path &root,
                                       std::uint16_t level,
                                       std::uint16_t room) {
  const auto tuple = resolve_level_resource_tuple(level, root);
  if (tuple.has_value()) {
    const auto exact_room_path = root / tuple->room_layout_filename;
    RuntimeState candidate_state = state;
    if (try_load_level_tileset_for_root(candidate_state, root, level) &&
        try_load_room_payload_from_file(candidate_state, exact_room_path, level,
                                        room)) {
      state = std::move(candidate_state);
      return true;
    }
  }

  const auto candidates = discover_room_payload_candidates(root);
  return std::any_of(candidates.begin(), candidates.end(),
                     [&](const std::filesystem::path &candidate) {
                       return try_load_room_payload_from_file(state, candidate,
                                                              level, room);
                     });
}

std::optional<std::vector<std::uint8_t>>
decode_level_script(std::span<const std::uint8_t> payload) {
  if (payload.size() != kLevelScriptBlockSize) {
    return std::nullopt;
  }
  std::vector<std::uint8_t> out(payload.size());
  std::transform(payload.begin(), payload.end(), out.begin(),
                 [](std::uint8_t b) {
                   return static_cast<std::uint8_t>(b ^ kLevelScriptXorKey);
                 });
  return out;
}

std::optional<std::vector<std::uint8_t>>
decode_level_script_payload(std::span<const std::uint8_t> payload) {
  if (payload.empty() || payload.size() > kLevelScriptBlockSize) {
    return std::nullopt;
  }
  if (payload.size() == kLevelScriptBlockSize) {
    return decode_level_script(payload);
  }
  std::vector<std::uint8_t> block(kLevelScriptBlockSize, kLevelScriptXorKey);
  std::copy(payload.begin(), payload.end(), block.begin());
  return decode_level_script(block);
}

std::optional<std::uint16_t>
level_script_offset(std::span<const std::uint8_t> decoded, std::size_t index) {
  const std::size_t at = index * 2;
  if (at + 2 > decoded.size()) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>(decoded[at] | (decoded[at + 1] << 8));
}

std::optional<ScriptDialogMessage>
extract_level_script_message(std::span<const std::uint8_t> decoded_script,
                             std::size_t message_index) {
  const auto first_off_opt = level_script_offset(decoded_script, 0);
  if (!first_off_opt.has_value()) {
    return std::nullopt;
  }
  const std::size_t first_off = *first_off_opt;
  if (first_off < 2 || first_off > decoded_script.size() ||
      (first_off % 2) != 0) {
    return std::nullopt;
  }
  const std::size_t max_messages = first_off / 2;
  if (message_index >= max_messages) {
    return std::nullopt;
  }

  const auto msg_off_opt = level_script_offset(decoded_script, message_index);
  if (!msg_off_opt.has_value()) {
    return std::nullopt;
  }
  const std::size_t msg_off = *msg_off_opt;
  if (msg_off < first_off || msg_off + 2 > decoded_script.size()) {
    return std::nullopt;
  }

  const std::uint8_t w = decoded_script[msg_off];
  const std::uint8_t h = decoded_script[msg_off + 1];
  if (w < 3 || h < 3 || w > 40 || h > 25) {
    return std::nullopt;
  }

  const std::size_t inner_w = static_cast<std::size_t>(w - 2);
  const std::size_t inner_h = static_cast<std::size_t>(h - 2);
  const std::size_t char_count = inner_w * inner_h;
  if (msg_off + 2 + char_count > decoded_script.size()) {
    return std::nullopt;
  }

  ScriptDialogMessage msg{};
  msg.width_cells = w;
  msg.height_cells = h;
  msg.lines.reserve(inner_h);

  const auto chars = decoded_script.subspan(msg_off + 2, char_count);
  for (std::size_t r = 0; r < inner_h; ++r) {
    const auto row_span = chars.subspan(r * inner_w, inner_w);
    std::string line(reinterpret_cast<const char *>(row_span.data()), inner_w);
    msg.lines.push_back(line);
    if (r > 0) {
      msg.text.push_back('\n');
    }
    msg.text.append(line);
  }

  return msg;
}

std::optional<TileTriggerRange>
parse_tile_trigger_range(std::span<const std::uint8_t> bytes,
                         std::size_t offset) {
  if (offset + 2 > bytes.size()) {
    return std::nullopt;
  }
  TileTriggerRange r;
  r.min_tile = bytes[offset];
  r.max_tile = bytes[offset + 1];
  if (r.max_tile < r.min_tile) {
    return std::nullopt;
  }
  const std::size_t count =
      static_cast<std::size_t>(r.max_tile - r.min_tile) + 1;
  if (offset + 2 + count > bytes.size()) {
    return std::nullopt;
  }
  r.values.assign(bytes.begin() + offset + 2,
                  bytes.begin() + offset + 2 + count);
  return r;
}

std::optional<std::uint8_t> evaluate_tile_trigger(const TileTriggerRange &range,
                                                  std::uint8_t tile_id) {
  if (tile_id < range.min_tile || tile_id > range.max_tile) {
    return std::nullopt;
  }
  const std::size_t idx = tile_id - range.min_tile;
  if (idx >= range.values.size()) {
    return std::nullopt;
  }
  return range.values[idx];
}

void init_room_vehicles(RuntimeState &state) {
  state.carrier = CarrierState{};
  if (state.current_level == 2U && state.current_room == 0U) {
    state.carrier.state = 1U;
    state.carrier.phase = 2U;
    state.carrier.vel_x = 0;
    state.carrier.x = 0xB0;
    state.carrier.y = 0xE0;
  }

  state.minecart = MinecartState{};
  if (state.current_level == 9U && state.current_room == 0U) {
    state.minecart.state = 1U;
    state.minecart.vel_y_dir = 0;
    state.minecart.vel_y = 0;
    state.minecart.x = 0x558;
    state.minecart.y = 0x20;
  }

  state.transient_tile_effects = {};
  state.crystal_shatter_effect = CrystalShatterEffect{};
  state.screen_shake_ticks = 0U;
}

void init_room_entry_mounted_vehicles(RuntimeState &state) {
  if (state.current_level == 2U && state.current_room == 1U &&
      state.player.x == 0) {
    state.carrier.state = 2U;
    state.carrier.phase = 2U;
    state.carrier.vel_x = 8;
    state.carrier.x = 0;
    state.carrier.y = 0x20;
  }
  if (state.current_level == 9U && state.current_room == 1U &&
      state.player.x == 0) {
    state.minecart.state = 2U;
    state.minecart.vel_y_dir = 0;
    state.minecart.vel_y = 0;
    state.minecart.x = 0;
    state.minecart.y = 0xC0;
  }
}

void execute_dos_room_spawn_reset(RuntimeState &state, std::uint16_t level,
                                  std::uint16_t room, std::int16_t spawn_x,
                                  std::int16_t spawn_y,
                                  bool force_level_reload) {
  // 1000:227B..2280: hud_draw_digits (1000:3AA0) & hud_draw_keys (1000:3A92).
  state.player.fireball_meter_counter = 0U;
  state.player.shield_meter_subbars = 0U;

  // 1000:2281..2293: shield refill countdown = 12, fuel floor = 25 (0x0205).
  state.player.shield_fill_countdown = 12U;
  state.player.hp = 12U;
  state.comic_hp = 12U;
  if (state.player.fuel < 25U) {
    state.player.fuel = 25U;
  }

  // 1000:22A1..22B6: restore spawn coordinates; preserve facing_right [0x218]
  // and is_swimming [0x219].
  const std::int16_t aligned_x = align_player_x_to_grid(spawn_x);
  state.player.x = aligned_x;
  state.player.y = spawn_y;
  state.room_entrance_x = aligned_x;
  state.room_entrance_y = spawn_y;
  state.comic_x = aligned_x;
  state.comic_y = spawn_y;

  // 1000:22B9..22EE: reset all transient player and room-effect state.
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.is_physics_active = false;
  state.player.wand_action_active = false;
  state.player.pickaxe_action_active = false;
  state.player.action_lock_ticks = 0U;
  state.player.is_hover_active = false;
  state.dropped_item_timer = 0U;
  state.dropped_item_room_slot = 0xFFFFU;
  state.player.weapon_cooldown = 0U;
  state.player.overlay_ticks = 0U;
  state.player.overlay_active = false;
  state.player.overlay_required_item_ptr = 0U;
  state.ui.npc_dialog_active = false;
  state.player.drop_through_ticks = 0U;
  state.player.splash_overlay = SplashOverlayState{};
  state.transient_tile_effects = {};
  state.player.death_freeze_ticks = 0U;
  state.player.pedestal_suppress = false;
  state.player.teleport_on_land = false;
  state.screen_shake_ticks = 0U;
  state.player.can_land_on_platform = true;
  state.player.active_action_mode = kActionModeBlaster;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  state.player.animation_frame = 0U;
  state.player.animation_ticks = 0U;

  state.projectiles.clear();
  state.projectile_impact_sparks.clear();
  state.enemy_projectiles = {};
  state.door_animation = DoorAnimationState{};
  state.pending_room_transition.reset();
  state.flags.level_transition_pending = false;
  state.transition_state = RoomTransitionState{};

  // 1000:22F0..22FD: synchronous map_load_room (1000:2329 / 1000:41EF set
  // [0x6FA] = 0xFFFF when force_level_reload is requested).
  const bool level_changed =
      force_level_reload || (state.current_level != level);
  if (force_level_reload) {
    state.current_level = 0xFFFFU;
  }

  bool loaded = false;
  if (!state.assets_root.empty()) {
    loaded = load_room_tilemap_from_asset_root(state, state.assets_root, level,
                                               room);
  }
  if (!loaded && !state.room_resource_bytes.empty()) {
    loaded = load_room_tilemap_from_resource_buffer(
        state, state.room_resource_bytes, level, room);
  }
  if (!loaded) {
    state.current_level = level;
    state.current_room = room;
    state.level_data = get_level_runtime_data(level);
    if (level_changed) {
      update_level5_crystal_progression(state, level);
    }
    build_room_collectibles(state);
    init_room_vehicles(state);
    state.runtime_slots.clear();
    state.active_entities.clear();
  }

  // 1000:2300 -> 1000:18E0 spr_render_player: mounted vehicles, clamped
  // camera, and viewport monster slot rebuild.
  init_room_entry_mounted_vehicles(state);
  const std::int32_t vp_w =
      state.bezel_frame.has_value()
          ? kPlayfieldWidth
          : static_cast<std::int32_t>(EgaPlanarSurface::kDefaultWidthPixels);
  const std::int32_t vp_h =
      state.bezel_frame.has_value()
          ? kPlayfieldHeight
          : static_cast<std::int32_t>(EgaPlanarSurface::kDefaultHeightRows);
  camera_update_x_follow_comic_clamped(
      state, vp_w,
      std::max<std::int32_t>(
          0, static_cast<std::int32_t>(state.room_grid.tile_w) * 16),
      kCameraCenterOffsetX);
  camera_update_y_follow_comic_clamped(
      state, vp_h,
      std::max<std::int32_t>(
          0, static_cast<std::int32_t>(state.room_grid.tile_h) * 16),
      kCameraCenterOffsetY);
  ent_build_room_monster_slots_for_viewport(state);

  // 1000:2311..231F: new-game beam-in when DS:0x0220 == 0xFF.
  if (state.story_script_progress == 0xFFU) {
    state.story_script_progress = 0U;
    state.door_animation = DoorAnimationState{
        .phase = DoorAnimationPhase::TeleportBeamIn,
        .tick = 0U,
        .set_pedestal_suppress_on_finish = false,
    };
  }
}

} // namespace comic2
