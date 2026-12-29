#include "comic2/renderer.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

#include "comic2/collectibles.hpp"
#include "comic2/level_data.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/tile_collision.hpp"

#ifdef COMIC2_USE_SDL2
#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
#error "SDL2 headers not found"
#endif
#endif

namespace comic2 {

Ega4PlaneImage make_masked_sprite_image(const MaskedSpriteRecord &record) {
  if (record.width_pixels == 0U || record.height_rows == 0U) {
    throw std::invalid_argument(
        "MaskedSpriteRecord width_pixels and height_rows must be non-zero");
  }

  const std::size_t width_bytes =
      (static_cast<std::size_t>(record.width_pixels) + 7U) / 8U;
  const std::size_t plane_bytes =
      width_bytes * static_cast<std::size_t>(record.height_rows);

  if (plane_bytes > std::numeric_limits<std::uint16_t>::max()) {
    throw std::invalid_argument(
        "MaskedSpriteRecord row span exceeds uint16_t limit");
  }

  for (std::size_t plane = 0; plane < record.planes.size(); ++plane) {
    if (record.planes[plane].size() < plane_bytes) {
      throw std::invalid_argument(
          "MaskedSpriteRecord plane size is smaller than width_bytes * "
          "height_rows");
    }
  }

  Ega4PlaneImage image{};
  image.width_bytes = static_cast<std::uint16_t>(width_bytes);
  image.height_rows = record.height_rows;
  image.row_span_bytes = static_cast<std::uint16_t>(plane_bytes);

  for (std::size_t plane = 0; plane < record.planes.size(); ++plane) {
    const auto &source = record.planes[plane];
    auto &target = image.planes[plane];
    target.assign(source.begin(),
                  source.begin() + static_cast<std::ptrdiff_t>(plane_bytes));
  }

  return image;
}

namespace {

std::size_t checked_offset(const EgaPlanarSurface &surface, std::size_t x_byte,
                           std::size_t y_row) {
  if (x_byte >= surface.row_stride_bytes()) {
    throw std::out_of_range("x_byte out of range");
  }
  if (y_row >= surface.height_rows()) {
    throw std::out_of_range("y_row out of range");
  }
  return y_row * surface.row_stride_bytes() + x_byte;
}

std::uint8_t read_surface_color(const EgaPlanarSurface &surface, std::int32_t x,
                                std::int32_t y) {
  if (x < 0 || y < 0 || x >= surface.width_pixels() ||
      y >= surface.height_rows()) {
    return 0;
  }

  const auto x_byte = static_cast<std::size_t>(x / 8);
  const auto bit = static_cast<std::uint8_t>(7 - (x % 8));
  const auto y_row = static_cast<std::size_t>(y);
  std::uint8_t color_index = 0;

  for (std::size_t plane = 0; plane < EgaPlanarSurface::kPlaneCount; ++plane) {
    const auto value = surface.get_plane_byte(plane, x_byte, y_row);
    if ((value & static_cast<std::uint8_t>(1U << bit)) != 0U) {
      color_index |= static_cast<std::uint8_t>(1U << plane);
    }
  }

  return color_index;
}

void set_surface_pixel(EgaPlanarSurface &surface, std::int32_t x,
                       std::int32_t y, std::uint8_t color_index) {
  if (x < 0 || y < 0 || x >= surface.width_pixels() ||
      y >= surface.height_rows()) {
    return;
  }

  const auto x_byte = static_cast<std::size_t>(x / 8);
  const auto bit = static_cast<std::uint8_t>(7 - (x % 8));
  const auto mask = static_cast<std::uint8_t>(1U << bit);
  const auto y_row = static_cast<std::size_t>(y);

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

void or_surface_pixel(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                      std::uint8_t color_index) {
  if (x < 0 || y < 0 || x >= surface.width_pixels() ||
      y >= surface.height_rows()) {
    return;
  }

  const auto x_byte = static_cast<std::size_t>(x / 8);
  const auto bit = static_cast<std::uint8_t>(7 - (x % 8));
  const auto mask = static_cast<std::uint8_t>(1U << bit);
  const auto y_row = static_cast<std::size_t>(y);

  for (std::size_t plane = 0; plane < EgaPlanarSurface::kPlaneCount; ++plane) {
    if (((color_index >> plane) & 0x1U) == 0U) {
      continue;
    }

    auto value = surface.get_plane_byte(plane, x_byte, y_row);
    value = static_cast<std::uint8_t>(value | mask);
    surface.set_plane_byte(plane, x_byte, y_row, value);
  }
}

std::uint8_t read_sprite_pixel_color(const Ega4PlaneImage &sprite,
                                     std::size_t x_pixels, std::size_t y_rows) {
  if (x_pixels >= static_cast<std::size_t>(sprite.width_bytes) * 8U ||
      y_rows >= static_cast<std::size_t>(sprite.height_rows)) {
    return 0;
  }

  const auto x_byte = x_pixels / 8U;
  const auto bit = static_cast<std::uint8_t>(7U - (x_pixels % 8U));
  const auto row_off = y_rows * static_cast<std::size_t>(sprite.width_bytes);
  std::uint8_t color_index = 0;

  for (std::size_t plane = 0; plane < sprite.planes.size(); ++plane) {
    const auto value = sprite.planes[plane][row_off + x_byte];
    if ((value & static_cast<std::uint8_t>(1U << bit)) != 0U) {
      color_index |= static_cast<std::uint8_t>(1U << plane);
    }
  }

  return color_index;
}

} // namespace

EgaPlanarSurface::EgaPlanarSurface(std::uint16_t width_pixels,
                                   std::uint16_t height_rows)
    : width_pixels_(width_pixels), height_rows_(height_rows),
      row_stride_bytes_(static_cast<std::size_t>(width_pixels + 7U) / 8U) {
  if (width_pixels == 0 || height_rows == 0) {
    throw std::invalid_argument("surface dimensions must be non-zero");
  }

  const auto plane_bytes = plane_size_bytes();
  for (auto &p : planes_) {
    p.assign(plane_bytes, 0);
  }
}

void EgaPlanarSurface::clear(std::uint8_t value) {
  for (auto &p : planes_) {
    std::fill(p.begin(), p.end(), value);
  }
}

// cppcheck-suppress functionConst
std::span<std::uint8_t> EgaPlanarSurface::plane(std::size_t index) {
  if (index >= kPlaneCount) {
    throw std::out_of_range("plane index out of range");
  }
  return planes_[index];
}

std::span<const std::uint8_t> EgaPlanarSurface::plane(std::size_t index) const {
  if (index >= kPlaneCount) {
    throw std::out_of_range("plane index out of range");
  }
  return planes_[index];
}

std::uint8_t EgaPlanarSurface::get_plane_byte(std::size_t plane_index,
                                              std::size_t x_byte,
                                              std::size_t y_row) const {
  if (plane_index >= kPlaneCount) {
    throw std::out_of_range("plane index out of range");
  }
  const auto off = checked_offset(*this, x_byte, y_row);
  return planes_[plane_index][off];
}

void EgaPlanarSurface::set_plane_byte(std::size_t plane_index,
                                      std::size_t x_byte, std::size_t y_row,
                                      std::uint8_t value) {
  if (plane_index >= kPlaneCount) {
    throw std::out_of_range("plane index out of range");
  }
  const auto off = checked_offset(*this, x_byte, y_row);
  planes_[plane_index][off] = value;
}

void EgaPageFlipper::init_double_buffering() {
  // Initialize double buffering with page 0x2000 as the active page
  // This matches the original assembly code behavior
  active_page_ = 0x2000;
}

void EgaPageFlipper::present_and_flip_page() {
  // Flip between pages by XORing with 0x2000
  // This matches the original assembly code behavior:
  // xor cs:word_773F, 2000h
  active_page_ ^= 0x2000;
}

namespace {

bool is_valid_masked_sprite_record(const MaskedSpriteRecord &record) {
  if (record.width_pixels == 0U || record.height_rows == 0U) {
    return false;
  }

  const auto expected_mask_bytes = record.mask_byte_count();
  if (expected_mask_bytes == 0U ||
      record.mask_bytes.size() != expected_mask_bytes ||
      record.mask_bytes.empty()) {
    return false;
  }

  return std::all_of(record.planes.begin(), record.planes.end(),
                     [expected_mask_bytes](const auto &plane) {
                       return plane.size() == expected_mask_bytes;
                     });
}

} // namespace

std::size_t
map_runtime_entity_slot_to_sprite_index(const RuntimeState &state,
                                        const RuntimeEntitySlot32 &slot) {
  // Authentic archetype sprite table lookup (1000:5090..50E4): resolve exact
  // byte offset from arch->left/right_sprite_offsets in
  // state.level_sprite_offsets.
  if (const auto *arch = find_monster_archetype(slot.unknown_0c);
      arch != nullptr && !state.level_sprite_offsets.empty()) {
    const auto &tbl = (slot.dir_toggle == 2U) ? arch->left_sprite_offsets
                                              : arch->right_sprite_offsets;
    if (!tbl.empty()) {
      std::size_t frame_idx = 0U;
      if ((slot.param_a != 0 || slot.param_b != 0) && arch->move_frames > 0U) {
        frame_idx = static_cast<std::size_t>(arch->idle_frames) +
                    (static_cast<std::size_t>(slot.anim_tick) %
                     static_cast<std::size_t>(arch->move_frames));
      } else if (arch->idle_frames > 0U) {
        frame_idx = static_cast<std::size_t>(slot.anim_tick) %
                    static_cast<std::size_t>(arch->idle_frames);
      }
      if (frame_idx >= tbl.size()) {
        frame_idx = frame_idx % tbl.size();
      }
      const std::uint16_t target_offset = tbl[frame_idx];
      const auto it =
          std::find(state.level_sprite_offsets.begin(),
                    state.level_sprite_offsets.end(), target_offset);
      if (it != state.level_sprite_offsets.end()) {
        return static_cast<std::size_t>(
            std::distance(state.level_sprite_offsets.begin(), it));
      }
    }
  }

  std::vector<std::size_t> candidates;
  candidates.reserve(state.level_sprites.size());
  for (std::size_t i = 0; i < state.level_sprites.size(); ++i) {
    const auto &record = state.level_sprites[i];
    if (!is_valid_masked_sprite_record(record)) {
      continue;
    }
    if (record.width_pixels == 16U && record.height_rows == 16U) {
      candidates.push_back(i);
    }
  }

  if (candidates.empty()) {
    return static_cast<std::size_t>(state.level_sprites.size());
  }

  const bool is_authentic_monster = (slot.unknown_0c != 0U);
  const auto behavior =
      static_cast<std::uint16_t>(slot.behavior_state & 0x000F);
  if (!is_authentic_monster && behavior == kBehaviorGem) {
    return candidates.front();
  }
  if (!is_authentic_monster && behavior == kBehaviorPowerup) {
    return candidates.size() > 1U ? candidates[1] : candidates.front();
  }

  const std::size_t frame_offset = compute_entity_animation_frame(slot);
  const std::size_t dir_offset = (slot.dir_toggle == 2) ? 1U : 0U;
  const std::uint16_t mixed = static_cast<std::uint16_t>(
      slot.type_flags ^ slot.behavior_state ^ slot.mapped_object_ptr);
  const std::size_t base_idx = static_cast<std::size_t>(mixed);
  return candidates[(base_idx + dir_offset + frame_offset) % candidates.size()];
}

namespace {

bool try_draw_level_sprite_record(EgaPlanarSurface &frame,
                                  const RuntimeState &state,
                                  std::size_t sprite_index,
                                  std::int32_t x_pixels, std::int32_t y_rows) {
  if (sprite_index >= state.level_sprites.size()) {
    return false;
  }

  const auto &record = state.level_sprites[sprite_index];
  if (!is_valid_masked_sprite_record(record)) {
    return false;
  }

  const auto vp = resolve_playfield_viewport(state, frame);
  if (!is_sprite_in_viewport(x_pixels, y_rows,
                             static_cast<std::int32_t>(record.width_pixels),
                             static_cast<std::int32_t>(record.height_rows),
                             vp.x, vp.y, vp.w, vp.h)) {
    return true;
  }

  gfx_blit_masked_sprite(frame, x_pixels, y_rows, record, vp);
  return true;
}

std::uint8_t resolve_entity_color(const RuntimeEntitySlot32 &slot) {
  const bool is_authentic_monster = (slot.unknown_0c != 0U);
  const auto behavior = slot.behavior_state & 0x000F;
  if (!is_authentic_monster && behavior == kBehaviorGem) {
    return 0x03U;
  }
  if (!is_authentic_monster && behavior == kBehaviorPowerup) {
    return 0x0CU;
  }

  const std::uint16_t seed = static_cast<std::uint16_t>(
      slot.behavior_state + slot.mapped_object_ptr + slot.type_flags);
  return static_cast<std::uint8_t>(((seed & 0x0F) | 0x01U) & 0x0FU);
}

void set_sprite_pixel(Ega4PlaneImage &sprite, std::size_t x_pixels,
                      std::size_t y_rows, std::uint8_t color) {
  if (x_pixels >= 16U || y_rows >= 16U) {
    return;
  }

  const std::size_t x_byte = x_pixels / 8U;
  const std::uint8_t bit = static_cast<std::uint8_t>(7U - (x_pixels % 8U));
  const std::size_t row_off =
      y_rows * static_cast<std::size_t>(sprite.width_bytes);

  for (std::size_t plane = 0; plane < sprite.planes.size(); ++plane) {
    if ((color >> plane) & 0x1U) {
      sprite.planes[plane][row_off + x_byte] |=
          static_cast<std::uint8_t>(1U << bit);
    }
  }
}

Ega4PlaneImage make_entity_placeholder_sprite(const RuntimeEntitySlot32 &slot) {
  Ega4PlaneImage sprite{};
  constexpr std::uint16_t kSpriteWidthBytes = 2;
  constexpr std::uint16_t kSpriteHeightRows = 16;
  sprite.width_bytes = kSpriteWidthBytes;
  sprite.height_rows = kSpriteHeightRows;
  sprite.row_span_bytes =
      static_cast<std::uint16_t>(kSpriteWidthBytes * kSpriteHeightRows);

  const std::uint8_t color = resolve_entity_color(slot);
  for (auto &plane_bytes : sprite.planes) {
    plane_bytes.assign(static_cast<std::size_t>(sprite.width_bytes) *
                           sprite.height_rows,
                       0x00);
  }

  const bool is_authentic_monster = (slot.unknown_0c != 0U);
  const auto behavior = slot.behavior_state & 0x000F;
  if (!is_authentic_monster && behavior == kBehaviorGem) {
    set_sprite_pixel(sprite, 0, 0, color);
    set_sprite_pixel(sprite, 8, 4, color);
    set_sprite_pixel(sprite, 9, 4, color);
    set_sprite_pixel(sprite, 8, 5, color);
    set_sprite_pixel(sprite, 9, 5, color);
    set_sprite_pixel(sprite, 8, 6, color);
    return sprite;
  }

  if (!is_authentic_monster && behavior == kBehaviorPowerup) {
    set_sprite_pixel(sprite, 0, 0, color);
    set_sprite_pixel(sprite, 7, 4, color);
    set_sprite_pixel(sprite, 8, 4, color);
    set_sprite_pixel(sprite, 7, 5, color);
    set_sprite_pixel(sprite, 8, 5, color);
    set_sprite_pixel(sprite, 7, 6, color);
    set_sprite_pixel(sprite, 8, 6, color);
    return sprite;
  }

  for (std::size_t plane = 0; plane < sprite.planes.size(); ++plane) {
    if ((color >> plane) & 0x1U) {
      auto &plane_bytes = sprite.planes[plane];
      for (std::size_t row = 0; row < sprite.height_rows; ++row) {
        const std::size_t row_off = row * sprite.width_bytes;
        plane_bytes[row_off] = 0xFF;
        plane_bytes[row_off + 1] = 0xFF;
      }
    }
  }

  return sprite;
}

std::uint8_t resolve_projectile_color(const ProjectileState &projectile) {
  const std::uint16_t seed = static_cast<std::uint16_t>(
      projectile.anim_frame * 5U + (projectile.active ? 0x01U : 0x00U) +
      (projectile.x_vel != 0 ? 0x02U : 0x00U));
  return static_cast<std::uint8_t>(((seed & 0x0FU) | 0x04U) & 0x0FU);
}

Ega4PlaneImage
make_projectile_placeholder_sprite(const ProjectileState &projectile) {
  Ega4PlaneImage sprite{};
  constexpr std::uint16_t kSpriteWidthBytes = 2;
  constexpr std::uint16_t kSpriteHeightRows = 8;
  sprite.width_bytes = kSpriteWidthBytes;
  sprite.height_rows = kSpriteHeightRows;
  sprite.row_span_bytes =
      static_cast<std::uint16_t>(kSpriteWidthBytes * kSpriteHeightRows);

  const std::uint8_t color = resolve_projectile_color(projectile);
  for (std::size_t plane = 0; plane < sprite.planes.size(); ++plane) {
    auto &plane_bytes = sprite.planes[plane];
    plane_bytes.assign(static_cast<std::size_t>(sprite.width_bytes) *
                           sprite.height_rows,
                       0x00);
    if ((color >> plane) & 0x1U) {
      for (std::size_t row = 0; row < sprite.height_rows; ++row) {
        const std::size_t row_off = row * sprite.width_bytes;
        plane_bytes[row_off] = 0xFF;
        plane_bytes[row_off + 1] = 0xFF;
      }
    }
  }

  return sprite;
}

} // namespace

void gfx_blit_masked_sprite(EgaPlanarSurface &dest, std::int32_t x_pixels,
                            std::int32_t y_rows,
                            const MaskedSpriteRecord &record,
                            const PlayfieldViewport &clip) {
  if (!is_valid_masked_sprite_record(record) || clip.w <= 0 || clip.h <= 0) {
    return;
  }

  const std::int32_t clip_x0 = std::max<std::int32_t>(0, clip.x);
  const std::int32_t clip_y0 = std::max<std::int32_t>(0, clip.y);
  const std::int32_t clip_x1 = std::min<std::int32_t>(
      static_cast<std::int32_t>(dest.width_pixels()), clip.x + clip.w);
  const std::int32_t clip_y1 = std::min<std::int32_t>(
      static_cast<std::int32_t>(dest.height_rows()), clip.y + clip.h);
  if (clip_x0 >= clip_x1 || clip_y0 >= clip_y1) {
    return;
  }

  const std::size_t width_bytes =
      (static_cast<std::size_t>(record.width_pixels) + 7U) / 8U;
  const std::size_t width_px = static_cast<std::size_t>(record.width_pixels);
  const std::size_t height_px = static_cast<std::size_t>(record.height_rows);

  for (std::size_t row = 0; row < height_px; ++row) {
    const std::int32_t dy = y_rows + static_cast<std::int32_t>(row);
    if (dy < clip_y0 || dy >= clip_y1) {
      continue;
    }
    const std::size_t row_off = row * width_bytes;
    for (std::size_t sx = 0; sx < width_px; ++sx) {
      const std::int32_t dx = x_pixels + static_cast<std::int32_t>(sx);
      if (dx < clip_x0 || dx >= clip_x1) {
        continue;
      }
      const std::size_t sbyte = sx / 8U;
      const std::uint8_t sbit = static_cast<std::uint8_t>(7U - (sx % 8U));
      const std::uint8_t mask_val = record.mask_bytes[row_off + sbyte];
      const bool keep_bg = ((mask_val >> sbit) & 0x1U) != 0U;

      std::uint8_t sprite_color = 0U;
      for (std::size_t plane = 0; plane < 4U; ++plane) {
        if (((record.planes[plane][row_off + sbyte] >> sbit) & 0x1U) != 0U) {
          sprite_color |= static_cast<std::uint8_t>(1U << plane);
        }
      }

      const std::uint8_t bg_color =
          keep_bg ? read_surface_color(dest, dx, dy) : 0U;
      set_surface_pixel(dest, dx, dy,
                        static_cast<std::uint8_t>(bg_color | sprite_color));
    }
  }
}

void gfx_blit_masked_sprite(EgaPlanarSurface &dest, std::int32_t x_pixels,
                            std::int32_t y_rows,
                            const MaskedSpriteRecord &record) {
  const PlayfieldViewport full_surface{
      0, 0, static_cast<std::int32_t>(dest.width_pixels()),
      static_cast<std::int32_t>(dest.height_rows())};
  gfx_blit_masked_sprite(dest, x_pixels, y_rows, record, full_surface);
}

void gfx_rle_blit_opaque_4plane(EgaPlanarSurface &dest, std::size_t x_pixels,
                                std::size_t y_rows,
                                const Ega4PlaneImage &image_data) {
  // Validate destination coordinates
  if (x_pixels >= dest.width_pixels() || y_rows >= dest.height_rows()) {
    throw std::out_of_range("blit coordinates out of range");
  }

  // Validate image dimensions
  if (image_data.width_bytes == 0 || image_data.height_rows == 0) {
    throw std::invalid_argument(
        "image width_bytes and height_rows must be non-zero for blitting");
  }

  // Calculate destination row stride in bytes
  const auto dest_row_stride = dest.row_stride_bytes();
  const auto dest_byte_offset = x_pixels / 8;

  if (dest_byte_offset + image_data.width_bytes > dest_row_stride ||
      y_rows + image_data.height_rows > dest.height_rows()) {
    throw std::out_of_range("blit region exceeds destination surface bounds");
  }

  const auto required_plane_bytes =
      static_cast<std::size_t>(image_data.width_bytes) *
      static_cast<std::size_t>(image_data.height_rows);
  for (std::size_t plane_index = 0; plane_index < 4; ++plane_index) {
    if (image_data.planes[plane_index].size() < required_plane_bytes) {
      throw std::invalid_argument(
          "image plane buffer smaller than width_bytes * height_rows");
    }
  }

  // For each plane, copy row-by-row using explicit image dimensions
  for (std::size_t plane_index = 0; plane_index < 4; ++plane_index) {
    const auto &source_plane = image_data.planes[plane_index];
    auto dest_plane_span = dest.plane(plane_index);
    auto dest_plane = dest_plane_span.data();

    for (std::size_t row = 0; row < image_data.height_rows; ++row) {
      const auto source_offset = row * image_data.width_bytes;
      const auto dest_offset =
          (y_rows + row) * dest_row_stride + dest_byte_offset;

      std::copy(
          source_plane.begin() + static_cast<std::ptrdiff_t>(source_offset),
          source_plane.begin() + static_cast<std::ptrdiff_t>(
                                     source_offset + image_data.width_bytes),
          dest_plane + static_cast<std::ptrdiff_t>(dest_offset));
    }
  }
}

bool is_sprite_in_viewport(std::int32_t x, std::int32_t y, std::int32_t width,
                           std::int32_t height, std::int32_t viewport_x,
                           std::int32_t viewport_y, std::int32_t viewport_width,
                           std::int32_t viewport_height) {
  const std::int32_t viewport_right = viewport_x + viewport_width;
  const std::int32_t viewport_bottom = viewport_y + viewport_height;

  return (x + width > viewport_x) && (x < viewport_right) &&
         (y + height > viewport_y) && (y < viewport_bottom);
}

// Authentic Captain Comic II 8x8 font glyph table (transcribed from
// comic2_data.asm SEG_STACK:0xA6F4 / data_0.bin offset 0x131C4, covering
// ASCII 0x20..0x5A including double-line window border glyphs 0x22..0x26 and
// 0x3A..0x3C). Each entry is 8 bytes, one byte per row, bit 7 = leftmost pixel.
std::array<std::uint8_t, 8> get_font_glyph_8x8(char c) {
  // clang-format off
  static constexpr std::uint8_t kGlyphs[59][8] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // 0x20 ' '
    {0x60, 0xF0, 0xF0, 0x60, 0x00, 0x60, 0x60, 0x00}, // 0x21 '!'
    {0xFF, 0x80, 0x80, 0x9F, 0x90, 0x90, 0x90, 0x90}, // 0x22 '"' (top-left border)
    {0xFF, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00}, // 0x23 '#' (top border)
    {0xFF, 0x01, 0x01, 0xF9, 0x09, 0x09, 0x09, 0x09}, // 0x24 '$' (top-right border)
    {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}, // 0x25 '%' (left border)
    {0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09}, // 0x26 '&' (right border)
    {0x18, 0x18, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00}, // 0x27 '\''
    {0x18, 0x30, 0x30, 0x30, 0x30, 0x30, 0x18, 0x00}, // 0x28 '('
    {0x30, 0x18, 0x18, 0x18, 0x18, 0x18, 0x30, 0x00}, // 0x29 ')'
    {0x00, 0x00, 0x00, 0x3C, 0x00, 0x00, 0x00, 0x00}, // 0x2A '*'
    {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}, // 0x2B '+'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30}, // 0x2C ','
    {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00}, // 0x2D '-'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30, 0x00}, // 0x2E '.'
    {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}, // 0x2F '/'
    {0x7C, 0x06, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 0x30 '0'
    {0x18, 0x00, 0x78, 0x18, 0x18, 0x18, 0x18, 0x00}, // 0x31 '1'
    {0x7C, 0xC0, 0x06, 0x7C, 0xE0, 0xC0, 0xFE, 0x00}, // 0x32 '2'
    {0x7C, 0xC0, 0x06, 0x3C, 0x06, 0xC6, 0x7C, 0x00}, // 0x33 '3'
    {0x1E, 0x30, 0x66, 0xC6, 0xFE, 0x06, 0x06, 0x00}, // 0x34 '4'
    {0xFC, 0x00, 0xC0, 0xFC, 0x06, 0xC6, 0x7C, 0x00}, // 0x35 '5'
    {0x7C, 0x00, 0xC0, 0xFC, 0xC6, 0xC6, 0x7C, 0x00}, // 0x36 '6'
    {0xFE, 0x00, 0xC6, 0x0C, 0x18, 0x30, 0x30, 0x00}, // 0x37 '7'
    {0x7C, 0x00, 0xC6, 0x7C, 0xC6, 0xC6, 0x7C, 0x00}, // 0x38 '8'
    {0x7C, 0xC0, 0xC6, 0x7E, 0x06, 0xC6, 0x7C, 0x00}, // 0x39 '9'
    {0x90, 0x90, 0x90, 0x90, 0x9F, 0x80, 0x80, 0xFF}, // 0x3A ':' (bottom-left border)
    {0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0xFF}, // 0x3B ';' (bottom border)
    {0x09, 0x09, 0x09, 0x09, 0xF9, 0x01, 0x01, 0xFF}, // 0x3C '<' (bottom-right border)
    {0x7C, 0x7C, 0x38, 0x10, 0x38, 0x7C, 0x7C, 0x38}, // 0x3D '='
    {0x7C, 0x7C, 0x28, 0x28, 0x10, 0x38, 0x38, 0x10}, // 0x3E '>'
    {0x7C, 0xC6, 0xC6, 0x0C, 0x18, 0x00, 0x18, 0x00}, // 0x3F '?'
    {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81}, // 0x40 '@'
    {0x7C, 0x06, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00}, // 0x41 'A'
    {0xFC, 0x06, 0xC6, 0xFC, 0xC6, 0xC6, 0xFC, 0x00}, // 0x42 'B'
    {0x7C, 0x06, 0xC0, 0xC0, 0xC0, 0xE6, 0x7C, 0x00}, // 0x43 'C'
    {0xF8, 0x0C, 0xC6, 0xC6, 0xC6, 0xCC, 0xF8, 0x00}, // 0x44 'D'
    {0xFE, 0x00, 0xC0, 0xF0, 0xC0, 0xC0, 0xFE, 0x00}, // 0x45 'E'
    {0xFE, 0x00, 0xC0, 0xF0, 0xC0, 0xC0, 0xC0, 0x00}, // 0x46 'F'
    {0x7C, 0x00, 0xC0, 0xDE, 0xC6, 0xE6, 0x7C, 0x00}, // 0x47 'G'
    {0xC6, 0x06, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00}, // 0x48 'H'
    {0xFC, 0x00, 0x30, 0x30, 0x30, 0x30, 0xFC, 0x00}, // 0x49 'I'
    {0x06, 0x00, 0x06, 0x06, 0xC6, 0xC6, 0x7C, 0x00}, // 0x4A 'J'
    {0xC6, 0x0C, 0xD8, 0xF0, 0xD8, 0xCC, 0xC6, 0x00}, // 0x4B 'K'
    {0xC0, 0x00, 0xC0, 0xC0, 0xC0, 0xC0, 0xFE, 0x00}, // 0x4C 'L'
    {0xC6, 0x0E, 0xFE, 0xD6, 0xC6, 0xC6, 0xC6, 0x00}, // 0x4D 'M'
    {0xC6, 0x06, 0xF6, 0xFE, 0xDE, 0xCE, 0xC6, 0x00}, // 0x4E 'N'
    {0x7C, 0x06, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 0x4F 'O'
    {0xFC, 0x06, 0xC6, 0xFC, 0xC0, 0xC0, 0xC0, 0x00}, // 0x50 'P'
    {0x7C, 0x06, 0xC6, 0xC6, 0xD6, 0xCE, 0x7D, 0x00}, // 0x51 'Q'
    {0xFC, 0x06, 0xC6, 0xFC, 0xCC, 0xC6, 0xC6, 0x00}, // 0x52 'R'
    {0x7C, 0x06, 0xC0, 0x7C, 0x06, 0xC6, 0x7C, 0x00}, // 0x53 'S'
    {0xFC, 0x00, 0x30, 0x30, 0x30, 0x30, 0x30, 0x00}, // 0x54 'T'
    {0xC6, 0x06, 0xC6, 0xC6, 0xC6, 0xEE, 0x7C, 0x00}, // 0x55 'U'
    {0xC6, 0x06, 0xC6, 0xC6, 0x6C, 0x6C, 0x38, 0x00}, // 0x56 'V'
    {0xC6, 0x06, 0xC6, 0xD6, 0xD6, 0xEE, 0x44, 0x00}, // 0x57 'W'
    {0xC6, 0x0C, 0x38, 0x10, 0x38, 0x6C, 0xC6, 0x00}, // 0x58 'X'
    {0xC6, 0x06, 0xC6, 0x7E, 0x06, 0xC6, 0x7C, 0x00}, // 0x59 'Y'
    {0xFE, 0x00, 0x18, 0x30, 0x60, 0xC0, 0xFE, 0x00}, // 0x5A 'Z'
  };
  // clang-format on

  if (c >= 'a' && c <= 'z') {
    c = static_cast<char>(c - 'a' + 'A');
  }
  const auto code = static_cast<unsigned char>(c);
  if (code >= 0x20U && code <= 0x5AU) {
    const auto &row = kGlyphs[code - 0x20U];
    std::array<std::uint8_t, 8> result{};
    std::copy(std::begin(row), std::end(row), result.begin());
    return result;
  }
  return {};
}

void blit_font_glyph(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                     char c, std::uint8_t color_index) {
  const auto glyph = get_font_glyph_8x8(c);
  for (std::int32_t row = 0; row < 8; ++row) {
    const std::uint8_t bits = glyph[static_cast<std::size_t>(row)];
    for (std::int32_t col = 0; col < 8; ++col) {
      if ((bits >> (7 - col)) & 0x1U) {
        set_surface_pixel(surface, x + col, y + row, color_index);
      }
    }
  }
}

void blit_string(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                 const char *text, std::uint8_t color_index) {
  if (text == nullptr) {
    return;
  }
  for (; *text != '\0'; ++text, x += 8) {
    blit_font_glyph(surface, x, y, *text, color_index);
  }
}

void gfx_rle_blit_masked_or_4plane(EgaPlanarSurface &dest, std::size_t x_pixels,
                                   std::size_t y_rows,
                                   const Ega4PlaneImage &image_data) {
  // Validate destination coordinates
  if (x_pixels >= dest.width_pixels() || y_rows >= dest.height_rows()) {
    throw std::out_of_range("blit coordinates out of range");
  }

  // Validate image dimensions
  if (image_data.width_bytes == 0 || image_data.height_rows == 0) {
    throw std::invalid_argument(
        "image width_bytes and height_rows must be non-zero for blitting");
  }

  const auto required_plane_bytes =
      static_cast<std::size_t>(image_data.width_bytes) *
      static_cast<std::size_t>(image_data.height_rows);
  for (std::size_t plane_index = 0; plane_index < 4; ++plane_index) {
    if (image_data.planes[plane_index].size() < required_plane_bytes) {
      throw std::invalid_argument(
          "image plane buffer smaller than width_bytes * height_rows");
    }
  }

  const auto dest_row_stride = dest.row_stride_bytes();
  const auto dest_byte_offset = x_pixels / 8;

  if ((x_pixels % 8U) == 0U &&
      dest_byte_offset + image_data.width_bytes <= dest_row_stride &&
      y_rows + image_data.height_rows <= dest.height_rows()) {

    for (std::size_t plane_index = 0; plane_index < 4; ++plane_index) {
      const auto &source_plane = image_data.planes[plane_index];
      auto dest_plane_span = dest.plane(plane_index);
      auto dest_plane = dest_plane_span.data();

      for (std::size_t row = 0; row < image_data.height_rows; ++row) {
        const auto source_offset = row * image_data.width_bytes;
        const auto dest_offset =
            (y_rows + row) * dest_row_stride + dest_byte_offset;

        for (std::size_t i = 0; i < image_data.width_bytes; ++i) {
          dest_plane[dest_offset + i] |= source_plane[source_offset + i];
        }
      }
    }
    return;
  }

  const auto sprite_width_pixels =
      static_cast<std::size_t>(image_data.width_bytes) * 8U;
  for (std::size_t row = 0; row < image_data.height_rows; ++row) {
    for (std::size_t src_x = 0; src_x < sprite_width_pixels; ++src_x) {
      const auto color_index = read_sprite_pixel_color(image_data, src_x, row);
      if (color_index == 0U) {
        continue;
      }

      const auto dest_x = static_cast<std::int32_t>(x_pixels) +
                          static_cast<std::int32_t>(src_x);
      const auto dest_y =
          static_cast<std::int32_t>(y_rows) + static_cast<std::int32_t>(row);
      or_surface_pixel(dest, dest_x, dest_y, color_index);
    }
  }
}

void draw_room_collectible_sprites(EgaPlanarSurface &frame,
                                   const RuntimeState &state,
                                   std::int32_t x_offset,
                                   std::int32_t y_offset) {
  const auto vp = resolve_playfield_viewport(state, frame);

  for (const auto &item : state.room_items) {
    if (item.x < 0 || item.y < 0 ||
        (item.record_index & kCollectibleHiddenFlag) != 0U) {
      continue;
    }
    const auto *sprite = find_collectible_item_sprite(item.sprite_offset);
    if (sprite == nullptr) {
      continue;
    }
    const std::int32_t sx = item.x - state.camera_x + x_offset;
    const std::int32_t sy = item.y - state.camera_y + y_offset;
    if (is_sprite_in_viewport(sx, sy,
                              static_cast<std::int32_t>(sprite->width_pixels),
                              static_cast<std::int32_t>(sprite->height_rows),
                              vp.x, vp.y, vp.w, vp.h)) {
      gfx_blit_masked_sprite(frame, sx, sy, *sprite, vp);
    }
  }

  // 1000:2931..2948: blink-render a freshly dropped item every odd tick.
  if (state.dropped_item_timer > 0U &&
      (state.player.frame_counter & 0x01U) != 0U &&
      state.dropped_item_room_slot < state.room_items.size()) {
    const auto &dropped = state.room_items[state.dropped_item_room_slot];
    const auto *sprite = find_collectible_item_sprite(dropped.sprite_offset);
    if (sprite != nullptr) {
      const std::int32_t sx = state.dropped_item_x - state.camera_x + x_offset;
      const std::int32_t sy = dropped.y - state.camera_y + y_offset;
      if (is_sprite_in_viewport(sx, sy,
                                static_cast<std::int32_t>(sprite->width_pixels),
                                static_cast<std::int32_t>(sprite->height_rows),
                                vp.x, vp.y, vp.w, vp.h)) {
        gfx_blit_masked_sprite(frame, sx, sy, *sprite, vp);
      }
    }
  }
}

void draw_runtime_entity_sprites(EgaPlanarSurface &frame,
                                 const RuntimeState &state,
                                 std::int32_t x_offset, std::int32_t y_offset) {
  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t vp_x = vp.x;
  const std::int32_t vp_y = vp.y;
  const std::int32_t vp_w = vp.w;
  const std::int32_t vp_h = vp.h;

  for (const auto &slot : state.runtime_slots) {
    if (!is_runtime_slot_active(slot)) {
      continue;
    }

    const std::int32_t px0 = slot.x - state.camera_x + x_offset;
    const std::int32_t py0 = slot.y - state.camera_y + y_offset;
    if (px0 < vp_x - 16 || py0 < vp_y - 16) {
      continue;
    }

    const auto sprite_index =
        map_runtime_entity_slot_to_sprite_index(state, slot);
    if (try_draw_level_sprite_record(frame, state, sprite_index, px0, py0)) {
      continue;
    }

    if (!is_sprite_in_viewport(px0, py0, 16, 16, vp_x, vp_y, vp_w, vp_h)) {
      continue;
    }

    const std::int32_t max_x = std::max<std::int32_t>(vp_x, vp_x + vp_w - 16);
    const std::int32_t max_y = std::max<std::int32_t>(vp_y, vp_y + vp_h - 16);
    const std::int32_t clamped_x =
        std::max<std::int32_t>(vp_x, std::min(px0, max_x));
    const std::int32_t clamped_y =
        std::max<std::int32_t>(vp_y, std::min(py0, max_y));
    const auto sprite = make_entity_placeholder_sprite(slot);
    gfx_rle_blit_masked_or_4plane(frame, static_cast<std::size_t>(clamped_x),
                                  static_cast<std::size_t>(clamped_y), sprite);
  }
}

void draw_runtime_projectile_sprites(EgaPlanarSurface &frame,
                                     const RuntimeState &state,
                                     std::int32_t x_offset,
                                     std::int32_t y_offset) {
  const auto vp = resolve_playfield_viewport(state, frame);
  const std::int32_t vp_x = vp.x;
  const std::int32_t vp_y = vp.y;
  const std::int32_t vp_w = vp.w;
  const std::int32_t vp_h = vp.h;
  const auto &fireball_sprites = get_embedded_fireball_sprites();

  for (const auto &projectile : state.projectiles) {
    if (!projectile.active) {
      continue;
    }

    const std::int32_t px0 = projectile.x - state.camera_x + x_offset;
    const std::int32_t py0 = projectile.y - state.camera_y + y_offset;
    if (px0 < vp_x - 16 || py0 < vp_y - 8) {
      continue;
    }

    if (!fireball_sprites.empty() &&
        is_valid_masked_sprite_record(fireball_sprites[0])) {
      const auto &fireball = fireball_sprites[0];
      if (is_sprite_in_viewport(
              px0, py0, static_cast<std::int32_t>(fireball.width_pixels),
              static_cast<std::int32_t>(fireball.height_rows), vp_x, vp_y, vp_w,
              vp_h)) {
        gfx_blit_masked_sprite(frame, px0, py0, fireball, vp);
      }
      continue;
    }

    if (!is_sprite_in_viewport(px0, py0, 8, 8, vp_x, vp_y, vp_w, vp_h)) {
      continue;
    }

    const std::int32_t max_x = std::max<std::int32_t>(vp_x, vp_x + vp_w - 8);
    const std::int32_t max_y = std::max<std::int32_t>(vp_y, vp_y + vp_h - 8);
    const std::int32_t clamped_x =
        std::max<std::int32_t>(vp_x, std::min(px0, max_x));
    const std::int32_t clamped_y =
        std::max<std::int32_t>(vp_y, std::min(py0, max_y));
    const auto sprite = make_projectile_placeholder_sprite(projectile);
    gfx_rle_blit_masked_or_4plane(frame, static_cast<std::size_t>(clamped_x),
                                  static_cast<std::size_t>(clamped_y), sprite);
  }

  // DOS 1000:5E38..5E4F: render wall-impact spark (SEG_STACK:0xA4D4).
  // The `add AX, 8; add BX, 8` instructions at 1000:5E38..5E3B apply the
  // (8, 8) bezel playfield offset (matching fireball rendering at
  // 1000:5DDB..5DDE and vid_blit_planar_block at 1000:7DE7/7E2D), which is
  // already supplied here via x_offset / y_offset.
  if (fireball_sprites.size() >= 2U &&
      is_valid_masked_sprite_record(fireball_sprites[1])) {
    const auto &spark = fireball_sprites[1];
    for (const auto &impact : state.projectile_impact_sparks) {
      const std::int32_t sx = impact.x - state.camera_x + x_offset;
      const std::int32_t sy = impact.y - state.camera_y + y_offset;
      if (is_sprite_in_viewport(sx, sy,
                                static_cast<std::int32_t>(spark.width_pixels),
                                static_cast<std::int32_t>(spark.height_rows),
                                vp_x, vp_y, vp_w, vp_h)) {
        gfx_blit_masked_sprite(frame, sx, sy, spark, vp);
      }
    }
  }
}

void load_ega_palette_table(
    RuntimeState &state,
    const std::array<std::array<std::uint8_t, 4>, 16> &palette_table) {
  state.palette.loaded = true;
  state.palette.entries = palette_table;
}

std::array<std::array<std::uint8_t, 4>, 16> make_default_ega_palette() {
  // Standard EGA/VGA (DOSBox) 16-color values: 0x00/0x55/0xAA/0xFF.
  return {{
      {0x00, 0x00, 0x00, 255}, // 0: Black
      {0x00, 0x00, 0xAA, 255}, // 1: Blue
      {0x00, 0xAA, 0x00, 255}, // 2: Green
      {0x00, 0xAA, 0xAA, 255}, // 3: Cyan
      {0xAA, 0x00, 0x00, 255}, // 4: Red
      {0xAA, 0x00, 0xAA, 255}, // 5: Magenta
      {0xAA, 0x55, 0x00, 255}, // 6: Brown
      {0xAA, 0xAA, 0xAA, 255}, // 7: Light gray
      {0x55, 0x55, 0x55, 255}, // 8: Dark gray
      {0x55, 0x55, 0xFF, 255}, // 9: Light blue
      {0x55, 0xFF, 0x55, 255}, // 10: Light green
      {0x55, 0xFF, 0xFF, 255}, // 11: Light cyan
      {0xFF, 0x55, 0x55, 255}, // 12: Light red
      {0xFF, 0x55, 0xFF, 255}, // 13: Light magenta
      {0xFF, 0xFF, 0x55, 255}, // 14: Yellow
      {0xFF, 0xFF, 0xFF, 255}, // 15: White
  }};
}

std::array<std::array<std::uint8_t, 4>, 16>
make_ega_palette_from_registers(const std::array<std::uint8_t, 16> &registers) {
  const auto base = make_default_ega_palette();
  std::array<std::array<std::uint8_t, 4>, 16> out{};
  for (std::size_t i = 0; i < 16U; ++i) {
    const std::uint8_t reg = registers[i];
    const std::size_t idx =
        static_cast<std::size_t>((reg & 0x07U) | ((reg & 0x10U) >> 1U));
    out[i] = base[idx];
  }
  return out;
}

std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_0013() {
  static constexpr std::array<std::uint8_t, 16> kRegs = {
      0x00, 0x10, 0x07, 0x17, 0x01, 0x01, 0x01, 0x01,
      0x11, 0x11, 0x11, 0x11, 0x00, 0x00, 0x00, 0x00,
  };
  return make_ega_palette_from_registers(kRegs);
}

std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_0024() {
  static constexpr std::array<std::uint8_t, 16> kRegs = {
      0x00, 0x10, 0x07, 0x17, 0x06, 0x06, 0x06, 0x06,
      0x16, 0x16, 0x16, 0x16, 0x14, 0x14, 0x14, 0x14,
  };
  return make_ega_palette_from_registers(kRegs);
}

std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_abc0() {
  static constexpr std::array<std::uint8_t, 16> kRegs = {
      0x00, 0x10, 0x07, 0x17, 0x01, 0x02, 0x03, 0x04,
      0x05, 0x06, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16,
  };
  return make_ega_palette_from_registers(kRegs);
}

std::array<std::array<std::uint8_t, 4>, 16>
make_ega_palette_ds_abd1(std::uint16_t cycle_tick, bool post_wipe) {
  std::array<std::uint8_t, 16> regs = {
      0x00, 0x01, 0x02, 0x00, 0x04, 0x00, 0x06, 0x07,
      0x10, 0x11, 0x12, 0x13, 0x14, 0x00, 0x16, 0x17,
  };
  if (!post_wipe) {
    // cs:0x7106 pre-wipe star twinkle on indices 3, 5, 13
    const bool phase = (cycle_tick % 2U) == 0U;
    regs[3] = phase ? 0x10U : 0x00U;
    regs[5] = phase ? 0x10U : 0x00U;
    regs[13] = phase ? 0x00U : 0x10U;
  } else {
    // cs:0x7120 post-wipe pulsing lights on indices 3, 5, 13
    const bool bright = (cycle_tick % 3U) == 2U;
    regs[3] = bright ? 0x12U : 0x02U;
    regs[5] = bright ? 0x16U : 0x06U;
    regs[13] = bright ? 0x14U : 0x04U;
  }
  return make_ega_palette_from_registers(regs);
}

std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_abe2() {
  static constexpr std::array<std::uint8_t, 16> kRegs = {
      0x00, 0x10, 0x07, 0x17, 0x02, 0x02, 0x02, 0x02,
      0x12, 0x12, 0x12, 0x12, 0x14, 0x14, 0x14, 0x14,
  };
  return make_ega_palette_from_registers(kRegs);
}

std::array<std::array<std::uint8_t, 4>, 16> make_black_palette_mask() {
  std::array<std::array<std::uint8_t, 4>, 16> mask{};
  mask.fill({0, 0, 0, 255});
  return mask;
}

bool is_black_palette_mask(const EgaPaletteState &palette) {
  return std::all_of(palette.entries.begin(), palette.entries.end(),
                     [](const auto &color) {
                       return color[0] == 0 && color[1] == 0 && color[2] == 0;
                     });
}

namespace {

struct PaletteScriptStep {
  std::uint8_t reg_value;
  std::uint8_t delay;
};

struct PaletteScriptChannel {
  std::uint8_t palette_index;
  std::array<PaletteScriptStep, 10> steps;
  std::uint8_t step_count;
};

// Per-level retrace palette scripts (cs:0x0278 via map_init_tileset at
// 1000:198E, executed by isr_timer_sound_int08 at 1000:0849..08B9). Each
// channel rewrites one EGA palette register; a step holds for delay+1 ticks.
constexpr std::array<std::array<PaletteScriptChannel, 3>, 10>
    kLevelPaletteScripts = {{
        {{{3, {{{0x11, 1}, {0x01, 1}, {0x01, 1}}}, 3},
          {5, {{{0x01, 1}, {0x11, 1}, {0x01, 1}}}, 3},
          {13, {{{0x01, 1}, {0x01, 1}, {0x11, 1}}}, 3}}},
        {{{3, {{{0x14, 1}, {0x00, 1}, {0x00, 1}}}, 3},
          {5, {{{0x00, 1}, {0x14, 1}, {0x00, 1}}}, 3},
          {13, {{{0x00, 1}, {0x00, 1}, {0x14, 1}}}, 3}}},
        {{{3, {{{0x16, 1}, {0x14, 1}, {0x04, 1}}}, 3},
          {5, {{{0x04, 1}, {0x16, 1}, {0x14, 1}}}, 3},
          {13, {{{0x14, 1}, {0x04, 1}, {0x16, 1}}}, 3}}},
        {{{3, {{{0x12, 1}, {0x02, 1}, {0x02, 1}}}, 3},
          {5, {{{0x02, 1}, {0x12, 1}, {0x02, 1}}}, 3},
          {13, {{{0x02, 1}, {0x02, 1}, {0x12, 1}}}, 3}}},
        {{{3, {{{0x00, 8}, {0x00, 8}, {0x00, 8}}}, 3},
          {5, {{{0x00, 8}, {0x00, 8}, {0x00, 8}}}, 3},
          {13, {{{0x00, 8}, {0x00, 8}, {0x00, 8}}}, 3}}},
        {{{3,
           {{{0x00, 40},
             {0x00, 40},
             {0x00, 40},
             {0x17, 1},
             {0x07, 1},
             {0x17, 1}}},
           6},
          {5,
           {{{0x00, 34},
             {0x17, 1},
             {0x07, 1},
             {0x17, 1},
             {0x00, 40},
             {0x00, 40},
             {0x17, 1},
             {0x07, 1},
             {0x17, 1}}},
           9},
          {13,
           {{{0x00, 40},
             {0x00, 34},
             {0x17, 1},
             {0x07, 1},
             {0x17, 1},
             {0x00, 40},
             {0x17, 1},
             {0x07, 1},
             {0x17, 1}}},
           9}}},
        {{{3, {{{0x11, 1}, {0x01, 1}, {0x01, 1}}}, 3},
          {5, {{{0x01, 1}, {0x11, 1}, {0x01, 1}}}, 3},
          {13, {{{0x01, 1}, {0x01, 1}, {0x11, 1}}}, 3}}},
        {{{3, {{{0x11, 1}, {0x01, 1}, {0x01, 1}}}, 3},
          {5, {{{0x01, 1}, {0x11, 1}, {0x01, 1}}}, 3},
          {13, {{{0x01, 1}, {0x01, 1}, {0x11, 1}}}, 3}}},
        {{{3, {{{0x12, 1}, {0x00, 1}, {0x00, 1}}}, 3},
          {5, {{{0x00, 1}, {0x12, 1}, {0x00, 1}}}, 3},
          {13, {{{0x00, 1}, {0x00, 1}, {0x12, 1}}}, 3}}},
        {{{3, {{{0x17, 1}, {0x01, 1}, {0x01, 1}}}, 3},
          {5, {{{0x01, 1}, {0x17, 1}, {0x01, 1}}}, 3},
          {13, {{{0x01, 1}, {0x01, 1}, {0x17, 1}}}, 3}}},
    }};

std::uint8_t palette_script_value_at(const PaletteScriptChannel &channel,
                                     std::uint32_t ticks) {
  std::uint32_t period = 0;
  for (std::size_t i = 0; i < channel.step_count; ++i) {
    period += static_cast<std::uint32_t>(channel.steps[i].delay) + 1U;
  }
  std::uint32_t t = period > 0 ? ticks % period : 0U;
  for (std::size_t i = 0; i < channel.step_count; ++i) {
    const std::uint32_t hold =
        static_cast<std::uint32_t>(channel.steps[i].delay) + 1U;
    if (t < hold) {
      return channel.steps[i].reg_value;
    }
    t -= hold;
  }
  return channel.steps[0].reg_value;
}

} // namespace

void apply_level_palette_script(
    std::array<std::array<std::uint8_t, 4>, 16> &entries, std::uint16_t level,
    std::uint32_t ticks) {
  if (level >= kLevelPaletteScripts.size()) {
    return;
  }
  const auto base = make_default_ega_palette();
  for (const auto &channel : kLevelPaletteScripts[level]) {
    const std::uint8_t reg = palette_script_value_at(channel, ticks);
    const std::size_t idx =
        static_cast<std::size_t>((reg & 0x07U) | ((reg & 0x10U) >> 1U));
    entries[channel.palette_index] = base[idx];
  }
}

void apply_teleporter_panel_palette_script(
    std::array<std::array<std::uint8_t, 4>, 16> &entries, std::uint32_t ticks) {
  // DOS cs:0x6634 palette cycling script for the Stage 5 R3 6-zone teleporter
  // panel (1000:66B2..66DF): reg 3 = 0x00, reg 5 cycles {0x00, 0x07, 0x17,
  // 0x07} holding 2 PIT ticks each, reg 13 = 0x00.
  const auto base = make_default_ega_palette();
  entries[3] = base[0];
  entries[13] = base[0];
  constexpr std::array<std::size_t, 4> kReg5Cycle = {0U, 7U, 15U, 7U};
  const std::size_t step = (ticks / 2U) % kReg5Cycle.size();
  entries[5] = base[kReg5Cycle[step]];
}

void update_room_lighting_palette(RuntimeState &state) {
  state.palette.loaded = true;
  if (state.is_dark_room && !state.player.lantern_equipped) {
    state.palette.entries = make_black_palette_mask();
  } else {
    state.palette.entries = make_default_ega_palette();
    apply_level_palette_script(state.palette.entries, state.current_level,
                               state.palette.cycle_ticks);
  }
}

void apply_cavern_darkness_mask(EgaPlanarSurface &surface,
                                const RuntimeState &state, std::int32_t vp_x,
                                std::int32_t vp_y, std::int32_t vp_w,
                                std::int32_t vp_h) {
  if (!state.is_dark_room || state.player.lantern_equipped) {
    return;
  }

  const std::int32_t x0 = std::max<std::int32_t>(0, vp_x);
  const std::int32_t y0 = std::max<std::int32_t>(0, vp_y);
  const std::int32_t x1 = std::min<std::int32_t>(
      static_cast<std::int32_t>(surface.width_pixels()),
      vp_w > 0 ? vp_x + vp_w
               : static_cast<std::int32_t>(surface.width_pixels()));
  const std::int32_t y1 = std::min<std::int32_t>(
      static_cast<std::int32_t>(surface.height_rows()),
      vp_h > 0 ? vp_y + vp_h
               : static_cast<std::int32_t>(surface.height_rows()));

  if (x0 >= x1 || y0 >= y1) {
    return;
  }

  // Fast path: byte-aligned spans (multiples of 8 pixels)
  if ((x0 % 8) == 0 && (x1 % 8) == 0) {
    const std::size_t start_byte = static_cast<std::size_t>(x0 / 8);
    const std::size_t byte_count = static_cast<std::size_t>((x1 - x0) / 8);
    const std::size_t stride = surface.row_stride_bytes();

    for (std::size_t p = 0; p < EgaPlanarSurface::kPlaneCount; ++p) {
      auto plane_span = surface.plane(p);
      for (std::int32_t y = y0; y < y1; ++y) {
        const std::size_t row_start =
            static_cast<std::size_t>(y) * stride + start_byte;
        std::fill(plane_span.begin() + row_start,
                  plane_span.begin() + row_start + byte_count,
                  static_cast<std::uint8_t>(0));
      }
    }
    return;
  }

  // Fallback for unaligned rectangles
  for (std::int32_t y = y0; y < y1; ++y) {
    for (std::int32_t x = x0; x < x1; ++x) {
      set_surface_pixel(surface, x, y, 0);
    }
  }
}

void apply_radial_darkness_mask(EgaPlanarSurface &surface,
                                std::int32_t center_x, std::int32_t center_y,
                                std::int32_t radius_pixels, std::int32_t vp_x,
                                std::int32_t vp_y, std::int32_t vp_w,
                                std::int32_t vp_h) {
  const std::int32_t x0 = std::max<std::int32_t>(0, vp_x);
  const std::int32_t y0 = std::max<std::int32_t>(0, vp_y);
  const std::int32_t x1 = std::min<std::int32_t>(
      static_cast<std::int32_t>(surface.width_pixels()),
      vp_w > 0 ? vp_x + vp_w
               : static_cast<std::int32_t>(surface.width_pixels()));
  const std::int32_t y1 = std::min<std::int32_t>(
      static_cast<std::int32_t>(surface.height_rows()),
      vp_h > 0 ? vp_y + vp_h
               : static_cast<std::int32_t>(surface.height_rows()));

  const std::int32_t radius_sq = radius_pixels * radius_pixels;

  for (std::int32_t y = y0; y < y1; ++y) {
    const std::int32_t dy = y - center_y;
    const std::int32_t dy_sq = dy * dy;
    for (std::int32_t x = x0; x < x1; ++x) {
      const std::int32_t dx = x - center_x;
      if (dx * dx + dy_sq > radius_sq) {
        set_surface_pixel(surface, x, y, 0);
      }
    }
  }
}

void camera_update_x_follow_comic_clamped(RuntimeState &state,
                                          std::int32_t viewport_width,
                                          std::int32_t room_width,
                                          std::int32_t center_offset) {
  if (viewport_width <= 0) {
    state.camera_x = 0;
    return;
  }

  const std::int32_t room_pixels = std::max<std::int32_t>(room_width, 0);
  const std::int32_t max_camera_x =
      std::max<std::int32_t>(0, room_pixels - viewport_width);
  const std::int32_t target_x = state.player.x - center_offset;
  state.camera_x = std::clamp(target_x, 0, max_camera_x);
}

void camera_update_y_follow_comic_clamped(RuntimeState &state,
                                          std::int32_t viewport_height,
                                          std::int32_t room_height,
                                          std::int32_t center_offset) {
  if (viewport_height <= 0) {
    state.camera_y = 0;
    return;
  }

  const std::int32_t room_pixels = std::max<std::int32_t>(room_height, 0);
  const std::int32_t max_camera_y =
      std::max<std::int32_t>(0, room_pixels - viewport_height);
  const std::int32_t target_y = state.player.y - center_offset;
  state.camera_y = std::clamp(target_y, 0, max_camera_y);
}

void camera_scroll_x_deadzone(RuntimeState &state, std::int32_t viewport_width,
                              std::int32_t room_width, bool moving_right,
                              bool swimming) {
  if (viewport_width <= 0 || room_width <= viewport_width) {
    return;
  }

  const std::int32_t max_camera_x =
      std::max<std::int32_t>(0, room_width - viewport_width);
  const std::int32_t rel_x =
      static_cast<std::int32_t>(state.player.x) - state.camera_x;

  if (!moving_right) {
    if (rel_x < kCameraDeadzoneLeftX && state.camera_x > 0) {
      state.camera_x = std::max<std::int32_t>(0, state.camera_x - 8);
    }
    return;
  }

  const std::int32_t right_limit =
      swimming ? kCameraDeadzoneRightSwimX : kCameraDeadzoneRightX;
  if (rel_x > right_limit && state.camera_x < max_camera_x) {
    state.camera_x = std::min<std::int32_t>(max_camera_x, state.camera_x + 8);
  }
}

void camera_scroll_y_deadzone(RuntimeState &state, std::int32_t viewport_height,
                              std::int32_t room_height) {
  if (viewport_height <= 0 || room_height <= viewport_height) {
    state.camera_y = 0;
    return;
  }

  const std::int32_t max_camera_y =
      std::max<std::int32_t>(0, room_height - viewport_height);
  const std::int32_t rel_y =
      static_cast<std::int32_t>(state.player.y) - state.camera_y;

  if (rel_y < kCameraDeadzoneTopY && state.camera_y > 0) {
    state.camera_y = std::max<std::int32_t>(
        0, static_cast<std::int32_t>(state.player.y) - kCameraDeadzoneTopY);
  } else if (rel_y > kCameraDeadzoneBottomY && state.camera_y < max_camera_y) {
    state.camera_y = std::min<std::int32_t>(
        max_camera_y,
        static_cast<std::int32_t>(state.player.y) - kCameraDeadzoneBottomY);
  }
}

namespace {

std::array<std::uint8_t, 8> get_debug_glyph_8x8(char c) {
  switch (c) {
  case ':':
    return {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00};
  case '-':
    return {0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00};
  case '+':
    return {0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00};
  case '/':
    return {0x00, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x00, 0x00};
  case '=':
    return {0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00};
  case '_':
    return {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00};
  case '[':
    return {0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00};
  case ']':
    return {0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00};
  case '>':
    return {0x00, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x00, 0x00};
  default:
    return get_font_glyph_8x8(c);
  }
}

void fill_debug_rect(EgaPlanarSurface &surface, std::int32_t x0,
                     std::int32_t y0, std::int32_t w, std::int32_t h,
                     std::uint8_t color_index) {
  const std::int32_t x1 =
      std::min<std::int32_t>(x0 + w, surface.width_pixels());
  const std::int32_t y1 = std::min<std::int32_t>(y0 + h, surface.height_rows());
  for (std::int32_t y = std::max<std::int32_t>(0, y0); y < y1; ++y) {
    for (std::int32_t x = std::max<std::int32_t>(0, x0); x < x1; ++x) {
      set_surface_pixel(surface, x, y, color_index);
    }
  }
}

void blit_debug_char(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                     char c, std::uint8_t fg_color, std::uint8_t bg_color) {
  const auto glyph = get_debug_glyph_8x8(c);
  for (std::int32_t row = 0; row < 8; ++row) {
    const std::uint8_t bits = glyph[static_cast<std::size_t>(row)];
    for (std::int32_t col = 0; col < 8; ++col) {
      const bool on = ((bits >> (7 - col)) & 0x1U) != 0U;
      set_surface_pixel(surface, x + col, y + row, on ? fg_color : bg_color);
    }
  }
}

void blit_debug_string(EgaPlanarSurface &surface, std::int32_t x,
                       std::int32_t y, const std::string &text,
                       std::uint8_t fg_color, std::uint8_t bg_color) {
  std::int32_t cx = x;
  for (const char ch : text) {
    if (cx + 8 > static_cast<std::int32_t>(surface.width_pixels())) {
      break;
    }
    if (cx >= 0) {
      blit_debug_char(surface, cx, y, ch, fg_color, bg_color);
    }
    cx += 8;
  }
}

void draw_rect_outline_clipped(EgaPlanarSurface &surface, std::int32_t x0,
                               std::int32_t y0, std::int32_t w, std::int32_t h,
                               std::uint8_t color_index,
                               const PlayfieldViewport &clip) {
  if (w <= 0 || h <= 0) {
    return;
  }
  const std::int32_t x1 = x0 + w - 1;
  const std::int32_t y1 = y0 + h - 1;
  const std::int32_t clip_x1 = clip.x + clip.w;
  const std::int32_t clip_y1 = clip.y + clip.h;
  if (x1 < clip.x || x0 >= clip_x1 || y1 < clip.y || y0 >= clip_y1) {
    return;
  }

  for (std::int32_t x = std::max(x0, clip.x); x <= std::min(x1, clip_x1 - 1);
       ++x) {
    if (y0 >= clip.y) {
      set_surface_pixel(surface, x, y0, color_index);
    }
    if (y1 < clip_y1) {
      set_surface_pixel(surface, x, y1, color_index);
    }
  }
  for (std::int32_t y = std::max(y0, clip.y); y <= std::min(y1, clip_y1 - 1);
       ++y) {
    if (x0 >= clip.x) {
      set_surface_pixel(surface, x0, y, color_index);
    }
    if (x1 < clip_x1) {
      set_surface_pixel(surface, x1, y, color_index);
    }
  }
}

void draw_corner_ticks_clipped(EgaPlanarSurface &surface, std::int32_t x0,
                               std::int32_t y0, std::int32_t w, std::int32_t h,
                               std::uint8_t color_index,
                               const PlayfieldViewport &clip) {
  if (w < 4 || h < 4) {
    return;
  }
  const std::int32_t x1 = x0 + w - 1;
  const std::int32_t y1 = y0 + h - 1;
  const std::int32_t cx1 = clip.x + clip.w;
  const std::int32_t cy1 = clip.y + clip.h;
  auto plot = [&](std::int32_t px, std::int32_t py) {
    if (px >= clip.x && px < cx1 && py >= clip.y && py < cy1) {
      set_surface_pixel(surface, px, py, color_index);
    }
  };
  for (int d = 0; d < 3; ++d) {
    plot(x0 + d, y0);
    plot(x0, y0 + d);
    plot(x1 - d, y0);
    plot(x1, y0 + d);
    plot(x0 + d, y1);
    plot(x0, y1 - d);
    plot(x1 - d, y1);
    plot(x1, y1 - d);
  }
}

std::string hex16(std::uint16_t v) {
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%04X", static_cast<unsigned>(v));
  return std::string(buf);
}

std::string hex8(std::uint8_t v) {
  char buf[4];
  std::snprintf(buf, sizeof(buf), "%02X", static_cast<unsigned>(v));
  return std::string(buf);
}

void draw_prompt_frame(EgaPlanarSurface &surface, std::int32_t x0,
                       std::int32_t y0, std::int32_t cols, std::int32_t rows,
                       std::uint8_t border_color, std::uint8_t bg_color) {
  fill_debug_rect(surface, x0, y0, cols * 8, rows * 8, bg_color);
  blit_font_glyph(surface, x0, y0, '"', border_color);
  for (std::int32_t c = 1; c < cols - 1; ++c) {
    blit_font_glyph(surface, x0 + c * 8, y0, '#', border_color);
  }
  blit_font_glyph(surface, x0 + (cols - 1) * 8, y0, '$', border_color);

  for (std::int32_t r = 1; r < rows - 1; ++r) {
    blit_font_glyph(surface, x0, y0 + r * 8, '%', border_color);
    blit_font_glyph(surface, x0 + (cols - 1) * 8, y0 + r * 8, '&',
                    border_color);
  }

  const std::int32_t by = y0 + (rows - 1) * 8;
  blit_font_glyph(surface, x0, by, ':', border_color);
  for (std::int32_t c = 1; c < cols - 1; ++c) {
    blit_font_glyph(surface, x0 + c * 8, by, ';', border_color);
  }
  blit_font_glyph(surface, x0 + (cols - 1) * 8, by, '<', border_color);
}

} // namespace

void render_cheat_prompt(EgaPlanarSurface &surface, const RuntimeState &state) {
  if (!state.cheats.debug_enabled ||
      state.cheats.active_prompt == CheatPromptKind::None) {
    return;
  }

  constexpr std::uint8_t kBg = 0x01U;
  constexpr std::uint8_t kBorder = 0x0FU;
  constexpr std::uint8_t kText = 0x0FU;
  constexpr std::uint8_t kHighlight = 0x0EU;
  constexpr std::uint8_t kHint = 0x0BU;

  switch (state.cheats.active_prompt) {
  case CheatPromptKind::LevelRoomWarp: {
    const std::int32_t x0 = 40;
    const std::int32_t y0 = 56;
    draw_prompt_frame(surface, x0, y0, 30, 8, kBorder, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 8, "WARP LEVEL / ROOM", kHighlight,
                      kBg);
    const std::string lvl_line =
        std::string(state.cheats.prompt_field == 0U ? "> " : "  ") +
        "LVL [0-14]: " + state.cheats.prompt_buf_a +
        (state.cheats.prompt_field == 0U ? "_" : "");
    const std::string rm_line =
        std::string(state.cheats.prompt_field == 1U ? "> " : "  ") +
        "ROOM:       " + state.cheats.prompt_buf_b +
        (state.cheats.prompt_field == 1U ? "_" : "");
    blit_debug_string(surface, x0 + 16, y0 + 24, lvl_line,
                      state.cheats.prompt_field == 0U ? kHighlight : kText,
                      kBg);
    blit_debug_string(surface, x0 + 16, y0 + 36, rm_line,
                      state.cheats.prompt_field == 1U ? kHighlight : kText,
                      kBg);
    blit_debug_string(surface, x0 + 16, y0 + 48, "TAB:FIELD ENTER:GO ESC:EXIT",
                      kHint, kBg);
    break;
  }
  case CheatPromptKind::PositionWarp: {
    const std::int32_t x0 = 40;
    const std::int32_t y0 = 52;
    draw_prompt_frame(surface, x0, y0, 30, 9, kBorder, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 8, "POSITION WARP", kHighlight,
                      kBg);
    const std::string x_line =
        std::string(state.cheats.prompt_field == 0U ? "> " : "  ") +
        "X: " + state.cheats.prompt_buf_a +
        (state.cheats.prompt_field == 0U ? "_" : "");
    const std::string y_line =
        std::string(state.cheats.prompt_field == 1U ? "> " : "  ") +
        "Y: " + state.cheats.prompt_buf_b +
        (state.cheats.prompt_field == 1U ? "_" : "");
    const std::string unit_line =
        std::string("  UNIT: ") +
        (state.cheats.prompt_use_tiles ? "TILES" : "PIXELS") + " [T]";
    blit_debug_string(surface, x0 + 16, y0 + 24, x_line,
                      state.cheats.prompt_field == 0U ? kHighlight : kText,
                      kBg);
    blit_debug_string(surface, x0 + 16, y0 + 34, y_line,
                      state.cheats.prompt_field == 1U ? kHighlight : kText,
                      kBg);
    blit_debug_string(surface, x0 + 16, y0 + 44, unit_line, kText, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 56, "TAB:FLD ENTER:GO ESC:EXIT",
                      kHint, kBg);
    break;
  }
  case CheatPromptKind::GrantItem: {
    static constexpr std::array<CheatItemKind, 12> kItems = {
        CheatItemKind::Boots,     CheatItemKind::Lantern,
        CheatItemKind::Corkscrew, CheatItemKind::Pinwheel,
        CheatItemKind::Jetpack,   CheatItemKind::Pickaxe,
        CheatItemKind::Wand,      CheatItemKind::Key,
        CheatItemKind::Firepower, CheatItemKind::FullShield,
        CheatItemKind::ExtraLife, CheatItemKind::AllEquipment,
    };
    const std::int32_t x0 = 40;
    const std::int32_t y0 = 14;
    draw_prompt_frame(surface, x0, y0, 30, 19, kBorder, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 8, "GRANT ITEM", kHighlight, kBg);
    for (std::size_t i = 0; i < kItems.size(); ++i) {
      const bool selected = (i == state.cheats.prompt_selection);
      std::string row =
          std::string(selected ? "> " : "  ") + to_string(kItems[i]);
      if (kItems[i] == CheatItemKind::Firepower) {
        row += " [" + std::to_string(state.cheats.prompt_firepower_value) + "]";
      }
      blit_debug_string(surface, x0 + 16,
                        y0 + 20 + static_cast<std::int32_t>(i) * 9, row,
                        selected ? kHighlight : kText, kBg);
    }
    blit_debug_string(surface, x0 + 16, y0 + 134, "UP/DN ENTER:GET ESC:EXIT",
                      kHint, kBg);
    break;
  }
  case CheatPromptKind::GrantKey: {
    const std::int32_t x0 = 40;
    const std::int32_t y0 = 14;
    draw_prompt_frame(surface, x0, y0, 30, 19, kBorder, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 8, "GRANT KEY", kHighlight, kBg);
    for (std::size_t i = 0; i < kAuthenticKeyCount; ++i) {
      const bool selected = (i == state.cheats.prompt_selection);
      const bool owned = (state.player.key_mask & (1U << i)) != 0U;
      const std::string row = std::string(selected ? "> " : "  ") +
                              (owned ? "[X] " : "[ ] ") +
                              authentic_key_name(static_cast<std::uint8_t>(i));
      blit_debug_string(surface, x0 + 16,
                        y0 + 20 + static_cast<std::int32_t>(i) * 9, row,
                        selected ? kHighlight : kText, kBg);
    }
    const bool all_selected =
        (state.cheats.prompt_selection == kAuthenticKeyCount);
    const bool all_owned = (state.player.key_mask & 0x07FFU) == 0x07FFU;
    const std::string all_row = std::string(all_selected ? "> " : "  ") +
                                (all_owned ? "[X] " : "[ ] ") + "ALL KEYS";
    blit_debug_string(surface, x0 + 16,
                      y0 + 20 +
                          static_cast<std::int32_t>(kAuthenticKeyCount) * 9,
                      all_row, all_selected ? kHighlight : kText, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 134, "UP/DN ENTER:GET ESC:EXIT",
                      kHint, kBg);
    break;
  }
  case CheatPromptKind::StateSnapshot: {
    const std::int32_t x0 = 40;
    const std::int32_t y0 = 60;
    draw_prompt_frame(surface, x0, y0, 30, 8, kBorder, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 8, "STATE SNAPSHOT [F9]",
                      kHighlight, kBg);
    blit_debug_string(
        surface, x0 + 16, y0 + 24,
        std::string(state.cheats.prompt_selection == 0U ? "> " : "  ") +
            "DUMP STATE [D]",
        state.cheats.prompt_selection == 0U ? kHighlight : kText, kBg);
    blit_debug_string(
        surface, x0 + 16, y0 + 36,
        std::string(state.cheats.prompt_selection == 1U ? "> " : "  ") +
            "RESTORE STATE [R]",
        state.cheats.prompt_selection == 1U ? kHighlight : kText, kBg);
    blit_debug_string(surface, x0 + 16, y0 + 48, "ENTER:OK ESC:EXIT", kHint,
                      kBg);
    break;
  }
  case CheatPromptKind::None:
    break;
  }
}

void render_debug_overlay(EgaPlanarSurface &surface,
                          const RuntimeState &state) {
  if (!state.cheats.debug_enabled) {
    return;
  }

  const PlayfieldViewport vp = resolve_playfield_viewport(state, surface);
  const TileCollisionConfig default_collision{};

  if (state.cheats.overlay_enabled) {
    // 1. Trigger and hazard tiles visible in viewport.
    if (state.room_grid.tile_w > 0U && state.room_grid.tile_h > 0U &&
        state.room_grid.row_pointers.size() >= state.room_grid.tile_h) {
      const std::int32_t cam_x = std::max<std::int32_t>(0, state.camera_x);
      const std::int32_t cam_y = std::max<std::int32_t>(0, state.camera_y);
      const std::size_t start_tx = static_cast<std::size_t>(cam_x / 16);
      const std::size_t start_ty = static_cast<std::size_t>(cam_y / 16);
      const std::size_t end_tx = std::min<std::size_t>(
          state.room_grid.tile_w,
          start_tx + static_cast<std::size_t>(vp.w / 16) + 2U);
      const std::size_t end_ty = std::min<std::size_t>(
          state.room_grid.tile_h,
          start_ty + static_cast<std::size_t>(vp.h / 16) + 2U);

      for (std::size_t ty = start_ty; ty < end_ty; ++ty) {
        const std::size_t row_base = state.room_grid.row_pointers[ty];
        for (std::size_t tx = start_tx; tx < end_tx; ++tx) {
          const std::size_t off = row_base + tx;
          if (off >= state.room_grid.tile_data.size()) {
            continue;
          }
          const std::uint8_t tile_id = state.room_grid.tile_data[off];
          const std::int32_t sx =
              vp.x + static_cast<std::int32_t>(tx * 16U) - cam_x;
          const std::int32_t sy =
              vp.y + static_cast<std::int32_t>(ty * 16U) - cam_y;
          if (is_hazard_tile(tile_id, default_collision)) {
            draw_corner_ticks_clipped(surface, sx, sy, 16, 16, 0x0CU, vp);
          } else if (state.level_data != nullptr &&
                     state.level_data->touch_trigger.min_tile != 0xFFU &&
                     evaluate_tile_trigger(state.level_data->touch_trigger,
                                           tile_id)
                         .has_value()) {
            draw_corner_ticks_clipped(surface, sx, sy, 16, 16, 0x09U, vp);
          }
        }
      }
    }

    // 2. Doorway & transition zones from extracted level tables.
    if (state.level_data != nullptr) {
      if (state.current_room < state.level_data->doorways.size()) {
        for (const auto &door :
             state.level_data->doorways[state.current_room]) {
          const std::int32_t dx = vp.x + door.x - state.camera_x;
          const std::int32_t dy = vp.y + door.y - state.camera_y;
          const std::int32_t dw = door.width > 0 ? door.width : 16;
          draw_rect_outline_clipped(surface, dx, dy, dw, 32, 0x0BU, vp);
        }
      }
      if (state.current_room < state.level_data->transition_zones.size()) {
        for (const auto &zone :
             state.level_data->transition_zones[state.current_room]) {
          const std::int32_t zx = vp.x + zone.x - state.camera_x;
          const std::int32_t zy = vp.y + zone.y_min - state.camera_y;
          const std::int32_t zh =
              std::max<std::int32_t>(16, zone.y_max - zone.y_min);
          draw_rect_outline_clipped(surface, zx, zy, 8, zh, 0x0EU, vp);
        }
      }
    }

    // 3. Room event anchor.
    if (state.room_event_anchor.active) {
      draw_rect_outline_clipped(
          surface, vp.x + state.room_event_anchor.x - state.camera_x,
          vp.y + state.room_event_anchor.y - state.camera_y, 16, 16, 0x0FU, vp);
    }

    // 4. Entity runtime slots + behavior IDs.
    for (const auto &slot : state.runtime_slots) {
      if (!is_runtime_slot_active(slot)) {
        continue;
      }
      const std::int32_t ex = vp.x + slot.x - state.camera_x;
      const std::int32_t ey = vp.y + slot.y - state.camera_y;
      const std::int32_t ew = slot.hitbox_w > 0U ? slot.hitbox_w : 16;
      const std::int32_t eh = slot.hitbox_h > 0U ? slot.hitbox_h : 16;
      draw_rect_outline_clipped(surface, ex, ey, ew, eh, 0x0DU, vp);
      if (ex >= vp.x && ex < vp.x + vp.w - 16 && ey - 8 >= vp.y &&
          ey < vp.y + vp.h) {
        blit_debug_string(surface, ex, ey - 8,
                          "B" + std::to_string(slot.behavior_state), 0x0DU,
                          0x00U);
      }
    }

    // 4b. Collectible room items (visible=cyan, hidden=dim gray).
    for (const auto &item : state.room_items) {
      if (item.x < 0 || item.y < 0) {
        continue;
      }
      const bool hidden = (item.record_index & kCollectibleHiddenFlag) != 0U;
      const std::int32_t ix = vp.x + item.x - state.camera_x;
      const std::int32_t iy = vp.y + item.y - state.camera_y;
      draw_rect_outline_clipped(surface, ix, iy, 16, 16, hidden ? 0x08U : 0x0BU,
                                vp);
    }

    // 5. Player hitbox.
    const std::int32_t pw = state.player.is_swimming ? 32 : 16;
    const std::int32_t ph = state.player.is_swimming ? 16 : 32;
    draw_rect_outline_clipped(surface, vp.x + state.player.x - state.camera_x,
                              vp.y + state.player.y - state.camera_y, pw, ph,
                              0x0AU, vp);

    // 6. Telemetry header rows (drawn at top of playfield/surface).
    const std::int16_t foot_x =
        static_cast<std::int16_t>(state.player.x + (pw / 2));
    const std::int16_t foot_y = static_cast<std::int16_t>(state.player.y + ph);
    const auto foot_tile = get_tile_at_pixels(state.room_grid, foot_x, foot_y);
    const bool foot_hazard = state.flags.tile_hazard_triggered ||
                             (foot_tile.has_value() &&
                              is_hazard_tile(*foot_tile, default_collision));

    std::string line1 = "L" + std::to_string(state.current_level) + " R" +
                        std::to_string(state.current_room) +
                        " X:" + std::to_string(state.player.x) +
                        " Y:" + std::to_string(state.player.y) +
                        " VX:" + std::to_string(state.player.x_vel) +
                        " VY:" + std::to_string(state.player.y_vel);
    std::string line2 =
        "JC:" + std::to_string(state.player.jump_counter) +
        " AS:" + std::to_string(state.player.animation_state) +
        " T:" + (foot_tile.has_value() ? hex8(*foot_tile) : "--") +
        " H:" + (foot_hazard ? "1" : "0");
    if (state.cheats.noclip) {
      line2 += " NC";
    }
    if (state.cheats.god_mode) {
      line2 += " GOD";
    }

    std::string line3 = "SND:NONE";
    if (state.audio.sound.is_playing) {
      line3 = "SND:" + hex16(state.audio.sound.stream_offset);
      if (!state.audio.event_log.empty()) {
        line3 += " ";
        line3 += to_string(state.audio.event_log.back().event);
      }
    } else if (!state.audio.event_log.empty()) {
      const auto &last = state.audio.event_log.back();
      line3 = "LAST:" + hex16(last.stream_offset) + " " + to_string(last.event);
    }

    const std::int32_t text_x = 0;
    const std::int32_t text_y = 0;
    fill_debug_rect(surface, text_x, text_y, 320, 26, 0x00U);
    blit_debug_string(surface, text_x, text_y + 1, line1, 0x0FU, 0x00U);
    blit_debug_string(surface, text_x, text_y + 9, line2, 0x0EU, 0x00U);
    blit_debug_string(surface, text_x, text_y + 17, line3, 0x0BU, 0x00U);
  }

  if (state.cheats.paused) {
    const std::int32_t py = std::max<std::int32_t>(vp.y, vp.y + vp.h - 10);
    blit_debug_string(surface, vp.x + 4, py, "PAUSED F7:RUN F8:STEP", 0x0EU,
                      0x00U);
  }

  if (state.cheats.status_message_ticks > 0U &&
      !state.cheats.status_message.empty()) {
    const std::int32_t sy = std::max<std::int32_t>(vp.y, vp.y + vp.h - 18);
    blit_debug_string(surface, vp.x + 4, sy, state.cheats.status_message, 0x0AU,
                      0x00U);
  }

  if (state.cheats.active_prompt != CheatPromptKind::None) {
    render_cheat_prompt(surface, state);
  }
}

void MemoryFramePresenter::present(const EgaPlanarSurface &frame) {
  last_frame_ = frame;
  has_frame_ = true;
}

void MemoryFramePresenter::set_palette(
    const std::array<std::array<std::uint8_t, 4>, 16> &palette_table) {
  last_palette_ = palette_table;
  has_palette_ = true;
}

const EgaPlanarSurface &MemoryFramePresenter::last_frame() const {
  if (!has_frame_) {
    throw std::logic_error("no frame has been presented");
  }
  return last_frame_;
}

#ifdef COMIC2_USE_SDL2
// ============================================================================
// SDL2 Frame Presenter Implementation
// ============================================================================

struct Sdl2FramePresenter::Impl {
  SDL_Window *window{};
  SDL_Renderer *renderer{};
  SDL_Texture *texture{};
  SDL_PixelFormat *pixel_format{};
  std::array<Uint32, 16> palette{};
  std::uint16_t window_width{};
  std::uint16_t window_height{};

  Impl(std::uint16_t ww, std::uint16_t hh)
      : window_width(ww), window_height(hh) {}

  ~Impl() {
    if (texture) {
      SDL_DestroyTexture(texture);
    }
    if (renderer) {
      SDL_DestroyRenderer(renderer);
    }
    if (window) {
      SDL_DestroyWindow(window);
    }
    if (pixel_format) {
      SDL_FreeFormat(pixel_format);
    }
    SDL_Quit();
  }
};

Sdl2FramePresenter::Sdl2FramePresenter(std::uint16_t window_width,
                                       std::uint16_t window_height) {
  // Initialize SDL
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    throw std::runtime_error("SDL_Init failed: " + std::string(SDL_GetError()));
  }

  impl_ = new Impl(window_width, window_height);

  // Create window
  impl_->window =
      SDL_CreateWindow("Captain Comic II: Fractured Reality (Reimplementation)",
                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       window_width, window_height, SDL_WINDOW_SHOWN);

  if (!impl_->window) {
    delete impl_;
    impl_ = nullptr;
    throw std::runtime_error("SDL_CreateWindow failed: " +
                             std::string(SDL_GetError()));
  }

  // Create renderer - try accelerated first, fall back to software for
  // headless/CI
  impl_->renderer = SDL_CreateRenderer(
      impl_->window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);

  if (!impl_->renderer) {
    // Acceleration not available (headless/dummy driver) - try software
    // renderer
    impl_->renderer =
        SDL_CreateRenderer(impl_->window, -1, SDL_RENDERER_SOFTWARE);
  }

  if (!impl_->renderer) {
    delete impl_;
    impl_ = nullptr;
    throw std::runtime_error("SDL_CreateRenderer failed: " +
                             std::string(SDL_GetError()));
  }

  // Create an explicit 32-bit RGBA format for display
  impl_->pixel_format = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA8888);
  if (!impl_->pixel_format) {
    delete impl_;
    impl_ = nullptr;
    throw std::runtime_error("SDL_AllocFormat failed: " +
                             std::string(SDL_GetError()));
  }

