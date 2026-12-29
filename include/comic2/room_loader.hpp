#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

#include "comic2/game_state.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/types.hpp"

namespace comic2 {

struct RoomTableHeader {
  std::uint16_t room_count = 0;
  std::uint16_t level_id = 0;

  bool operator==(const RoomTableHeader &) const = default;
};

std::optional<RoomTableHeader>
parse_room_table_header(std::span<const std::uint8_t> bytes);

struct RoomLoadSpec {
  std::filesystem::path source_path;
  std::uint16_t level = 0;
  std::uint16_t room = 0;
  std::uint16_t room_count = 0;
  std::uint16_t level_id = 0;
  ResourceAssetKind asset_kind = ResourceAssetKind::RoomPayload;
  std::size_t table_offset = 0x04;
  std::size_t room_entry_offset = 0;
  std::size_t resource_offset = 0;
  FrdataRoomEntry room_entry{};

  bool operator==(const RoomLoadSpec &) const = default;
};

std::optional<RoomLoadSpec> resolve_room_load_spec(
    const std::filesystem::path &source_path,
    std::span<const std::uint8_t> bytes, std::uint16_t level,
    std::uint16_t room,
    ResourceAssetKind asset_kind = ResourceAssetKind::RoomPayload);

std::optional<FrdataRoomEntry>
decode_frdata_room_entry(std::span<const std::uint8_t> bytes,
                         std::size_t offset);

std::optional<std::vector<std::uint16_t>>
build_room_row_pointer_table(std::span<const std::uint8_t> decoded_room_bytes,
                             std::uint16_t tile_h);

std::optional<std::vector<MappedObject12>>
decode_room_mapped_objects(std::span<const std::uint8_t> decoded_room_bytes);

// FR###.3 payload (0xC00 bytes) is XOR-0x25 encoded (io_read_xor25_block_9ec0).
inline constexpr std::size_t kLevelScriptBlockSize = 0x0C00;
inline constexpr std::uint8_t kLevelScriptXorKey = 0x25;

std::optional<std::vector<std::uint8_t>>
decode_level_script(std::span<const std::uint8_t> payload);

// Prepares a 0x0C00 (3072 byte) block from script file bytes (matching DOS
// io_read_xor25_block_9ec0), padding unread bytes with 0x25 (so decrypted tail
// is zeroed), and applies XOR-0x25 decoding. Returns std::nullopt if payload is
// empty or exceeds kLevelScriptBlockSize.
std::optional<std::vector<std::uint8_t>>
decode_level_script_payload(std::span<const std::uint8_t> payload);

// Script block starts with u16 offsets (relative to block start), indexed
// by message id (see ent_process_interaction_script_and_queue_message).
std::optional<std::uint16_t>
level_script_offset(std::span<const std::uint8_t> decoded, std::size_t index);

// Decoded FR###.3 message record ([width_cells][height_cells][inner text
// rows]).
struct ScriptDialogMessage {
  std::uint8_t width_cells = 0;
  std::uint8_t height_cells = 0;
  std::vector<std::string> lines;
  std::string text;

  bool operator==(const ScriptDialogMessage &) const = default;
};

std::optional<ScriptDialogMessage>
extract_level_script_message(std::span<const std::uint8_t> decoded_script,
                             std::size_t message_index);

// Per-level tile-ID trigger range (load_room_effect_script_and_trigger_ranges,
// 1000:1990). Layout: [min_tile][max_tile][max-min+1 spawn-type bytes].
// Three tables exist per level: touch (byte_256AA), projectile impact
// (byte_256B6) and mode-2 collision (byte_256C2). A tile in [min,max] spawns
// transient slot type values[tile - min] (ent_spawn_transient_slot).
struct TileTriggerRange {
  std::uint8_t min_tile = 0;
  std::uint8_t max_tile = 0;
  std::vector<std::uint8_t> values;

  bool operator==(const TileTriggerRange &) const = default;
};

std::optional<TileTriggerRange>
parse_tile_trigger_range(std::span<const std::uint8_t> bytes,
                         std::size_t offset = 0);

std::optional<std::uint8_t> evaluate_tile_trigger(const TileTriggerRange &range,
                                                  std::uint8_t tile_id);

bool load_room_tilemap_from_resource_buffer(RuntimeState &state,
                                            std::span<const std::uint8_t> bytes,
                                            std::uint16_t level,
                                            std::uint16_t room);

bool load_room_tilemap_from_resource_file(
    RuntimeState &state, const std::filesystem::path &source_path,
    std::span<const std::uint8_t> bytes, std::uint16_t level,
    std::uint16_t room);

bool load_room_tilemap_from_asset_root(RuntimeState &state,
                                       const std::filesystem::path &root,
                                       std::uint16_t level, std::uint16_t room);

void init_room_vehicles(RuntimeState &state);
void init_room_entry_mounted_vehicles(RuntimeState &state);

// DOS spr_animate_player (1000:227B..2320) and spr_set_player_frame
// (1000:2323..233E): synchronous room reload, full transient/player reset
// (preserving facing_right [0x218] and is_swimming [0x219]), fuel floor 25,
// 12-tick shield refill, camera clamp, and monster slot rebuild.
void execute_dos_room_spawn_reset(RuntimeState &state, std::uint16_t level,
                                  std::uint16_t room, std::int16_t spawn_x,
                                  std::int16_t spawn_y,
                                  bool force_level_reload = false);

} // namespace comic2
