#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "comic2/game_state.hpp"
#include "comic2/resource_formats.hpp"

namespace comic2 {

class EgaPlanarSurface {
public:
  static constexpr std::size_t kPlaneCount = 4;
  static constexpr std::uint16_t kDefaultWidthPixels = 320;
  static constexpr std::uint16_t kDefaultHeightRows = 200;
  static constexpr std::uint16_t kPage0 = 0x0000;
  static constexpr std::uint16_t kPage1 = 0x2000;

  explicit EgaPlanarSurface(std::uint16_t width_pixels = kDefaultWidthPixels,
                            std::uint16_t height_rows = kDefaultHeightRows);

  std::uint16_t width_pixels() const noexcept { return width_pixels_; }
  std::uint16_t height_rows() const noexcept { return height_rows_; }
  std::size_t row_stride_bytes() const noexcept { return row_stride_bytes_; }
  std::size_t plane_size_bytes() const noexcept {
    return row_stride_bytes_ * static_cast<std::size_t>(height_rows_);
  }

  void clear(std::uint8_t value = 0);

  std::span<std::uint8_t> plane(std::size_t index);
  std::span<const std::uint8_t> plane(std::size_t index) const;

  std::uint8_t get_plane_byte(std::size_t plane_index, std::size_t x_byte,
                              std::size_t y_row) const;
  void set_plane_byte(std::size_t plane_index, std::size_t x_byte,
                      std::size_t y_row, std::uint8_t value);

private:
  std::uint16_t width_pixels_;
  std::uint16_t height_rows_;
  std::size_t row_stride_bytes_;
  std::array<std::vector<std::uint8_t>, kPlaneCount> planes_;
};

class IFramePresenter {
public:
  virtual ~IFramePresenter() = default;
  virtual void present(const EgaPlanarSurface &frame) = 0;
  virtual void set_palette(
      const std::array<std::array<std::uint8_t, 4>, 16> &palette_table) {
    (void)palette_table;
  }
};

class MemoryFramePresenter final : public IFramePresenter {
public:
  void present(const EgaPlanarSurface &frame) override;
  void set_palette(const std::array<std::array<std::uint8_t, 4>, 16>
                       &palette_table) override;

  bool has_frame() const noexcept { return has_frame_; }
  const EgaPlanarSurface &last_frame() const;

  bool has_palette() const noexcept { return has_palette_; }
  const std::array<std::array<std::uint8_t, 4>, 16> &
  last_palette() const noexcept {
    return last_palette_;
  }

private:
  bool has_frame_ = false;
  EgaPlanarSurface last_frame_{};
  bool has_palette_ = false;
  std::array<std::array<std::uint8_t, 4>, 16> last_palette_{};
};

#ifdef COMIC2_USE_SDL2
class Sdl2FramePresenter final : public IFramePresenter {
public:
  explicit Sdl2FramePresenter(std::uint16_t window_width = 640,
                              std::uint16_t window_height = 400);
  ~Sdl2FramePresenter() override;

  void present(const EgaPlanarSurface &frame) override;
  void set_palette(const std::array<std::array<std::uint8_t, 4>, 16>
                       &palette_table) override;

  // Disable copying
  Sdl2FramePresenter(const Sdl2FramePresenter &) = delete;
  Sdl2FramePresenter &operator=(const Sdl2FramePresenter &) = delete;

private:
  struct Impl;
  Impl *impl_{};
};
#endif // COMIC2_USE_SDL2

// Page flipping abstraction for EGA double buffering
class EgaPageFlipper {
public:
  // Initialize double buffering with page 0x2000 as the active page
  void init_double_buffering();

  // Present current draw page and flip to the other page
  void present_and_flip_page();

  // Get the current active page address
  std::uint16_t active_page() const noexcept { return active_page_; }