  const auto default_palette = make_default_ega_palette();
  for (std::size_t i = 0; i < impl_->palette.size(); ++i) {
    impl_->palette[i] = SDL_MapRGBA(
        impl_->pixel_format, default_palette[i][0], default_palette[i][1],
        default_palette[i][2], default_palette[i][3]);
  }

  impl_->texture = SDL_CreateTexture(impl_->renderer, SDL_PIXELFORMAT_RGBA8888,
                                     SDL_TEXTUREACCESS_STREAMING,
                                     320, // EGA resolution width
                                     200  // EGA resolution height
  );

  if (!impl_->texture) {
    delete impl_;
    impl_ = nullptr;
    throw std::runtime_error("SDL_CreateTexture failed: " +
                             std::string(SDL_GetError()));
  }
}

Sdl2FramePresenter::~Sdl2FramePresenter() { delete impl_; }

void Sdl2FramePresenter::set_palette(
    const std::array<std::array<std::uint8_t, 4>, 16> &palette_table) {
  if (!impl_ || !impl_->pixel_format) {
    return;
  }
  for (std::size_t i = 0; i < impl_->palette.size(); ++i) {
    impl_->palette[i] = SDL_MapRGBA(impl_->pixel_format, palette_table[i][0],
                                    palette_table[i][1], palette_table[i][2],
                                    palette_table[i][3]);
  }
}

void Sdl2FramePresenter::present(const EgaPlanarSurface &frame) {
  if (!impl_ || !impl_->renderer || !impl_->texture) {
    return;
  }

  // Convert 4-plane EGA data to packed 32-bit pixels
  // EGA uses 4 planes, each pixel is represented by 4 bits (one bit per plane)
  if (frame.width_pixels() != 320 || frame.height_rows() != 200) {
    throw std::invalid_argument(
        "Sdl2FramePresenter expects a 320x200 EGA frame");
  }

  void *pixels = nullptr;
  int pitch = 0;
  if (SDL_LockTexture(impl_->texture, nullptr, &pixels, &pitch) != 0) {
    return;
  }

  if (pitch % sizeof(Uint32) != 0) {
    SDL_UnlockTexture(impl_->texture);
    throw std::runtime_error("SDL texture pitch is not a multiple of Uint32");
  }

  auto *dst = static_cast<Uint32 *>(pixels);
  const auto row_pixels = static_cast<std::size_t>(pitch / sizeof(Uint32));
  const auto row_stride = frame.row_stride_bytes();
  const auto *plane0 = frame.plane(0).data();
  const auto *plane1 = frame.plane(1).data();
  const auto *plane2 = frame.plane(2).data();
  const auto *plane3 = frame.plane(3).data();

  for (std::size_t y = 0; y < 200; ++y) {
    for (std::size_t x = 0; x < 320; ++x) {
      const auto byte_x = x / 8;
      const auto bit_x = 7 - (x % 8);
      const auto off = y * row_stride + byte_x;

      std::uint8_t color_index = 0;
      if (plane0[off] & (1u << bit_x)) {
        color_index |= 0x1;
      }
      if (plane1[off] & (1u << bit_x)) {
        color_index |= 0x2;
      }
      if (plane2[off] & (1u << bit_x)) {
        color_index |= 0x4;
      }
      if (plane3[off] & (1u << bit_x)) {
        color_index |= 0x8;
      }

      dst[y * row_pixels + x] = impl_->palette[color_index];
    }
  }

  // Unlock texture and update
  SDL_UnlockTexture(impl_->texture);

  // Copy texture to renderer
  SDL_RenderClear(impl_->renderer);
  SDL_RenderCopy(impl_->renderer, impl_->texture, nullptr, nullptr);
  SDL_RenderPresent(impl_->renderer);
}
#endif // COMIC2_USE_SDL2

} // namespace comic2
