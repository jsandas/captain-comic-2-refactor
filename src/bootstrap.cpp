#include "comic2/bootstrap.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <thread>
#include <vector>

#include "asset_root_candidates.hpp"
#include "comic2/cheats.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/input_handler.hpp"
#include "comic2/level_data.hpp"
#include "comic2/oracle.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/ui.hpp"

namespace comic2 {

namespace {
// Comic's in-game frame set is the EXE-embedded player sprite block
// (kSegStackComicPlayerSprites: 17 poses facing right from SEG_STACK:0x4882
// followed by 17 poses facing left from SEG_STACK:0x4860). The per-level
// sprite sheet records are monster/prop graphics (level 1's records 0-2 are
// the walking-plant entity frames) and must not be used for the player.
std::size_t comic_facing_base(const RuntimeState &state) {
  return state.player.facing_right ? 0U : kComicSpritesPerFacing;
}

std::size_t comic_pose_index(const RuntimeState &state) {
  const auto animation_state =
      static_cast<PlayerAnimationState>(state.player.animation_state);

  // Get base offset for this animation state
  const std::size_t state_offset = get_state_frame_offset(animation_state);

  // For animated states (WalkCycle, Swim, Wand, Hover, Pickaxe), DOS cycles
  // animation_frame as 1 -> 2 -> 3 -> 1; map 1-based frames to 0..2 (with
  // 0 safely mapping to 0).
  if (is_animated_state(animation_state)) {
    const std::uint8_t zero_based_frame =
        (state.player.animation_frame == 0U)
            ? 0U
            : static_cast<std::uint8_t>((state.player.animation_frame - 1U) %
                                        3U);
    return state_offset + static_cast<std::size_t>(zero_based_frame);
  }

  // For non-animated states, just return the state offset
  return state_offset;
}

std::size_t fallback_player_sprite_frame_index(const RuntimeState &state) {
  return comic_pose_index(state);
}

bool has_valid_player_sprite_sheet(const RuntimeState &state) {
  (void)state;
  return get_embedded_comic_player_sprites().size() >=
         kComicSpritesPerFacing * 2U;
}

std::size_t mapped_player_sprite_frame_index(const RuntimeState &state) {
  return comic_facing_base(state) + comic_pose_index(state);
}

bool draw_level_sprite_by_byte_offset(
    EgaPlanarSurface &frame, const RuntimeState &state,
    std::uint16_t byte_offset, std::int32_t world_x, std::int32_t world_y,
    std::int32_t x_offset, std::int32_t y_offset) {
  if (state.level_sprite_offsets.empty() || state.level_sprites.empty()) {
    return false;
  }
  const auto it = std::find(state.level_sprite_offsets.begin(),
                            state.level_sprite_offsets.end(), byte_offset);
  if (it == state.level_sprite_offsets.end()) {
    return false;
  }
  const std::size_t idx = static_cast<std::size_t>(
      std::distance(state.level_sprite_offsets.begin(), it));
  if (idx >= state.level_sprites.size()) {
    return false;
  }
  const auto &sprite = state.level_sprites[idx];
  if (sprite.width_pixels == 0U || sprite.height_rows == 0U) {
    return false;
  }
  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t sx = world_x - state.camera_x + x_offset;
  const std::int32_t sy = world_y - state.camera_y + y_offset;
  if (is_sprite_in_viewport(sx, sy,
                            static_cast<std::int32_t>(sprite.width_pixels),
                            static_cast<std::int32_t>(sprite.height_rows), vp.x,
                            vp.y, vp.w, vp.h)) {
    gfx_blit_masked_sprite(frame, sx, sy, sprite, vp);
  }
  return true;
}

bool draw_level_sprite_record(EgaPlanarSurface &frame,
                              const RuntimeState &state,
                              std::size_t sprite_index,
                              std::int32_t x_offset = 0,
                              std::int32_t y_offset = 0) {
  const auto &comic_frames = get_embedded_comic_player_sprites();
  if (sprite_index >= comic_frames.size()) {
    return false;
  }

  const auto &record = comic_frames[sprite_index];
  const std::size_t width_bytes =
      (static_cast<std::size_t>(record.width_pixels) + 7U) / 8U;
  const std::size_t plane_bytes =
      width_bytes * static_cast<std::size_t>(record.height_rows);
  if (record.width_pixels == 0U || record.height_rows == 0U ||
      record.width_pixels > frame.width_pixels() ||
      record.height_rows > frame.height_rows() ||
      width_bytes > frame.row_stride_bytes() ||
      plane_bytes > std::numeric_limits<std::uint16_t>::max() ||
      record.mask_bytes.size() != record.mask_byte_count() ||
      record.mask_bytes.empty() ||
      std::any_of(record.planes.begin(), record.planes.end(),
                  [&record, plane_bytes](const auto &plane) {
                    return plane.size() != record.mask_byte_count() ||
                           plane.size() < plane_bytes || plane.empty();
                  })) {
    return false;
  }

  const auto vp = resolve_playfield_viewport(state, frame);
  std::int32_t px = state.player.x - state.camera_x + x_offset;
  const std::int32_t py = state.player.y - state.camera_y + y_offset;
  const auto animation_state =
      static_cast<PlayerAnimationState>(state.player.animation_state);
  const bool is_left_extended_tool =
      (animation_state == PlayerAnimationState::Wand ||
       animation_state == PlayerAnimationState::Pickaxe) &&
      (state.player.action_dir == 2U ||
       (state.player.action_dir == 0U && !state.player.facing_right));
  if (is_left_extended_tool) {
    px -= 8;
  }
  if (!is_sprite_in_viewport(px, py,
                             static_cast<std::int32_t>(record.width_pixels),
                             static_cast<std::int32_t>(record.height_rows),
                             vp.x, vp.y, vp.w, vp.h)) {
    return true;
  }

  gfx_blit_masked_sprite(frame, px, py, record, vp);
  return true;
}
bool is_player_hidden_for_door_animation(const DoorAnimationState &anim) {
  switch (anim.phase) {
  case DoorAnimationPhase::SlidingEnter:
    return anim.tick >= 4U;
  case DoorAnimationPhase::SlidingExit:
    return anim.tick < 2U;
  case DoorAnimationPhase::WaterfallEnter:
    return true;
  case DoorAnimationPhase::TeleportBeamOut:
    return anim.tick >= 10U;
  case DoorAnimationPhase::TeleportBeamIn:
    return true;
  case DoorAnimationPhase::None:
    return false;
  }
  return false;
}
} // namespace

std::size_t select_player_sprite_frame(const RuntimeState &state) {
  if (has_valid_player_sprite_sheet(state)) {
    return mapped_player_sprite_frame_index(state);
  }

  return fallback_player_sprite_frame_index(state);
}

bool should_render_player_sprite(const RuntimeState &state) {
  // DOS 1000:3DFB draws Comic's standing sprite unconditionally during crystal
  // shatter and finale cutscene frames.
  if (state.crystal_shatter_effect.active || state.finale_cutscene.active) {
    return true;
  }
  if (is_player_hidden_for_door_animation(state.door_animation)) {
    return false;
  }
  if (state.player.invuln_ticks == 0) {
    return true;
  }

  return (state.player.invuln_ticks % 2U) == 0U;
}

bool should_render_timed_overlay(const RuntimeState &state) {
  return state.player.overlay_active && state.player.overlay_ticks > 0 &&
         !state.ui.modal_active && (state.player.frame_counter & 1U) != 0U;
}

namespace {

constexpr int kDefaultBootstrapTicks = 2;
constexpr std::int16_t kTileSizePixels = 16;
constexpr std::chrono::milliseconds kOriginalTickInterval{110};

// Global keyboard input handler (initialized on first use)
KeyboardInputHandler *g_keyboard_handler = nullptr;

KeyboardInputHandler *get_keyboard_handler() {
  static KeyboardInputHandler handler;
  return &handler;
}

bool has_room_grid_data(const RuntimeState &state) {
  return state.room_grid.tile_w > 0 && state.room_grid.tile_h > 0 &&
         !state.room_grid.row_pointers.empty() &&
         !state.room_grid.tile_data.empty();
}

bool has_valid_level_tileset(const RuntimeState &state) {
  if (state.level_tileset.empty()) {
    return false;
  }

  return std::all_of(
      state.level_tileset.begin(), state.level_tileset.end(),
      [](const auto &tile) {
        if (tile.width_bytes != 2U || tile.height_rows != kTileSizePixels ||
            tile.row_span_bytes != 32U) {
          return false;
        }

        return std::all_of(
            tile.planes.begin(), tile.planes.end(),
            [](const auto &plane) { return plane.size() == 32U; });
      });
}

void clamp_player_to_room_bounds(RuntimeState &state) {
  if (!has_room_grid_data(state)) {
    return;
  }

  const std::int32_t room_pixel_w =
      static_cast<std::int32_t>(state.room_grid.tile_w) * kTileSizePixels;
  const std::int32_t room_pixel_h =
      static_cast<std::int32_t>(state.room_grid.tile_h) * kTileSizePixels;

  const std::int32_t max_x = std::max<std::int32_t>(0, room_pixel_w - 16);
  const std::int32_t max_y = std::max<std::int32_t>(0, room_pixel_h - 32);

  if (state.player.x < 0) {
    state.player.x = 0;
  } else if (state.player.x > max_x) {
    state.player.x = static_cast<std::int16_t>(max_x);
  }

  if (state.player.y < 0) {
    state.player.y = 0;
  } else if (state.player.y > max_y) {
    state.player.y = static_cast<std::int16_t>(max_y);
  }
}

void init_keyboard_handler() {
  if (!g_keyboard_handler)
    g_keyboard_handler = get_keyboard_handler();
}

void set_pixel(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
               std::uint8_t color_index) {
  if (x < 0 || y < 0 || x >= surface.width_pixels() ||
      y >= surface.height_rows()) {
    return;
  }

  const auto x_byte = static_cast<std::size_t>(x / 8);
  const auto bit = static_cast<std::uint8_t>(7 - (x % 8));
  const auto y_row = static_cast<std::size_t>(y);
  const auto mask = static_cast<std::uint8_t>(1U << bit);

  for (std::size_t plane = 0; plane < EgaPlanarSurface::kPlaneCount; ++plane) {
    auto value = surface.get_plane_byte(plane, x_byte, y_row);
    if ((color_index >> plane) & 0x1U) {
      value = static_cast<std::uint8_t>(value | mask);
    } else {
      value =
          static_cast<std::uint8_t>(value & static_cast<std::uint8_t>(~mask));
    }
    surface.set_plane_byte(plane, x_byte, y_row, value);
  }
}

void fill_playfield_black_rect(EgaPlanarSurface &frame,
                               const PlayfieldViewport &vp, std::int32_t sx,
                               std::int32_t sy, std::int32_t w,
                               std::int32_t h) {
  const std::int32_t x0 = std::max(sx, vp.x);
  const std::int32_t y0 = std::max(sy, vp.y);
  const std::int32_t x1 = std::min(sx + w, vp.x + vp.w);
  const std::int32_t y1 = std::min(sy + h, vp.y + vp.h);
  for (std::int32_t y = y0; y < y1; ++y) {
    for (std::int32_t x = x0; x < x1; ++x) {
      set_pixel(frame, x, y, 0U);
    }
  }
}

void draw_door_tile_half(EgaPlanarSurface &frame, const PlayfieldViewport &vp,
                         const Ega4PlaneImage &tile, std::size_t src_byte_col,
                         std::int32_t dst_x, std::int32_t dst_y) {
  if (tile.width_bytes != 2U || tile.height_rows != 16U || src_byte_col >= 2U) {
    return;
  }
  for (std::size_t p = 0; p < 4U; ++p) {
    if (tile.planes[p].size() < 32U) {
      return;
    }
  }
  for (std::int32_t row = 0; row < 16; ++row) {
    const std::int32_t py = dst_y + row;
    if (py < vp.y || py >= vp.y + vp.h) {
      continue;
    }
    const std::size_t byte_idx =
        static_cast<std::size_t>(row) * 2U + src_byte_col;
    for (std::int32_t col = 0; col < 8; ++col) {
      const std::int32_t px = dst_x + col;
      if (px < vp.x || px >= vp.x + vp.w) {
        continue;
      }
      const auto bit_mask = static_cast<std::uint8_t>(1U << (7 - col));
      std::uint8_t color = 0U;
      for (std::size_t p = 0; p < 4U; ++p) {
        if ((tile.planes[p][byte_idx] & bit_mask) != 0U) {
          color = static_cast<std::uint8_t>(color | (1U << p));
        }
      }
      set_pixel(frame, px, py, color);
    }
  }
}

void draw_half_open_door_panels(EgaPlanarSurface &frame,
                                const RuntimeState &state,
                                const PlayfieldViewport &vp,
                                std::int32_t door_sx, std::int32_t door_sy) {
  const auto &anim = state.door_animation;
  const auto draw_if_valid = [&](std::uint8_t tile_id, std::size_t byte_col,
                                 std::int32_t dx, std::int32_t dy) {
    if (tile_id < state.level_tileset.size()) {
      draw_door_tile_half(frame, vp, state.level_tileset[tile_id], byte_col,
                          door_sx + dx, door_sy + dy);
    }
  };
  draw_if_valid(anim.tile_tl, 1U, 0, 0);
  draw_if_valid(anim.tile_tr, 0U, 24, 0);
  draw_if_valid(anim.tile_bl, 1U, 0, 16);
  draw_if_valid(anim.tile_br, 0U, 24, 16);
}

std::uint8_t read_room_tile(const RuntimeState &state, std::size_t tile_x,
                            std::size_t tile_y) {
  if (tile_x >= state.room_grid.tile_w || tile_y >= state.room_grid.tile_h ||
      tile_y >= state.room_grid.row_pointers.size()) {
    return 0;
  }

  const std::size_t row_base = state.room_grid.row_pointers[tile_y];
  const std::size_t off = row_base + tile_x;
  if (off >= state.room_grid.tile_data.size()) {
    return 0;
  }
  return state.room_grid.tile_data[off];
}

void copy_bezel_canvas(EgaPlanarSurface &frame, const Ega4PlaneImage &bezel) {
  const std::size_t width_bytes =
      std::min<std::size_t>(bezel.width_bytes, frame.row_stride_bytes());
  const std::size_t height_rows =
      std::min<std::size_t>(bezel.height_rows, frame.height_rows());
  const std::size_t bezel_row_bytes =
      bezel.width_bytes == 0U ? 1U
                              : static_cast<std::size_t>(bezel.width_bytes);

  for (std::size_t plane = 0; plane < EgaPlanarSurface::kPlaneCount; ++plane) {
    const auto &source = bezel.planes[plane];
    if (source.empty()) {
      continue;
    }

    for (std::size_t y = 0; y < height_rows; ++y) {
      const auto source_row_offset = y * bezel_row_bytes;
      if (source_row_offset + width_bytes > source.size()) {
        break;
      }
      for (std::size_t x = 0; x < width_bytes; ++x) {
        frame.set_plane_byte(plane, x, y, source[source_row_offset + x]);
      }
    }
  }
}

void draw_fallback_background(EgaPlanarSurface &frame,
                              const RuntimeState &state) {
  frame.clear(static_cast<std::uint8_t>(
      (state.current_level * 5u + state.current_room * 3u + state.player.hp) &
      0x0F));
  for (std::size_t y = 0; y < frame.height_rows(); ++y) {
    const auto x = static_cast<std::int32_t>((y % 20U) * 16U);
    set_pixel(frame, x, static_cast<std::int32_t>(y), 0x0F);
    set_pixel(frame, x + 1, static_cast<std::int32_t>(y), 0x07);
  }
}

std::uint8_t expand_color_bit(bool enabled, std::uint8_t mask) {
  return enabled ? mask : 0x00;
}

void draw_room_tile(EgaPlanarSurface &frame, std::int32_t px0, std::int32_t py0,
                    std::uint8_t base_color, std::uint8_t accent_color,
                    std::int32_t clip_left = 0, std::int32_t clip_top = 0,
                    std::int32_t clip_right = 0, std::int32_t clip_bottom = 0) {
  if (clip_right <= 0) {
    clip_right = frame.width_pixels();
  }
  if (clip_bottom <= 0) {
    clip_bottom = frame.height_rows();
  }

  // Only draw tiles fully inside the active viewport clip.
  if (px0 < clip_left || py0 < clip_top || px0 + kTileSizePixels > clip_right ||
      py0 + kTileSizePixels > clip_bottom) {
    return;
  }

  if (px0 < 0 || py0 < 0 || px0 + kTileSizePixels > frame.width_pixels() ||
      py0 + kTileSizePixels > frame.height_rows()) {
    return;
  }

  const std::size_t x_byte0 = static_cast<std::size_t>(px0 / 8);
  const std::size_t x_byte1 = x_byte0 + 1;
  const std::uint8_t accent_top_bottom = 0xFF;

  for (std::size_t plane = 0; plane < EgaPlanarSurface::kPlaneCount; ++plane) {
    const bool base_plane_on = ((base_color >> plane) & 0x1U) != 0;
    const bool accent_plane_on = ((accent_color >> plane) & 0x1U) != 0;
    const std::uint8_t middle_left =
        static_cast<std::uint8_t>(expand_color_bit(base_plane_on, 0x7F) |
                                  expand_color_bit(accent_plane_on, 0x80));
    const std::uint8_t middle_right =
        static_cast<std::uint8_t>(expand_color_bit(base_plane_on, 0xFE) |
                                  expand_color_bit(accent_plane_on, 0x01));
    const std::uint8_t edge_fill =
        expand_color_bit(accent_plane_on, accent_top_bottom);

    for (std::int32_t py = 0; py < kTileSizePixels; ++py) {
      const auto y_row = static_cast<std::size_t>(py0 + py);
      if (py == 0 || py == kTileSizePixels - 1) {
        frame.set_plane_byte(plane, x_byte0, y_row, edge_fill);
        frame.set_plane_byte(plane, x_byte1, y_row, edge_fill);
      } else {
        frame.set_plane_byte(plane, x_byte0, y_row, middle_left);
        frame.set_plane_byte(plane, x_byte1, y_row, middle_right);
      }
    }
  }
}

void draw_room_tilemap(EgaPlanarSurface &frame, const RuntimeState &state,
                       std::int32_t x_offset = 0, std::int32_t y_offset = 0,
                       std::int32_t clip_w = 0, std::int32_t clip_h = 0) {
  const std::int32_t vp_right =
      x_offset +
      (clip_w > 0 ? clip_w
                  : static_cast<std::int32_t>(frame.width_pixels()) - x_offset);
  const std::int32_t vp_bottom =
      y_offset +
      (clip_h > 0 ? clip_h
                  : static_cast<std::int32_t>(frame.height_rows()) - y_offset);

  const std::size_t visible_tiles_x =
      static_cast<std::size_t>(vp_right - x_offset) / kTileSizePixels;
  const std::size_t visible_tiles_y =
      static_cast<std::size_t>(vp_bottom - y_offset) / kTileSizePixels;

  const std::size_t start_tile_x =
      state.camera_x > 0 ? static_cast<std::size_t>(state.camera_x) /
                               static_cast<std::size_t>(kTileSizePixels)
                         : 0U;
  const std::size_t start_tile_y =
      state.camera_y > 0 ? static_cast<std::size_t>(state.camera_y) /
                               static_cast<std::size_t>(kTileSizePixels)
                         : 0U;
  const std::size_t end_tile_x =
      std::min(static_cast<std::size_t>(state.room_grid.tile_w),
               start_tile_x + visible_tiles_x + 1U);
  const std::size_t end_tile_y =
      std::min(static_cast<std::size_t>(state.room_grid.tile_h),
               start_tile_y + visible_tiles_y + 1U);

  for (std::size_t tile_y = start_tile_y; tile_y < end_tile_y; ++tile_y) {
    for (std::size_t tile_x = start_tile_x; tile_x < end_tile_x; ++tile_x) {
      const std::uint8_t tile_id = read_room_tile(state, tile_x, tile_y);
      const std::uint8_t base_color = static_cast<std::uint8_t>(tile_id & 0x0F);
      const std::uint8_t accent_color =
          static_cast<std::uint8_t>((base_color + 2U) & 0x0F);
      const auto px0 = static_cast<std::int32_t>(tile_x * kTileSizePixels) -
                       state.camera_x + x_offset;
      const auto py0 = static_cast<std::int32_t>(tile_y * kTileSizePixels) -
                       state.camera_y + y_offset;

      draw_room_tile(frame, px0, py0, base_color, accent_color, x_offset,
                     y_offset, vp_right, vp_bottom);
    }
  }
}

bool normalize_asset_image_dimensions(Ega4PlaneImage &image) {
  if (image.width_bytes > 0 && image.height_rows > 0) {
    return true;
  }

  if (image.row_span_bytes == 0) {
    return false;
  }

  // Known FRPAK full-frame streams use a 40-byte row stride (320 pixels).
  if (image.row_span_bytes % 40 == 0) {
    image.width_bytes = 40;
    image.height_rows = static_cast<std::uint16_t>(image.row_span_bytes / 40);
    return image.height_rows > 0;
  }

  return false;
}

bool extract_tile_from_asset(const Ega4PlaneImage &atlas,
                             std::size_t tile_index, Ega4PlaneImage &tile) {
  if (atlas.width_bytes < 2 || atlas.height_rows < kTileSizePixels) {
    return false;
  }

  const std::size_t tiles_per_row = atlas.width_bytes / 2;
  const std::size_t tiles_per_col =
      static_cast<std::size_t>(atlas.height_rows) / kTileSizePixels;
  if (tiles_per_row == 0 || tiles_per_col == 0) {
    return false;
  }

  const std::size_t tile_count = tiles_per_row * tiles_per_col;
  const std::size_t wrapped_index = tile_index % tile_count;
  const std::size_t src_tile_x_bytes = (wrapped_index % tiles_per_row) * 2;
  const std::size_t src_tile_y_rows =
      (wrapped_index / tiles_per_row) * kTileSizePixels;

  tile = Ega4PlaneImage{};
  tile.width_bytes = 2;
  tile.height_rows = static_cast<std::uint16_t>(kTileSizePixels);
  tile.row_span_bytes = static_cast<std::uint16_t>(2 * kTileSizePixels);

  for (std::size_t plane = 0; plane < tile.planes.size(); ++plane) {
    const auto &src = atlas.planes[plane];
    auto &dst = tile.planes[plane];
    dst.resize(static_cast<std::size_t>(tile.width_bytes) * tile.height_rows);

    for (std::size_t row = 0; row < tile.height_rows; ++row) {
      const std::size_t src_off =
          (src_tile_y_rows + row) * atlas.width_bytes + src_tile_x_bytes;
      const std::size_t dst_off = row * tile.width_bytes;
      if (src_off + tile.width_bytes > src.size()) {
        return false;
      }
      dst[dst_off] = src[src_off];
      dst[dst_off + 1] = src[src_off + 1];
    }
  }

  return true;
}

// Draws a 16x16 tile clipped to [clip_x0, clip_x1) x [clip_y0, clip_y1) so
// partially visible tiles at the viewport edges are rendered (sub-tile scroll).
void blit_tile_clipped(EgaPlanarSurface &frame, std::int32_t px0,
                       std::int32_t py0, const Ega4PlaneImage &tile,
                       std::int32_t clip_x0, std::int32_t clip_y0,
                       std::int32_t clip_x1, std::int32_t clip_y1) {
  if (px0 >= clip_x0 && py0 >= clip_y0 && px0 + kTileSizePixels <= clip_x1 &&
      py0 + kTileSizePixels <= clip_y1 && (px0 % 8) == 0) {
    gfx_rle_blit_opaque_4plane(frame, static_cast<std::size_t>(px0),
                               static_cast<std::size_t>(py0), tile);
    return;
  }
  const std::int32_t fw = static_cast<std::int32_t>(frame.width_pixels());
  const std::int32_t fh = static_cast<std::int32_t>(frame.height_rows());
  const std::int32_t x_begin = std::max({px0, clip_x0, 0});
  const std::int32_t x_end =
      std::min({px0 + static_cast<std::int32_t>(kTileSizePixels), clip_x1, fw});
  const std::int32_t y_begin = std::max({py0, clip_y0, 0});
  const std::int32_t y_end =
      std::min({py0 + static_cast<std::int32_t>(kTileSizePixels), clip_y1, fh});
  for (std::int32_t y = y_begin; y < y_end; ++y) {
    const std::size_t src_row = static_cast<std::size_t>(y - py0);
    for (std::int32_t x = x_begin; x < x_end; ++x) {
      const std::size_t sx = static_cast<std::size_t>(x - px0);
      const std::size_t src_idx = src_row * tile.width_bytes + sx / 8U;
      const std::uint8_t src_mask =
          static_cast<std::uint8_t>(0x80U >> (sx % 8U));
      const std::size_t dst_byte = static_cast<std::size_t>(x / 8);
      const std::uint8_t dst_mask = static_cast<std::uint8_t>(0x80U >> (x % 8));
      for (std::size_t plane = 0; plane < 4; ++plane) {
        std::uint8_t v =
            frame.get_plane_byte(plane, dst_byte, static_cast<std::size_t>(y));
        if (tile.planes[plane][src_idx] & src_mask) {
          v = static_cast<std::uint8_t>(v | dst_mask);
        } else {
          v = static_cast<std::uint8_t>(v & ~dst_mask);
        }
        frame.set_plane_byte(plane, dst_byte, static_cast<std::size_t>(y), v);
      }
    }
  }
}

bool draw_room_tilemap_from_level_tileset(EgaPlanarSurface &frame,
                                          const RuntimeState &state,
                                          std::int32_t x_offset = 0,
                                          std::int32_t y_offset = 0,
                                          std::int32_t clip_w = 0,
                                          std::int32_t clip_h = 0) {
  if (!has_room_grid_data(state) || !has_valid_level_tileset(state)) {
    return false;
  }

  // 0 means "fill from offset to frame edge" - avoids hardcoding bezel sizes.
  const std::int32_t vp_right =
      x_offset +
      (clip_w > 0 ? clip_w
                  : static_cast<std::int32_t>(frame.width_pixels()) - x_offset);
  const std::int32_t vp_bottom =
      y_offset +
      (clip_h > 0 ? clip_h
                  : static_cast<std::int32_t>(frame.height_rows()) - y_offset);

  const std::int32_t cam_x = std::max<std::int32_t>(0, state.camera_x);
  const std::int32_t cam_y = std::max<std::int32_t>(0, state.camera_y);
  const std::size_t start_tile_x =
      static_cast<std::size_t>(cam_x / kTileSizePixels);
  const std::size_t start_tile_y =
      static_cast<std::size_t>(cam_y / kTileSizePixels);

  for (std::size_t tile_y = start_tile_y; tile_y < state.room_grid.tile_h;
       ++tile_y) {
    const std::int32_t py0 =
        static_cast<std::int32_t>(tile_y * kTileSizePixels) - cam_y + y_offset;
    if (py0 >= vp_bottom) {
      break;
    }

    for (std::size_t tile_x = start_tile_x; tile_x < state.room_grid.tile_w;
         ++tile_x) {
      const std::int32_t px0 =
          static_cast<std::int32_t>(tile_x * kTileSizePixels) - cam_x +
          x_offset;
      if (px0 >= vp_right) {
        break;
      }
      const std::uint8_t tile_id = read_room_tile(state, tile_x, tile_y);
      if (tile_id >= state.level_tileset.size()) {
        return false;
      }
      blit_tile_clipped(frame, px0, py0, state.level_tileset[tile_id], x_offset,
                        y_offset, vp_right, vp_bottom);
    }
  }

  return true;
}

bool draw_room_tilemap_from_asset(EgaPlanarSurface &frame,
                                  const RuntimeState &state,
                                  const Ega4PlaneImage &atlas,
                                  std::int32_t x_offset = 0,
                                  std::int32_t y_offset = 0,
                                  std::int32_t clip_w = 0,
                                  std::int32_t clip_h = 0) {
  if (!has_room_grid_data(state)) {
    return false;
  }
  if (atlas.width_bytes < 2 || atlas.height_rows < kTileSizePixels) {
    return false;
  }

  const std::int32_t vp_right =
      x_offset +
      (clip_w > 0 ? clip_w
                  : static_cast<std::int32_t>(frame.width_pixels()) - x_offset);
  const std::int32_t vp_bottom =
      y_offset +
      (clip_h > 0 ? clip_h
                  : static_cast<std::int32_t>(frame.height_rows()) - y_offset);

  const std::size_t visible_tiles_x =
      static_cast<std::size_t>(vp_right - x_offset) / kTileSizePixels;
  const std::size_t start_tile_x =
      state.camera_x > 0 ? static_cast<std::size_t>(state.camera_x) /
                               static_cast<std::size_t>(kTileSizePixels)
                         : 0U;
  const std::size_t end_tile_x =
      std::min(static_cast<std::size_t>(state.room_grid.tile_w),
               start_tile_x + visible_tiles_x + 1U);

  Ega4PlaneImage tile;
  for (std::size_t tile_y = 0; tile_y < state.room_grid.tile_h; ++tile_y) {
    const std::int32_t py0 =
        static_cast<std::int32_t>(tile_y * kTileSizePixels) - state.camera_y +
        y_offset;

    if (py0 + kTileSizePixels <= y_offset) {
      continue; // tile entirely above viewport top
    }
    if (py0 >= vp_bottom) {
      break; // all remaining tiles below viewport bottom
    }
    if (py0 < y_offset) {
      continue; // tile partially above viewport top (no sub-tile clip yet)
    }
    if (py0 + kTileSizePixels > vp_bottom) {
      break; // tile partially below viewport bottom (no sub-tile clip yet)
    }

    for (std::size_t tile_x = start_tile_x; tile_x < end_tile_x; ++tile_x) {
      const std::uint8_t tile_id = read_room_tile(state, tile_x, tile_y);
      if (!extract_tile_from_asset(atlas, tile_id, tile)) {
        return false;
      }

      const std::int32_t px0 =
          static_cast<std::int32_t>(tile_x * kTileSizePixels) - state.camera_x +
          x_offset;
      if (px0 < x_offset || px0 + kTileSizePixels > vp_right) {
        continue; // partial horizontal tiles unsupported (no sub-tile clip yet)
      }
      gfx_rle_blit_opaque_4plane(frame, static_cast<std::size_t>(px0),
                                 static_cast<std::size_t>(py0), tile);
    }
  }

  return true;
}

bool draw_player_sprite_from_asset(EgaPlanarSurface &frame,
                                   const RuntimeState &state,
                                   const Ega4PlaneImage &atlas,
                                   std::int32_t x_offset = 0,
                                   std::int32_t y_offset = 0) {
  if (has_valid_player_sprite_sheet(state)) {
    const std::size_t sprite_index = select_player_sprite_frame(state);
    if (draw_level_sprite_record(frame, state, sprite_index, x_offset,
                                 y_offset)) {
      return true;
    }
  }

  const std::size_t sprite_index = select_player_sprite_frame(state);
  Ega4PlaneImage sprite;
  if (!extract_tile_from_asset(atlas, sprite_index, sprite)) {
    return false;
  }

  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t vp_x = vp.x;
  const std::int32_t vp_y = vp.y;
  const std::int32_t vp_w = vp.w;
  const std::int32_t vp_h = vp.h;

  const std::int32_t px = state.player.x - state.camera_x + x_offset;
  const std::int32_t py = state.player.y - state.camera_y + y_offset;
  if (!is_sprite_in_viewport(px, py, 16, 16, vp_x, vp_y, vp_w, vp_h)) {
    return true;
  }

  const std::size_t clamped_px = static_cast<std::size_t>(
      std::clamp<std::int32_t>(px, vp_x, std::max(vp_x, vp_x + vp_w - 16)));
  const std::size_t clamped_py = static_cast<std::size_t>(
      std::clamp<std::int32_t>(py, vp_y, std::max(vp_y, vp_y + vp_h - 16)));
  gfx_rle_blit_masked_or_4plane(frame, clamped_px, clamped_py, sprite);
  return true;
}
MaskedSpriteRecord
make_masked_sprite_from_16x16_image(const Ega4PlaneImage &img) {
  MaskedSpriteRecord record{};
  if (img.width_bytes != 2U || img.height_rows != 16U) {
    return record;
  }
  constexpr std::size_t kPlaneBytes = 32U;
  for (std::size_t p = 0; p < kEgaPlaneCount; ++p) {
    if (img.planes[p].size() < kPlaneBytes) {
      return record;
    }
  }
  record.width_pixels = 16U;
  record.height_rows = 16U;
  record.image_data_off = static_cast<std::uint16_t>(kPlaneBytes);
  record.mask_bytes.resize(kPlaneBytes);
  for (std::size_t p = 0; p < kEgaPlaneCount; ++p) {
    record.planes[p].assign(img.planes[p].begin(),
                            img.planes[p].begin() + kPlaneBytes);
  }
  for (std::size_t i = 0; i < kPlaneBytes; ++i) {
    const std::uint8_t union_bits =
        static_cast<std::uint8_t>(record.planes[0][i] | record.planes[1][i] |
                                  record.planes[2][i] | record.planes[3][i]);
    record.mask_bytes[i] = static_cast<std::uint8_t>(~union_bits);
  }
  return record;
}

const MaskedSpriteRecord &
get_masked_door_lock_overlay_sprite(std::uint16_t lock_ptr) {
  static const MaskedSpriteRecord kProhibitedSprite =
      make_masked_sprite_from_16x16_image(
          get_door_lock_overlay_image(kProhibitedLockPtr));
  static const std::array<MaskedSpriteRecord, 11> kKeySprites = {{
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(0U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(1U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(2U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(3U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(4U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(5U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(6U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(7U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(8U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(9U)),
      make_masked_sprite_from_16x16_image(get_hud_key_icon_image(10U)),
  }};
  static const MaskedSpriteRecord kEmpty{};
  if (lock_ptr == kEmptyFuelHintPtr) {
    return get_embedded_empty_fuel_sprite();
  }
  if (lock_ptr == kProhibitedLockPtr) {
    return kProhibitedSprite;
  }
  const auto key_index = key_index_for_door_lock_ptr(lock_ptr);
  if (key_index.has_value() && *key_index < kKeySprites.size()) {
    return kKeySprites[*key_index];
  }
  return kEmpty;
}

bool draw_timed_overlay_key_sprite(EgaPlanarSurface &frame,
                                   const RuntimeState &state,
                                   std::int32_t x_offset = 0,
                                   std::int32_t y_offset = 0) {
  const MaskedSpriteRecord &sprite = get_masked_door_lock_overlay_sprite(
      state.player.overlay_required_item_ptr);
  if (sprite.width_pixels == 0U || sprite.height_rows == 0U) {
    return false;
  }

  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t px = state.player.x - state.camera_x + x_offset;
  const std::int32_t py = state.player.y - 16 - state.camera_y + y_offset;
  if (!is_sprite_in_viewport(px, py,
                             static_cast<std::int32_t>(sprite.width_pixels),
                             static_cast<std::int32_t>(sprite.height_rows),
                             vp.x, vp.y, vp.w, vp.h)) {
    return true;
  }

  gfx_blit_masked_sprite(frame, px, py, sprite, vp);
  return true;
}

bool draw_timed_overlay_sprite_from_asset(EgaPlanarSurface &frame,
                                          const RuntimeState &state,
                                          const Ega4PlaneImage &atlas,
                                          std::int32_t x_offset = 0,
                                          std::int32_t y_offset = 0) {
  if (!should_render_timed_overlay(state)) {
    return false;
  }

  Ega4PlaneImage sprite;
  const std::size_t sprite_index =
      static_cast<std::size_t>(state.player.overlay_sprite_frame);
  if (!extract_tile_from_asset(atlas, sprite_index, sprite)) {
    return false;
  }

  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t vp_x = vp.x;
  const std::int32_t vp_y = vp.y;
  const std::int32_t vp_w = vp.w;
  const std::int32_t vp_h = vp.h;

  const std::int32_t px = state.player.x - state.camera_x + x_offset;
  const std::int32_t py = state.player.y - state.camera_y + y_offset;
  if (!is_sprite_in_viewport(px, py, 16, 16, vp_x, vp_y, vp_w, vp_h)) {
    return true;
  }

  const std::size_t clamped_px = static_cast<std::size_t>(
      std::clamp<std::int32_t>(px, vp_x, std::max(vp_x, vp_x + vp_w - 16)));
  const std::size_t clamped_py = static_cast<std::size_t>(
      std::clamp<std::int32_t>(py, vp_y, std::max(vp_y, vp_y + vp_h - 16)));
  gfx_rle_blit_masked_or_4plane(frame, clamped_px, clamped_py, sprite);
  return true;
}
std::optional<Ega4PlaneImage> try_decode_bootstrap_asset(RuntimeState &state) {
  if (state.frpak_catalog.files.empty()) {
    return std::nullopt;
  }

  const auto &file = state.frpak_catalog.files.front();
  const auto decoded = decode_frpak_record(state, file.pak_id, 0);
  if (!decoded.has_value()) {
    return std::nullopt;
  }

  Ega4PlaneImage image = *decoded;
  if (!normalize_asset_image_dimensions(image)) {
    return std::nullopt;
  }
  return image;
}

void draw_player_marker(EgaPlanarSurface &frame, const RuntimeState &state,
                        std::int32_t x_offset = 0, std::int32_t y_offset = 0) {
  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t vp_x = vp.x;
  const std::int32_t vp_y = vp.y;
  const std::int32_t vp_w = vp.w;
  const std::int32_t vp_h = vp.h;

  const std::int32_t px0 = state.player.x - state.camera_x + x_offset;
  const std::int32_t py0 = state.player.y - state.camera_y + y_offset;
  const std::uint8_t body_color = state.player.is_airborne ? 0x0E : 0x0C;

  if (!is_sprite_in_viewport(px0, py0, 8, 16, vp_x, vp_y, vp_w, vp_h)) {
    return;
  }

  for (std::int32_t py = 0; py < 16; ++py) {
    for (std::int32_t px = 0; px < 8; ++px) {
      const std::int32_t dx = px0 + px;
      const std::int32_t dy = py0 + py;
      if (dx >= vp_x && dx < vp_x + vp_w && dy >= vp_y && dy < vp_y + vp_h) {
        set_pixel(frame, dx, dy, body_color);
      }
    }
  }
}

void draw_room_event_anchor_sprite(EgaPlanarSurface &frame,
                                   const RuntimeState &state,
                                   std::int32_t x_offset = 0,
                                   std::int32_t y_offset = 0) {
  const auto &anchor = state.room_event_anchor;
  if (!anchor.active) {
    return;
  }

  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t vp_x = vp.x;
  const std::int32_t vp_y = vp.y;
  const std::int32_t vp_w = vp.w;
  const std::int32_t vp_h = vp.h;

  const std::int32_t px0 = anchor.x - state.camera_x + x_offset;
  const std::int32_t py0 = anchor.y - state.camera_y + y_offset;
  if (!is_sprite_in_viewport(px0, py0, 12, 12, vp_x, vp_y, vp_w, vp_h)) {
    return;
  }

  for (std::int32_t py = 0; py < 12; ++py) {
    for (std::int32_t px = 0; px < 12; ++px) {
      const bool is_border = py == 0 || py == 11 || px == 0 || px == 11;
      const bool is_center_cross = (px == 5 || px == 6 || py == 5 || py == 6);
      if (is_border || is_center_cross) {
        const std::int32_t dx = px0 + px;
        const std::int32_t dy = py0 + py;
        if (dx >= vp_x && dx < vp_x + vp_w && dy >= vp_y && dy < vp_y + vp_h) {
          set_pixel(frame, dx, dy, 0x0B);
        }
      }
    }
  }
}

} // namespace

SceneBootstrapSummary
initialize_runtime_scene(RuntimeState &state,
                         const std::filesystem::path &root) {
  SceneBootstrapSummary summary{};

  const auto candidates = detail::build_asset_root_candidates(root);
  for (const auto &candidate : candidates) {
    RuntimeState candidate_state = state;
    const auto canonical_candidate =
        std::filesystem::weakly_canonical(candidate);
    const auto load =
        load_initial_bootstrap_resources(candidate_state, canonical_candidate);
    summary.metadata_files_tried += load.metadata_files_tried;
    summary.sprite_files_tried += load.sprite_files_tried;

    if (load.room_grid_loaded) {
      candidate_state.player.is_physics_active = true;
      clamp_player_to_room_bounds(candidate_state);
      const std::int32_t vp_w =
          candidate_state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
      const std::int32_t vp_h =
          candidate_state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
      camera_update_x_follow_comic_clamped(
          candidate_state, vp_w,
          static_cast<std::int32_t>(candidate_state.room_grid.tile_w) *
              kTileSizePixels);
      camera_update_y_follow_comic_clamped(
          candidate_state, vp_h,
          static_cast<std::int32_t>(candidate_state.room_grid.tile_h) *
              kTileSizePixels);
      candidate_state.assets_root = canonical_candidate;
      candidate_state.level_data =
          get_level_runtime_data(candidate_state.current_level);
      state = candidate_state;
      summary.room_grid_loaded = true;
      summary.using_placeholder = false;
      summary.assets_root_used = canonical_candidate;
      break;
    }
  }

  state.player.is_physics_active = true;

  return summary;
}

bool read_bootstrap_bool_env(const char *name) {
  const char *value = std::getenv(name);
  return value != nullptr && (*value == '1' || *value == 't' || *value == 'T' ||
                              *value == 'y' || *value == 'Y');
}

int read_bootstrap_tick_budget(int default_ticks) {
  const char *value = std::getenv("COMIC2_BOOTSTRAP_TICKS");
  if (value == nullptr || *value == '\0') {
    return default_ticks > 0 ? default_ticks : kDefaultBootstrapTicks;
  }

  try {
    const int parsed = std::stoi(value);
    return parsed > 0
               ? parsed
               : (default_ticks > 0 ? default_ticks : kDefaultBootstrapTicks);
  } catch (const std::exception &) {
    return default_ticks > 0 ? default_ticks : kDefaultBootstrapTicks;
  }
}

std::chrono::milliseconds
read_bootstrap_frame_interval(std::chrono::milliseconds default_interval) {
  const char *value = std::getenv("COMIC2_BOOTSTRAP_FRAME_MS");
  if (value == nullptr || *value == '\0') {
    return default_interval.count() > 0 ? default_interval
                                        : kOriginalTickInterval;
  }

  try {
    const int parsed = std::stoi(value);
    if (parsed > 0) {
      return std::chrono::milliseconds(parsed);
    }
  } catch (const std::exception &) {
  }

  return default_interval.count() > 0 ? default_interval
                                      : kOriginalTickInterval;
}

bool poll_bootstrap_input(RuntimeState &state) {
  init_keyboard_handler();

  if (g_keyboard_handler) {
    // Sync active key bindings into the keyboard input handler
    if (!(g_keyboard_handler->key_bindings() == state.key_bindings)) {
      g_keyboard_handler->set_key_bindings(state.key_bindings);
    }
    // Use real SDL2 keyboard input
    if (!g_keyboard_handler->poll_events(state.input)) {
      return false;
    }
    if (state.input.sdl_keyboard_active &&
        state.input.last_dos_scancode == 0x01U &&
        !(state.cheats.debug_enabled &&
          state.cheats.active_prompt != CheatPromptKind::None)) {
      if (!state.ui.lifecycle_enabled ||
          (state.ui.lifecycle_state == GameLifecycleState::Menu &&
           !state.ui.retire_player_mode && !state.ui.editing_player_name &&
           !state.ui.key_rebinding_active)) {
        return false;
      }
    }
    return true;
  } else {
    // Fallback to environment variables
    state.input.jump_pressed = read_bootstrap_bool_env("COMIC2_INPUT_JUMP");
    state.input.left_pressed = read_bootstrap_bool_env("COMIC2_INPUT_LEFT");
    state.input.right_pressed = read_bootstrap_bool_env("COMIC2_INPUT_RIGHT");
    state.input.down_pressed = read_bootstrap_bool_env("COMIC2_INPUT_DOWN");
    state.input.fire_pressed = read_bootstrap_bool_env("COMIC2_INPUT_FIRE");
    return !read_bootstrap_bool_env("COMIC2_INPUT_QUIT");
  }
}

void capture_oracle_trace_if_enabled(RuntimeState &state,
                                     const GameDispatcher &dispatcher,
                                     const std::vector<InputState> &inputs,
                                     std::vector<ReplaySnapshot> &snapshots) {
  if (!read_bootstrap_bool_env("COMIC2_ORACLE_REPLAY")) {
    return;
  }

  const auto captured = capture_runtime_snapshots(
      const_cast<RuntimeState &>(state), dispatcher, inputs);
  snapshots.insert(snapshots.end(), captured.begin(), captured.end());

  const char *log_path_env = std::getenv("COMIC2_ORACLE_LOG");
  if (log_path_env == nullptr || *log_path_env == '\0') {
    return;
  }

  std::ofstream out(log_path_env, std::ios::app);
  if (!out) {
    return;
  }
  for (const auto &snapshot : captured) {
    out << "tick=" << snapshot.tick << " x=" << snapshot.player_x
        << " y=" << snapshot.player_y << " x_vel=" << snapshot.player_x_vel
        << " y_vel=" << snapshot.player_y_vel
        << " grounded=" << (snapshot.grounded ? 1 : 0)
        << " facing=" << (snapshot.facing_right ? 1 : 0)
        << " hp=" << snapshot.hp << " score=" << snapshot.score
        << " gems=" << snapshot.gems << " lives=" << snapshot.lives << "\n";
  }
}

std::size_t estimate_runtime_state_bytes(const RuntimeState &state) {
  std::size_t bytes = sizeof(RuntimeState);
  bytes += state.room_grid.tile_data.size() * sizeof(std::uint8_t);
  bytes += state.room_grid.row_pointers.size() * sizeof(std::uint16_t);
  bytes += state.mapped_objects.size() * sizeof(MappedObject12);
  bytes += state.active_entities.size() * sizeof(ActiveEntity8);
  bytes += state.runtime_slots.size() * sizeof(RuntimeEntitySlot32);
  bytes += state.projectiles.size() * sizeof(ProjectileState);
  return bytes;
}

void render_bootstrap_surface(EgaPlanarSurface &frame, RuntimeState &state) {
  if (state.ui.teleporter_panel_active) {
    render_teleporter_panel(frame, state);
    render_debug_overlay(frame, state);
    return;
  }

  const bool has_room_grid = has_room_grid_data(state);
  bool used_bezel_background = false;
  bool used_level_tileset_background = false;
  bool used_asset_background = false;
  std::optional<Ega4PlaneImage> asset;

  if (state.bezel_frame.has_value()) {
    copy_bezel_canvas(frame, *state.bezel_frame);
    used_bezel_background = true;
  }

  // When a bezel is present, render game content inside the authentic playfield
  // viewport. Pass the explicit clip size so the function does not bleed into
  // the bezel border. Without a bezel, omit clip_w/clip_h (defaults to full
  // frame) to preserve original full-frame behavior.
  const std::int32_t vp_x = used_bezel_background ? kPlayfieldX : 0;
  const std::int32_t vp_y = used_bezel_background ? kPlayfieldY : 0;
  const std::int32_t vp_w = used_bezel_background ? kPlayfieldWidth : 0;
  const std::int32_t vp_h = used_bezel_background ? kPlayfieldHeight : 0;

  if (has_valid_level_tileset(state) && has_room_grid) {
    used_level_tileset_background = draw_room_tilemap_from_level_tileset(
        frame, state, vp_x, vp_y, vp_w, vp_h);
  }

  if (!used_level_tileset_background &&
      (asset = try_decode_bootstrap_asset(state)).has_value()) {
    used_asset_background = draw_room_tilemap_from_asset(
        frame, state, *asset, vp_x, vp_y, vp_w, vp_h);
  }

  if (!used_level_tileset_background && !used_asset_background &&
      has_room_grid) {
    draw_room_tilemap(frame, state, vp_x, vp_y, vp_w, vp_h);
  } else if (!used_level_tileset_background && !used_asset_background &&
             !used_bezel_background) {
    draw_fallback_background(frame, state);
  }

  // Authentic DOS sliding-door cutout & back half-open panels (1000:3c13..3da0)
  // rendered after the tilemap and behind Comic.
  const auto &door_anim = state.door_animation;
  if (door_anim.active()) {
    const auto vp = resolve_playfield_viewport(state, frame);
    const std::int32_t door_sx = door_anim.door_x - state.camera_x + vp_x;
    const std::int32_t door_sy = door_anim.door_y - state.camera_y + vp_y;
    const bool draw_cutout =
        (door_anim.phase == DoorAnimationPhase::SlidingEnter &&
         door_anim.tick >= 1U && door_anim.tick <= 3U) ||
        (door_anim.phase == DoorAnimationPhase::SlidingExit &&
         door_anim.tick >= 2U && door_anim.tick <= 4U);
    if (draw_cutout) {
      fill_playfield_black_rect(frame, vp, door_sx, door_sy, 32, 32);
    }
    const bool draw_back_panels =
        (door_anim.phase == DoorAnimationPhase::SlidingEnter &&
         door_anim.tick == 1U) ||
        (door_anim.phase == DoorAnimationPhase::SlidingExit &&
         door_anim.tick == 4U);
    if (draw_back_panels) {
      draw_half_open_door_panels(frame, state, vp, door_sx, door_sy);
    }
  }

  // Phase 10.1: draw collectible items behind entities (DOS 1000:437B).
  draw_room_collectible_sprites(frame, state, vp_x, vp_y);

  // Phase 10.1: draw background first.
  draw_runtime_entity_sprites(frame, state, vp_x, vp_y);

  // Phase 10.1: draw projectiles above entities.
  draw_runtime_projectile_sprites(frame, state, vp_x, vp_y);

  // Phase 10.5: draw room-event anchors above projectiles.
  draw_room_event_anchor_sprite(frame, state, vp_x, vp_y);

  // Phase 10.1: draw the player above projectiles.
  // During death_freeze_ticks (1000:27BA..27F4):
  //   ticks 9..2: draw dematerialize frame (9 - ticks) % 4
  //   tick 1: hide Comic before checkpoint respawn.
  if (should_render_player_sprite(state)) {
    if (state.player.death_freeze_ticks > 1U) {
      const bool use_horiz_demat =
          state.player.is_swimming || state.minecart.state == 2U;
      const auto &demat_sprites =
          use_horiz_demat ? get_embedded_dematerialize_swim_sprites()
                          : get_embedded_dematerialize_stand_sprites();
      if (!demat_sprites.empty()) {
        const std::size_t frame_idx =
            (state.player.death_freeze_ticks <= 9U
                 ? static_cast<std::size_t>(9U -
                                            state.player.death_freeze_ticks)
                 : 0U) %
            demat_sprites.size();
        const auto &sprite = demat_sprites[frame_idx];
        const auto vp = resolve_playfield_viewport(state, frame);
        const std::int32_t px = state.player.x - state.camera_x + vp_x;
        const std::int32_t py = state.player.y - state.camera_y + vp_y;
        if (is_sprite_in_viewport(
                px, py, static_cast<std::int32_t>(sprite.width_pixels),
                static_cast<std::int32_t>(sprite.height_rows), vp.x, vp.y, vp.w,
                vp.h)) {
          gfx_blit_masked_sprite(frame, px, py, sprite, vp);
        }
      }
    } else if (state.player.death_freeze_ticks == 0U) {
      bool drew_player = false;
      if (state.carrier.state > 1U) {
        // Mounted Stage 2 carrier (1000:27F7..2837, FR002.2 offsets).
        std::uint16_t off = 0x0C9EU;
        std::int32_t dy = 6;
        if (state.carrier.phase == 2U) {
          off = 0x0A18U;
          dy = 0;
        } else if (state.carrier.phase == 1U) {
          off = 0x0792U;
          dy = 6;
        }
        drew_player =
            draw_level_sprite_by_byte_offset(frame, state, off, state.carrier.x,
                                             state.carrier.y + dy, vp_x, vp_y);
      } else if (state.minecart.state > 1U) {
        // Mounted Stage 9 minecart (1000:2838..2873, FR009.2 offsets).
        std::uint16_t off = 0x0286U;
        std::int32_t dy = 0;
        if (state.minecart.vel_y_dir > 0) {
          off = 0x0792U;
          dy = 3;
        } else if (state.minecart.vel_y_dir < 0) {
          off = 0x050CU;
          dy = 3;
        }
        drew_player = draw_level_sprite_by_byte_offset(
            frame, state, off, state.minecart.x, state.minecart.y + dy, vp_x,
            vp_y);
      }
      if (!drew_player && has_valid_player_sprite_sheet(state)) {
        const std::size_t sprite_index = select_player_sprite_frame(state);
        drew_player =
            draw_level_sprite_record(frame, state, sprite_index, vp_x, vp_y);
      }
      if (!drew_player && used_asset_background) {
        drew_player =
            draw_player_sprite_from_asset(frame, state, *asset, vp_x, vp_y);
      }
      if (!drew_player) {
        draw_player_marker(frame, state, vp_x, vp_y);
      }
    }
  }

  // Authentic DOS sliding-door front half-open panels and waterfall door splash
  // (1000:3bc6..3d39) rendered over Comic.
  if (door_anim.active()) {
    const auto vp = resolve_playfield_viewport(state, frame);
    const std::int32_t door_sx = door_anim.door_x - state.camera_x + vp_x;
    const std::int32_t door_sy = door_anim.door_y - state.camera_y + vp_y;
    const bool draw_front_panels =
        (door_anim.phase == DoorAnimationPhase::SlidingEnter &&
         door_anim.tick == 3U) ||
        (door_anim.phase == DoorAnimationPhase::SlidingExit &&
         door_anim.tick == 2U);
    if (draw_front_panels) {
      draw_half_open_door_panels(frame, state, vp, door_sx, door_sy);
    }
    if (door_anim.phase == DoorAnimationPhase::WaterfallEnter &&
        door_anim.tick == 0U) {
      const auto &splash = get_embedded_water_splash_sprite();
      if (splash.width_pixels > 0U && splash.height_rows > 0U) {
        const std::int32_t sx = state.player.x - 12 - state.camera_x + vp_x;
        const std::int32_t sy = state.player.y + 8 - state.camera_y + vp_y;
        if (is_sprite_in_viewport(
                sx, sy, static_cast<std::int32_t>(splash.width_pixels),
                static_cast<std::int32_t>(splash.height_rows), vp.x, vp.y, vp.w,
                vp.h)) {
          gfx_blit_masked_sprite(frame, sx, sy, splash, vp);
        }
      }
    }
    // Authentic DOS TeleportBeamOut (1000:3EC4..3EF7, frames 0..8 on ticks
    // 10..18) and TeleportBeamIn (1000:3E5B..3E8E, frames 8..0 on ticks
    // 15..23).
    if ((door_anim.phase == DoorAnimationPhase::TeleportBeamOut &&
         door_anim.tick >= 10U && door_anim.tick <= 18U) ||
        (door_anim.phase == DoorAnimationPhase::TeleportBeamIn &&
         door_anim.tick >= 15U && door_anim.tick <= 23U)) {
      const auto &beam_sprites = get_embedded_teleport_beam_sprites();
      if (beam_sprites.size() >= 9U) {
        const std::size_t beam_idx =
            (door_anim.phase == DoorAnimationPhase::TeleportBeamOut)
                ? static_cast<std::size_t>(door_anim.tick - 10U)
                : static_cast<std::size_t>(8U - (door_anim.tick - 15U));
        const auto &sprite = beam_sprites[beam_idx];
        const std::int32_t sx = state.player.x - state.camera_x + vp_x;
        const std::int32_t sy = state.player.y - state.camera_y + vp_y;
        if (is_sprite_in_viewport(
                sx, sy, static_cast<std::int32_t>(sprite.width_pixels),
                static_cast<std::int32_t>(sprite.height_rows), vp.x, vp.y, vp.w,
                vp.h)) {
          gfx_blit_masked_sprite(frame, sx, sy, sprite, vp);
        }
      }
    }
  }

  // Render authentic 16x16 explosion/transient puff sprites (types 1..3,
  // SEG_STACK:0x6A30..0x7006) when active (1000:31EB..326C).
  {
    const auto &puffs = get_embedded_explosion_puff_sprites();
    if (puffs.size() >= 9U) {
      const auto vp = resolve_playfield_viewport(state, frame);
      for (const auto &eff : state.transient_tile_effects) {
        if (eff.type < 1U || eff.type > 3U || eff.frame >= 3U) {
          continue;
        }
        const std::size_t idx =
            static_cast<std::size_t>(eff.type - 1U) * 3U + eff.frame;
        const auto &sprite = puffs[idx];
        const std::int32_t sx = eff.x - state.camera_x + vp_x;
        const std::int32_t sy = eff.y - state.camera_y + vp_y;
        if (is_sprite_in_viewport(
                sx, sy, static_cast<std::int32_t>(sprite.width_pixels),
                static_cast<std::int32_t>(sprite.height_rows), vp.x, vp.y, vp.w,
                vp.h)) {
          gfx_blit_masked_sprite(frame, sx, sy, sprite, vp);
        }
      }
    }
  }

  // Render 7-frame Stage 14 crystal shatter effect (1000:401B..406E) over
  // the 16x32 footprint at (item.x, item.y - 0x10). Prefer authentic FR005.2
  // sprite frames at 0x0A3C + frame * 0x0146; fall back to puffs when absent.
  if (state.crystal_shatter_effect.active &&
      state.crystal_shatter_effect.frame < 7U) {
    const std::uint16_t shatter_off = static_cast<std::uint16_t>(
        0x0A3CU + state.crystal_shatter_effect.frame * 0x0146U);
    if (!draw_level_sprite_by_byte_offset(
            frame, state, shatter_off, state.crystal_shatter_effect.x,
            state.crystal_shatter_effect.y, vp_x, vp_y)) {
      const auto &puffs = get_embedded_explosion_puff_sprites();
      if (puffs.size() >= 9U) {
        const auto vp = resolve_playfield_viewport(state, frame);
        const std::size_t idx =
            static_cast<std::size_t>(state.crystal_shatter_effect.frame % 3U) +
            3U;
        const auto &sprite = puffs[idx];
        const std::int32_t sx =
            state.crystal_shatter_effect.x - state.camera_x + vp_x;
        const std::int32_t sy_top =
            state.crystal_shatter_effect.y - state.camera_y + vp_y;
        const std::int32_t sy_bot = sy_top + 16;
        if (is_sprite_in_viewport(
                sx, sy_top, static_cast<std::int32_t>(sprite.width_pixels),
                static_cast<std::int32_t>(sprite.height_rows), vp.x, vp.y, vp.w,
                vp.h)) {
          gfx_blit_masked_sprite(frame, sx, sy_top, sprite, vp);
        }
        if (is_sprite_in_viewport(
                sx, sy_bot, static_cast<std::int32_t>(sprite.width_pixels),
                static_cast<std::int32_t>(sprite.height_rows), vp.x, vp.y, vp.w,
                vp.h)) {
          gfx_blit_masked_sprite(frame, sx, sy_bot, sprite, vp);
        }
      }
    }
  }

  // Render authentic 6-crystal rising beam finale cutscene (1000:40C5..41D5)
  // using FR005.2 @ 0x08F6 (16x32).
  if (state.finale_cutscene.active && !state.crystal_shatter_effect.active) {
    const auto &fc = state.finale_cutscene;
    constexpr std::uint16_t kFinaleBeamSpriteOffset = 0x08F6U;
    if (fc.phase == 0U) {
      struct BeamOffset {
        std::int16_t dx;
        std::int16_t dy;
      };
      // DS:0x9718 table (9 entries).
      static constexpr std::array<BeamOffset, 9> kBeamTable = {{
          {32, 0},
          {96, 8},
          {-48, 16},
          {64, 24},
          {-80, 32},
          {16, 40},
          {80, 48},
          {-16, 56},
          {-64, 64},
      }};
      std::int16_t jitter = fc.x_jitter;
      for (const auto &entry : kBeamTable) {
        jitter = static_cast<std::int16_t>(jitter ^ 4);
        draw_level_sprite_by_byte_offset(
            frame, state, kFinaleBeamSpriteOffset,
            state.player.x + entry.dx - jitter,
            state.player.y + entry.dy + fc.beam_y_offset, vp_x, vp_y);
      }
      for (const auto &entry : kBeamTable) {
        jitter = static_cast<std::int16_t>(jitter ^ 4);
        draw_level_sprite_by_byte_offset(
            frame, state, kFinaleBeamSpriteOffset,
            state.player.x + entry.dx - jitter,
            state.player.y + entry.dy + fc.beam_y_offset - 0x60, vp_x, vp_y);
      }
    } else if (fc.phase == 1U) {
      draw_level_sprite_by_byte_offset(
          frame, state, kFinaleBeamSpriteOffset, state.player.x - 8,
          state.player.y + fc.beam_y_offset, vp_x, vp_y);
    } else {
      draw_level_sprite_by_byte_offset(frame, state, kFinaleBeamSpriteOffset,
                                       state.player.x - 8, state.player.y, vp_x,
                                       vp_y);
    }
  }

  // Render authentic 40x16 masked water splash overlay (SEG_STACK:0x48D6,
  // ds:0x089e..0x08a2) when active (1000:2902..2919).
  if (state.player.splash_overlay.timer > 0U) {
    const auto &splash = get_embedded_water_splash_sprite();
    if (splash.width_pixels > 0U && splash.height_rows > 0U) {
      const auto vp = resolve_playfield_viewport(state, frame);
      const std::int32_t sx =
          state.player.splash_overlay.x - state.camera_x + vp_x;
      const std::int32_t sy =
          state.player.splash_overlay.y - state.camera_y + vp_y;
      if (is_sprite_in_viewport(sx, sy,
                                static_cast<std::int32_t>(splash.width_pixels),
                                static_cast<std::int32_t>(splash.height_rows),
                                vp.x, vp.y, vp.w, vp.h)) {
        gfx_blit_masked_sprite(frame, sx, sy, splash, vp);
      }
    }
  }

  // Phase 10.1: draw any timed overlay last before the HUD.
  if (should_render_timed_overlay(state)) {
    bool drew_overlay = false;
    if (state.player.overlay_required_item_ptr != 0U) {
      drew_overlay = draw_timed_overlay_key_sprite(frame, state, vp_x, vp_y);
    }
    if (!drew_overlay && used_asset_background) {
      drew_overlay = draw_timed_overlay_sprite_from_asset(frame, state, *asset,
                                                          vp_x, vp_y);
    }
    if (!drew_overlay) {
      draw_player_marker(frame, state, vp_x, vp_y);
    }
  }

  // Unmounted Stage 2 carrier (1000:297F..2988 -> 1000:378E..385E, FR002.2):
  // mirror vid_blit_planar_block visibility check and trigger respawn only on
  // blit failure (AX == 0).
  if (state.carrier.state == 1U) {
    std::uint16_t off = 0x0000U;
    std::int32_t dy = 6;
    if (state.carrier.phase == 2U) {
      off = 0x0286U;
      dy = 0;
    } else if (state.carrier.phase == 3U) {
      off = 0x050CU;
      dy = 6;
    }
    const auto vp = resolve_playfield_viewport(state, frame);
    std::int32_t sprite_w = 32;
    std::int32_t sprite_h = 32;
    const auto it = std::find(state.level_sprite_offsets.begin(),
                              state.level_sprite_offsets.end(), off);
    if (it != state.level_sprite_offsets.end()) {
      const std::size_t idx = static_cast<std::size_t>(
          std::distance(state.level_sprite_offsets.begin(), it));
      if (idx < state.level_sprites.size() &&
          state.level_sprites[idx].width_pixels > 0U &&
          state.level_sprites[idx].height_rows > 0U) {
        sprite_w =
            static_cast<std::int32_t>(state.level_sprites[idx].width_pixels);
        sprite_h =
            static_cast<std::int32_t>(state.level_sprites[idx].height_rows);
      }
    }
    if (is_planar_block_visible_in_playfield(
            state.carrier.x, state.carrier.y + dy, sprite_w, sprite_h,
            state.camera_x, state.camera_y, vp.w, vp.h)) {
      draw_level_sprite_by_byte_offset(frame, state, off, state.carrier.x,
                                       state.carrier.y + dy, vp_x, vp_y);
    } else {
      respawn_stage2_carrier_if_offscreen(state);
    }
  }

  // Unmounted / post-crash Stage 9 minecart (1000:2989..29A7, FR009.2).
  if (state.minecart.state == 1U ||
      (state.minecart.state > 1U && state.player.death_freeze_ticks != 0U)) {
    draw_level_sprite_by_byte_offset(frame, state, 0x0000U, state.minecart.x,
                                     state.minecart.y, vp_x, vp_y);
  }

  // Cavern Lantern & Darkness Mechanics (Phase 14 Slice 2 / Gate 14-B)
  // Applied after playfield rendering so unlit cavern playfields remain black.
  update_room_lighting_palette(state);
  apply_cavern_darkness_mask(frame, state, vp_x, vp_y, vp_w, vp_h);

  if (state.ui.menu_state == MenuState::Pause ||
      state.ui.menu_state == MenuState::Options ||
      state.ui.menu_state == MenuState::Help ||
      state.ui.menu_state == MenuState::GameSelect) {
    ui_render_option_list(frame, state);
  }

  if (state.level_complete && state.ui.level_complete_modal &&
      state.ui.modal_active && state.ui.cinematic_frame != 0U) {
    event_finale_transition_sequence(frame, state);
  }

  if (state.ui.modal_active) {
    ui_render_modal_prompt(frame, state);
  }

  hud_render_overlay(frame, state);
  render_debug_overlay(frame, state);
}

void render_bootstrap_frame(IFramePresenter &presenter, RuntimeState &state) {
  EgaPlanarSurface frame(320, 200);
  render_bootstrap_surface(frame, state);
  if (state.palette.loaded) {
    presenter.set_palette(state.palette.entries);
  }
  presenter.present(frame);
}

IntegratedLoopSummary run_integrated_bootstrap_loop(
    const std::filesystem::path &root, IFramePresenter &presenter,
    int frame_budget, std::chrono::milliseconds frame_interval,
    IAudioBackend *audio_backend, bool debug_mode, bool debug_audio_log) {
  auto state = make_default_runtime_state();
  const auto bootstrap = initialize_runtime_scene(state, root);
  state.cheats.debug_enabled =
      debug_mode || read_bootstrap_bool_env("COMIC2_DEBUG");
  state.cheats.log_audio_to_stderr =
      state.cheats.debug_enabled &&
      (debug_audio_log || read_bootstrap_bool_env("COMIC2_DEBUG_AUDIO_LOG"));
  state.ui.lifecycle_enabled = !read_bootstrap_bool_env("COMIC2_SKIP_FRONTEND");
  state.ui.player_slot_menu_active = true;
  if (!state.ui.lifecycle_enabled && bootstrap.room_grid_loaded &&
      state.current_level == 0U && state.current_room == 0U &&
      state.player.x == 64 && state.player.y == 96) {
    state.player.x = 568; // 0x0238 (Level 0 Room 0 authentic spawn)
    state.player.y = 80;  // 0x0050
    state.player.facing_right = true;
    state.comic_x = 568;
    state.comic_y = 80;
    state.room_entrance_x = 568;
    state.room_entrance_y = 80;
    const std::int32_t vp_w =
        state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
    const std::int32_t vp_h =
        state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
    camera_update_x_follow_comic_clamped(
        state, vp_w,
        static_cast<std::int32_t>(state.room_grid.tile_w) * kTileSizePixels);
    camera_update_y_follow_comic_clamped(
        state, vp_h,
        static_cast<std::int32_t>(state.room_grid.tile_h) * kTileSizePixels);
    ent_build_room_monster_slots_for_viewport(state);
  }
  if (state.ui.persistence_dir.empty()) {
    state.ui.persistence_dir =
        state.assets_root.empty() ? root : state.assets_root;
  }

  auto dispatcher = make_default_game_dispatcher();
  dispatcher.set_trace_enabled(
      read_bootstrap_bool_env("COMIC2_TRACE_DISPATCH"));

  const auto loop = run_render_loop(state, dispatcher, presenter, frame_budget,
                                    frame_interval, audio_backend);

  return IntegratedLoopSummary{.bootstrap = bootstrap, .loop = loop};
}

FrameLoopSummary run_render_loop(RuntimeState &state,
                                 GameDispatcher &dispatcher,
                                 IFramePresenter &presenter, int frame_budget,
                                 std::chrono::milliseconds frame_interval,
                                 IAudioBackend *audio_backend) {
  FrameLoopSummary summary{};
  if (frame_budget <= 0) {
    return summary;
  }

  bool audio_enabled = false;
  if (audio_backend != nullptr) {
    audio_enabled = audio_backend->initialize();
    state.audio.audio_enabled = audio_enabled;
    if (audio_enabled) {
      if (!state.ui.lifecycle_enabled) {
        queue_audio_event(state, AudioEvent::StartupChime);
        flush_audio_events(state, audio_backend);
      }
    } else {
      // Clear any accumulated events if audio failed to initialize
      state.audio.pending_events.clear();
    }
  }

  std::vector<ReplaySnapshot> oracle_snapshots;
  auto next_tick = std::chrono::steady_clock::now();
  std::uint8_t previous_hp = state.player.hp;

  for (int frame = 0; frame < frame_budget; ++frame) {
    if (frame_interval.count() > 0) {
      const auto now = std::chrono::steady_clock::now();
      if (now < next_tick) {
        std::this_thread::sleep_until(next_tick);
      }
    }

    if (!poll_bootstrap_input(state)) {
      summary.quit_requested = true;
      break;
    }

    if (state.cheats.debug_enabled) {
      if (handle_cheat_input(state, state.input)) {
        state.input.left_pressed = false;
        state.input.right_pressed = false;
        state.input.up_pressed = false;
        state.input.down_pressed = false;
        state.input.jump_pressed = false;
        state.input.fire_pressed = false;
        state.input.mode_activate_pressed = false;
        state.input.mode_prev_pressed = false;
        state.input.mode_next_pressed = false;
        state.input.inventory_pressed = false;
        state.input.teleport_pressed = false;
        state.input.pause_pressed = false;
        state.input.any_key_pressed = false;
      }
      dispatcher.run_cheat_commands(state);
      if (state.cheats.status_message_ticks > 0U) {
        --state.cheats.status_message_ticks;
      }
    }

    const bool cheat_prompt_blocking =
        state.cheats.debug_enabled &&
        state.cheats.active_prompt != CheatPromptKind::None;
    const bool cheat_stepping =
        state.cheats.debug_enabled && state.cheats.paused &&
        state.cheats.step_one_tick && !cheat_prompt_blocking;
    const bool cheat_paused_skip =
        state.cheats.debug_enabled &&
        (cheat_prompt_blocking || (state.cheats.paused && !cheat_stepping));
    if (cheat_stepping) {
      state.cheats.step_one_tick = false;
    }

    const auto tick_start = std::chrono::steady_clock::now();
    DispatchStage current_stage = summary.last_stage;
    bool did_gameplay_tick = false;
    bool did_lifecycle_step = false;

    if (!cheat_paused_skip) {
      if (state.ui.lifecycle_enabled) {
        const bool was_gameplay =
            (state.ui.lifecycle_state == GameLifecycleState::Gameplay);
        const std::uint64_t ticks_before = state.cheats.tick_counter;
        if (!update_game_lifecycle(state, state.input, &dispatcher) ||
            state.ui.lifecycle_state == GameLifecycleState::Quit) {
          summary.quit_requested = true;
          break;
        }
        did_gameplay_tick = (state.cheats.tick_counter != ticks_before);
        did_lifecycle_step = !was_gameplay || did_gameplay_tick;
        if (did_gameplay_tick && !dispatcher.trace_log().empty()) {
          current_stage = dispatcher.trace_log().back();
        }
      } else {
        const auto result = dispatcher.run_tick(state);
        current_stage = result.stage;
        did_gameplay_tick = true;
        did_lifecycle_step = true;
      }
    }

    const auto tick_end = std::chrono::steady_clock::now();
    const auto tick_us = std::chrono::duration_cast<std::chrono::microseconds>(
                             tick_end - tick_start)
                             .count();
    summary.total_frame_time_us += static_cast<std::uint64_t>(tick_us);
    summary.max_frame_time_us = std::max(summary.max_frame_time_us,
                                         static_cast<std::uint64_t>(tick_us));

    if (!cheat_paused_skip && !state.ui.gameplay_paused) {
      // Two 18.2 Hz PIT ticks elapse per ~110 ms game frame.
      state.palette.cycle_ticks += 2U;
    }

    if (state.ui.lifecycle_enabled) {
      EgaPlanarSurface lifecycle_frame(320, 200);
      render_game_lifecycle_frame(lifecycle_frame, state);
      if (state.palette.loaded) {
        presenter.set_palette(state.palette.entries);
      }
      presenter.present(lifecycle_frame);
    } else {
      render_bootstrap_frame(presenter, state);
    }

    if (!cheat_paused_skip) {
      if (audio_enabled) {
        // The jump sound is queued by the player controller at actual jump
        // initiation (player_do_jump int3 at 1000:2476); do not queue it here
        // from the airborne flag edge or ledge fall-triggers would beep too.
        if (previous_hp > 0 && state.player.hp == 0) {
          queue_audio_event(state, AudioEvent::Hazard);
        }
        flush_audio_events(state, audio_backend);
        audio_backend->update();
      }

      // Advance the in-state PIT 18.2 Hz sound playback stream (2 PIT ticks per
      // ~110 ms game frame, matching isr_timer_sound_int08 at 1000:0866).
      for (int pit_step = 0; pit_step < 2 && state.audio.sound.is_playing;
           ++pit_step) {
        advance_sound_stream(state.audio.sound, 44100);
      }

      if (did_gameplay_tick &&
          read_bootstrap_bool_env("COMIC2_ORACLE_REPLAY")) {
        std::vector<InputState> single_frame_inputs(1, state.input);
        RuntimeState oracle_state = state;
        capture_oracle_trace_if_enabled(oracle_state, dispatcher,
                                        single_frame_inputs, oracle_snapshots);
      }

      if (did_lifecycle_step) {
        summary.ticks_processed += 1;
      }
      previous_hp = state.player.hp;
    }

    summary.frames_rendered += 1;
    summary.last_stage = current_stage;

    if (frame_interval.count() > 0) {
      next_tick += frame_interval;
      const auto now = std::chrono::steady_clock::now();
      if (next_tick < now) {
        next_tick = now + frame_interval;
      }
    }
  }

  if (audio_enabled) {
    audio_backend->shutdown();
  }

  if (summary.frames_rendered > 0) {
    summary.average_frame_time_us =
        summary.total_frame_time_us /
        static_cast<std::uint64_t>(summary.frames_rendered);
  }
  summary.estimated_state_bytes = estimate_runtime_state_bytes(state);

  return summary;
}

int run_bootstrap_entry(const std::filesystem::path &root) {
  std::cout << "Starting comic2 bootstrap from: " << root.string() << "\n";

  auto state = make_default_runtime_state();
  const auto bootstrap = initialize_runtime_scene(state, root);

  if (!bootstrap.room_grid_loaded) {
    std::cerr << "WARNING: no bootstrap room grid loaded from " << root.string()
              << " (room loader remains provisional)\n";
  }

  std::cout << "Bootstrap resources: metadata_files="
            << bootstrap.metadata_files_tried
            << " sprite_files=" << bootstrap.sprite_files_tried
            << " room_grid_loaded=" << std::boolalpha
            << bootstrap.room_grid_loaded
            << " using_placeholder=" << bootstrap.using_placeholder
            << std::noboolalpha << "\n";
  if (!bootstrap.assets_root_used.empty()) {
    std::cout << "Assets root: " << bootstrap.assets_root_used.string() << "\n";
  }
  std::cout << "Loaded metadata bytes=" << state.level_metadata_bytes.size()
            << " room_bytes=" << state.room_resource_bytes.size()
            << " sprite_bytes=" << state.sprite_resource_bytes.size() << "\n";

  auto dispatcher = make_default_game_dispatcher();
  dispatcher.set_trace_enabled(true);

  MemoryFramePresenter presenter;
  const int tick_budget = read_bootstrap_tick_budget();
  const auto loop_summary = run_render_loop(
      state, dispatcher, presenter, tick_budget, std::chrono::milliseconds(0));

  std::cout << "Bootstrap loop frames=" << loop_summary.frames_rendered
            << " last_stage=" << to_string(loop_summary.last_stage)
            << " input_left=" << state.input.left_pressed
            << " input_right=" << state.input.right_pressed
            << " input_jump=" << state.input.jump_pressed
            << " input_down=" << state.input.down_pressed << "\n";

  std::cout << "Bootstrap ready: level=" << state.current_level
            << " room=" << state.current_room
            << " frame_captured=" << std::boolalpha << presenter.has_frame()
            << std::noboolalpha << "\n";

  return 0;
}

BootstrapTickSummary run_bootstrap_tick(RuntimeState &state,
                                        GameDispatcher &dispatcher,
                                        IFramePresenter &presenter) {

  (void)poll_bootstrap_input(state);
  const auto result = dispatcher.run_tick(state);
  render_bootstrap_frame(presenter, state);

  return BootstrapTickSummary{
      .stage = result.stage, .input_captured = true, .frame_presented = true};
}

} // namespace comic2
