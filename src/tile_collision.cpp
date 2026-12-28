#include "comic2/tile_collision.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "comic2/audio.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/level_data.hpp"
#include "comic2/room_loader.hpp"

namespace comic2 {

namespace {

constexpr std::int16_t kTileSizePixels = 16;
constexpr std::int16_t kPlayerWidthPixels = 16;
constexpr std::int16_t kPlayerHeightPixels = 32;
constexpr std::int16_t kFootProbeInsetPixels = 2;

bool has_valid_room_grid(const RoomTileGrid &grid) {
  return grid.tile_w > 0 && grid.tile_h > 0 &&
         grid.row_pointers.size() >= grid.tile_h;
}

bool try_apply_tile_trigger(RuntimeState &state, const TileTriggerRange &range,
                            std::int16_t probe_x, std::int16_t probe_y,
                            std::int16_t tile_id) {
  if (tile_id < 0 || tile_id > 0xFF ||
      (range.min_tile == 0xFFU && range.max_tile == 0xFFU)) {
    return false;
  }
  const auto replacement =
      evaluate_tile_trigger(range, static_cast<std::uint8_t>(tile_id));
  if (!replacement.has_value()) {
    return false;
  }
  const std::int16_t aligned_x = static_cast<std::int16_t>(probe_x & ~0x0F);
  const std::int16_t aligned_y = static_cast<std::int16_t>(probe_y & ~0x0F);
  // DOS proj_spawn_burst (1000:31d1) immediately redraws the replacement tile
  // visually via map_draw_tile_row and writes the map byte after 3 frames
  // (1000:325b). C++ renders directly from room_grid, so we update room_grid
  // immediately and keep the deferred write in update_transient_tile_effects
  // idempotent.
  set_tile_at_pixels(state.room_grid, aligned_x, aligned_y, *replacement);

  if (allocate_transient_tile_effect(state, /*type=*/1U, *replacement,
                                     aligned_x, aligned_y)) {
    queue_audio_event(state, AudioEvent::TransientBreak);
  }
  return true;
}

bool is_hazard_at_pixels(const RoomTileGrid &grid, std::int16_t pixel_x,
                         std::int16_t pixel_y,
                         const TileCollisionConfig &config) {
  const std::optional<std::uint8_t> tile_id =
      get_tile_at_pixels(grid, pixel_x, pixel_y);
  return tile_id.has_value() && is_hazard_tile(*tile_id, config);
}

} // namespace

bool allocate_transient_tile_effect(RuntimeState &state, std::uint8_t type,
                                    std::uint8_t replacement_tile,
                                    std::int16_t x, std::int16_t y) {
  const bool already_active = std::any_of(
      state.transient_tile_effects.begin(), state.transient_tile_effects.end(),
      [x, y](const TransientTileEffect &slot) {
        return slot.type != 0U && slot.x == x && slot.y == y;
      });
  if (already_active) {
    return false;
  }
  const auto free_it = std::find_if(
      state.transient_tile_effects.begin(), state.transient_tile_effects.end(),
      [](const TransientTileEffect &slot) { return slot.type == 0U; });
  if (free_it != state.transient_tile_effects.end()) {
    free_it->type = type;
    free_it->replacement_tile = replacement_tile;
    free_it->frame = 0U;
    free_it->x = x;
    free_it->y = y;
    // 1000:31D7..31DF: breaking a solid tile into an open tile
    // (replacement > wall_threshold [DS:0x0292]) immediately reveals any hidden
    // collectible item at that tile position (1000:4579).
    if (type == 1U &&
        static_cast<std::int16_t>(replacement_tile) >
            effective_wall_threshold(state, TileCollisionConfig{})) {
      reveal_room_collectibles_at(state, x, y);
    }
    return true;
  }
  return false;
}

std::optional<std::uint8_t> get_tile_at_pixels(const RoomTileGrid &grid,
                                               std::int16_t pixel_x,
                                               std::int16_t pixel_y) {
  if (grid.tile_w == 0 || grid.tile_h == 0 ||
      grid.row_pointers.size() < grid.tile_h) {
    return std::nullopt;
  }

  if (pixel_x < 0 || pixel_y < 0) {
    return std::nullopt;
  }

  const std::int32_t tile_x =
      static_cast<std::int32_t>(pixel_x) / kTileSizePixels;
  const std::int32_t tile_y =
      static_cast<std::int32_t>(pixel_y) / kTileSizePixels;

  if (tile_x < 0 || tile_y < 0 || tile_x >= grid.tile_w ||
      tile_y >= grid.tile_h) {
    return std::nullopt;
  }

  const std::size_t row_base =
      grid.row_pointers[static_cast<std::size_t>(tile_y)];
  const std::size_t tile_off = row_base + static_cast<std::size_t>(tile_x);
  if (tile_off >= grid.tile_data.size()) {
    return std::nullopt;
  }

  return grid.tile_data[tile_off];
}

std::int16_t get_tile_or_open_at_pixels(const RoomTileGrid &grid,
                                        std::int16_t pixel_x,
                                        std::int16_t pixel_y) {
  const auto tile = get_tile_at_pixels(grid, pixel_x, pixel_y);
  return tile.has_value() ? static_cast<std::int16_t>(*tile) : kOpenSpaceTileId;
}

bool set_tile_at_coords(RoomTileGrid &grid, std::uint16_t tile_x,
                        std::uint16_t tile_y, std::uint8_t tile_id) {
  if (grid.tile_w == 0 || grid.tile_h == 0 ||
      grid.row_pointers.size() < grid.tile_h) {
    return false;
  }
  if (tile_x >= grid.tile_w || tile_y >= grid.tile_h) {
    return false;
  }
  const std::size_t row_base = grid.row_pointers[tile_y];
  const std::size_t tile_off = row_base + static_cast<std::size_t>(tile_x);
  if (tile_off >= grid.tile_data.size()) {
    return false;
  }
  grid.tile_data[tile_off] = tile_id;
  return true;
}

bool set_tile_at_pixels(RoomTileGrid &grid, std::int16_t pixel_x,
                        std::int16_t pixel_y, std::uint8_t tile_id) {
  if (pixel_x < 0 || pixel_y < 0) {
    return false;
  }
  const auto tile_x = static_cast<std::uint16_t>(pixel_x / kTileSizePixels);
  const auto tile_y = static_cast<std::uint16_t>(pixel_y / kTileSizePixels);
  return set_tile_at_coords(grid, tile_x, tile_y, tile_id);
}

std::int16_t effective_wall_threshold(const RuntimeState &state,
                                      const TileCollisionConfig &config) {
  if (state.has_loaded_tile_thresholds || state.tile_ceiling_threshold != 0U) {
    return static_cast<std::int16_t>(state.tile_ceiling_threshold);
  }
  return static_cast<std::int16_t>(config.ceiling_tile_threshold);
}

std::int16_t effective_floor_threshold(const RuntimeState &state,
                                       const TileCollisionConfig &config) {
  if (state.has_loaded_tile_thresholds ||
      (state.tile_hazard_bounds[0] != 0U &&
       state.tile_hazard_bounds[0] <= 0xFFU)) {
    return static_cast<std::int16_t>(state.tile_hazard_bounds[0]);
  }
  return static_cast<std::int16_t>(config.floor_tile_threshold);
}

std::int16_t effective_water_threshold(const RuntimeState &state) {
  if (state.has_loaded_tile_thresholds || state.tile_water_threshold >= 0) {
    return state.tile_water_threshold;
  }
  if (state.tile_hazard_bounds[1] != 0U) {
    return static_cast<std::int16_t>(state.tile_hazard_bounds[1]);
  }
  return -1;
}

bool tile_meets_threshold(std::uint8_t tile_id, std::uint8_t threshold) {
  // Authentic probe semantics (1000:2c9d): solid when tile_id <= threshold.
  return tile_id <= threshold;
}

bool is_solid_wall_tile(std::int16_t tile_id, const RuntimeState &state,
                        const TileCollisionConfig &config) {
  return tile_id <= effective_wall_threshold(state, config);
}

bool is_floor_tile(std::int16_t tile_id, std::int16_t threshold) {
  return tile_id <= threshold;
}

bool is_water_tile(std::int16_t tile_id, const RuntimeState &state,
                   const TileCollisionConfig &config) {
  const std::int16_t water_threshold = effective_water_threshold(state);
  const std::int16_t floor_threshold = effective_floor_threshold(state, config);
  return tile_id > floor_threshold && tile_id <= water_threshold;
}

bool is_tile_passable(std::uint8_t tile_id, const TileCollisionConfig &config) {
  return tile_id > config.floor_tile_threshold;
}

bool is_tile_passable_at_pixels(const RoomTileGrid &grid, std::int16_t pixel_x,
                                std::int16_t pixel_y,
                                const TileCollisionConfig &config) {
  const auto tile = get_tile_at_pixels(grid, pixel_x, pixel_y);
  if (!tile.has_value()) {
    return false;
  }
  return is_tile_passable(*tile, config);
}

bool is_hazard_tile(std::uint8_t tile_id, const TileCollisionConfig &config) {
  return tile_id >= config.hazard_tile_min && tile_id <= config.hazard_tile_max;
}

bool update_player_hazard_state(RuntimeState &state,
                                const TileCollisionConfig &config) {
  if (state.cheats.debug_enabled &&
      (state.cheats.noclip || state.cheats.god_mode)) {
    state.flags.tile_hazard_triggered = false;
    return false;
  }
  if (!has_valid_room_grid(state.room_grid)) {
    state.flags.tile_hazard_triggered = false;
    return false;
  }

  const std::int16_t probe_y =
      static_cast<std::int16_t>(state.player.y + kPlayerHeightPixels);
  const std::int16_t left_probe_x =
      static_cast<std::int16_t>(state.player.x + kFootProbeInsetPixels);
  const std::int16_t right_probe_x = static_cast<std::int16_t>(
      state.player.x + kPlayerWidthPixels - 1 - kFootProbeInsetPixels);

  const bool left_hazard =
      is_hazard_at_pixels(state.room_grid, left_probe_x, probe_y, config);
  const bool right_hazard =
      is_hazard_at_pixels(state.room_grid, right_probe_x, probe_y, config);

  state.flags.tile_hazard_triggered = left_hazard || right_hazard;
  return state.flags.tile_hazard_triggered;
}

FloorCollisionResult check_floor_collision(RuntimeState &state,
                                           std::int16_t probe_x,
                                           std::int16_t probe_y,
                                           std::int16_t threshold,
                                           std::uint8_t trigger_arm) {
  FloorCollisionResult result{};
  if (!has_valid_room_grid(state.room_grid)) {
    return result;
  }

  auto probe_point = [&](std::int16_t px, std::int16_t py,
                         std::int16_t tile_id) {
    result.last_tile_id = tile_id;
    if (tile_id <= threshold) {
      result.hit = true;
      if (trigger_arm >= 1U && state.level_data != nullptr) {
        try_apply_tile_trigger(state, state.level_data->projectile_trigger, px,
                               py, tile_id);
      }
    }
    if (trigger_arm >= 2U && state.level_data != nullptr) {
      if (try_apply_tile_trigger(state, state.level_data->mode2_trigger, px, py,
                                 tile_id)) {
        result.hit = true;
      }
    }
  };

  const std::int16_t primary_tile =
      get_tile_or_open_at_pixels(state.room_grid, probe_x, probe_y);
  if (primary_tile == kOpenSpaceTileId) {
    return result;
  }
  probe_point(probe_x, probe_y, primary_tile);

  // Width straddle (1000:2cd1 test CX, 0x0C): only check second tile when
  // probe_x is not 16-px aligned.
  if ((probe_x & 0x0C) != 0) {
    const std::int16_t right_x = static_cast<std::int16_t>(probe_x + 16);
    const std::int16_t right_tile =
        get_tile_or_open_at_pixels(state.room_grid, right_x, probe_y);
    probe_point(right_x, probe_y, right_tile);
  }

  return result;
}

FloorCollisionResult check_floor_collision(const RuntimeState &state,
                                           std::int16_t probe_x,
                                           std::int16_t probe_y,
                                           std::int16_t threshold) {
  FloorCollisionResult result{};
  if (!has_valid_room_grid(state.room_grid)) {
    return result;
  }

  const std::int16_t primary_tile =
      get_tile_or_open_at_pixels(state.room_grid, probe_x, probe_y);
  if (primary_tile == kOpenSpaceTileId) {
    return result;
  }
  result.last_tile_id = primary_tile;
  if (primary_tile <= threshold) {
    result.hit = true;
  }

  if ((probe_x & 0x0C) != 0) {
    const std::int16_t right_tile = get_tile_or_open_at_pixels(
        state.room_grid, static_cast<std::int16_t>(probe_x + 16), probe_y);
    result.last_tile_id = right_tile;
    if (right_tile <= threshold) {
      result.hit = true;
    }
  }

  return result;
}

bool tile_check_horizontal_step_clear(RuntimeState &state,
                                      std::int16_t probe_edge_x,
                                      const TileCollisionConfig &config) {
  if (state.cheats.debug_enabled && state.cheats.noclip) {
    return true;
  }
  if (!has_valid_room_grid(state.room_grid)) {
    return true;
  }

  const std::int16_t wall_threshold = effective_wall_threshold(state, config);
  const std::int16_t floor_threshold = effective_floor_threshold(state, config);
  const std::int16_t upper_y = static_cast<std::int16_t>(state.player.y + 13);
  const std::int16_t lower_y = static_cast<std::int16_t>(upper_y + 16);

  const std::int16_t tile_upper =
      get_tile_or_open_at_pixels(state.room_grid, probe_edge_x, upper_y);
  if (tile_upper <= wall_threshold) {
    return false;
  }

  const std::int16_t tile_lower =
      get_tile_or_open_at_pixels(state.room_grid, probe_edge_x, lower_y);
  if (tile_lower <= wall_threshold) {
    // Anti-stuck escape (1000:2d87): allow step if current column is also
    // embedded in solid geometry at lower_y.
    const std::int16_t cur_lower =
        get_tile_or_open_at_pixels(state.room_grid, state.player.x, lower_y);
    return cur_lower <= wall_threshold;
  }

  if (tile_lower <= floor_threshold) {
    // One-way platform edge (1000:2da1): stepping sideways into a platform
    // clears can_land_on_platform if current column is passable.
    const std::int16_t cur_lower =
        get_tile_or_open_at_pixels(state.room_grid, state.player.x, lower_y);
    if (cur_lower > floor_threshold) {
      state.player.can_land_on_platform = false;
    }
  }

  return true;
}

bool check_swim_vertical_clear(const RuntimeState &state, std::int16_t probe_x,
                               std::int16_t probe_y,
                               const TileCollisionConfig &config) {
  if (state.cheats.debug_enabled && state.cheats.noclip) {
    return true;
  }
  if (!has_valid_room_grid(state.room_grid)) {
    return true;
  }
  const std::int16_t room_h_px =
      static_cast<std::int16_t>(state.room_grid.tile_h * kTileSizePixels);
  if (probe_y >= room_h_px) {
    return false;
  }

  const std::int16_t wall_threshold = effective_wall_threshold(state, config);
  if (get_tile_or_open_at_pixels(state.room_grid, probe_x, probe_y) <=
      wall_threshold) {
    return false;
  }
  if (get_tile_or_open_at_pixels(state.room_grid,
                                 static_cast<std::int16_t>(probe_x + 16),
                                 probe_y) <= wall_threshold) {
    return false;
  }
  if ((probe_x & 0x0C) != 0) {
    if (get_tile_or_open_at_pixels(state.room_grid,
                                   static_cast<std::int16_t>(probe_x + 32),
                                   probe_y) <= wall_threshold) {
      return false;
    }
  }
  return true;
}

bool check_swim_side_clear(const RuntimeState &state, std::int16_t edge_x,
                           std::int16_t probe_y,
                           const TileCollisionConfig &config) {
  if (state.cheats.debug_enabled && state.cheats.noclip) {
    return true;
  }
  if (!has_valid_room_grid(state.room_grid)) {
    return true;
  }
  const std::int16_t floor_threshold = effective_floor_threshold(state, config);
  if (get_tile_or_open_at_pixels(state.room_grid, edge_x, probe_y) <=
      floor_threshold) {
    return false;
  }
  if ((probe_y & 0x0F) > 4) {
    if (get_tile_or_open_at_pixels(state.room_grid, edge_x,
                                   static_cast<std::int16_t>(probe_y + 16)) <=
        floor_threshold) {
      return false;
    }
  }
  return true;
}

bool has_floor_support(const RuntimeState &state,
                       const TileCollisionConfig &config) {
  if (!has_valid_room_grid(state.room_grid)) {
    return false;
  }

  const std::int16_t floor_threshold = effective_floor_threshold(state, config);
  const std::int16_t probe_y =
      static_cast<std::int16_t>(state.player.y + kPlayerHeightPixels);
  return check_floor_collision(state, state.player.x, probe_y, floor_threshold)
      .hit;
}

bool resolve_ground_contact(RuntimeState &state,
                            const TileCollisionConfig &config) {
  if (!has_valid_room_grid(state.room_grid)) {
    return false;
  }

  if (state.player.y_vel < 0) {
    return false;
  }

  const std::int16_t floor_threshold = effective_floor_threshold(state, config);
  const std::int16_t probe_y =
      static_cast<std::int16_t>(state.player.y + kPlayerHeightPixels);
  if (!check_floor_collision(state, state.player.x, probe_y, floor_threshold, 0)
           .hit) {
    return false;
  }

  const std::int16_t tile_top = static_cast<std::int16_t>(probe_y & 0xFFF0);
  state.player.y = static_cast<std::int16_t>(tile_top - kPlayerHeightPixels);
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.is_physics_active = false;
  return true;
}

bool try_break_grate_tile(RuntimeState &state, std::int16_t pixel_x,
                          std::int16_t pixel_y,
                          const TileTransformationConfig &config) {
  if (!state.player.corkscrew_equipped) {
    return false;
  }
  const auto tile = get_tile_at_pixels(state.room_grid, pixel_x, pixel_y);
  if (!tile.has_value() || *tile != config.grate_tile) {
    return false;
  }
  return set_tile_at_pixels(state.room_grid, pixel_x, pixel_y,
                            config.passable_tile);
}

bool try_unlock_door_tile(RuntimeState &state, std::int16_t pixel_x,
                          std::int16_t pixel_y,
                          const TileTransformationConfig &config) {
  if (state.player.key_count == 0) {
    return false;
  }
  const auto tile = get_tile_at_pixels(state.room_grid, pixel_x, pixel_y);
  if (!tile.has_value() || *tile != config.locked_door_tile) {
    return false;
  }
  const bool changed = set_tile_at_pixels(state.room_grid, pixel_x, pixel_y,
                                          config.passable_tile);
  if (changed) {
    --state.player.key_count;
    queue_audio_event(state, AudioEvent::DoorOpen);
  }
  return changed;
}

bool try_use_teleport_wand(RuntimeState &state,
                           const TileTransformationConfig &config) {
  (void)config;
  if (!state.player.wand_equipped) {
    return false;
  }
  if (state.player.wand_charges > 0) {
    --state.player.wand_charges;
  }
  if (state.warp_beacon.has_value()) {
    state.player.x = align_player_x_to_grid(state.warp_beacon->first);
    state.player.y = state.warp_beacon->second;
  } else {
    state.player.x = align_player_x_to_grid(state.room_entrance_x);
    state.player.y = state.room_entrance_y;
  }
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;
  state.player.last_step_dir = 0;
  queue_audio_event(state, AudioEvent::Teleport);
  return true;
}

bool try_activate_warp_beacon(RuntimeState &state, std::int16_t pixel_x,
                              std::int16_t pixel_y,
                              const TileTransformationConfig &config) {
  if (!state.player.wand_equipped) {
    return false;
  }
  const auto tile = get_tile_at_pixels(state.room_grid, pixel_x, pixel_y);
  if (!tile.has_value() || *tile != config.warp_beacon_tile) {
    return false;
  }
  const auto tile_x = static_cast<std::uint16_t>(pixel_x / kTileSizePixels);
  const auto tile_y = static_cast<std::uint16_t>(pixel_y / kTileSizePixels);
  const bool changed = set_tile_at_coords(state.room_grid, tile_x, tile_y,
                                          config.active_warp_portal_tile);
  if (changed) {
    state.warp_beacon = {static_cast<std::int16_t>(tile_x * kTileSizePixels),
                         static_cast<std::int16_t>(tile_y * kTileSizePixels)};
    queue_audio_event(state, AudioEvent::Teleport);
  }
  return changed;
}

bool process_player_tile_interactions(RuntimeState &state,
                                      const TileTransformationConfig &config) {
  if (!has_valid_room_grid(state.room_grid)) {
    return false;
  }

  const std::int16_t px = state.player.x;
  const std::int16_t py = state.player.y;

  const std::pair<std::int16_t, std::int16_t> probe_points[] = {
      {static_cast<std::int16_t>(
           px + (state.player.facing_right ? kPlayerWidthPixels : -1)),
       static_cast<std::int16_t>(py + 8)},
      {static_cast<std::int16_t>(
           px + (state.player.facing_right ? kPlayerWidthPixels : -1)),
       static_cast<std::int16_t>(py + 24)},
      {static_cast<std::int16_t>(
           px + (state.player.facing_right ? -1 : kPlayerWidthPixels)),
       static_cast<std::int16_t>(py + 8)},
      {static_cast<std::int16_t>(
           px + (state.player.facing_right ? -1 : kPlayerWidthPixels)),
       static_cast<std::int16_t>(py + 24)},
      {static_cast<std::int16_t>(px + 8), static_cast<std::int16_t>(py + 16)},
      {static_cast<std::int16_t>(px + 4),
       static_cast<std::int16_t>(py + kPlayerHeightPixels)},
      {static_cast<std::int16_t>(px + 12),
       static_cast<std::int16_t>(py + kPlayerHeightPixels)},
      {static_cast<std::int16_t>(px + 8), static_cast<std::int16_t>(py - 1)},
  };

  std::vector<std::pair<std::uint16_t, std::uint16_t>> visited_tiles;
  for (const auto &[test_x, test_y] : probe_points) {
    if (test_x < 0 || test_y < 0) {
      continue;
    }
    const auto tx = static_cast<std::uint16_t>(test_x / kTileSizePixels);
    const auto ty = static_cast<std::uint16_t>(test_y / kTileSizePixels);
    if (tx >= state.room_grid.tile_w || ty >= state.room_grid.tile_h) {
      continue;
    }
    const bool already_visited = std::any_of(
        visited_tiles.begin(), visited_tiles.end(),
        [tx, ty](const auto &vt) { return vt.first == tx && vt.second == ty; });
    if (!already_visited) {
      visited_tiles.push_back({tx, ty});
    }
  }

  bool modified = false;
  for (const auto &[tx, ty] : visited_tiles) {
    const std::int16_t tile_pixel_x =
        static_cast<std::int16_t>(tx * kTileSizePixels);
    const std::int16_t tile_pixel_y =
        static_cast<std::int16_t>(ty * kTileSizePixels);
    const auto tile_id =
        get_tile_at_pixels(state.room_grid, tile_pixel_x, tile_pixel_y);
    if (!tile_id.has_value()) {
      continue;
    }

    if (*tile_id == config.grate_tile) {
      if (try_break_grate_tile(state, tile_pixel_x, tile_pixel_y, config)) {
        modified = true;
      }
    } else if (*tile_id == config.locked_door_tile) {
      if (try_unlock_door_tile(state, tile_pixel_x, tile_pixel_y, config)) {
        modified = true;
      }
    } else if (*tile_id == config.warp_beacon_tile) {
      if (try_activate_warp_beacon(state, tile_pixel_x, tile_pixel_y, config)) {
        modified = true;
      }
    }
  }

  return modified;
}

} // namespace comic2
