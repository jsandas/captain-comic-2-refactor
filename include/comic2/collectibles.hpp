#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "comic2/resource_formats.hpp"
#include "comic2/types.hpp"

namespace comic2 {

struct RuntimeState;

inline constexpr std::size_t kCollectibleItemCount = 250U;
inline constexpr std::size_t kInventorySlotCount = 13U;
inline constexpr std::size_t kMaxRoomCollectibles = 50U;
inline constexpr std::uint16_t kInventorySelectorSpriteOffset = 0xA334U;
inline constexpr std::uint16_t kCollectibleLevelCollected = 0xFFFFU;
inline constexpr std::uint16_t kCollectibleLevelDestroyed = 0xFFFEU;
inline constexpr std::uint16_t kCollectibleHiddenFlag = 0x8000U;
inline constexpr std::uint8_t kDroppedItemCooldownTicks = 20U;

// Canonical 250-entry collectible table from unpacked.exe CS:0x0AF0..0x16A7.
const std::array<CollectibleItem12, kCollectibleItemCount> &
default_world_collectibles() noexcept;

// Human-readable name for any of the 41 SEG_STACK collectible/HUD item sprites.
std::string_view collectible_item_name(std::uint16_t sprite_offset) noexcept;

// Lookup decoded 16x16 masked EGA sprite by SEG_STACK offset (0x9C12..0xB902).
const MaskedSpriteRecord *
find_collectible_item_sprite(std::uint16_t sprite_offset);

// Reset world_items, room_items, inventory_slots (-1), clock_placed, and drop
// cooldown state to authentic new-game defaults.
void reset_world_collectibles(RuntimeState &state);

// Populate state.room_items (DS:0x0700) from state.world_items for the current
// (current_level, current_room), mirroring map_spawn_room_entities 1000:1AC2.
void build_room_collectibles(RuntimeState &state);

// Clear bit 15 (hidden inside breakable tile) on room_items matching (x, y),
// mirroring 1000:4579..459A.
void reveal_room_collectibles_at(RuntimeState &state, std::int16_t x,
                                 std::int16_t y);

// Flip negative Y coordinates to positive magnitudes in active room_items
// (DS:0x0700) so boss reward crystals become visible and collectible after boss
// defeat (1000:48D4..48EC). Never mutates persistent world_items (CS:0x0AF0).
void unhide_boss_room_collectibles(RuntimeState &state);

// Additively synchronize equipment and key flags for world_items records that
// are currently held (level == 0xFFFFU). Used after loading a savegame.
void sync_collected_world_item_flags(RuntimeState &state);

// Mark a world_items record as collected, hide any matching floor copy in
// room_items, sync raw save bytes, and idempotently insert it into the first
// empty bottom inventory slot (DS:0x0239). Returns true if already held or
// newly inserted, false if all 13 slots are full.
bool grant_world_collectible_to_inventory(
    RuntimeState &state, std::size_t rec_idx,
    std::uint16_t override_sprite_offset = 0U);

// Per-tick collectible overlap detection and pickup handler dispatch
// (1000:437B..451B, jump table CS:0x4367 handlers 0x00..0x09).
void update_room_collectibles(RuntimeState &state);

// Signed DOS 1000:350F..3514 check: story_script_progress (DS:0x0220) >= 5.
bool is_crystal_shatter_unlocked(const RuntimeState &state) noexcept;

// DOS 1000:1BFB..1C62 (check_word_is_ffff_or_0005 /
// update_level5_memory_signature): when entering Level 5 with all 6 Power
// Crystals collected or placed in Level 5, advance story_script_progress
// (DS:0x0220) to 5 so Stage 5 R0 doorway #2 unlocks (CS:0x93DD = 0xFFFF) and
// crystal shattering begins.
bool update_level5_crystal_progression(RuntimeState &state,
                                       std::uint16_t level_id);

// Execute the DOS 1000:3591..35DB / 1000:401B / 1000:409C Stage 14 crystal
// shatter sequence (FX at (item_x, item_y - 0x10), sound 0x9894, animation/lock
// reset, screen shake timer 0x14, crystal count increment, 6-crystal finale).
void trigger_crystal_shatter(RuntimeState &state, std::int16_t item_x,
                             std::int16_t item_y);

// Advance the 7-frame crystal shatter effect and DS:0x093B +/-2px screen shake.
void step_crystal_shatter_and_screen_shake(RuntimeState &state);

// Advance the blocking 6-crystal finale beam cutscene (1000:4073..4205) and
// queue the Level 0 Room 7 epilogue transition with story_script_progress = 6.
void step_finale_cutscene(RuntimeState &state);

// Attempt Mode 3 Wand transformation (or Stage 14 crystal shatter) on a visible
// room_items entry at (tx, ty), mirroring 1000:34C6..35CF. Returns true if a
// room_items entry matched.
bool try_transform_room_collectible(RuntimeState &state, std::int16_t tx,
                                    std::int16_t ty);

// Open the bottom 13-slot inventory selector bar (1000:2657..2679).
bool try_open_inventory_bar(RuntimeState &state);

// Step inventory selector navigation, close, and item drop (1000:46E6..486F).
void step_inventory_bar(RuntimeState &state);

// Advance the 20-tick dropped-item blink/pickup cooldown (1000:292B..2951).
void step_dropped_item_cooldown(RuntimeState &state);

} // namespace comic2