  // Get the other page address
  std::uint16_t other_page() const noexcept { return active_page_ ^ 0x2000; }

private:
  std::uint16_t active_page_ = 0;
};

// Blit functions for EGA 4-plane sprites
//
// These functions implement the core blitting operations that mirror the
// original Captain Comic II assembly implementations:
// - gfx_rle_blit_opaque_4plane: Copies RLE-encoded 4-plane sprite data
// - gfx_rle_blit_masked_or_4plane: ORs RLE-encoded 4-plane sprite data (masked
// blitting)
//
// Parameters:
//   dest: The destination surface to blit to
//   x_pixels: X coordinate in pixels where to start blitting
//   y_rows: Y coordinate in rows where to start blitting
//   image_data: The RLE-encoded 4-plane sprite data to blit
void gfx_rle_blit_opaque_4plane(EgaPlanarSurface &dest, std::size_t x_pixels,
                                std::size_t y_rows,
                                const Ega4PlaneImage &image_data);
void gfx_rle_blit_masked_or_4plane(EgaPlanarSurface &dest, std::size_t x_pixels,
                                   std::size_t y_rows,
                                   const Ega4PlaneImage &image_data);

// Converts a MaskedSpriteRecord into an Ega4PlaneImage suitable for blitting.
Ega4PlaneImage make_masked_sprite_image(const MaskedSpriteRecord &record);

// Blits a 5-plane MaskedSpriteRecord applying its transparency mask (AND mask,
// then OR 4 color planes) matching vid_clear_page (1000:77a3).
void gfx_blit_masked_sprite(EgaPlanarSurface &dest, std::int32_t x_pixels,
                            std::int32_t y_rows,
                            const MaskedSpriteRecord &record);

// Authentic in-game playfield viewport within the 320x200 bezel frame.
// The FRPAK.001 bezel has an 8-pixel top/left border and a 208x160 (0xD0x0xA0)
// playfield cutout at (8, 8).
constexpr std::int32_t kPlayfieldX = 8;
constexpr std::int32_t kPlayfieldY = 8;
constexpr std::int32_t kPlayfieldWidth = 208;
constexpr std::int32_t kPlayfieldHeight = 160;

// Playfield rectangle in frame coordinates (bezel cutout or full frame).
struct PlayfieldViewport {
  std::int32_t x;
  std::int32_t y;
  std::int32_t w;
  std::int32_t h;
};

void gfx_blit_masked_sprite(EgaPlanarSurface &dest, std::int32_t x_pixels,
                            std::int32_t y_rows,
                            const MaskedSpriteRecord &record,
                            const PlayfieldViewport &clip);

inline PlayfieldViewport
resolve_playfield_viewport(const RuntimeState &state,
                           const EgaPlanarSurface &frame) {
  if (state.bezel_frame.has_value()) {
    return {kPlayfieldX, kPlayfieldY, kPlayfieldWidth, kPlayfieldHeight};
  }
  return {0, 0, static_cast<std::int32_t>(frame.width_pixels()),
          static_cast<std::int32_t>(frame.height_rows())};
}

bool is_sprite_in_viewport(
    std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height,
    std::int32_t viewport_x = 0, std::int32_t viewport_y = 0,
    std::int32_t viewport_width =
        static_cast<std::int32_t>(EgaPlanarSurface::kDefaultWidthPixels),
    std::int32_t viewport_height =
        static_cast<std::int32_t>(EgaPlanarSurface::kDefaultHeightRows));

// Returns the 8-byte monochrome bitmap for a given ASCII character (8x8 font).
// Each byte is one row; bit 7 is the leftmost pixel. Falls back to blank.
std::array<std::uint8_t, 8> get_font_glyph_8x8(char c);

// Blits an 8x8 character glyph onto the surface at pixel coords (x, y).
void blit_font_glyph(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                     char c, std::uint8_t color_index);
inline void blit_char(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                      char c, std::uint8_t color_index) {
  blit_font_glyph(surface, x, y, c, color_index);
}

// Blits a null-terminated string of 8x8 glyphs, advancing x by 8 per char.
void blit_string(EgaPlanarSurface &surface, std::int32_t x, std::int32_t y,
                 const char *text, std::uint8_t color_index);

void draw_runtime_entity_sprites(EgaPlanarSurface &frame,
                                 const RuntimeState &state,
                                 std::int32_t x_offset = 0,
                                 std::int32_t y_offset = 0);
void draw_runtime_projectile_sprites(EgaPlanarSurface &frame,
                                     const RuntimeState &state,
                                     std::int32_t x_offset = 0,
                                     std::int32_t y_offset = 0);

void apply_transition_palette_tint(EgaPlanarSurface &surface,
                                   const RoomTransitionState &transition);
void load_ega_palette_table(
    RuntimeState &state,
    const std::array<std::array<std::uint8_t, 4>, 16> &palette_table);

// Standard 16-color EGA palette table (RGBA values).
std::array<std::array<std::uint8_t, 4>, 16> make_default_ega_palette();

// Converts a 16-byte Mode 0Dh EGA Attribute Controller register table
// (values in 0x00..0x07, 0x10..0x17) into an RGBA palette table.
std::array<std::array<std::uint8_t, 4>, 16>
make_ega_palette_from_registers(const std::array<std::uint8_t, 16> &registers);

// Authentic DOS EGA palette tables from comic2_data.asm:
std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_0013();
std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_0024();
std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_abc0();
std::array<std::array<std::uint8_t, 4>, 16>
make_ega_palette_ds_abd1(std::uint16_t cycle_tick = 0, bool post_wipe = false);
std::array<std::array<std::uint8_t, 4>, 16> make_ega_palette_ds_abe2();

// All-black 16-color EGA palette mask table (RGBA values).
std::array<std::array<std::uint8_t, 4>, 16> make_black_palette_mask();

// Checks if the given palette represents a black mask (all RGB channels are 0).
bool is_black_palette_mask(const EgaPaletteState &palette);

// Synchronizes state.palette with room darkness and lantern equipped status:
// If is_dark_room and !player.lantern_equipped, applies black palette mask.
// Otherwise, restores default visible EGA palette.
void update_room_lighting_palette(RuntimeState &state);
void apply_level_palette_script(
    std::array<std::array<std::uint8_t, 4>, 16> &entries, std::uint16_t level,
    std::uint32_t ticks);

// Applies cavern darkness mask to playfield viewport on planar surface frame.
// When is_dark_room is active and lantern is not equipped, masks the playfield
// viewport pixels to black (color index 0).
void apply_cavern_darkness_mask(EgaPlanarSurface &surface,
                                const RuntimeState &state,
                                std::int32_t vp_x = kPlayfieldX,
                                std::int32_t vp_y = kPlayfieldY,
                                std::int32_t vp_w = kPlayfieldWidth,
                                std::int32_t vp_h = kPlayfieldHeight);

// Applies a radial lantern illumination mask around a center point (e.g.
// Comic). Pixels outside the radius in the playfield viewport are masked to
// black.
void apply_radial_darkness_mask(EgaPlanarSurface &surface,
                                std::int32_t center_x, std::int32_t center_y,
                                std::int32_t radius_pixels,
                                std::int32_t vp_x = kPlayfieldX,
                                std::int32_t vp_y = kPlayfieldY,
                                std::int32_t vp_w = kPlayfieldWidth,
                                std::int32_t vp_h = kPlayfieldHeight);

void room_transition_palette_wave(EgaPlanarSurface &surface,
                                  const RoomTransitionState &transition);
void room_transition_reveal_sequence_a(EgaPlanarSurface &surface,
                                       const RoomTransitionState &transition);
void room_transition_reveal_sequence_b(EgaPlanarSurface &surface,
                                       const RoomTransitionState &transition);
void room_transition_draw_reveal_quad(EgaPlanarSurface &surface,
                                      std::int32_t x0, std::int32_t y0,
                                      std::int32_t width, std::int32_t height,
                                      std::uint8_t color);
void room_transition_player_entry_sequence(RuntimeState &state);
void room_transition_player_exit_sequence(RuntimeState &state);
// Original ASM centering offsets (sub AX,0x60 / sub AX,0x40 at 0x18F2/0x1910):
// camera = clamp(player - offset, 0, room - viewport).
inline constexpr std::int32_t kCameraCenterOffsetX = 0x60;
inline constexpr std::int32_t kCameraCenterOffsetY = 0x40;
inline constexpr std::int32_t kCameraDeadzoneLeftX = 0x50;
inline constexpr std::int32_t kCameraDeadzoneRightX = 0x70;
inline constexpr std::int32_t kCameraDeadzoneRightSwimX = 0x60;
inline constexpr std::int32_t kCameraDeadzoneTopY = 0x30;
inline constexpr std::int32_t kCameraDeadzoneBottomY = 0x50;
void camera_update_x_follow_comic_clamped(
    RuntimeState &state, std::int32_t viewport_width, std::int32_t room_width,
    std::int32_t center_offset = kCameraCenterOffsetX);
void camera_update_y_follow_comic_clamped(
    RuntimeState &state, std::int32_t viewport_height, std::int32_t room_height,
    std::int32_t center_offset = kCameraCenterOffsetY);
void camera_scroll_x_deadzone(RuntimeState &state, std::int32_t viewport_width,
                              std::int32_t room_width, bool moving_right,
                              bool swimming = false);
void camera_scroll_y_deadzone(RuntimeState &state, std::int32_t viewport_height,
                              std::int32_t room_height);

} // namespace comic2
