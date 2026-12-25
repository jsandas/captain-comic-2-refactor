#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "comic2/room_loader.hpp"

namespace comic2 {

struct RoomTransitionZone {
  std::int16_t x = 0;
  std::int16_t y_min = 0;
  std::int16_t y_max = 0;
  std::uint16_t target_level = 0;
  std::uint16_t target_room = 0;
  std::uint16_t spawn_index = 0;

  bool operator==(const RoomTransitionZone &) const = default;
};

struct RoomEntitySpawnDef {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::uint16_t flags = 0;
  std::uint16_t sprite_index = 0;
  std::uint16_t param_a = 0;
  std::uint16_t param_b = 0;
  std::uint16_t desc_addr = 0;

  bool operator==(const RoomEntitySpawnDef &) const = default;
};

struct MonsterArchetypeDef {
  std::uint16_t cs_ptr = 0;
  std::uint16_t hitbox_w = 16;
  std::uint16_t hitbox_h = 16;
  std::uint16_t type_flags = 0;
  std::uint16_t behavior_id = 0;
  std::uint16_t idle_frames = 0;
  std::uint16_t move_frames = 0;
  std::vector<std::uint16_t> left_sprite_offsets;
  std::vector<std::uint16_t> right_sprite_offsets;

  bool operator==(const MonsterArchetypeDef &) const = default;
};

const MonsterArchetypeDef *find_monster_archetype(std::uint16_t cs_ptr);

struct RoomDoorwayDef {
  std::int16_t x = 0;                  // +0x00
  std::int16_t y = 0;                  // +0x02
  std::int16_t width = 0;              // +0x04
  std::uint8_t anim_type = 0;          // +0x06
  std::uint8_t anim_param = 0;         // +0x07
  std::uint16_t anim_tiles = 0;        // +0x08
  std::uint16_t target_level = 0;      // +0x0A
  std::uint16_t target_room = 0;       // +0x0C
  std::uint16_t target_door_idx = 0;   // +0x0E
  std::uint16_t required_item_ptr = 0; // +0x10

  bool operator==(const RoomDoorwayDef &) const = default;
};

struct LevelRuntimeData {
  std::uint16_t level_id = 0;
  std::uint16_t room_count = 0;
  TileTriggerRange touch_trigger;
  TileTriggerRange projectile_trigger;
  TileTriggerRange mode2_trigger;
  std::vector<std::vector<RoomTransitionZone>>
      transition_zones; // indexed by room
  std::vector<std::vector<RoomEntitySpawnDef>>
      active_enemies; // indexed by room (List C)
  std::vector<std::vector<RoomEntitySpawnDef>>
      special_entities; // indexed by room (List A)
  std::vector<std::vector<RoomDoorwayDef>>
      doorways; // indexed by room (18-byte records from List A)
};

const LevelRuntimeData *get_level_runtime_data(std::uint16_t level_id);

std::optional<RoomTransitionZone>
check_room_transition_zone(std::uint16_t level_id, std::uint16_t room_id,
                           std::int16_t player_x, std::int16_t player_y);

std::optional<RoomDoorwayDef> find_matching_doorway(std::uint16_t level_id,
                                                    std::uint16_t room_id,
                                                    std::int16_t player_x,
                                                    std::int16_t player_y);

std::optional<RoomDoorwayDef>
get_room_doorway_by_index(std::uint16_t level_id, std::uint16_t room_id,
                          std::uint16_t door_index);

// Returns true if the specified level/room is an unlit cavern requiring the
// lantern to illuminate.
bool is_cavern_room_dark(std::uint16_t level_id, std::uint16_t room_id);

} // namespace comic2
