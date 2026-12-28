#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace comic2 {

struct RuntimeState;
using GameState = RuntimeState;

#pragma pack(push, 1)

struct MappedObject12 {
  std::uint16_t room_x;
  std::uint16_t room_y;
  std::uint16_t descriptor_ptr;
  std::uint16_t state_flags;
  std::uint16_t world_x;
  std::uint16_t world_y;

  bool operator==(const MappedObject12 &) const = default;
};

// Authentic 12-byte collectible item record mirroring CS:0x0AF0..0x16A7
// (250 entries = 3,000 bytes, persisted verbatim at GAME.00x offset 0x0000).
struct CollectibleItem12 {
  std::uint16_t level = 0;         // +0x00 (0xFFFF=collected, 0xFFFE=destroyed)
  std::uint16_t room = 0;          // +0x02
  std::int16_t x = 0;              // +0x04
  std::int16_t y = 0;              // +0x06 (negative = hidden boss reward)
  std::uint16_t sprite_offset = 0; // +0x08 SEG_STACK offset (0x9C12..0xB902)
  std::uint16_t flags = 0;         // +0x0A bit 15=hidden, <0x80=handler 0..9,
                                   // >=0x80=inventory item (hi byte * 10 pts)

  bool operator==(const CollectibleItem12 &) const = default;
};
static_assert(sizeof(CollectibleItem12) == 12U,
              "CollectibleItem12 must be 12 bytes to match DOS CS:0x0AF0");

// Active room collectible record mirroring DS:0x0700 (8-byte entries, max 50).
struct ActiveRoomCollectible {
  std::int16_t x = 0; // -1 = collected or hidden during drop cooldown
  std::int16_t y = 0;
  std::uint16_t record_index = 0; // bits 0..14=world_items idx, bit 15=hidden
  std::uint16_t sprite_offset = 0;

  bool operator==(const ActiveRoomCollectible &) const = default;
};
static_assert(sizeof(ActiveRoomCollectible) == 8U,
              "ActiveRoomCollectible must be 8 bytes to match DOS DS:0x0700");

struct EnemyProjectileSlot {
  bool active = false;
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t vx = 0;
  std::int16_t vy = 0;
  std::uint8_t anim_frame = 0;
  std::uint8_t timer = 0;

  bool operator==(const EnemyProjectileSlot &) const = default;
};

struct ActiveEntity8 {
  std::int16_t x;
  std::int16_t y;
  std::uint16_t flags_or_slot;
  std::uint16_t sprite_or_obj;

  bool operator==(const ActiveEntity8 &) const = default;
};

struct RuntimeEntitySlot32 {
  std::uint16_t hitbox_w;
  std::uint16_t hitbox_h;
  std::uint16_t type_flags;
  std::uint16_t behavior_state;
  std::uint16_t anim_span;
  std::uint16_t anim_period;
  std::uint16_t unknown_0c;
  std::uint16_t unknown_0e;
  std::int16_t x;
  std::int16_t y;
  std::int16_t param_a;
  std::int16_t param_b;
  std::uint16_t dir_toggle;
  std::uint16_t anim_tick;
  std::uint16_t unknown_1c;
  std::uint16_t mapped_object_ptr;

  bool operator==(const RuntimeEntitySlot32 &) const = default;
};

struct RoomMonsterDescriptor {
  std::int16_t orig_x = 0;         // +0x00
  std::int16_t orig_y = 0;         // +0x02
  std::uint16_t archetype_ptr = 0; // +0x04 (CS ptr to MonsterArchetypeDef)
  std::uint16_t state_word =
      0; // +0x06 (lo: 0=ready,1=active,2=dead; hi: 1..6 spawner timer)
  std::int16_t cur_x = 0;      // +0x08
  std::int16_t cur_y = 0;      // +0x0A
  std::uint16_t desc_addr = 0; // CS address of record (NPC identity 1000:6806)

  bool operator==(const RoomMonsterDescriptor &) const = default;
};

struct FrdataRoomEntry {
  std::uint16_t tile_w;
  std::uint16_t tile_h;
  std::uint16_t rle_data_off;

  bool operator==(const FrdataRoomEntry &) const = default;
};

// Authentic DOS key bindings structure as serialized to KEYS.DEF (6 bytes)
struct DosKeyBindings {
  std::uint8_t left = 0x4B;  // Left arrow
  std::uint8_t right = 0x4D; // Right arrow
  std::uint8_t up = 0x48;    // Up arrow
  std::uint8_t down = 0x50;  // Down arrow
  std::uint8_t jump = 0x39;  // Space bar
  std::uint8_t fire = 0x52;  // 'R' / Ins / trigger

  bool operator==(const DosKeyBindings &) const = default;
};

#pragma pack(pop)

// Authentic DOS configuration data as serialized to FR.CFG (102 bytes)
struct DosConfig {
  std::uint16_t player_count = 0;
  std::array<std::string, 5> player_names{};
  std::array<std::uint16_t, 5> player_awards{};
  std::array<std::uint16_t, 10> records{};

  bool operator==(const DosConfig &) const = default;
};

struct RoomTileGrid {
  std::uint16_t tile_w = 0;
  std::uint16_t tile_h = 0;
  std::vector<std::uint16_t> row_pointers;
  std::vector<std::uint8_t> tile_data;

  bool operator==(const RoomTileGrid &) const = default;
};

} // namespace comic2
