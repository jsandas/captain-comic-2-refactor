#include "comic2/ui.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

#include "comic2/audio.hpp"
#include "comic2/bootstrap.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/dispatcher.hpp"
#include "comic2/input_handler.hpp"
#include "comic2/level_data.hpp"
#include "comic2/persistence.hpp"
#include "comic2/room_loader.hpp"

namespace comic2 {
namespace {

// Authentic 16x16 4-plane HUD tool mode icons from unpacked.exe /
// comic2_data.asm (color planes after 6-byte header + 32-byte mask):
// - Mode 0 (Y=0x5E): Blastola Cola is already baked into FRPAK.001 bezel
// (1000:186e..18cb).
// - Mode 1 (Y=0x77, DS:0x021D): Pickaxe (SEG_STACK:0x9EAA)
// - Mode 2 (Y=0x90, DS:0x021E): Jetpack (SEG_STACK:0x9F50)
// - Mode 3 (Y=0xA9, DS:0x021F): Wand    (SEG_STACK:0x9FF6)
constexpr std::array<std::uint8_t, 128> kHudPickaxeIconPlanes = {
    // Plane 0
    0x00,
    0x00,
    0x07,
    0x00,
    0x01,
    0xc0,
    0x00,
    0x70,
    0x00,
    0x38,
    0x00,
    0x18,
    0x00,
    0x0c,
    0x00,
    0x04,
    0x00,
    0x06,
    0x00,
    0x02,
    0x00,
    0x02,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    // Plane 1
    0x00,
    0x00,
    0x07,
    0x00,
    0x01,
    0xc0,
    0x00,
    0x70,
    0x00,
    0x38,
    0x00,
    0x18,
    0x00,
    0x0c,
    0x00,
    0x04,
    0x00,
    0x06,
    0x00,
    0x02,
    0x00,
    0x02,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    // Plane 2
    0x00,
    0x00,
    0x07,
    0x00,
    0x01,
    0xc0,
    0x00,
    0x70,
    0x00,
    0x38,
    0x00,
    0x78,
    0x00,
    0xec,
    0x01,
    0xc4,
    0x03,
    0x86,
    0x07,
    0x02,
    0x0e,
    0x02,
    0x1c,
    0x00,
    0x38,
    0x00,
    0x70,
    0x00,
    0x60,
    0x00,
    0x00,
    0x00,
    // Plane 3
    0x00,
    0x00,
    0x01,
    0x00,
    0x00,
    0x40,
    0x00,
    0x10,
    0x00,
    0x08,
    0x00,
    0x68,
    0x00,
    0xc4,
    0x01,
    0x84,
    0x03,
    0x02,
    0x06,
    0x02,
    0x0c,
    0x02,
    0x18,
    0x00,
    0x30,
    0x00,
    0x60,
    0x00,
    0x40,
    0x00,
    0x00,
    0x00,
};

constexpr std::array<std::uint8_t, 128> kHudJetpackIconPlanes = {
    // Plane 0
    0x00,
    0x00,
    0x00,
    0x00,
    0x12,
    0x08,
    0x0f,
    0x7c,
    0x5f,
    0x7e,
    0xdf,
    0x7f,
    0xdf,
    0x7f,
    0xdf,
    0x7f,
    0x5f,
    0x7e,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x0f,
    0x3c,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    // Plane 1
    0x00,
    0x00,
    0x00,
    0x00,
    0x12,
    0x08,
    0x0f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x0f,
    0x3c,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    // Plane 2
    0x07,
    0xe0,
    0x0f,
    0xf0,
    0x0c,
    0x30,
    0x1e,
    0x38,
    0x0f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x1f,
    0x7c,
    0x0f,
    0x3c,
    0x0c,
    0x30,
    0x0c,
    0x30,
    0x1e,
    0x78,
    0x07,
    0xe0,
    // Plane 3
    0x07,
    0xe0,
    0x00,
    0x10,
    0x04,
    0x10,
    0x16,
    0x58,
    0x33,
    0x8c,
    0x61,
    0x86,
    0xa1,
    0x85,
    0x61,
    0x86,
    0x21,
    0x84,
    0x21,
    0x84,
    0x21,
    0x84,
    0x21,
    0x84,
    0x31,
    0xc4,
    0x16,
    0x58,
    0x04,
    0x10,
    0x06,
    0x18,
};

constexpr std::array<std::uint8_t, 128> kHudWandIconPlanes = {
    // Plane 0
    0x00,
    0x00,
    0x00,
    0x0e,
    0x00,
    0x1e,
    0x00,
    0x3e,
    0x00,
    0x7c,
    0x00,
    0x78,
    0x00,
    0xf0,
    0x01,
    0xc0,
    0x03,
    0x80,
    0x0f,
    0x00,
    0x1e,
    0x00,
    0x3e,
    0x00,
    0x3c,
    0x00,
    0x78,
    0x00,
    0x60,
    0x00,
    0x00,
    0x00,
    // Plane 1
    0x00,
    0x00,
    0x00,
    0x0e,
    0x00,
    0x1e,
    0x00,
    0x3e,
    0x00,
    0x3c,
    0x00,
    0x18,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    // Plane 2
    0x00,
    0x00,
    0x00,
    0x0e,
    0x00,
    0x1e,
    0x00,
    0x3e,
    0x00,
    0x3c,
    0x00,
    0x18,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    0x00,
    // Plane 3
    0x00,
    0x00,
    0x00,
    0x0a,
    0x00,
    0x14,
    0x00,
    0x2a,
    0x00,
    0x14,
    0x00,
    0x08,
    0x00,
    0x20,
    0x00,
    0x40,
    0x00,
    0x80,
    0x01,
    0x00,
    0x04,
    0x00,
    0x0a,
    0x00,
    0x14,
    0x00,
    0x08,
    0x00,
    0x20,
    0x00,
    0x00,
    0x00,
};

Ega4PlaneImage
make_16x16_hud_icon_image(const std::array<std::uint8_t, 128> &packed_planes) {
  Ega4PlaneImage img{};
  img.width_bytes = 2U;
  img.height_rows = 16U;
  img.row_span_bytes = 32U;
  for (std::size_t p = 0; p < 4U; ++p) {
    img.planes[p].assign(packed_planes.begin() + p * 32U,
                         packed_planes.begin() + (p + 1U) * 32U);
  }
  return img;
}

Ega4PlaneImage make_8x15_mode_bar_image(bool selected) {
  // Authentic 8x15 indicator sprite from comic2_data.asm (0x123BA / 0x123FA,
  // seg_5E:0x98EA / 0x992A)
  Ega4PlaneImage img{};
  img.width_bytes = 1U;
  img.height_rows = 15U;
  img.row_span_bytes = 15U;
  img.planes[0].assign(15U, 0x40U);
  img.planes[1].assign(15U, 0x5FU);
  img.planes[2].assign(15U, 0x40U);
  img.planes[3].assign(15U, selected ? 0xBFU : 0xA0U);
  return img;
}

// Authentic 8x16 LED 7-segment digit bitmaps from comic2_data.asm
// (SEG_STACK:0x996A..0x9BCE at 0x1243A..0x126DD, pointer table at 0x98C4).
// Planes 0 and 1 are 0x00; Planes 2 and 3 carry the bitmap (EGA color 0x0C,
// bright red on a black 8x16 cell).
constexpr std::uint8_t kHudDigit8x16Bitmaps[10][16] = {
    {0x3C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x00, 0x42, 0x42, 0x42, 0x42,
     0x42, 0x42, 0x3C, 0x00}, // 0 (0x996A)
    {0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x02, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x00, 0x00}, // 1 (0x99AE)
    {0x3C, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x3C, 0x40, 0x40, 0x40, 0x40,
     0x40, 0x40, 0x3C, 0x00}, // 2 (0x99F2)
    {0x3C, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x3C, 0x02, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x3C, 0x00}, // 3 (0x9A36)
    {0x00, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x02, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x00, 0x00}, // 4 (0x9A7A)
    {0x3C, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x3C, 0x02, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x3C, 0x00}, // 5 (0x9ABE)
    {0x3C, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40, 0x3C, 0x42, 0x42, 0x42, 0x42,
     0x42, 0x42, 0x3C, 0x00}, // 6 (0x9B02)
    {0x3C, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00, 0x02, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x00, 0x00}, // 7 (0x9B46)
    {0x3C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x42, 0x42, 0x42, 0x42,
     0x42, 0x42, 0x3C, 0x00}, // 8 (0x9B8A)
    {0x3C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x02, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x3C, 0x00}, // 9 (0x9BCE)
};

Ega4PlaneImage make_8x16_hud_digit_image(std::uint8_t digit) {
  const auto idx = static_cast<std::size_t>(digit % 10U);
  Ega4PlaneImage img{};
  img.width_bytes = 1U;
  img.height_rows = 16U;
  img.row_span_bytes = 16U;
  img.planes[0].assign(16U, 0x00U);
  img.planes[1].assign(16U, 0x00U);
  img.planes[2].assign(std::begin(kHudDigit8x16Bitmaps[idx]),
                       std::end(kHudDigit8x16Bitmaps[idx]));
  img.planes[3].assign(std::begin(kHudDigit8x16Bitmaps[idx]),
                       std::end(kHudDigit8x16Bitmaps[idx]));
  return img;
}

// Authentic 8x16 Fireball & Shield meter cell sprite from comic2_data.asm
// (SEG_STACK:0x98D8 pointer table -> 0xA462 empty, 0xA41E half-lit, 0xA3DA
// full-lit at 0x12EAA..0x12F75).
Ega4PlaneImage make_8x16_meter_cell_image(std::uint8_t lit_subbars) {
  Ega4PlaneImage img{};
  img.width_bytes = 1U;
  img.height_rows = 16U;
  img.row_span_bytes = 16U;
  img.planes[0].assign(16U, 0x88U);
  img.planes[0][0] = 0xFFU;
  img.planes[0][15] = 0xFFU;
  img.planes[1] = img.planes[0];
  img.planes[2].assign(16U, 0xFFU);
  const std::uint8_t intensity =
      (lit_subbars >= 2U) ? 0x77U : ((lit_subbars == 1U) ? 0x70U : 0x00U);
  img.planes[3].assign(16U, intensity);
  img.planes[3][0] = 0x00U;
  img.planes[3][15] = 0x00U;
  return img;
}

// Authentic 16x16 inventory key/unlock item icons from unpacked.exe /
// comic2_data.asm (SEG_STACK color planes after 6-byte header + 32-byte mask,
// matching the 15 door lock records at DS:0x0253..0x028E).
constexpr std::array<std::array<std::uint8_t, 128>, 11> kHudInventoryKeyIcons =
    {{
        // 0xA64E Green Base Key (SEG_STACK:0xa64e)
        {
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x78U,
            0x00U, 0xfcU, 0x01U, 0xfeU, 0x01U, 0xf6U, 0x01U, 0xfeU, 0x01U,
            0xfeU, 0x01U, 0xfeU, 0x03U, 0xfcU, 0x07U, 0xf8U, 0x0fU, 0x00U,
            0x1fU, 0x00U, 0x3eU, 0x00U, 0x78U, 0x00U, 0x78U, 0x00U, 0x70U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x78U, 0x00U, 0xfcU, 0x01U, 0xe6U, 0x01U, 0xe6U, 0x01U, 0xfeU,
            0x01U, 0xfeU, 0x01U, 0xfcU, 0x02U, 0xf8U, 0x05U, 0x00U, 0x0bU,
            0x00U, 0x16U, 0x00U, 0x28U, 0x00U, 0x58U, 0x00U, 0x70U, 0x00U,
            0x00U, 0x00U,
        },
        // 0xAB64 Blue Mines Key (SEG_STACK:0xab64)
        {
            0x00U, 0x38U, 0x00U, 0x7cU, 0x00U, 0xfeU, 0x01U, 0xc7U, 0x03U,
            0x87U, 0x03U, 0x87U, 0x03U, 0x8eU, 0x01U, 0xfcU, 0x03U, 0xf8U,
            0x07U, 0x70U, 0x0eU, 0x00U, 0x1eU, 0x00U, 0x3fU, 0x00U, 0x7aU,
            0x00U, 0x7cU, 0x00U, 0x08U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x38U, 0x00U, 0x44U, 0x00U, 0x82U, 0x01U, 0x02U, 0x01U, 0x02U,
            0x01U, 0x04U, 0x00U, 0x88U, 0x01U, 0x70U, 0x02U, 0x00U, 0x04U,
            0x00U, 0x0cU, 0x00U, 0x12U, 0x00U, 0x30U, 0x00U, 0x08U, 0x00U,
            0x00U, 0x00U,
        },
        // 0xACB0 Green Skull Key (SEG_STACK:0xacb0)
        {
            0x03U, 0xc0U, 0x07U, 0xe0U, 0x05U, 0xa0U, 0x05U, 0xa0U, 0x03U,
            0xc0U, 0x02U, 0x40U, 0x01U, 0x80U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x03U, 0xc0U, 0x07U, 0xe0U,
            0x05U, 0xa0U, 0x05U, 0xa0U, 0x03U, 0xc0U, 0x02U, 0x40U, 0x01U,
            0x80U, 0x01U, 0x80U, 0x01U, 0x80U, 0x01U, 0x80U, 0x03U, 0xe0U,
            0x01U, 0x80U, 0x07U, 0xc0U, 0x01U, 0x80U, 0x03U, 0xe0U, 0x01U,
            0x80U, 0x03U, 0xc0U, 0x07U, 0xe0U, 0x05U, 0xa0U, 0x05U, 0xa0U,
            0x03U, 0xc0U, 0x02U, 0x40U, 0x01U, 0x80U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0xc0U, 0x0fU,
            0xe0U, 0x0fU, 0xe0U, 0x0fU, 0xe0U, 0x07U, 0xc0U, 0x07U, 0xc0U,
            0x03U, 0x80U, 0x00U, 0x80U, 0x00U, 0x80U, 0x00U, 0x80U, 0x02U,
            0xe0U, 0x00U, 0x80U, 0x06U, 0xc0U, 0x00U, 0x80U, 0x02U, 0xe0U,
            0x00U, 0x80U,
        },
        // 0xAC0A Yellow Temple Key (SEG_STACK:0xac0a)
        {
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x70U,
            0x00U, 0xf8U, 0x01U, 0xecU, 0x01U, 0x36U, 0x01U, 0xbaU, 0x00U,
            0xeeU, 0x01U, 0xe6U, 0x03U, 0xfcU, 0x07U, 0x18U, 0x0eU, 0x00U,
            0x1eU, 0x00U, 0x3eU, 0x00U, 0x3eU, 0x00U, 0x0cU, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x70U, 0x00U, 0xf8U, 0x01U, 0xecU,
            0x01U, 0x36U, 0x01U, 0xbaU, 0x00U, 0xeeU, 0x01U, 0xe6U, 0x03U,
            0xfcU, 0x07U, 0x18U, 0x0eU, 0x00U, 0x1eU, 0x00U, 0x3eU, 0x00U,
            0x3eU, 0x00U, 0x0cU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x70U, 0x00U, 0xc8U, 0x01U, 0x24U, 0x01U, 0x12U, 0x00U, 0xaaU,
            0x00U, 0xc6U, 0x01U, 0xe4U, 0x03U, 0x18U, 0x06U, 0x00U, 0x0cU,
            0x00U, 0x1eU, 0x00U, 0x3aU, 0x00U, 0x0cU, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U,
        },
        // 0xAD56 Red Castle Key (SEG_STACK:0xad56)
        {
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0xf0U, 0x01U, 0x98U,
            0x01U, 0x8cU, 0x00U, 0xccU, 0x01U, 0xecU, 0x03U, 0xb8U, 0x07U,
            0x00U, 0x0eU, 0x00U, 0x1eU, 0x00U, 0x3bU, 0x00U, 0x78U, 0x00U,
            0x6cU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x70U, 0x00U, 0x88U, 0x00U, 0x84U, 0x00U, 0x44U,
            0x00U, 0xe4U, 0x01U, 0x98U, 0x03U, 0x00U, 0x06U, 0x00U, 0x0eU,
            0x00U, 0x19U, 0x00U, 0x38U, 0x00U, 0x24U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U,
        },
        // 0xB1E0 Key Card (SEG_STACK:0xb1e0)
        {
            0x00U, 0x00U, 0x0fU, 0xf0U, 0x00U, 0x48U, 0x0fU, 0xf8U, 0x00U,
            0x40U, 0x0fU, 0xf8U, 0x00U, 0x60U, 0x0fU, 0xd8U, 0x00U, 0x40U,
            0x00U, 0x78U, 0x0fU, 0xc8U, 0x00U, 0x70U, 0x0fU, 0xf8U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x0fU, 0xf0U,
            0x00U, 0x48U, 0x0fU, 0xf8U, 0x00U, 0x40U, 0x0fU, 0xf8U, 0x00U,
            0x60U, 0x0fU, 0xd8U, 0x00U, 0x40U, 0x00U, 0x78U, 0x0fU, 0xc8U,
            0x00U, 0x70U, 0x0fU, 0xf8U, 0x0aU, 0xa8U, 0x0aU, 0xa8U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x0fU, 0xf8U, 0x0fU, 0xf8U, 0x0fU, 0xf8U,
            0x0fU, 0xf8U, 0x0fU, 0xf8U, 0x0fU, 0xf8U, 0x0fU, 0xf8U, 0x0fU,
            0xf8U, 0x0fU, 0xf8U, 0x0fU, 0xf8U, 0x0fU, 0xf8U, 0x0fU, 0xf8U,
            0x0aU, 0xa8U, 0x0aU, 0xa8U, 0x00U, 0x00U, 0x0fU, 0xf8U, 0x10U,
            0x0cU, 0x1fU, 0xb4U, 0x10U, 0x04U, 0x1fU, 0xbcU, 0x10U, 0x04U,
            0x1fU, 0x9cU, 0x10U, 0x24U, 0x1fU, 0xbcU, 0x1fU, 0x84U, 0x10U,
            0x34U, 0x1fU, 0x8cU, 0x10U, 0x04U, 0x1fU, 0xfcU, 0x1fU, 0xfcU,
            0x0fU, 0xf8U,
        },
        // 0xB32C White Snow Key (SEG_STACK:0xb32c)
        {
            0x00U, 0x00U, 0x00U, 0x78U, 0x00U, 0xfcU, 0x01U, 0xceU, 0x01U,
            0x86U, 0x01U, 0x86U, 0x01U, 0xceU, 0x03U, 0xfcU, 0x07U, 0xf8U,
            0x0fU, 0x00U, 0x1fU, 0x00U, 0x3dU, 0x80U, 0x78U, 0x80U, 0x3cU,
            0x00U, 0x06U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x78U,
            0x00U, 0xfcU, 0x01U, 0xceU, 0x01U, 0x86U, 0x01U, 0x86U, 0x01U,
            0xceU, 0x03U, 0xfcU, 0x07U, 0xf8U, 0x0fU, 0x00U, 0x1fU, 0x00U,
            0x3dU, 0x80U, 0x78U, 0x80U, 0x3cU, 0x00U, 0x06U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x78U, 0x00U, 0x04U, 0x00U, 0x02U,
            0x00U, 0x82U, 0x00U, 0x82U, 0x00U, 0xc2U, 0x01U, 0xf0U, 0x02U,
            0x00U, 0x05U, 0x00U, 0x09U, 0x00U, 0x10U, 0x80U, 0x28U, 0x00U,
            0x04U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x78U, 0x00U, 0xfcU, 0x01U, 0xceU, 0x01U, 0x86U, 0x01U, 0x86U,
            0x01U, 0xceU, 0x03U, 0xfcU, 0x07U, 0xf8U, 0x0fU, 0x00U, 0x1fU,
            0x00U, 0x3dU, 0x80U, 0x78U, 0x80U, 0x3cU, 0x00U, 0x06U, 0x00U,
            0x00U, 0x00U,
        },
        // 0xB478 Yellow Time Machine Key (SEG_STACK:0xb478)
        {
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x30U, 0x00U, 0x78U,
            0x00U, 0x6cU, 0x00U, 0x66U, 0x03U, 0xc3U, 0x06U, 0x1eU, 0x03U,
            0x30U, 0x03U, 0xb0U, 0x07U, 0xf0U, 0x0eU, 0x60U, 0x1eU, 0x00U,
            0x3bU, 0x00U, 0x78U, 0x00U, 0xecU, 0x00U, 0xe6U, 0x00U, 0x30U,
            0x00U, 0x00U, 0x30U, 0x00U, 0x78U, 0x00U, 0x6cU, 0x00U, 0x66U,
            0x03U, 0xc3U, 0x06U, 0x1eU, 0x03U, 0x30U, 0x03U, 0xb0U, 0x07U,
            0xf0U, 0x0eU, 0x60U, 0x1eU, 0x00U, 0x3bU, 0x00U, 0x78U, 0x00U,
            0xecU, 0x00U, 0xe6U, 0x00U, 0x30U, 0x00U, 0x00U, 0x20U, 0x00U,
            0x50U, 0x00U, 0x48U, 0x00U, 0x44U, 0x03U, 0x82U, 0x04U, 0x1cU,
            0x02U, 0x20U, 0x03U, 0x20U, 0x07U, 0xa0U, 0x0cU, 0x40U, 0x1cU,
            0x00U, 0x32U, 0x00U, 0x70U, 0x00U, 0xc8U, 0x00U, 0xc4U, 0x00U,
            0x20U, 0x00U,
        },
        // 0xB66A Red Crystal Chamber Key (SEG_STACK:0xb66a)
        {
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x30U, 0x00U, 0x78U, 0x00U, 0x6cU, 0x00U, 0x66U,
            0x03U, 0xc3U, 0x06U, 0x1eU, 0x03U, 0x30U, 0x03U, 0xb0U, 0x07U,
            0xf0U, 0x0eU, 0x60U, 0x1eU, 0x00U, 0x3bU, 0x00U, 0x78U, 0x00U,
            0xecU, 0x00U, 0xe6U, 0x00U, 0x30U, 0x00U, 0x00U, 0x20U, 0x00U,
            0x50U, 0x00U, 0x48U, 0x00U, 0x44U, 0x03U, 0x82U, 0x04U, 0x1cU,
            0x02U, 0x20U, 0x03U, 0x20U, 0x07U, 0xa0U, 0x0cU, 0x40U, 0x1cU,
            0x00U, 0x32U, 0x00U, 0x70U, 0x00U, 0xc8U, 0x00U, 0xc4U, 0x00U,
            0x20U, 0x00U,
        },
        // 0xB51E Teddy Bear (SEG_STACK:0xb51e)
        {
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x30U, 0x0cU, 0x31U, 0x8cU, 0x03U, 0xc0U,
            0x03U, 0xc0U, 0x03U, 0xc0U, 0x03U, 0xc0U, 0x01U, 0x80U, 0x00U,
            0x00U, 0x18U, 0x18U, 0x18U, 0x18U, 0x1bU, 0xd8U, 0x3fU, 0xfcU,
            0x1dU, 0xb8U, 0x0dU, 0xb0U, 0x0eU, 0x70U, 0x06U, 0x60U, 0x3bU,
            0xdcU, 0x3fU, 0xfcU, 0x1fU, 0xf8U, 0x0fU, 0xf0U, 0x07U, 0xe0U,
            0x07U, 0xe0U, 0x0fU, 0xf0U, 0x1fU, 0xf8U, 0x1eU, 0x78U, 0x1cU,
            0x38U, 0x1bU, 0xd8U, 0x3fU, 0xfcU, 0x1dU, 0xb8U, 0x0dU, 0xb0U,
            0x0eU, 0x70U, 0x07U, 0xe0U, 0x3bU, 0xdcU, 0x3fU, 0xfcU, 0x1fU,
            0xf8U, 0x0fU, 0xf0U, 0x07U, 0xe0U, 0x07U, 0xe0U, 0x0fU, 0xf0U,
            0x1fU, 0xf8U, 0x1eU, 0x78U, 0x1cU, 0x38U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x02U, 0x40U, 0x02U, 0x40U, 0x01U, 0x80U, 0x01U, 0x80U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U,
        },
        // 0xB902 Blue Team Key (SEG_STACK:0xb902)
        {
            0x00U, 0x18U, 0x00U, 0x38U, 0x00U, 0x58U, 0x00U, 0x7eU, 0x00U,
            0x76U, 0x00U, 0xfcU, 0x01U, 0xc0U, 0x03U, 0x80U, 0x07U, 0x00U,
            0x0eU, 0x00U, 0x1eU, 0x00U, 0x3bU, 0x80U, 0x78U, 0x00U, 0xeeU,
            0x00U, 0xe0U, 0x00U, 0x38U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x20U, 0x00U, 0x00U,
            0x00U, 0x08U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
            0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x10U, 0x00U,
            0x30U, 0x00U, 0x70U, 0x00U, 0x7eU, 0x00U, 0x7cU, 0x00U, 0xf8U,
            0x01U, 0x80U, 0x03U, 0x00U, 0x06U, 0x00U, 0x0cU, 0x00U, 0x1cU,
            0x00U, 0x33U, 0x00U, 0x70U, 0x00U, 0xccU, 0x00U, 0xc0U, 0x00U,
            0x30U, 0x00U,
        },
    }};

// 0xA502 Corkscrew (cs:0x1018, item 110) (SEG_STACK:0xa502)
constexpr std::array<std::uint8_t, 128> kHudCorkscrewIconPlanes = {
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x20U, 0x01U, 0xc0U, 0x01U, 0x00U, 0x06U, 0x80U, 0x05U, 0x00U, 0x1aU, 0x00U,
    0x14U, 0x00U, 0x68U, 0x00U, 0x50U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x20U,
    0x01U, 0xc0U, 0x01U, 0x00U, 0x06U, 0x80U, 0x05U, 0x00U, 0x1aU, 0x00U, 0x14U,
    0x00U, 0x68U, 0x00U, 0x50U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0xc0U, 0x00U, 0xe0U, 0x00U, 0x70U, 0x00U, 0x38U, 0x00U, 0x3cU, 0x01U,
    0xceU, 0x01U, 0x06U, 0x06U, 0x80U, 0x05U, 0x00U, 0x1aU, 0x00U, 0x14U, 0x00U,
    0x68U, 0x00U, 0x50U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0xc0U, 0x00U, 0x60U, 0x00U, 0x30U, 0x00U, 0x18U, 0x00U, 0x4cU, 0x01U, 0x06U,
    0x01U, 0x82U, 0x05U, 0x80U, 0x06U, 0x00U, 0x16U, 0x00U, 0x18U, 0x00U, 0x58U,
    0x00U, 0x40U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
};

// 0xA5A8 Pinwheel (cs:0x127c, item 161) (SEG_STACK:0xa5a8)
constexpr std::array<std::uint8_t, 128> kHudPinwheelIconPlanes = {
    0x00U, 0x00U, 0x03U, 0xc2U, 0x01U, 0xe6U, 0x00U, 0xeeU, 0x00U, 0x7eU, 0x01U,
    0xfcU, 0x03U, 0xf0U, 0x03U, 0xb8U, 0x03U, 0x3cU, 0x02U, 0x1eU, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x20U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x20U, 0x00U,
    0x00U, 0x00U, 0x40U, 0x00U, 0x80U, 0x05U, 0x00U, 0x0eU, 0x00U, 0x1cU, 0x00U,
    0x38U, 0x00U, 0x70U, 0x00U, 0x60U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x03U,
    0xc2U, 0x00U, 0x62U, 0x00U, 0x22U, 0x00U, 0x06U, 0x01U, 0x8cU, 0x03U, 0x00U,
    0x02U, 0x20U, 0x02U, 0x30U, 0x02U, 0x1eU, 0x04U, 0x00U, 0x08U, 0x00U, 0x10U,
    0x00U, 0x20U, 0x00U, 0x40U, 0x00U, 0x00U, 0x00U,
};

// 0xB094 Jumping Boots (cs:0x0e5c transformed, item 73) (SEG_STACK:0xb094)
constexpr std::array<std::uint8_t, 128> kHudJumpingBootsIconPlanes = {
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x38U, 0x00U, 0xc6U, 0x03U, 0x0eU, 0x03U, 0xfeU, 0x03U, 0xfeU,
    0x02U, 0x7cU, 0x04U, 0xfaU, 0x0dU, 0x76U, 0x11U, 0xdcU, 0x35U, 0xb8U, 0x57U,
    0x40U, 0x76U, 0x80U, 0x7dU, 0x00U, 0x52U, 0x00U, 0x3cU, 0x00U, 0x00U, 0x00U,
    0x00U, 0x38U, 0x00U, 0xc6U, 0x03U, 0x0eU, 0x03U, 0xfeU, 0x03U, 0xfeU, 0x03U,
    0xfcU, 0x07U, 0xfaU, 0x0fU, 0xf6U, 0x1fU, 0xdcU, 0x3fU, 0xb8U, 0x7fU, 0x40U,
    0x7eU, 0x80U, 0x7dU, 0x00U, 0x52U, 0x00U, 0x3cU, 0x00U, 0x00U, 0x00U, 0x00U,
    0x38U, 0x00U, 0xfcU, 0x01U, 0xf8U, 0x00U, 0xf0U, 0x02U, 0x00U, 0x01U, 0xc2U,
    0x03U, 0x04U, 0x06U, 0x88U, 0x0fU, 0x20U, 0x1aU, 0x40U, 0x2cU, 0x80U, 0x09U,
    0x00U, 0x02U, 0x00U, 0x2cU, 0x00U, 0x00U, 0x00U,
};

// 0xA142 Broken Lantern (cs:0x0e5c initial, item 73) (SEG_STACK:0xa142)
constexpr std::array<std::uint8_t, 128> kHudBrokenLanternIconPlanes = {
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x04U, 0x00U, 0x04U, 0x00U, 0x04U, 0x20U, 0x02U, 0x40U, 0x01U, 0x80U,
    0x00U, 0x40U, 0x00U, 0x40U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U,
    0xc0U, 0x08U, 0x20U, 0x11U, 0x10U, 0x13U, 0x90U, 0x17U, 0xd0U, 0x0fU, 0xe0U,
    0x14U, 0x10U, 0x14U, 0x10U, 0x14U, 0x30U, 0x12U, 0x50U, 0x11U, 0x90U, 0x10U,
    0x50U, 0x09U, 0x60U, 0x07U, 0xc0U, 0x0fU, 0xe0U, 0x1fU, 0xf0U, 0x07U, 0xc0U,
    0x08U, 0x20U, 0x11U, 0x10U, 0x13U, 0x90U, 0x17U, 0xd0U, 0x0fU, 0xe0U, 0x14U,
    0x10U, 0x14U, 0x10U, 0x14U, 0x30U, 0x12U, 0x50U, 0x11U, 0x90U, 0x10U, 0x50U,
    0x09U, 0x60U, 0x07U, 0xc0U, 0x0fU, 0xe0U, 0x1fU, 0xf0U, 0x00U, 0xc0U, 0x00U,
    0x20U, 0x01U, 0x10U, 0x00U, 0x90U, 0x00U, 0xc0U, 0x00U, 0x60U, 0x08U, 0x10U,
    0x08U, 0x10U, 0x08U, 0x10U, 0x0cU, 0x30U, 0x0eU, 0x70U, 0x0fU, 0xb0U, 0x06U,
    0x80U, 0x00U, 0xc0U, 0x00U, 0x60U, 0x00U, 0x30U,
};

void write_bcd_digit(EgaPlanarSurface &surface, std::size_t x, std::size_t y,
                     std::uint8_t value) {
  if (value > 9) {
    value = 9;
  }
  const std::uint8_t glyph = static_cast<std::uint8_t>('0' + value);
  constexpr std::uint8_t kColorIndex = 0x0F;

  if ((x % 8) != 0) {
    // Unaligned digits are not supported by this byte-oriented helper yet.
    return;
  }

  const std::size_t x_byte = x / 8;
  for (std::size_t row = 0; row < 8; ++row) {
    std::uint8_t mask = 0;
    for (std::size_t col = 0; col < 8; ++col) {
      if ((glyph + row + col) % 7 != 0) {
        mask = static_cast<std::uint8_t>(mask | (1U << (7 - col)));
      }
    }

    for (std::size_t plane = 0; plane < 4; ++plane) {
      const std::uint8_t byte_value =
          ((kColorIndex >> plane) & 0x1U) ? mask : 0;
      surface.set_plane_byte(plane, x_byte, y + row, byte_value);
    }
  }
}

void write_two_digit_counter(EgaPlanarSurface &surface, std::size_t x,
                             std::size_t y, std::uint8_t value) {
  const auto tens = static_cast<std::uint8_t>((value / 10U) % 10U);
  const auto ones = static_cast<std::uint8_t>(value % 10U);
  write_bcd_digit(surface, x, y, tens);
  write_bcd_digit(surface, x + 8, y, ones);
}

void draw_rect(EgaPlanarSurface &surface, std::size_t x, std::size_t y,
               std::size_t w, std::size_t h, std::uint8_t color) {
  if (w == 0 || h == 0) {
    return;
  }
  if ((x % 8) != 0 || (w % 8) != 0) {
    // Unaligned rects would need bit masking; keep the helper byte-aligned.
    return;
  }

  const std::size_t start_byte = x / 8;
  const std::size_t byte_count = w / 8;

  for (std::size_t py = 0; py < h; ++py) {
    const std::size_t y_row = y + py;
    for (std::size_t plane = 0; plane < 4; ++plane) {
      const std::uint8_t byte_value = ((color >> plane) & 0x1U) ? 0xFF : 0x00;
      for (std::size_t i = 0; i < byte_count; ++i) {
        surface.set_plane_byte(plane, start_byte + i, y_row, byte_value);
      }
    }
  }
}

bool should_draw_hud_overlay(const RuntimeState &state) {
  return state.bezel_frame.has_value() ||
         state.ui.menu_state != MenuState::None || state.ui.modal_active ||
         state.player.score != 0 || state.player.gems != 0 ||
         state.player.lives != 3 || state.ui.active_mode_mask != 0 ||
         state.ui.inventory_mask != 0 ||
         state.progression.mode_inventory_mask != 0 ||
         state.player.boots_equipped || state.player.lantern_equipped ||
         state.player.corkscrew_equipped || state.player.wand_equipped ||
         state.player.pickaxe_equipped || state.player.jetpack_equipped ||
         state.progression.boots_acquired ||
         state.progression.lantern_acquired ||
         state.progression.corkscrew_acquired ||
         state.progression.wand_acquired || state.ui.cinematic_frame != 0;
}

bool can_blit_opaque_image(const EgaPlanarSurface &surface,
                           std::size_t x_pixels, std::size_t y_rows,
                           const Ega4PlaneImage &image) {
  if (image.width_bytes == 0U || image.height_rows == 0U) {
    return false;
  }
  if (x_pixels >= surface.width_pixels() || y_rows >= surface.height_rows()) {
    return false;
  }
  const std::size_t dest_byte_offset = x_pixels / 8U;
  if (dest_byte_offset + static_cast<std::size_t>(image.width_bytes) >
          surface.row_stride_bytes() ||
      y_rows + static_cast<std::size_t>(image.height_rows) >
          surface.height_rows()) {
    return false;
  }
  const std::size_t required_plane_bytes =
      static_cast<std::size_t>(image.width_bytes) *
      static_cast<std::size_t>(image.height_rows);
  return std::all_of(image.planes.begin(), image.planes.end(),
                     [required_plane_bytes](const auto &plane) {
                       return plane.size() >= required_plane_bytes;
                     });
}

bool can_make_masked_sprite_image(const MaskedSpriteRecord &record) {
  if (record.width_pixels == 0U || record.height_rows == 0U) {
    return false;
  }
  const std::size_t width_bytes =
      (static_cast<std::size_t>(record.width_pixels) + 7U) / 8U;
  const std::size_t plane_bytes =
      width_bytes * static_cast<std::size_t>(record.height_rows);
  if (plane_bytes > std::numeric_limits<std::uint16_t>::max()) {
    return false;
  }
  return std::all_of(
      record.planes.begin(), record.planes.end(),
      [plane_bytes](const auto &plane) { return plane.size() >= plane_bytes; });
}

} // namespace

std::uint8_t bcd_increment(std::uint8_t value) {
  if (value >= 0x99) {
    return 0x99;
  }
  const auto low = static_cast<std::uint8_t>(value & 0x0F);
  if (low < 0x09) {
    return static_cast<std::uint8_t>(value + 1U);
  }
  const auto high = static_cast<std::uint8_t>((value >> 4) & 0x0F);
  if (high < 0x09) {
    return static_cast<std::uint8_t>((high + 1) << 4);
  }
  return 0x99;
}

std::uint8_t bcd_decrement(std::uint8_t value) {
  if (value == 0x00) {
    return 0x00;
  }
  if (value >= 0x10 && (value & 0x0F) == 0x00) {
    return static_cast<std::uint8_t>(value - 0x10U + 0x09U);
  }
  if ((value & 0x0F) != 0x00) {
    return static_cast<std::uint8_t>(value - 1U);
  }
  return static_cast<std::uint8_t>(value - 0x10U);
}

void ui_draw_framed_text_box_and_text(EgaPlanarSurface &surface,
                                      const std::vector<std::string> &lines,
                                      std::uint8_t width_cells,
                                      std::uint8_t height_cells,
                                      std::uint8_t border_color,
                                      std::uint8_t text_color) {
  if (lines.empty()) {
    return;
  }

  const auto longest_it =
      std::max_element(lines.begin(), lines.end(),
                       [](const std::string &a, const std::string &b) {
                         return a.size() < b.size();
                       });
  const std::size_t max_line_len =
      longest_it != lines.end() ? longest_it->size() : 0U;

  std::size_t inner_w = std::clamp<std::size_t>(max_line_len, 1U, 38U);
  std::size_t inner_h = std::clamp<std::size_t>(lines.size(), 1U, 23U);
  if (width_cells >= 3U && height_cells >= 3U && width_cells <= 40U &&
      height_cells <= 25U &&
      static_cast<std::size_t>(height_cells - 2U) == lines.size() &&
      static_cast<std::size_t>(width_cells - 2U) >= max_line_len) {
    inner_w = static_cast<std::size_t>(width_cells - 2U);
    inner_h = static_cast<std::size_t>(height_cells - 2U);
  }

  const std::size_t w_cells = inner_w + 2U;
  const std::size_t h_cells = inner_h + 2U;
  const std::size_t box_w_px = w_cells * 8U;
  const std::size_t box_h_px = h_cells * 8U;

  // Authentic DOS centering formula from ui_draw_window_box (1000:4206):
  const std::int32_t x0 =
      (box_w_px <= 0xD0U)
          ? static_cast<std::int32_t>((((0xD0U - box_w_px) >> 1U) & ~7U) + 8U)
          : 0;
  const std::int32_t y0 =
      (box_h_px <= 0xA0U)
          ? static_cast<std::int32_t>((((0xA0U - box_h_px) >> 1U) & ~7U) + 8U)
          : 0;

  draw_rect(surface, static_cast<std::size_t>(x0), static_cast<std::size_t>(y0),
            box_w_px, box_h_px, 0x00U);

  // Top border row: '"' (0x22), '#' (0x23) * inner_w, '$' (0x24)
  blit_char(surface, x0, y0, '"', border_color);
  for (std::size_t col = 0U; col < inner_w; ++col) {
    blit_char(surface, x0 + static_cast<std::int32_t>((col + 1U) * 8U), y0, '#',
              border_color);
  }
  blit_char(surface, x0 + static_cast<std::int32_t>((inner_w + 1U) * 8U), y0,
            '$', border_color);

  // Interior text rows: '%' (0x25), text chars, '&' (0x26)
  for (std::size_t row = 0U; row < inner_h; ++row) {
    const std::int32_t y = y0 + static_cast<std::int32_t>((row + 1U) * 8U);
    blit_char(surface, x0, y, '%', border_color);
    for (std::size_t col = 0U; col < inner_w; ++col) {
      const char ch = (row < lines.size() && col < lines[row].size())
                          ? lines[row][col]
                          : ' ';
      blit_char(surface, x0 + static_cast<std::int32_t>((col + 1U) * 8U), y, ch,
                text_color);
    }
    blit_char(surface, x0 + static_cast<std::int32_t>((inner_w + 1U) * 8U), y,
              '&', border_color);
  }

  // Bottom border row: ':' (0x3A), ';' (0x3B) * inner_w, '<' (0x3C)
  const std::int32_t bottom_y =
      y0 + static_cast<std::int32_t>((inner_h + 1U) * 8U);
  blit_char(surface, x0, bottom_y, ':', border_color);
  for (std::size_t col = 0U; col < inner_w; ++col) {
    blit_char(surface, x0 + static_cast<std::int32_t>((col + 1U) * 8U),
              bottom_y, ';', border_color);
  }
  blit_char(surface, x0 + static_cast<std::int32_t>((inner_w + 1U) * 8U),
            bottom_y, '<', border_color);
}

void ui_render_modal_prompt(EgaPlanarSurface &surface,
                            const RuntimeState &state) {
  if (!state.ui.modal_active || state.ui.modal_prompt.empty()) {
    return;
  }

  std::vector<std::string> lines;
  std::size_t start = 0U;
  while (start <= state.ui.modal_prompt.size()) {
    const std::size_t nl = state.ui.modal_prompt.find('\n', start);
    if (nl == std::string::npos) {
      lines.push_back(state.ui.modal_prompt.substr(start));
      break;
    }
    lines.push_back(state.ui.modal_prompt.substr(start, nl - start));
    start = nl + 1U;
  }

  const std::uint8_t text_color = state.ui.modal_game_over ? 0x0CU : 0x07U;
  ui_draw_framed_text_box_and_text(surface, lines, state.ui.modal_width_cells,
                                   state.ui.modal_height_cells, 0x09U,
                                   text_color);
}

const Ega4PlaneImage &get_hud_key_icon_image(std::size_t key_index) {
  static const std::array<Ega4PlaneImage, 11> kKeyImages = {{
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[0]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[1]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[2]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[3]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[4]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[5]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[6]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[7]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[8]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[9]),
      make_16x16_hud_icon_image(kHudInventoryKeyIcons[10]),
  }};
  static const Ega4PlaneImage kEmpty{};
  if (key_index < kKeyImages.size()) {
    return kKeyImages[key_index];
  }
  return kEmpty;
}

// Authentic 16x16 prohibited/no-entry icon (SEG_STACK:0xb7b6,
// data_0:0x142ac..0x1432b). Referenced by door lock record DS:0x0287 and by
// the stage-14 mode-2 hint at 1000:23bd.
constexpr std::array<std::uint8_t, 128> kHudProhibitedIconPlanes = {
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
    0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x07U, 0xe0U,
    0x1fU, 0xf8U, 0x3cU, 0x3cU, 0x70U, 0x1eU, 0x60U, 0x3eU, 0xe0U, 0x77U, 0xc0U,
    0xe3U, 0xc1U, 0xc3U, 0xc3U, 0x83U, 0xc7U, 0x03U, 0xeeU, 0x07U, 0x7cU, 0x06U,
    0x78U, 0x0eU, 0x3cU, 0x3cU, 0x1fU, 0xf8U, 0x07U, 0xe0U, 0x07U, 0xe0U, 0x1fU,
    0xf8U, 0x3cU, 0x3cU, 0x70U, 0x1eU, 0x60U, 0x3eU, 0xe0U, 0x77U, 0xc0U, 0xe3U,
    0xc1U, 0xc3U, 0xc3U, 0x83U, 0xc7U, 0x03U, 0xeeU, 0x07U, 0x7cU, 0x06U, 0x78U,
    0x0eU, 0x3cU, 0x3cU, 0x1fU, 0xf8U, 0x07U, 0xe0U,
};

std::optional<std::uint8_t>
key_index_for_door_lock_ptr(std::uint16_t lock_ptr) {
  switch (lock_ptr) {
  case 0x0253U:
  case 0x0257U:
    return std::uint8_t{0U}; // Green Base Key
  case 0x0263U:
  case 0x0267U:
    return std::uint8_t{1U}; // Blue Mines Key
  case 0x025FU:
  case 0x026BU:
    return std::uint8_t{2U}; // Green Skull Key
  case 0x025BU:
    return std::uint8_t{3U}; // Yellow Temple Key
  case 0x026FU:
    return std::uint8_t{4U}; // Red Castle Key
  case 0x0273U:
    return std::uint8_t{5U}; // Key Card
  case 0x0277U:
    return std::uint8_t{6U}; // White Snow Key
  case 0x027BU:
    return std::uint8_t{7U}; // Yellow Time Machine Key
  case 0x027FU:
    return std::uint8_t{8U}; // Red Crystal Chamber Key
  case 0x0283U:
    return std::uint8_t{9U}; // Teddy Bear
  case 0x028BU:
    return std::uint8_t{10U}; // Blue Team Key
  // DS:0x0287 -> SEG_STACK:0xB7B6 (prohibited/no-entry icon), not a key icon.
  default:
    return std::nullopt;
  }
}

const Ega4PlaneImage &get_door_lock_overlay_image(std::uint16_t lock_ptr) {
  if (lock_ptr == kProhibitedLockPtr) {
    static const Ega4PlaneImage kProhibited =
        make_16x16_hud_icon_image(kHudProhibitedIconPlanes);
    return kProhibited;
  }
  if (const auto key_index = key_index_for_door_lock_ptr(lock_ptr);
      key_index.has_value()) {
    return get_hud_key_icon_image(*key_index);
  }
  static const Ega4PlaneImage kEmpty{};
  return kEmpty;
}

void hud_update_mode_icons(EgaPlanarSurface &surface,
                           const RuntimeState &state) {
  // Authentic coordinates from comic2_standalone.asm (1000:186e..18cb):
  // - Row 0 (Y = 0x5E): Blastola Cola is already baked into FRPAK.001; DOS
  //   never blits over it.
  // - Row 1 (Y = 0x77, DS:0x021D): Pickaxe (SEG_STACK:0x9EAA)
  // - Row 2 (Y = 0x90, DS:0x021E): Jetpack (SEG_STACK:0x9F50)
  // - Row 3 (Y = 0xA9, DS:0x021F): Wand    (SEG_STACK:0x9FF6)
  // - 8x15 mode indicator bars (hud_draw_item_icon at 1000:3a17):
  //   X = 0x100 (256), Y = 0x5E (94), 0x77 (119), 0x90 (144), 0xA9 (169).
  constexpr std::size_t kIconX = 0xF0U; // 240
  constexpr std::size_t kBarX = 0x100U; // 256
  constexpr std::array<std::size_t, 4> kRowY = {0x5EU, 0x77U, 0x90U, 0xA9U};

  if (state.player.pickaxe_equipped) {
    static const auto kPickaxeImg =
        make_16x16_hud_icon_image(kHudPickaxeIconPlanes);
    if (can_blit_opaque_image(surface, kIconX, kRowY[1], kPickaxeImg)) {
      gfx_rle_blit_opaque_4plane(surface, kIconX, kRowY[1], kPickaxeImg);
    }
  }
  if (state.player.jetpack_equipped) {
    static const auto kJetpackImg =
        make_16x16_hud_icon_image(kHudJetpackIconPlanes);
    if (can_blit_opaque_image(surface, kIconX, kRowY[2], kJetpackImg)) {
      gfx_rle_blit_opaque_4plane(surface, kIconX, kRowY[2], kJetpackImg);
    }
  }
  if (state.player.wand_equipped) {
    static const auto kWandImg = make_16x16_hud_icon_image(kHudWandIconPlanes);
    if (can_blit_opaque_image(surface, kIconX, kRowY[3], kWandImg)) {
      gfx_rle_blit_opaque_4plane(surface, kIconX, kRowY[3], kWandImg);
    }
  }

  // Render active/inactive 8x15 mode indicator bars (seg_5E:0x98EA / 0x992A)
  // at X = 0x100 (256). In the original game (1000:2309 -> 1000:3a17), mode 0
  // (row 0) is active by default unless another mode is selected.
  if (state.bezel_frame.has_value() || state.ui.active_mode_mask != 0U ||
      state.player.active_mode_effect != 0U) {
    static const auto kSelectedBar = make_8x15_mode_bar_image(true);
    static const auto kUnselectedBar = make_8x15_mode_bar_image(false);
    const std::uint8_t explicit_mask = static_cast<std::uint8_t>(
        (state.ui.active_mode_mask | state.player.active_mode_effect) & 0x0FU);
    const std::uint8_t effective_mask =
        explicit_mask != 0U
            ? explicit_mask
            : static_cast<std::uint8_t>(
                  1U << (state.player.active_action_mode & 0x03U));
    for (std::size_t row = 0; row < 4U; ++row) {
      const bool row_selected = (effective_mask & (1U << row)) != 0U;
      const auto &bar = row_selected ? kSelectedBar : kUnselectedBar;
      if (can_blit_opaque_image(surface, kBarX, kRowY[row], bar)) {
        gfx_rle_blit_opaque_4plane(surface, kBarX, kRowY[row], bar);
      }
    }
  }
}

void hud_render_overlay(EgaPlanarSurface &surface, const RuntimeState &state) {
  if (!should_draw_hud_overlay(state)) {
    return;
  }

  if (state.bezel_frame.has_value()) {
    static const std::array<Ega4PlaneImage, 10> kHudDigits = {
        make_8x16_hud_digit_image(0), make_8x16_hud_digit_image(1),
        make_8x16_hud_digit_image(2), make_8x16_hud_digit_image(3),
        make_8x16_hud_digit_image(4), make_8x16_hud_digit_image(5),
        make_8x16_hud_digit_image(6), make_8x16_hud_digit_image(7),
        make_8x16_hud_digit_image(8), make_8x16_hud_digit_image(9),
    };
    static const std::array<Ega4PlaneImage, 3> kMeterCells = {
        make_8x16_meter_cell_image(0), // 0xA462 empty
        make_8x16_meter_cell_image(1), // 0xA41E half-lit
        make_8x16_meter_cell_image(2), // 0xA3DA full-lit
    };

    const auto blit_digit_8x16 = [&](std::size_t x, std::size_t y,
                                     std::uint8_t digit) {
      const auto &img = kHudDigits[static_cast<std::size_t>(digit % 10U)];
      if (can_blit_opaque_image(surface, x, y, img)) {
        gfx_rle_blit_opaque_4plane(surface, x, y, img);
      }
    };

    const auto blit_two_digit_8x16 = [&](std::size_t x, std::size_t y,
                                         std::uint8_t val) {
      const std::uint8_t clamped = std::min<std::uint8_t>(val, 99U);
      blit_digit_8x16(x, y, static_cast<std::uint8_t>((clamped / 10U) % 10U));
      blit_digit_8x16(x + 8U, y, static_cast<std::uint8_t>(clamped % 10U));
    };

    const auto blit_meter_bar_6cells = [&](std::size_t x, std::size_t y,
                                           std::uint8_t lit_subbars) {
      const std::uint8_t clamped = std::min<std::uint8_t>(lit_subbars, 12U);
      for (std::size_t cell = 0; cell < 6U; ++cell) {
        const std::uint8_t cell_base = static_cast<std::uint8_t>(cell * 2U);
        const std::uint8_t cell_state =
            (clamped >= cell_base + 2U)
                ? 2U
                : ((clamped == cell_base + 1U) ? 1U : 0U);
        const auto &img = kMeterCells[cell_state];
        if (can_blit_opaque_image(surface, x + cell * 8U, y, img)) {
          gfx_rle_blit_opaque_4plane(surface, x + cell * 8U, y, img);
        }
      }
    };

    // 1. Score (6 digits / 3 digit-pair words [0x934]/[0x936]/[0x938] inside
    // the FRPAK.001 score box at X = 0xF0, 0x100, 0x110 -> digits at 240..280,
    // ending at 287, Y = 0x10 = 16; see 1000:6d94..6dc7).
    {
      const std::uint32_t full_score =
          (static_cast<std::uint32_t>(state.player.score_high) << 16U) |
          state.player.score;
      std::uint32_t rem = full_score % 1000000U;
      std::array<std::uint8_t, 6> digits{};
      for (int i = 5; i >= 0; --i) {
        digits[static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>(rem % 10U);
        rem /= 10U;
      }
      for (std::size_t i = 0; i < 6U; ++i) {
        blit_digit_8x16(0xF0U + i * 8U, 0x10U, digits[i]);
      }
    }

    // 2. Fireball meter (6 cells of 8x16 at X = 0x100..0x128 (256..296), Y =
    // 0x2A (42)). Driven by [DS:0x08ea] (0..23): hud_draw_number_word
    // (1000:3ace) and hud_draw_char (1000:3b12) update one half-bar on each
    // even transition of [0x8ea] (0->1, 2->3, ..., 22->23), lighting
    // ([0x8ea] + 1) / 2 sub-bars (0..12).
    {
      const std::uint8_t clamped_counter =
          std::min<std::uint8_t>(0x17U, state.player.fireball_meter_counter);
      const std::uint8_t fireball_subbars =
          static_cast<std::uint8_t>((clamped_counter + 1U) / 2U);
      blit_meter_bar_6cells(0x100U, 0x2AU, fireball_subbars);
    }

    // 3. Shield meter (6 cells of 8x16 at X = 0x100..0x128 (256..296), Y = 0x43
    // (67)). Driven by [DS:0x08eb] (0..12 lit sub-bars), filled 1 sub-bar per
    // tick by hud_flash_item (1000:3b51) while the room-entry/pickup countdown
    // [DS:0x08ed] = 12 (1000:2281) decrements at 1000:29c9..29d4, and
    // decremented on damage via 1000:3b8c (1000:4ddc..4e15).
    {
      const std::uint8_t shield_subbars =
          std::min<std::uint8_t>(12U, state.player.shield_meter_subbars);
      blit_meter_bar_6cells(0x100U, 0x43U, shield_subbars);
    }

    // 4. Four 2-digit 8x16 LED counters at X = 0x120 (288), Y = 0x5E, 0x77,
    // 0x90, 0xA9 (1000:183a..1870, hud_draw_shield_bar at 1000:3a5f):
    // - Row 0 (Y = 0x5E = 94): byte [DS:0x021C]. UNVERIFIED mapping to
    //   Blastola Cola/firepower: no writes to it found in disassembly, and
    //   1000:4FD0 (mov CL,[0x21C]) uses it as an entity-table (0x8EE) loop
    //   bound, so the "cola" semantics are a plausible guess only.
    // - Row 1 (Y = 0x77 = 119): word [DS:0x0224]. UNVERIFIED mapping to gems
    //   (no writes found in disassembly).
    // - Row 2 (Y = 0x90 = 144): Fuel count (corroborated)
    // - Row 3 (Y = 0xA9 = 169): Lives count (corroborated)
    blit_two_digit_8x16(0x120U, 0x5EU, state.player.firepower);
    blit_two_digit_8x16(0x120U, 0x77U, state.player.gems);
    blit_two_digit_8x16(0x120U, 0x90U, state.player.fuel);
    blit_two_digit_8x16(0x120U, 0xA9U, state.player.lives);

    // 5. Mode icons (X = 0xF0 = 240) and mode indicator bars (X = 0x100 = 256)
    hud_update_mode_icons(surface, state);

    // 6. Bottom 13-slot inventory window (X = 8 + slot * 16, Y = 0xB1 = 177)
    // (ui_draw_dialog_message at 1000:451c, 1000:18cc..18d9)
    {
      static const Ega4PlaneImage kCorkscrewSlotImg =
          make_16x16_hud_icon_image(kHudCorkscrewIconPlanes);
      static const Ega4PlaneImage kPinwheelSlotImg =
          make_16x16_hud_icon_image(kHudPinwheelIconPlanes);
      static const Ega4PlaneImage kJumpingBootsSlotImg =
          make_16x16_hud_icon_image(kHudJumpingBootsIconPlanes);
      static const Ega4PlaneImage kBrokenLanternSlotImg =
          make_16x16_hud_icon_image(kHudBrokenLanternIconPlanes);
      std::array<const Ega4PlaneImage *, 13> slot_imgs{};
      std::size_t slot_count = 0U;
      auto push_slot = [&](const Ega4PlaneImage *img) {
        if (slot_count < slot_imgs.size()) {
          slot_imgs[slot_count++] = img;
        }
      };
      if (state.player.corkscrew_equipped) {
        push_slot(&kCorkscrewSlotImg);
      }
      if (state.player.pinwheel_equipped) {
        push_slot(&kPinwheelSlotImg);
      }
      if (state.player.boots_equipped) {
        push_slot(&kJumpingBootsSlotImg);
      }
      if (state.player.lantern_equipped) {
        push_slot(&kBrokenLanternSlotImg);
      }
      std::size_t pushed_keys = 0U;
      for (std::size_t k = 0;
           k < kHudInventoryKeyIcons.size() && slot_count < slot_imgs.size();
           ++k) {
        if ((state.player.key_mask & (1U << k)) != 0U) {
          push_slot(&get_hud_key_icon_image(k));
          ++pushed_keys;
        }
      }
      const std::size_t target_keys =
          static_cast<std::size_t>(state.player.key_count);
      for (std::size_t k = 0;
           pushed_keys < target_keys && slot_count < slot_imgs.size(); ++k) {
        if (k < kHudInventoryKeyIcons.size() &&
            (state.player.key_mask & (1U << k)) != 0U) {
          continue;
        }
        push_slot(&get_hud_key_icon_image(k % kHudInventoryKeyIcons.size()));
        ++pushed_keys;
      }

      // Pass 1: clear all 13 slots, draw explicit world inventory records, and
      // track which equipment/key flags are already represented so flag-only
      // items never disappear when a world item occupies a slot.
      bool drawn_corkscrew = false;
      bool drawn_pinwheel = false;
      bool drawn_boots = false;
      bool drawn_lantern = false;
      std::uint16_t drawn_key_mask = 0U;
      std::size_t drawn_key_count = 0U;

      struct HudKeyBinding {
        std::size_t rec_idx;
        std::uint16_t sprite_offset;
        std::uint8_t key_bit;
      };
      constexpr std::array<HudKeyBinding, 11> kHudKeyBindings = {{
          {38U, 0xA64EU, 0U},
          {91U, 0xAB64U, 1U},
          {93U, 0xACB0U, 2U},
          {100U, 0xAC0AU, 3U},
          {111U, 0xAD56U, 4U},
          {157U, 0xB1E0U, 5U},
          {163U, 0xB32CU, 6U},
          {191U, 0xB478U, 7U},
          {210U, 0xB66AU, 8U},
          {207U, 0xB51EU, 9U},
          {221U, 0xB902U, 10U},
      }};

      std::array<bool, kInventorySlotCount> slot_occupied{};
      for (std::size_t slot = 0; slot < kInventorySlotCount; ++slot) {
        const std::size_t slot_x = 8U + slot * 16U;
        constexpr std::size_t kSlotY = 0xB1U; // 177
        draw_rect(surface, slot_x, kSlotY, 16U, 16U, 0x00U);
        const std::int16_t rec_idx_s = state.inventory_slots[slot];
        if (rec_idx_s < 0 ||
            static_cast<std::size_t>(rec_idx_s) >= kCollectibleItemCount) {
          continue;
        }
        const std::size_t rec_idx = static_cast<std::size_t>(rec_idx_s);
        const std::uint16_t spr_off = state.world_items[rec_idx].sprite_offset;
        const auto *spr = find_collectible_item_sprite(spr_off);
        if (spr != nullptr) {
          gfx_blit_masked_sprite(surface, static_cast<std::int32_t>(slot_x),
                                 static_cast<std::int32_t>(kSlotY), *spr,
                                 PlayfieldViewport{0, 0, 320, 200});
        }
        slot_occupied[slot] = true;
        if (rec_idx == 110U) {
          drawn_corkscrew = true;
        } else if (rec_idx == 161U) {
          drawn_pinwheel = true;
        } else if (rec_idx == 73U && spr_off == 0xB094U) {
          drawn_boots = true;
        } else if (rec_idx == 171U && spr_off == 0xA1E8U) {
          drawn_lantern = true;
        } else {
          const auto key_it = std::find_if(
              kHudKeyBindings.begin(), kHudKeyBindings.end(),
              [rec_idx, spr_off](const HudKeyBinding &b) {
                return b.rec_idx == rec_idx && b.sprite_offset == spr_off;
              });
          if (key_it != kHudKeyBindings.end()) {
            drawn_key_mask = static_cast<std::uint16_t>(
                drawn_key_mask |
                static_cast<std::uint16_t>(1U << key_it->key_bit));
            ++drawn_key_count;
          }
        }
      }

      // Pass 2: collect any remaining flag-only items not already drawn.
      slot_count = 0U;
      if (state.player.corkscrew_equipped && !drawn_corkscrew) {
        push_slot(&kCorkscrewSlotImg);
      }
      if (state.player.pinwheel_equipped && !drawn_pinwheel) {
        push_slot(&kPinwheelSlotImg);
      }
      if (state.player.boots_equipped && !drawn_boots) {
        push_slot(&kJumpingBootsSlotImg);
      }
      if (state.player.lantern_equipped && !drawn_lantern) {
        push_slot(&kBrokenLanternSlotImg);
      }
      std::size_t accounted_keys = drawn_key_count;
      for (std::size_t k = 0;
           k < kHudInventoryKeyIcons.size() && slot_count < slot_imgs.size();
           ++k) {
        const std::uint16_t bit = static_cast<std::uint16_t>(1U << k);
        if ((state.player.key_mask & bit) != 0U &&
            (drawn_key_mask & bit) == 0U) {
          push_slot(&get_hud_key_icon_image(k));
          ++accounted_keys;
        }
      }
      for (std::size_t k = 0;
           accounted_keys < target_keys && slot_count < slot_imgs.size(); ++k) {
        if (k < kHudInventoryKeyIcons.size() &&
            (state.player.key_mask & (1U << k)) != 0U) {
          continue;
        }
        push_slot(&get_hud_key_icon_image(k % kHudInventoryKeyIcons.size()));
        ++accounted_keys;
      }

      // Pass 3: fill remaining empty slots with those legacy flag icons.
      std::size_t fallback_idx = 0U;
      for (std::size_t slot = 0;
           slot < kInventorySlotCount && fallback_idx < slot_count; ++slot) {
        if (slot_occupied[slot]) {
          continue;
        }
        const std::size_t slot_x = 8U + slot * 16U;
        constexpr std::size_t kSlotY = 0xB1U; // 177
        if (slot_imgs[fallback_idx] != nullptr &&
            can_blit_opaque_image(surface, slot_x, kSlotY,
                                  *slot_imgs[fallback_idx])) {
          gfx_rle_blit_opaque_4plane(surface, slot_x, kSlotY,
                                     *slot_imgs[fallback_idx]);
        }
        ++fallback_idx;
      }
      if (state.ui.inventory_bar_active) {
        const auto *sel =
            find_collectible_item_sprite(kInventorySelectorSpriteOffset);
        if (sel != nullptr) {
          const std::size_t sel_slot = std::min<std::size_t>(
              state.ui.inventory_cursor, kInventorySlotCount - 1U);
          gfx_blit_masked_sprite(surface,
                                 static_cast<std::int32_t>(8U + sel_slot * 16U),
                                 static_cast<std::int32_t>(0xB1U), *sel,
                                 PlayfieldViewport{0, 0, 320, 200});
        }
      }
    }
    return;
  }

  // Fallback HUD strip at bottom of frame (no bezel present).
  draw_rect(surface, 0, 184, 320, 16, 0x03);
  write_two_digit_counter(surface, 8, 188, state.player.score & 0xFF);
  write_two_digit_counter(surface, 56, 188, state.player.gems);
  write_two_digit_counter(surface, 104, 188, state.player.lives);

  draw_rect(surface, 144, 188, 8, 8, 0x0F);
  draw_rect(surface, 152, 188, 8, 8, 0x0E);
  draw_rect(surface, 160, 188, 8, 8, 0x0C);

  if ((state.ui.active_mode_mask & 0x01U) != 0U) {
    draw_rect(surface, 144, 188, 8, 8, 0x0F);
  }
  if ((state.ui.active_mode_mask & 0x02U) != 0U) {
    draw_rect(surface, 144, 188, 8, 8, 0x0E);
  }
  if ((state.ui.active_mode_mask & 0x04U) != 0U) {
    draw_rect(surface, 144, 188, 8, 8, 0x0D);
  }
  if ((state.ui.active_mode_mask & 0x08U) != 0U) {
    draw_rect(surface, 144, 188, 8, 8, 0x0C);
  }
  if ((state.ui.inventory_mask & 0x01U) != 0U || state.player.boots_equipped ||
      state.progression.boots_acquired) {
    draw_rect(surface, 152, 188, 8, 8, 0x0E);
  }
  if ((state.ui.inventory_mask & 0x02U) != 0U ||
      state.player.lantern_equipped || state.progression.lantern_acquired) {
    draw_rect(surface, 160, 188, 8, 8, 0x0C);
  }
  if (((state.ui.inventory_mask & 0x04U) != 0U) ||
      state.progression.mode_inventory_mask != 0U ||
      state.player.corkscrew_equipped || state.player.wand_equipped ||
      state.progression.corkscrew_acquired || state.progression.wand_acquired) {
    draw_rect(surface, 160, 188, 8, 8, 0x0C);
  }
  hud_update_mode_icons(surface, state);
}

namespace {

void draw_dos_menu_frame(EgaPlanarSurface &surface) {
  // Authentic DOS Game Selection frame from ui_draw_menu_frame (1000:5f86):
  surface.clear(0x00U);

  // Header strings above border box in color 0x07
  blit_string(surface, 16, 0, "CAPTAIN COMIC II - FRACTURED REALITY", 0x07U);
  blit_string(surface, 40, 16, "  G A M E  S E L E C T I O N  ", 0x07U);

  // Double-line border box in light blue (0x09) from Y=24 to Y=192, X=0..312
  blit_char(surface, 0, 24, '"', 0x09U);
  for (std::int32_t col = 1; col <= 38; ++col) {
    blit_char(surface, col * 8, 24, '#', 0x09U);
  }
  blit_char(surface, 312, 24, '$', 0x09U);

  for (std::int32_t row_y = 32; row_y <= 184; row_y += 8) {
    blit_char(surface, 0, row_y, '%', 0x09U);
    blit_char(surface, 312, row_y, '&', 0x09U);
  }

  blit_char(surface, 0, 192, ':', 0x09U);
  for (std::int32_t col = 1; col <= 38; ++col) {
    blit_char(surface, col * 8, 192, ';', 0x09U);
  }
  blit_char(surface, 312, 192, '<', 0x09U);
}

std::size_t active_player_award_slot(const RuntimeState &state) {
  if (state.ui.active_player_slot > 0U && state.ui.active_player_slot <= 5U) {
    return static_cast<std::size_t>(state.ui.active_player_slot - 1U);
  }
  return 0U;
}

} // namespace

std::uint16_t compute_dos_medal_count(const RuntimeState &state) {
  // Exact 1000:63AE..6474 medal/award count calculation.
  // Reads the canonical persistent 250-record CS:0x0AF0 table in
  // state.world_items (falling back to default_world_collectibles() only when
  // world_items is completely zero-initialized so uninitialized structs never
  // falsely award 15 medals).
  std::uint16_t count = static_cast<std::uint16_t>(state.player.firepower);
  const bool all_zero_world =
      std::all_of(state.world_items.begin(), state.world_items.end(),
                  [](const CollectibleItem12 &rec) {
                    return rec.level == 0U && rec.room == 0U && rec.x == 0 &&
                           rec.y == 0 && rec.sprite_offset == 0U &&
                           rec.flags == 0U;
                  });
  const auto &items =
      all_zero_world ? default_world_collectibles() : state.world_items;

  auto is_rec_collected = [&](std::size_t rec_idx) -> bool {
    return (items[rec_idx].flags & 0x0F00U) == 0U;
  };

  constexpr std::array<std::size_t, 15> kMedalRecordIndices = {
      38U,  // 0x0CB8: Green Base Key
      91U,  // 0x0F34: Blue Mines Key
      100U, // 0x0FA0: Yellow Temple Key
      123U, // 0x10B4: Magic Crystal
      148U, // 0x11E0: Techno Crystal
      164U, // 0x12A0: Ice Crystal
      175U, // 0x1324: Nature Crystal
      214U, // 0x14F8: Time Crystal
      222U, // 0x1558: Dreams Crystal
      110U, // 0x1018: Corkscrew
      168U, // 0x12D0: Snow Boots / Ice Cleats
      161U, // 0x127C: Pinwheel
      93U,  // 0x0F4C: Green Skull Key
      191U, // 0x13E4: Yellow Time Machine Key
      207U, // 0x14A4: Teddy Bear
  };
  for (std::size_t rec_idx : kMedalRecordIndices) {
    if (is_rec_collected(rec_idx)) {
      ++count;
    }
  }
  if ((items[73U].flags & 0x0F00U) == 0U &&
      items[73U].sprite_offset == 0xB094U) {
    ++count; // 0x0E5C: Jumping Boots (transformed from 0xA142 -> 0xB094)
  }
  if (state.player.jetpack_equipped) {
    ++count; // DS:0x021E == 1: Jetpack
  }
  if (static_cast<std::int8_t>(state.story_script_progress) >= 4) {
    ++count; // DS:0x0220 >= 4 (signed jl at 1000:643C..6441)
  }
  if (state.player.pickaxe_equipped) {
    ++count; // DS:0x021D == 1: Pickaxe
  }
  return count;
}

void ui_render_quit_save_prompt(EgaPlanarSurface &surface,
                                const RuntimeState &state) {
  // Authentic DOS "DO YOU WISH SAVE YOUR PROGRESS?" screen (1000:6477..6544):
  draw_dos_menu_frame(surface);

  if (state.ui.quit_medal_delta > 0U) {
    blit_string(surface, 64, 40, "YOU HAVE EARNED ", 0x0EU);
    if (state.ui.quit_medal_delta == 1U) {
      blit_string(surface, 192, 40, "A MEDAL!!   ", 0x0EU);
    } else {
      const std::uint16_t shown =
          std::min<std::uint16_t>(state.ui.quit_medal_delta, 9U);
      blit_char(surface, 192, 40, static_cast<char>('0' + shown), 0x0EU);
      blit_string(surface, 200, 40, " MEDALS!   ", 0x0EU);
    }
  }

  blit_string(surface, 40, 56, "DO YOU WISH SAVE YOUR PROGRESS?", 0x07U);

  static constexpr std::array<const char *, 2> kSaveOptions = {
      "       SAVE GAME ",
      "      DO NOT SAVE",
  };
  const auto &menu_sprites = get_embedded_menu_sprites();
  const std::size_t selected = state.ui.save_option_index == 1U ? 1U : 0U;
  for (std::size_t i = 0; i < kSaveOptions.size(); ++i) {
    const std::int32_t row_y = static_cast<std::int32_t>(80U + i * 16U);
    const bool is_selected = (i == selected);
    blit_string(surface, 72, row_y, kSaveOptions[i],
                is_selected ? 0x0AU : 0x07U);
    if (is_selected) {
      if (menu_sprites.size() >= 3U) {
        gfx_blit_masked_sprite(surface, 56, row_y - 4, menu_sprites[2]);
      } else {
        blit_char(surface, 56, row_y, '+', 0x0FU);
      }
    }
  }
}

void ui_render_option_list(EgaPlanarSurface &surface,
                           const RuntimeState &state) {
  // Authentic DOS Game Selection / Player Save Slot screen
  // (ui_draw_menu_frame at 1000:5f86 & ui_render_option_list at 1000:606b):
  draw_dos_menu_frame(surface);

  // Column header inside box
  blit_string(surface, 64, 32, "PLAYER         AWARDS", 0x07U);

  const auto &menu_sprites = get_embedded_menu_sprites();

  for (std::size_t i = 0; i < state.ui.option_labels.size() && i < 8U; ++i) {
    const bool is_selected = (i == state.ui.selected_option_index);
    const std::uint8_t color = is_selected ? 0x0AU : 0x07U;
    const std::int32_t row_y = static_cast<std::int32_t>(44U + i * 16U);

    if (is_selected) {
      if (menu_sprites.size() >= 4U) {
        const std::size_t cursor_idx = state.ui.retire_player_mode ? 3U : 2U;
        gfx_blit_masked_sprite(surface, 44, row_y - 4,
                               menu_sprites[cursor_idx]);
      } else {
        blit_char(surface, 48, row_y, '+', 0x0FU);
      }
    }

    if (state.ui.editing_player_name && is_selected && i < 5U) {
      const std::string editing_text = state.ui.pending_player_name_input + "+";
      blit_string(surface, 64, row_y, editing_text.c_str(), 0x07U);
    } else {
      const std::string &label = state.ui.option_labels[i];
      if (!label.empty()) {
        blit_string(surface, 64, row_y, label.c_str(), color);
      }
    }

    // Render high score / award entries from ds_high_scores_buffer (FR.CFG
    // records[4..8] / player_awards[0..4]) only for populated player slots
    // 0..4 (DOS 1000:60bc..60cc: empty/unselectable slots do not draw awards
    // or medals).
    if (i < 5U && !state.dos_config.player_names[i].empty()) {
      const std::uint16_t awards = state.dos_config.player_awards[i] != 0U
                                       ? state.dos_config.player_awards[i]
                                       : state.dos_config.records[4U + i];
      char award_buf[8];
      std::snprintf(award_buf, sizeof(award_buf), "%02u",
                    static_cast<unsigned>(awards % 100U));
      blit_string(surface, 200, row_y, award_buf, 0x0EU);

      if (menu_sprites.size() >= 2U && awards > 0U) {
        std::uint16_t rem = std::min<std::uint16_t>(awards, 25U);
        std::int32_t medal_x = 224;
        while (rem >= 5U && medal_x <= 296) {
          gfx_blit_masked_sprite(surface, medal_x, row_y, menu_sprites[0]);
          medal_x += 8;
          rem = static_cast<std::uint16_t>(rem - 5U);
        }
        while (rem > 0U && medal_x <= 296) {
          gfx_blit_masked_sprite(surface, medal_x, row_y, menu_sprites[1]);
          medal_x += 8;
          --rem;
        }
      }
    }
  }
}

void ui_render_game_selection_panel(EgaPlanarSurface &surface,
                                    const RuntimeState &state) {
  if (state.ui.player_slot_menu_active) {
    ui_render_option_list(surface, state);
    if (state.ui.modal_active) {
      ui_render_modal_prompt(surface, state);
    }
    return;
  }

  if (state.bezel_frame.has_value() &&
      can_blit_opaque_image(surface, 0, 0, *state.bezel_frame)) {
    gfx_rle_blit_opaque_4plane(surface, 0, 0, *state.bezel_frame);
  }

  static constexpr std::array<const char *, 6> kWorldNames = {
      "NATURE", "MAGIC", "TIME", "ICE", "TECHNO", "DREAMS",
  };

  if (state.menu_panel.has_value() &&
      can_blit_opaque_image(surface, 8, 8, *state.menu_panel) &&
      state.menu_buttons.size() >= 2 &&
      can_make_masked_sprite_image(state.menu_buttons[0]) &&
      can_make_masked_sprite_image(state.menu_buttons[1])) {
    gfx_rle_blit_opaque_4plane(surface, 8, 8, *state.menu_panel);

    struct WorldButton {
      std::size_t x;
      std::size_t y;
      const char *name;
    };
    static constexpr std::array<WorldButton, 6> kWorldButtons = {{
        {24, 24, "NATURE"},
        {88, 24, "MAGIC"},
        {152, 24, "TIME"},
        {24, 112, "ICE"},
        {88, 112, "TECHNO"},
        {152, 112, "DREAMS"},
    }};

    const auto unselected_image =
        make_masked_sprite_image(state.menu_buttons[1]);
    const auto selected_image = make_masked_sprite_image(state.menu_buttons[0]);
    for (std::size_t i = 0; i < kWorldButtons.size(); ++i) {
      const bool is_selected = (i == state.ui.selected_option_index);
      const auto &btn_img = is_selected ? selected_image : unselected_image;
      if (kWorldButtons[i].x < surface.width_pixels() &&
          kWorldButtons[i].y < surface.height_rows()) {
        gfx_rle_blit_masked_or_4plane(surface, kWorldButtons[i].x,
                                      kWorldButtons[i].y, btn_img);
      }
    }
    if (state.ui.selected_option_index < kWorldButtons.size()) {
      blit_string(surface, 136, 90,
                  kWorldButtons[state.ui.selected_option_index].name, 0x0F);
    }
    if (state.ui.player_slot_menu_active) {
      ui_render_option_list(surface, state);
    }
    if (state.ui.modal_active) {
      ui_render_modal_prompt(surface, state);
    }
    hud_render_overlay(surface, state);
    return;
  }

  draw_rect(surface, 20, 20, 280, 140, 0x02);
  draw_rect(surface, 28, 32, 264, 12, 0x0F);
  if (state.ui.menu_state == MenuState::GameSelect) {
    draw_rect(surface, 80, 70, 160, 8, 0x0E);
  }
  blit_string(surface, 48, 34, "GAME SELECTION", 0x01);
  const std::size_t world_idx =
      state.ui.selected_option_index < kWorldNames.size()
          ? state.ui.selected_option_index
          : 0U;
  blit_string(surface, 136, 90, kWorldNames[world_idx], 0x0F);

  // Render high score / player slot summary lines below world label
  for (std::size_t slot = 0; slot < 5U; ++slot) {
    if (!state.dos_config.player_names[slot].empty()) {
      const std::int32_t y = static_cast<std::int32_t>(104U + slot * 10U);
      blit_string(surface, 48, y, state.dos_config.player_names[slot].c_str(),
                  0x07);
      const std::uint16_t awards = state.dos_config.player_awards[slot] != 0U
                                       ? state.dos_config.player_awards[slot]
                                       : state.dos_config.records[4U + slot];
      char award_buf[8];
      std::snprintf(award_buf, sizeof(award_buf), "%02u",
                    static_cast<unsigned>(awards % 100U));
      blit_string(surface, 200, y, award_buf, 0x0E);
    }
  }

  if (state.ui.player_slot_menu_active) {
    ui_render_option_list(surface, state);
  }
  if (state.ui.modal_active) {
    ui_render_modal_prompt(surface, state);
  }
}

void step_teleporter_panel(RuntimeState &state) {
  // DOS 1000:66E3..6779 -> 1000:2323..2340: Stage 5 R3 6-zone teleporter panel
  // (2x3 grid navigation, Jump/Fire/Enter/ESC exits to pedestal (0x288, 0x70)).
  if (!state.ui.teleporter_panel_active) {
    return;
  }

  std::uint16_t world =
      std::min<std::uint16_t>(state.selected_teleporter_world, 5U);
  bool move_up = false;
  bool move_down = false;
  bool move_left = false;
  bool move_right = false;
  bool confirm = false;

  if (state.input.sdl_keyboard_active) {
    const std::uint8_t sc = state.input.last_dos_scancode;
    if (sc != 0U) {
      if (sc == state.key_bindings.up) {
        move_up = true;
      } else if (sc == state.key_bindings.down) {
        move_down = true;
      } else if (sc == state.key_bindings.left) {
        move_left = true;
      } else if (sc == state.key_bindings.right) {
        move_right = true;
      } else if (sc == state.key_bindings.jump ||
                 sc == state.key_bindings.fire || sc == 0x1CU || sc == 0x01U) {
        confirm = true;
      }
      state.input.last_dos_scancode = 0U;
    }
  } else {
    if (state.input.up_pressed) {
      move_up = true;
      state.input.up_pressed = false;
    } else if (state.input.down_pressed) {
      move_down = true;
      state.input.down_pressed = false;
    } else if (state.input.left_pressed) {
      move_left = true;
      state.input.left_pressed = false;
    } else if (state.input.right_pressed) {
      move_right = true;
      state.input.right_pressed = false;
    } else if (state.input.jump_pressed || state.input.fire_pressed ||
               state.input.pause_pressed ||
               state.input.last_dos_scancode == 0x1CU ||
               state.input.last_dos_scancode == 0x01U) {
      confirm = true;
      state.input.jump_pressed = false;
      state.input.fire_pressed = false;
      state.input.pause_pressed = false;
      state.input.last_dos_scancode = 0U;
    }
  }

  if (move_up && world > 2U) {
    world = static_cast<std::uint16_t>(world - 3U);
  } else if (move_down && world < 3U) {
    world = static_cast<std::uint16_t>(world + 3U);
  } else if (move_left && world != 0U && world != 3U) {
    world = static_cast<std::uint16_t>(world - 1U);
  } else if (move_right && world != 2U && world != 5U) {
    world = static_cast<std::uint16_t>(world + 1U);
  }
  state.selected_teleporter_world = world;

  if (confirm) {
    state.ui.teleporter_panel_active = false;
    // DOS 1000:2332..233E: place Comic on Stage 5 Room 3 pedestal.
    state.player.x = 0x288;
    state.player.y = 0x70;
    state.player.x_vel = 0;
    state.player.y_vel = 0;
    state.player.is_airborne = false;
    state.player.is_physics_active = false;
    state.player.is_swimming = false;
    state.player.is_hover_active = false;
    state.player.wand_action_active = false;
    state.player.pickaxe_action_active = false;
    state.player.action_lock_ticks = 0U;
    state.player.door_cooldown = 5U;
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Idle);
    state.player.shield_fill_countdown = 12U;
    if (state.player.fuel < 25U) {
      state.player.fuel = 25U;
    }
    const std::int32_t vp_w =
        state.bezel_frame.has_value()
            ? kPlayfieldWidth
            : static_cast<std::int32_t>(EgaPlanarSurface::kDefaultWidthPixels);
    const std::int32_t vp_h =
        state.bezel_frame.has_value()
            ? kPlayfieldHeight
            : static_cast<std::int32_t>(EgaPlanarSurface::kDefaultHeightRows);
    camera_update_x_follow_comic_clamped(
        state, vp_w, std::max<std::int32_t>(0, state.room_grid.tile_w * 16),
        kCameraCenterOffsetX);
    camera_update_y_follow_comic_clamped(
        state, vp_h, std::max<std::int32_t>(0, state.room_grid.tile_h * 16),
        kCameraCenterOffsetY);
  }
}

void render_teleporter_panel(EgaPlanarSurface &surface, RuntimeState &state) {
  // DOS 1000:677A..6805: Stage 5 R3 6-zone teleporter panel renderer.
  state.palette.loaded = true;
  state.palette.entries = make_default_ega_palette();
  apply_teleporter_panel_palette_script(state.palette.entries,
                                        state.palette.cycle_ticks);

  if (state.bezel_frame.has_value() &&
      can_blit_opaque_image(surface, 0, 0, *state.bezel_frame)) {
    gfx_rle_blit_opaque_4plane(surface, 0, 0, *state.bezel_frame);
  }

  static constexpr std::array<const char *, 6> kWorldNames = {
      "NATURE", "MAGIC", "TIME", "ICE", "TECHNO", "DREAMS",
  };
  struct WorldButtonPos {
    std::size_t x;
    std::size_t y;
  };
  // DS:0x9E90 button coordinates
  static constexpr std::array<WorldButtonPos, 6> kWorldButtons = {{
      {24, 24},
      {88, 24},
      {152, 24},
      {24, 112},
      {88, 112},
      {152, 112},
  }};

  const std::size_t world_idx = std::min<std::size_t>(
      static_cast<std::size_t>(state.selected_teleporter_world), 5U);

  if (state.menu_panel.has_value() &&
      can_blit_opaque_image(surface, 8, 8, *state.menu_panel)) {
    gfx_rle_blit_opaque_4plane(surface, 8, 8, *state.menu_panel);
  } else {
    draw_rect(surface, 8, 8, kPlayfieldWidth, kPlayfieldHeight, 0x08U);
  }

  if (state.menu_buttons.size() >= 2U &&
      can_make_masked_sprite_image(state.menu_buttons[0]) &&
      can_make_masked_sprite_image(state.menu_buttons[1])) {
    const auto selected_img = make_masked_sprite_image(state.menu_buttons[0]);
    const auto unselected_img = make_masked_sprite_image(state.menu_buttons[1]);
    for (std::size_t i = 0; i < kWorldButtons.size(); ++i) {
      const auto &btn = (i == world_idx) ? selected_img : unselected_img;
      if (kWorldButtons[i].x < surface.width_pixels() &&
          kWorldButtons[i].y < surface.height_rows()) {
        gfx_rle_blit_masked_or_4plane(surface, kWorldButtons[i].x,
                                      kWorldButtons[i].y, btn);
      }
    }
  }

  // Clear text box at (0x88, 0x5A) = (136, 90), 48x8 (0x30 x 0x08) to black,
  // then draw world name in color 0x09 (1000:6798..67DC).
  draw_rect(surface, 136, 90, 48, 8, 0x00U);
  blit_string(surface, 136, 90, kWorldNames[world_idx], 0x09U);

  // Blit selected 32x16 realm icon at (0x60, 0x4C) = (96, 76)
  // (1000:67DE..67FA).
  const auto &icons = get_embedded_teleporter_realm_icons();
  if (world_idx < icons.size() &&
      can_blit_opaque_image(surface, 96, 76, icons[world_idx])) {
    gfx_rle_blit_opaque_4plane(surface, 96, 76, icons[world_idx]);
  }

  hud_render_overlay(surface, state);
}

// cppcheck-suppress unusedFunction ; reserved for Phase 10
bool ui_show_modal_prompt_wait_key(RuntimeState &state,
                                   const std::string &prompt,
                                   std::uint8_t awaited_key) {
  state.ui.modal_prompt = prompt;
  state.ui.awaited_key = awaited_key;
  state.ui.modal_active = true;
  queue_audio_event(state, AudioEvent::ModalPrompt);
  return true;
}

void ui_option_list_input_loop(RuntimeState &state, const InputState &input) {
  if (state.ui.menu_state != MenuState::Pause &&
      state.ui.menu_state != MenuState::Options &&
      state.ui.menu_state != MenuState::GameSelect) {
    return;
  }

  if (input.pause_pressed) {
    state.ui.menu_state = MenuState::Pause;
    return;
  }

  if (input.left_pressed) {
    if (state.ui.player_slot_menu_active) {
      ui_select_prev_valid_option(state);
    } else {
      ui_select_next_valid_option(state);
    }
  } else if (input.right_pressed || input.down_pressed) {
    ui_select_next_valid_option(state);
  }
}

void ui_edit_selected_option_text(RuntimeState &state,
                                  const std::string &text) {
  std::string sanitized;
  sanitized.reserve(15U);
  for (char ch : text) {
    if (sanitized.size() >= 15U) {
      break;
    }
    const unsigned char uch = static_cast<unsigned char>(ch);
    const char upper = static_cast<char>(std::toupper(uch));
    if (upper == ' ' || (upper >= '0' && upper <= 'Z')) {
      sanitized.push_back(upper);
    }
  }
  if (state.ui.selected_option_index < state.ui.option_labels.size()) {
    state.ui.option_labels[state.ui.selected_option_index] = sanitized;
  }
  if (state.ui.selected_option_index < state.dos_config.player_names.size()) {
    state.dos_config.player_names[state.ui.selected_option_index] = sanitized;
  }
}

bool ui_is_option_selectable(const RuntimeState &state,
                             std::size_t option_index) {
  const std::size_t count =
      !state.ui.option_labels.empty()
          ? state.ui.option_labels.size()
          : (state.ui.menu_state == MenuState::GameSelect ? 6U : 0U);
  if (option_index >= count) {
    return false;
  }
  if (!state.ui.player_slot_menu_active) {
    if (!state.ui.option_labels.empty()) {
      return !state.ui.option_labels[option_index].empty();
    }
    return true;
  }

  // Authentic DOS ui_is_option_selectable (1000:6030):
  // Rows 0..4: selectable only if player slot is non-empty
  // Row 5: blank separator (never selectable)
  // Row 6: "ENTER A NEW PLAYER" selectable when !retire_player_mode &&
  //        player_count < 5
  // Row 7: "RETIRE A PLAYER" selectable when !retire_player_mode &&
  //        player_count > 0; in retire_player_mode ("HIT (ESC) TO ABORT"),
  //        selectable to abort.
  if (option_index < 5U) {
    return !state.dos_config.player_names[option_index].empty();
  }
  if (option_index == 5U) {
    return false;
  }
  if (option_index == 6U) {
    if (state.ui.retire_player_mode) {
      return false;
    }
    return state.dos_config.player_count < 5U;
  }
  if (option_index == 7U) {
    if (state.ui.retire_player_mode) {
      return true;
    }
    return state.dos_config.player_count > 0U;
  }
  return false;
}

void ui_select_next_valid_option(RuntimeState &state) {
  const std::size_t count =
      !state.ui.option_labels.empty()
          ? state.ui.option_labels.size()
          : (state.ui.menu_state == MenuState::GameSelect ? 6U : 0U);
  if (count == 0U) {
    return;
  }

  for (std::size_t step = 1U; step <= count; ++step) {
    const std::size_t candidate =
        (state.ui.selected_option_index + step) % count;
    if (ui_is_option_selectable(state, candidate)) {
      state.ui.selected_option_index = candidate;
      return;
    }
  }
}

bool ui_select_prev_valid_option(RuntimeState &state) {
  const std::size_t count =
      !state.ui.option_labels.empty()
          ? state.ui.option_labels.size()
          : (state.ui.menu_state == MenuState::GameSelect ? 6U : 0U);
  if (count == 0U) {
    return false;
  }

  for (std::size_t step = 1U; step <= count; ++step) {
    const std::size_t candidate =
        (state.ui.selected_option_index + count - step) % count;
    if (ui_is_option_selectable(state, candidate)) {
      state.ui.selected_option_index = candidate;
      return true;
    }
  }
  return false;
}

void ui_init_player_slot_menu(RuntimeState &state) {
  state.ui.player_slot_menu_active = true;
  state.ui.menu_state = MenuState::Options;

  const auto active_count = static_cast<std::uint16_t>(
      std::count_if(state.dos_config.player_names.begin(),
                    state.dos_config.player_names.end(),
                    [](const std::string &name) { return !name.empty(); }));
  state.dos_config.player_count = active_count;

  state.ui.option_labels.assign(8U, "");
  for (std::size_t i = 0; i < 5U; ++i) {
    state.ui.option_labels[i] = state.dos_config.player_names[i];
  }
  state.ui.option_labels[5] = "";
  if (state.ui.editing_player_name) {
    state.ui.option_labels[6] = "ENTER YOUR NAME.";
    state.ui.option_labels[7] = "HIT (ESC) TO ABORT";
  } else if (state.ui.retire_player_mode) {
    state.ui.option_labels[6] = "ERASE WHICH PLAYER?";
    state.ui.option_labels[7] = "HIT (ESC) TO ABORT";
  } else {
    state.ui.option_labels[6] = "ENTER A NEW PLAYER";
    state.ui.option_labels[7] = "RETIRE A PLAYER";
  }

  for (std::size_t i = 0; i < state.ui.option_labels.size(); ++i) {
    if (ui_is_option_selectable(state, i)) {
      state.ui.selected_option_index = i;
      break;
    }
  }
}

bool ui_enter_new_player(RuntimeState &state, const std::string &player_name) {
  std::size_t target_slot = 5U;
  for (std::size_t i = 0; i < 5U; ++i) {
    if (state.dos_config.player_names[i].empty()) {
      target_slot = i;
      break;
    }
  }
  if (target_slot >= 5U) {
    return false;
  }

  state.ui.selected_option_index = target_slot;
  ui_edit_selected_option_text(state, player_name);
  if (state.dos_config.player_names[target_slot].empty()) {
    return false;
  }

  state.dos_config.player_awards[target_slot] = 0U;
  state.dos_config.records[4U + target_slot] = 0U;
  state.ui.active_player_slot = static_cast<std::uint8_t>(target_slot + 1U);
  state.ui.retire_player_mode = false;
  state.ui.editing_player_name = false;
  ui_init_player_slot_menu(state);
  state.ui.selected_option_index = target_slot;

  // Initialize new player starting position to the authentic Level 0 Room 0
  // spawn (0x0238, 0x0050) when still at the default bootstrap coordinates.
  if (state.current_level == 0U && state.current_room == 0U &&
      state.player.x == 64 && state.player.y == 96) {
    state.player.x = 568; // 0x0238 (Level 0 Room 0 spawn X)
    state.player.y = 80;  // 0x0050 (Level 0 Room 0 spawn Y)
    state.room_entrance_x = 568;
    state.room_entrance_y = 80;
    state.player.facing_right = true;
  }

  reset_world_collectibles(state);
  state.savegame_mapped_objects_raw.clear();
  state.savegame_tail_bytes.clear();
  savegame_write_snapshot(state, state.saved_snapshot_bytes);
  if (!state.ui.persistence_dir.empty()) {
    std::filesystem::create_directories(state.ui.persistence_dir);
    cfg_save_options_file(state, state.ui.persistence_dir / "FR.CFG");
    savegame_write_slot_file(state, state.ui.persistence_dir,
                             state.ui.active_player_slot);
    if (!std::filesystem::exists(state.ui.persistence_dir / "GAME.000")) {
      savegame_write_slot_file(state, state.ui.persistence_dir, 0U);
    }
  }
  return true;
}

bool ui_retire_player(RuntimeState &state, std::size_t slot_index) {
  if (slot_index >= 5U || state.dos_config.player_names[slot_index].empty()) {
    return false;
  }

  state.dos_config.player_names[slot_index].clear();
  state.dos_config.player_awards[slot_index] = 0U;
  state.dos_config.records[4U + slot_index] = 0U;
  state.ui.retire_player_mode = false;
  ui_init_player_slot_menu(state);

  if (!state.ui.persistence_dir.empty()) {
    std::filesystem::create_directories(state.ui.persistence_dir);
    cfg_save_options_file(state, state.ui.persistence_dir / "FR.CFG");
  }
  return true;
}

std::uint16_t world_selection_to_level(std::size_t world_index) {
  // Authentic 6-world target level table from DS:0x0990 in comic2_data.asm
  // (game_switch_room at 1000:2253):
  // 0: NATURE (10), 1: MAGIC (6), 2: TIME (11), 3: ICE (9), 4: TECHNO (8),
  // 5: DREAMS (13)
  static constexpr std::array<std::uint16_t, 6> kWorldLevels = {
      10U, 6U, 11U, 9U, 8U, 13U,
  };
  return kWorldLevels[world_index % kWorldLevels.size()];
}

bool ui_select_world_or_save_slot(RuntimeState &state, std::size_t slot_index) {
  const std::size_t clamped = slot_index % 6U;
  state.ui.selected_option_index = clamped;
  state.ui.active_player_slot = static_cast<std::uint8_t>(clamped);

  bool loaded_snapshot = false;
  if (!state.ui.persistence_dir.empty()) {
    cfg_load_options_file(state, state.ui.persistence_dir / "FR.CFG");
    keys_load_file(state.key_bindings, state.ui.persistence_dir / "KEYS.DEF");
    if (savegame_read_slot_file(state, state.ui.persistence_dir, clamped)) {
      loaded_snapshot = true;
    }
  }

  if (!loaded_snapshot && !state.assets_root.empty() && clamped > 0U) {
    state.current_level = world_selection_to_level(clamped);
    state.current_room = 0U;
    load_room_tilemap_from_asset_root(state, state.assets_root,
                                      state.current_level, state.current_room);
  }
  return loaded_snapshot;
}

void ui_begin_key_rebinding(RuntimeState &state) {
  state.ui.key_rebinding_active = true;
  state.ui.key_rebinding_step = 0U;
  state.ui.pending_key_bindings = DosKeyBindings{0, 0, 0, 0, 0, 0};
  state.ui.modal_active = true;
  state.ui.modal_prompt = "DEFINE KEYS\nMOVE LEFT  : ";
}

bool ui_submit_key_rebinding_scancode(RuntimeState &state,
                                      std::uint8_t dos_scancode) {
  if (!state.ui.key_rebinding_active) {
    return false;
  }
  if (dos_scancode == 0x01U) {
    // ESC aborts key rebinding
    state.ui.key_rebinding_active = false;
    state.ui.key_rebinding_step = 0U;
    state.ui.modal_active = false;
    state.ui.modal_prompt.clear();
    return false;
  }
  if (!is_valid_unique_dos_key_binding(dos_scancode,
                                       state.ui.pending_key_bindings,
                                       state.ui.key_rebinding_step)) {
    return false;
  }

  switch (state.ui.key_rebinding_step) {
  case 0U:
    state.ui.pending_key_bindings.left = dos_scancode;
    break;
  case 1U:
    state.ui.pending_key_bindings.right = dos_scancode;
    break;
  case 2U:
    state.ui.pending_key_bindings.up = dos_scancode;
    break;
  case 3U:
    state.ui.pending_key_bindings.down = dos_scancode;
    break;
  case 4U:
    state.ui.pending_key_bindings.jump = dos_scancode;
    break;
  case 5U:
    state.ui.pending_key_bindings.fire = dos_scancode;
    break;
  default:
    return false;
  }

  ++state.ui.key_rebinding_step;

  static constexpr std::array<const char *, 6> kActionPrompts = {
      "MOVE LEFT  : ", "MOVE RIGHT : ", "MOVE UP    : ",
      "MOVE DOWN  : ", "JUMP       : ", "TRIGGER    : ",
  };
  const std::array<std::uint8_t, 6> bound_codes = {
      state.ui.pending_key_bindings.left, state.ui.pending_key_bindings.right,
      state.ui.pending_key_bindings.up,   state.ui.pending_key_bindings.down,
      state.ui.pending_key_bindings.jump, state.ui.pending_key_bindings.fire,
  };

  std::string prompt = "DEFINE KEYS";
  const std::size_t visible_steps =
      std::min<std::size_t>(state.ui.key_rebinding_step + 1U, 6U);
  for (std::size_t i = 0; i < visible_steps; ++i) {
    prompt += "\n";
    prompt += kActionPrompts[i];
    if (i < state.ui.key_rebinding_step) {
      prompt += std::string(dos_scancode_name(bound_codes[i]));
    }
  }

  if (state.ui.key_rebinding_step >= 6U) {
    state.key_bindings = state.ui.pending_key_bindings;
    state.ui.key_rebinding_active = false;
    state.ui.modal_prompt = prompt + "\nSETUP SAVED";
    if (!state.ui.persistence_dir.empty()) {
      std::filesystem::create_directories(state.ui.persistence_dir);
      keys_save_file(state.key_bindings, state.ui.persistence_dir / "KEYS.DEF");
      cfg_save_options_file(state, state.ui.persistence_dir / "FR.CFG");
    }
    return true;
  }

  state.ui.modal_prompt = prompt;
  return true;
}

bool render_title_screen(EgaPlanarSurface &surface, const RuntimeState &state) {
  if (state.title_screen.has_value() &&
      can_blit_opaque_image(surface, 0, 0, *state.title_screen)) {
    const auto &starfield = state.starfield_screen.has_value()
                                ? *state.starfield_screen
                                : get_embedded_starfield_screen();
    if (can_blit_opaque_image(surface, 0, 0, starfield)) {
      gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
      gfx_rle_blit_masked_or_4plane(surface, 0, 0, *state.title_screen);
    } else {
      gfx_rle_blit_opaque_4plane(surface, 0, 0, *state.title_screen);
    }
    return true;
  }

  draw_rect(surface, 0, 0, 320, 200, 0x01);
  draw_rect(surface, 40, 40, 240, 120, 0x09);
  blit_string(surface, 64, 80, "CAPTAIN COMIC II", 0x0F);
  blit_string(surface, 80, 100, "FRACTURED REALITY", 0x0E);
  return false;
}

namespace {

void render_horizontal_split_wipe(EgaPlanarSurface &surface,
                                  const Ega4PlaneImage &img_from,
                                  const Ega4PlaneImage &img_to,
                                  std::size_t step_bytes) {
  // Implements ui_draw_title_stars (1000:74e1):
  // Rows 0..15 and 176..199 come from img_from; rows 16..175 pan horizontally
  // so the left `step_bytes` columns come from the right side of img_to and
  // the remaining `40 - step_bytes` columns come from the left side of
  // img_from.
  if (!can_blit_opaque_image(surface, 0, 0, img_from) ||
      !can_blit_opaque_image(surface, 0, 0, img_to)) {
    return;
  }
  gfx_rle_blit_opaque_4plane(surface, 0, 0, img_from);
  const std::size_t k = std::clamp<std::size_t>(step_bytes, 0U, 40U);
  for (std::size_t plane = 0; plane < 4U; ++plane) {
    auto dst = surface.plane(plane);
    const auto &src_from = img_from.planes[plane];
    const auto &src_to = img_to.planes[plane];
    for (std::size_t y = 16U; y < 176U; ++y) {
      const std::size_t row_off = y * 40U;
      for (std::size_t xb = 0; xb < k; ++xb) {
        dst[row_off + xb] = src_to[row_off + (40U - k) + xb];
      }
      for (std::size_t xb = k; xb < 40U; ++xb) {
        dst[row_off + xb] = src_from[row_off + (xb - k)];
      }
    }
  }
}

} // namespace

bool render_startup_demo_and_backstory(EgaPlanarSurface &surface,
                                       RuntimeState &state) {
  const auto &starfield = state.starfield_screen.has_value()
                              ? *state.starfield_screen
                              : get_embedded_starfield_screen();
  const auto &credits = state.credits_overlay.has_value()
                            ? *state.credits_overlay
                            : get_embedded_credits_overlay();
  const auto &walk_sprites = !state.demo_walk_sprites.empty()
                                 ? state.demo_walk_sprites
                                 : get_embedded_comic_walk_sprites();

  const bool has_demo_assets = state.intro_screens.size() >= 4U &&
                               state.demo_ship_sprites.size() >= 8U &&
                               state.demo_flash_sprites.size() >= 2U &&
                               state.demo_overlay_images.size() >= 4U &&
                               state.demo_beam_sprites.size() >= 6U &&
                               walk_sprites.size() >= 6U;

  const std::uint16_t tick = state.ui.startup_demo_tick;
  if (state.ui.startup_demo_tick < 60000U) {
    ++state.ui.startup_demo_tick;
  }

  // If demo assets aren't loaded (e.g. minimal unit test state), jump directly
  // to the Title + Backstory composition (or fallback).
  if (!has_demo_assets) {
    if (!state.ui.title_music_started) {
      state.ui.title_music_started = true;
      queue_audio_event(state, AudioEvent::StartupChime);
    }
    load_ega_palette_table(state, make_ega_palette_ds_0024());
    if (state.intro_screens.size() >= 4U &&
        can_blit_opaque_image(surface, 0, 0, starfield) &&
        can_blit_opaque_image(surface, 0, 0, state.intro_screens[3])) {
      gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
      gfx_rle_blit_masked_or_4plane(surface, 0, 0, state.intro_screens[3]);
      return true;
    }
    return render_title_screen(surface, state);
  }

  // Phase 0 (ticks 0..24, 25 ticks): Initial credits splash (1000:00EE..0131)
  if (tick < 25U) {
    load_ega_palette_table(state, make_ega_palette_ds_0013());
    gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
    gfx_rle_blit_masked_or_4plane(surface, 0, 0, credits);
    return true;
  }

  // Phase 1 (ticks 25..119, 95 ticks): Spaceship landing on Planet Ogron
  // (ui_story_screen at 1000:7164..71FB)
  if (tick < 120U) {
    const std::uint16_t p1 = static_cast<std::uint16_t>(tick - 25U);
    load_ega_palette_table(state, make_ega_palette_ds_abc0());
    gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
    if (p1 >= 18U) {
      // Planet horizon graphic FRDEMO.0[7] (0x1722) at (72, 96)
      gfx_blit_masked_sprite(surface, 72, 96, state.demo_ship_sprites[7]);
    }
    if (p1 >= 63U) {
      // 32 steps of spaceship descent from (256, 0) across FRDEMO.0[6..1]
      const std::uint16_t step = static_cast<std::uint16_t>(p1 - 63U);
      std::int32_t sx = 256;
      std::int32_t sy = 0;
      std::size_t sprite_idx = 6U;
      for (std::uint16_t s = 0; s <= step && s < 32U; ++s) {
        if (s < 6U) {
          sx -= 4;
          sy += 3;
          sprite_idx = 6U;
        } else if (s < 12U) {
          sx -= 4;
          sy += 3;
          sprite_idx = 5U;
        } else if (s < 17U) {
          sx -= 8;
          sy += 6;
          sprite_idx = 4U;
        } else if (s < 22U) {
          sx -= 8;
          sy += 6;
          sprite_idx = 3U;
        } else if (s < 27U) {
          sx -= 12;
          sy += 8;
          sprite_idx = 2U;
        } else {
          sx -= 12;
          sy += 8;
          sprite_idx = 1U;
        }
      }
      gfx_blit_masked_sprite(surface, sx, sy,
                             state.demo_ship_sprites[sprite_idx]);
    }
    return true;
  }

  // Phase 2 (ticks 120..431, 312 ticks): Planet Ogron surface
  // (ui_title_screen at 1000:7298..74DF)
  if (tick < 432U) {
    const std::uint16_t p2 = static_cast<std::uint16_t>(tick - 120U);
    const auto &frpak003 = state.intro_screens[0];
    const auto &frpak004 = state.intro_screens[1];

    if (p2 < 50U) {
      load_ega_palette_table(state, make_ega_palette_ds_abd1(p2, false));
      gfx_rle_blit_opaque_4plane(surface, 0, 0, frpak003);
      return true;
    }
    if (p2 < 90U) {
      const std::size_t wipe_step = static_cast<std::size_t>(p2 - 50U + 1U);
      load_ega_palette_table(state, make_ega_palette_ds_abd1(p2, false));
      render_horizontal_split_wipe(surface, frpak003, frpak004, wipe_step);
      return true;
    }

    // Post-wipe sequence on FRPAK.004 with cs:0x7120 palette cycling
    const std::uint16_t act = static_cast<std::uint16_t>(p2 - 90U);
    load_ega_palette_table(state, make_ega_palette_ds_abd1(act, true));
    gfx_rle_blit_opaque_4plane(surface, 0, 0, frpak004);

    auto draw_walk = [&](bool facing_right, std::int32_t x,
                         std::uint16_t step_idx) {
      const std::size_t base = facing_right ? 0U : 3U;
      const std::size_t frame = base + (step_idx % 3U);
      gfx_blit_masked_sprite(surface, x, 129, walk_sprites[frame]);
    };
    auto draw_flash = [&](std::int32_t x, std::uint16_t flash_tick,
                          int overlay_idx) {
      if (overlay_idx >= 0 && static_cast<std::size_t>(overlay_idx) <
                                  state.demo_overlay_images.size()) {
        gfx_rle_blit_opaque_4plane(
            surface, 192, 80,
            state.demo_overlay_images[static_cast<std::size_t>(overlay_idx)]);
      }
      if (flash_tick == 1U) {
        queue_audio_event(state, AudioEvent::IntroFlashB);
      }
      const std::size_t f_idx = (flash_tick % 2U == 0U) ? 0U : 1U;
      gfx_blit_masked_sprite(surface, x, 129, state.demo_flash_sprites[f_idx]);
    };

    if (act < 16U) {
      // Walk right 16 steps from x=0 to x=120 (ends at x=128)
      draw_walk(true, static_cast<std::int32_t>(act * 8U), act);
    } else if (act < 26U) {
      // Flash 1 at x=128
      draw_flash(128, static_cast<std::uint16_t>(act - 16U), -1);
    } else if (act < 36U) {
      // Walk left 10 steps from x=128 to x=56 (ends at x=48)
      const std::uint16_t s = static_cast<std::uint16_t>(act - 26U);
      draw_walk(false, 128 - static_cast<std::int32_t>(s * 8U), s);
    } else if (act < 46U) {
      // Flash 2 at x=48
      draw_flash(48, static_cast<std::uint16_t>(act - 36U), -1);
    } else if (act < 48U) {
      // Walk right 2 steps from x=48 to x=56 (ends at x=64)
      const std::uint16_t s = static_cast<std::uint16_t>(act - 46U);
      draw_walk(true, 48 + static_cast<std::int32_t>(s * 8U), s);
    } else if (act < 58U) {
      // Flash 3 at x=64, followed by IntroFlashA (DS:0xAC3A) on completion
      const std::uint16_t ft = static_cast<std::uint16_t>(act - 48U);
      draw_flash(64, ft, -1);
      if (ft == 9U) {
        queue_audio_event(state, AudioEvent::IntroFlash);
      }
    } else if (act < 76U) {
      // Walk right 18 steps from x=64 to x=200 (ends at x=208) with overlay 0
      const std::uint16_t s = static_cast<std::uint16_t>(act - 58U);
      gfx_rle_blit_opaque_4plane(surface, 192, 80,
                                 state.demo_overlay_images[0]);
      draw_walk(true, 64 + static_cast<std::int32_t>(s * 8U), s);
    } else if (act < 86U) {
      // Flash 4a at x=208 with overlay 0 (0x028C)
      draw_flash(208, static_cast<std::uint16_t>(act - 76U), 0);
    } else if (act < 96U) {
      // Flash 4b at x=208 with overlay 1 (0x0710)
      const std::uint16_t ft = static_cast<std::uint16_t>(act - 86U);
      draw_flash(208, ft, 1);
      if (ft == 9U) {
        queue_audio_event(state, AudioEvent::IntroOverlay);
      }
    } else if (act < 126U) {
      // Hold 30 ticks with overlay 1 (0x0710) and Comic standing at (208, 129)
      gfx_rle_blit_opaque_4plane(surface, 192, 80,
                                 state.demo_overlay_images[1]);
      gfx_blit_masked_sprite(surface, 208, 129, state.demo_flash_sprites[1]);
    } else if (act < 136U) {
      // Flash 4c at x=208 with overlay 1 (0x0710)
      draw_flash(208, static_cast<std::uint16_t>(act - 126U), 1);
    } else if (act < 146U) {
      // Flash 4d at x=208 with overlay 2 (0x0B94)
      const std::uint16_t ft = static_cast<std::uint16_t>(act - 136U);
      draw_flash(208, ft, 2);
      if (ft == 9U) {
        queue_audio_event(state, AudioEvent::IntroOverlay);
      }
    } else if (act < 176U) {
      // Hold 30 ticks with overlay 2 (0x0B94)
      gfx_rle_blit_opaque_4plane(surface, 192, 80,
                                 state.demo_overlay_images[2]);
      gfx_blit_masked_sprite(surface, 208, 129, state.demo_flash_sprites[1]);
    } else if (act < 186U) {
      // Flash 4e at x=208 with overlay 2 (0x0B94), then IntroFlashA (DS:0xAC3A)
      const std::uint16_t ft = static_cast<std::uint16_t>(act - 176U);
      draw_flash(208, ft, 2);
      if (ft == 9U) {
        queue_audio_event(state, AudioEvent::IntroFlash);
      }
    } else {
      // Walk left 26 steps from x=208 to x=8 with overlay 3 (0x1018)
      const std::uint16_t s = static_cast<std::uint16_t>(act - 186U);
      gfx_rle_blit_opaque_4plane(surface, 192, 80,
                                 state.demo_overlay_images[3]);
      draw_walk(false, 208 - static_cast<std::int32_t>(s * 8U), s);
    }
    return true;
  }

  // Phase 3 (ticks 432..443, 12 ticks): Comic beaming up through space
  // (1000:7660..76D5)
  if (tick < 444U) {
    const std::uint16_t p3 = static_cast<std::uint16_t>(tick - 432U);
    load_ega_palette_table(state, make_ega_palette_ds_abc0());
    gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
    const std::size_t beam_idx =
        std::min<std::size_t>(p3 / 2U, state.demo_beam_sprites.size() - 1U);
    const std::int32_t by = 180 - static_cast<std::int32_t>(p3 * 10U);
    gfx_blit_masked_sprite(surface, 132, by, state.demo_beam_sprites[beam_idx]);
    return true;
  }

  // Phase 4a (ticks 444..483, 40 ticks): Title Logo Screen (FRPAK.005 over
  // SEG_PALETTE:0x1CD0 with green palette DS:0xABE2 and TitleAndIntroTheme
  // DS:0x00DB, matching 1000:76D6..770B)
  if (!state.ui.title_music_started) {
    state.ui.title_music_started = true;
    queue_audio_event(state, AudioEvent::StartupChime);
  }
  if (tick < 484U) {
    load_ega_palette_table(state, make_ega_palette_ds_abe2());
    gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
    gfx_rle_blit_masked_or_4plane(surface, 0, 0, state.intro_screens[2]);
    return true;
  }

  // Phase 4b (ticks >= 484, holds until keypress): Title Banner + Backstory
  // Screen (FRPAK.006 over SEG_PALETTE:0x1CD0 with gold/yellow/red palette
  // DS:0x0024 and TitleAndIntroTheme DS:0x00DB, matching 1000:770C..773E)
  load_ega_palette_table(state, make_ega_palette_ds_0024());
  gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
  gfx_rle_blit_masked_or_4plane(surface, 0, 0, state.intro_screens[3]);
  return true;
}

bool render_title_config_options_screen(EgaPlanarSurface &surface,
                                        RuntimeState &state) {
  if (state.ui.key_rebinding_active) {
    load_ega_palette_table(state, make_default_ega_palette());
    surface.clear(0x00);
    blit_string(surface, 112, 40, "DEFINE KEYS", 0x07);
    static constexpr std::array<const char *, 6> kActionPrompts = {
        "MOVE LEFT  : ", "MOVE RIGHT : ", "MOVE UP    : ",
        "MOVE DOWN  : ", "JUMP       : ", "TRIGGER    : ",
    };
    const std::array<std::uint8_t, 6> bound_codes = {
        state.ui.pending_key_bindings.left, state.ui.pending_key_bindings.right,
        state.ui.pending_key_bindings.up,   state.ui.pending_key_bindings.down,
        state.ui.pending_key_bindings.jump, state.ui.pending_key_bindings.fire,
    };
    const std::size_t visible_steps =
        std::min<std::size_t>(state.ui.key_rebinding_step + 1U, 6U);
    for (std::size_t i = 0; i < visible_steps; ++i) {
      std::string line = kActionPrompts[i];
      if (i < state.ui.key_rebinding_step) {
        line += std::string(dos_scancode_name(bound_codes[i]));
      }
      blit_string(surface, 72, static_cast<std::int32_t>(64U + i * 12U),
                  line.c_str(), 0x07);
    }
    return true;
  }

  if (state.ui.joystick_calibration_active) {
    load_ega_palette_table(state, make_default_ega_palette());
    surface.clear(0x00);
    blit_string(surface, 88, 48, "CALIBRATE JOYSTICK", 0x07);
    blit_string(surface, 72, 64, "PRESS ANY KEY TO ABORT", 0x07);
    blit_string(surface, 32, 96, "CENTER JOYSTICK AND PRESS BUTTON", 0x07);
    return true;
  }

  // Authentic Keyboard & Joystick Configuration Title Screen
  // (vid_init_screen_pages at 1000:02B4):
  // Opaque-blit SEG_PALETTE:0x1CD0 (starfield) + Masked-OR blit
  // SEG_PALETTE:0x0CDC (keyboard/joystick options overlay) with palette
  // DS:0x0024.
  load_ega_palette_table(state, make_ega_palette_ds_0024());
  const auto &starfield = state.starfield_screen.has_value()
                              ? *state.starfield_screen
                              : get_embedded_starfield_screen();
  const auto &config_overlay = state.config_prompt_overlay.has_value()
                                   ? *state.config_prompt_overlay
                                   : get_embedded_config_prompt_overlay();
  if (can_blit_opaque_image(surface, 0, 0, starfield) &&
      can_blit_opaque_image(surface, 0, 0, config_overlay)) {
    gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
    gfx_rle_blit_masked_or_4plane(surface, 0, 0, config_overlay);
    return true;
  }
  return false;
}

bool play_intro_cinematic(EgaPlanarSurface &surface, RuntimeState &state) {
  if (!state.intro_screens.empty()) {
    const std::size_t count = state.intro_screens.size();
    const std::size_t index =
        static_cast<std::size_t>(state.ui.cinematic_frame) % count;
    if (can_blit_opaque_image(surface, 0, 0, state.intro_screens[index])) {
      gfx_rle_blit_opaque_4plane(surface, 0, 0, state.intro_screens[index]);
      state.ui.cinematic_frame =
          static_cast<std::uint8_t>(state.ui.cinematic_frame + 1U);
      return state.ui.cinematic_frame >= count;
    }
  }

  draw_rect(surface, 0, 0, 320, 200, 0x00);
  draw_rect(surface, 40, 50, 240, 100, 0x0F);
  state.ui.cinematic_frame =
      static_cast<std::uint8_t>(state.ui.cinematic_frame + 1U);
  return state.ui.cinematic_frame >= 4U;
}

bool event_finale_transition_sequence(EgaPlanarSurface &surface,
                                      RuntimeState &state) {
  if (state.victory_screen.has_value() &&
      can_blit_opaque_image(surface, 0, 0, *state.victory_screen)) {
    const auto &starfield = state.starfield_screen.has_value()
                                ? *state.starfield_screen
                                : get_embedded_starfield_screen();
    if (can_blit_opaque_image(surface, 0, 0, starfield)) {
      gfx_rle_blit_opaque_4plane(surface, 0, 0, starfield);
      gfx_rle_blit_masked_or_4plane(surface, 0, 0, *state.victory_screen);
    } else {
      gfx_rle_blit_opaque_4plane(surface, 0, 0, *state.victory_screen);
    }
    state.progression.flags =
        static_cast<std::uint8_t>(state.progression.flags | 0x80U);
    state.ui.cinematic_frame =
        static_cast<std::uint8_t>(state.ui.cinematic_frame + 1U);
    return true;
  }

  draw_rect(surface, 0, 0, 320, 200, 0x08);
  draw_rect(surface, 20, 20, 280, 160, 0x0C);
  state.ui.cinematic_frame =
      static_cast<std::uint8_t>(state.ui.cinematic_frame + 1U);
  return true;
}

GameLifecycleState get_game_lifecycle_state(const RuntimeState &state) {
  return state.ui.lifecycle_state;
}

void set_game_lifecycle_state(RuntimeState &state,
                              GameLifecycleState next_state) {
  state.ui.lifecycle_state = next_state;
}

bool can_transition_game_lifecycle(GameLifecycleState current,
                                   GameLifecycleState next) {
  if (current == next) {
    return true;
  }
  switch (current) {
  case GameLifecycleState::Title:
    return next == GameLifecycleState::Intro ||
           next == GameLifecycleState::Menu || next == GameLifecycleState::Quit;
  case GameLifecycleState::Intro:
    return next == GameLifecycleState::Menu ||
           next == GameLifecycleState::Gameplay ||
           next == GameLifecycleState::Title ||
           next == GameLifecycleState::Quit;
  case GameLifecycleState::Menu:
    return next == GameLifecycleState::Gameplay ||
           next == GameLifecycleState::Title ||
           next == GameLifecycleState::Quit;
  case GameLifecycleState::Gameplay:
    return next == GameLifecycleState::Save ||
           next == GameLifecycleState::Victory ||
           next == GameLifecycleState::GameOver ||
           next == GameLifecycleState::Menu || next == GameLifecycleState::Quit;
  case GameLifecycleState::Save:
    return next == GameLifecycleState::Gameplay ||
           next == GameLifecycleState::Victory ||
           next == GameLifecycleState::Menu || next == GameLifecycleState::Quit;
  case GameLifecycleState::Victory:
    return next == GameLifecycleState::Menu ||
           next == GameLifecycleState::Title ||
           next == GameLifecycleState::Quit;
  case GameLifecycleState::GameOver:
    return next == GameLifecycleState::Menu ||
           next == GameLifecycleState::Title ||
           next == GameLifecycleState::Quit;
  case GameLifecycleState::Quit:
    return false;
  }
  return false;
}

bool transition_game_lifecycle(RuntimeState &state,
                               GameLifecycleState next_state) {
  if (!can_transition_game_lifecycle(state.ui.lifecycle_state, next_state)) {
    return false;
  }
  if (state.ui.lifecycle_state == next_state) {
    return true;
  }

  // Handle entry side-effects
  switch (next_state) {
  case GameLifecycleState::Title:
    state.ui.cinematic_frame = 0;
    state.ui.startup_demo_tick = 0;
    state.ui.title_music_started = false;
    break;
  case GameLifecycleState::Intro:
    state.ui.cinematic_frame = 0;
    state.ui.key_rebinding_active = false;
    state.ui.joystick_calibration_active = false;
    state.ui.joystick_calibration_step = 0;
    if (!state.ui.persistence_dir.empty()) {
      keys_load_file(state.key_bindings, state.ui.persistence_dir / "KEYS.DEF");
    }
    queue_audio_event(state, AudioEvent::StartupChime);
    break;
  case GameLifecycleState::Menu:
    state.ui.gameplay_paused = false;
    state.ui.quit_save_prompt_active = false;
    state.ui.modal_active = false;
    state.ui.modal_prompt.clear();
    state.ui.modal_lines.clear();
    state.ui.modal_width_cells = 0U;
    state.ui.modal_height_cells = 0U;
    state.ui.npc_dialog_active = false;
    state.transition_state.player_frozen = false;
    state.ui.menu_state = MenuState::GameSelect;
    state.ui.selected_option_index = 0;
    queue_audio_event(state, AudioEvent::MenuTheme);
    if (!state.ui.persistence_dir.empty()) {
      cfg_load_options_file(state, state.ui.persistence_dir / "FR.CFG");
      keys_load_file(state.key_bindings, state.ui.persistence_dir / "KEYS.DEF");
    } else if (!state.assets_root.empty()) {
      cfg_load_options_file(state, state.assets_root / "FR.CFG");
    }
    if (state.ui.player_slot_menu_active) {
      ui_init_player_slot_menu(state);
    } else if (state.ui.option_labels.empty()) {
      state.ui.option_labels = {"NATURE", "MAGIC",  "TIME",
                                "ICE",    "TECHNO", "DREAMS"};
    }
    break;
  case GameLifecycleState::Gameplay:
    state.ui.gameplay_paused = false;
    state.ui.quit_save_prompt_active = false;
    state.ui.quit_earned_medals = 0U;
    state.ui.quit_medal_delta = 0U;
    if (state.ui.lifecycle_state == GameLifecycleState::Menu) {
      // Authentic post-menu selection sound stop (1000:5EEA: mov AX, 3; int 3)
      // and room-entry fuel top-up to 25 (1000:2286..2292).
      state.audio.pending_events.clear();
      handle_sound_command(state.audio.sound, SoundCommand::Stop, 0U, 0U, 0U);
      if (state.player.fuel < 25U) {
        state.player.fuel = 25U;
      }
    }
    state.ui.menu_state = MenuState::None;
    state.ui.player_slot_menu_active = false;
    state.player.is_physics_active = true;
    if (state.room_grid.tile_data.empty() && !state.assets_root.empty()) {
      load_room_tilemap_from_asset_root(
          state, state.assets_root, state.current_level, state.current_room);
    }
    if (state.ui.lifecycle_state == GameLifecycleState::Menu &&
        state.room_grid.tile_w > 0U && state.room_grid.tile_h > 0U) {
      // Position camera on Comic's spawn coordinates (spr_render_player at
      // 1000:18EC..1925).
      const std::int32_t vp_w =
          state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
      const std::int32_t vp_h =
          state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
      camera_update_x_follow_comic_clamped(
          state, vp_w, static_cast<std::int32_t>(state.room_grid.tile_w) * 16);
      camera_update_y_follow_comic_clamped(
          state, vp_h, static_cast<std::int32_t>(state.room_grid.tile_h) * 16);
    }
    if (state.ui.modal_prompt == "Room Event Triggered" ||
        state.ui.room_event_modal_active) {
      state.ui.modal_active = false;
      state.ui.modal_prompt.clear();
      state.ui.modal_lines.clear();
      state.ui.modal_width_cells = 0;
      state.ui.modal_height_cells = 0;
      state.ui.room_event_modal_active = false;
      state.transition_state.player_frozen = false;
    }
    state.flags.room_event_triggered = false;
    break;
  case GameLifecycleState::Save: {
    if (state.ui.quit_save_prompt_active) {
      // Authentic DOS quit-to-menu save prompt (1000:63AB..64F2): do NOT write
      // to disk until the player explicitly confirms "SAVE GAME".
      state.ui.save_option_index = 0U;
      state.ui.modal_active = false;
      state.ui.modal_prompt.clear();
      state.ui.modal_lines.clear();
      state.ui.modal_width_cells = 0U;
      state.ui.modal_height_cells = 0U;
      state.ui.room_event_modal_active = false;
      state.ui.npc_dialog_active = false;
      state.transition_state.player_frozen = false;
      break;
    }
    // Perform authentic snapshot serialization and award computation.
    // 1000:64c0: active_player_slot is 1-based (GAME.001..005 -> slots 0..4).
    state.ui.save_option_index = 0U;
    const std::size_t award_slot = active_player_award_slot(state);
    const std::uint16_t earned_awards = compute_dos_medal_count(state);
    if (!state.dos_config.player_names[award_slot].empty() &&
        earned_awards > state.dos_config.player_awards[award_slot]) {
      state.dos_config.player_awards[award_slot] = earned_awards;
      state.dos_config.records[4U + award_slot] = earned_awards;
    }
    savegame_write_snapshot(state, state.saved_snapshot_bytes);
    if (!state.ui.persistence_dir.empty()) {
      std::filesystem::create_directories(state.ui.persistence_dir);
      savegame_write_slot_file(state, state.ui.persistence_dir,
                               state.ui.active_player_slot);
      cfg_save_options_file(state, state.ui.persistence_dir / "FR.CFG");
      keys_save_file(state.key_bindings, state.ui.persistence_dir / "KEYS.DEF");
    }
    if (!state.ui.pending_event_message.empty()) {
      state.ui.modal_active = true;
      state.ui.modal_prompt = state.ui.pending_event_message;
      state.ui.pending_event_message.clear();
      state.ui.room_event_modal_active = true;
      state.transition_state.player_frozen = true;
    } else if (!state.ui.modal_active || state.ui.modal_prompt.empty()) {
      state.ui.modal_active = true;
      state.ui.modal_prompt = "Room Event Triggered";
      state.ui.room_event_modal_active = true;
      state.transition_state.player_frozen = true;
    }
    state.flags.room_event_triggered = false;
    break;
  }
  case GameLifecycleState::Victory:
    state.progression.flags =
        static_cast<std::uint8_t>(state.progression.flags | 0x80U);
    state.ui.cinematic_frame = 0;
    queue_audio_event(state, AudioEvent::VictoryFanfare);
    break;
  case GameLifecycleState::GameOver:
    state.ui.modal_active = true;
    state.ui.modal_game_over = true;
    state.ui.game_over = true;
    if (state.ui.modal_prompt.empty()) {
      state.ui.modal_prompt = "Game Over";
    }
    break;
  case GameLifecycleState::Quit:
    break;
  }

  state.ui.lifecycle_state = next_state;
  return true;
}

bool update_game_lifecycle(RuntimeState &state, const InputState &input,
                           const GameDispatcher *dispatcher) {
  switch (state.ui.lifecycle_state) {
  case GameLifecycleState::Title:
    if (input.sdl_keyboard_active) {
      if (input.any_key_pressed) {
        return transition_game_lifecycle(state, GameLifecycleState::Intro);
      }
    } else if (input.any_key_pressed || input.jump_pressed ||
               input.fire_pressed || input.pause_pressed ||
               input.mode_activate_pressed || input.left_pressed ||
               input.right_pressed || input.up_pressed || input.down_pressed) {
      return transition_game_lifecycle(state, GameLifecycleState::Intro);
    }
    return true;

  case GameLifecycleState::Intro:
    if (state.ui.key_rebinding_active) {
      if (input.last_dos_scancode != 0U) {
        ui_submit_key_rebinding_scancode(state, input.last_dos_scancode);
        if (!state.ui.key_rebinding_active) {
          state.ui.modal_active = false;
          state.ui.modal_prompt.clear();
        }
      } else if (input.pause_pressed) {
        ui_submit_key_rebinding_scancode(state, 0x01U);
      }
      return true;
    }
    if (state.ui.joystick_calibration_active) {
      if (input.any_key_pressed ||
          (!input.sdl_keyboard_active &&
           (input.jump_pressed || input.fire_pressed || input.pause_pressed))) {
        state.ui.joystick_calibration_active = false;
        state.ui.joystick_calibration_step = 0U;
      }
      return true;
    }
    if (input.last_dos_scancode == 0x25U) {
      ui_begin_key_rebinding(state);
      return true;
    }
    if (input.last_dos_scancode == 0x24U) {
      state.ui.joystick_calibration_active = true;
      state.ui.joystick_calibration_step = 0U;
      return true;
    }
    if (input.last_dos_scancode == 0x01U) {
      return transition_game_lifecycle(state, GameLifecycleState::Quit);
    }
    if (state.ui.cinematic_frame >= 4U ||
        (!state.intro_screens.empty() &&
         state.ui.cinematic_frame >= state.intro_screens.size())) {
      return transition_game_lifecycle(state, GameLifecycleState::Menu);
    }
    if (input.sdl_keyboard_active) {
      if (input.any_key_pressed) {
        state.ui.player_slot_menu_active = true;
        return transition_game_lifecycle(state, GameLifecycleState::Menu);
      }
    } else if (input.any_key_pressed || input.pause_pressed ||
               input.jump_pressed || input.fire_pressed ||
               input.mode_activate_pressed) {
      if (state.ui.lifecycle_enabled) {
        state.ui.player_slot_menu_active = true;
      }
      return transition_game_lifecycle(state, GameLifecycleState::Menu);
    }
    return true;

  case GameLifecycleState::Menu:
    if (state.ui.key_rebinding_active) {
      if (input.pause_pressed) {
        ui_submit_key_rebinding_scancode(state, 0x01U);
      }
      return true;
    }
    if (state.ui.player_slot_menu_active) {
      if (state.ui.editing_player_name) {
        if (input.last_dos_scancode == 0x01U) {
          state.ui.editing_player_name = false;
          state.ui.pending_player_name_input.clear();
          ui_init_player_slot_menu(state);
          return true;
        }
        if (input.last_dos_scancode == 0x0EU ||
            input.last_dos_scancode == 0x4BU) {
          if (!state.ui.pending_player_name_input.empty()) {
            state.ui.pending_player_name_input.pop_back();
          }
          return true;
        }
        if (input.last_dos_scancode == 0x1CU) {
          const std::string entered = state.ui.pending_player_name_input;
          state.ui.editing_player_name = false;
          state.ui.pending_player_name_input.clear();
          if (!entered.empty()) {
            ui_enter_new_player(state, entered);
          } else {
            ui_init_player_slot_menu(state);
          }
          return true;
        }
        if (input.last_dos_scancode != 0U &&
            state.ui.pending_player_name_input.size() < 15U) {
          char ch = '\0';
          if (input.last_dos_scancode == 0x39U) {
            ch = ' ';
          } else {
            const auto key_name = dos_scancode_name(input.last_dos_scancode);
            if (key_name.size() == 1U) {
              const char c = key_name[0];
              if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
                ch = c;
              }
            }
          }
          if (ch != '\0') {
            state.ui.pending_player_name_input.push_back(ch);
          }
        }
        return true;
      }

      if (input.sdl_keyboard_active && input.last_dos_scancode == 0x01U) {
        if (state.ui.retire_player_mode) {
          state.ui.retire_player_mode = false;
          ui_init_player_slot_menu(state);
          return true;
        }
        return transition_game_lifecycle(state, GameLifecycleState::Quit);
      }

      const bool move_prev =
          input.sdl_keyboard_active
              ? (input.last_dos_scancode == 0x48U ||
                 input.last_dos_scancode == 0x4BU ||
                 input.last_dos_scancode == state.key_bindings.up ||
                 input.last_dos_scancode == state.key_bindings.left)
              : input.left_pressed;
      const bool move_next =
          input.sdl_keyboard_active
              ? (input.last_dos_scancode == 0x50U ||
                 input.last_dos_scancode == 0x4DU ||
                 input.last_dos_scancode == state.key_bindings.down ||
                 input.last_dos_scancode == state.key_bindings.right)
              : (input.right_pressed || input.down_pressed);
      const bool confirm_pressed =
          input.sdl_keyboard_active
              ? (input.last_dos_scancode == 0x1CU ||
                 input.last_dos_scancode == 0x39U ||
                 input.last_dos_scancode == 0x52U ||
                 input.last_dos_scancode == state.key_bindings.jump ||
                 input.last_dos_scancode == state.key_bindings.fire)
              : (input.jump_pressed || input.fire_pressed);

      if (move_prev) {
        ui_select_prev_valid_option(state);
      }
      if (move_next) {
        ui_select_next_valid_option(state);
      }
      if (confirm_pressed) {
        if (state.ui.retire_player_mode) {
          if (state.ui.selected_option_index < 5U) {
            ui_retire_player(state, state.ui.selected_option_index);
          } else {
            state.ui.retire_player_mode = false;
            ui_init_player_slot_menu(state);
          }
          return true;
        }
        if (state.ui.selected_option_index == 6U) {
          if (input.sdl_keyboard_active &&
              state.ui.pending_player_name_input.empty()) {
            std::size_t target_slot = 5U;
            for (std::size_t i = 0; i < 5U; ++i) {
              if (state.dos_config.player_names[i].empty()) {
                target_slot = i;
                break;
              }
            }
            if (target_slot < 5U) {
              state.ui.editing_player_name = true;
              state.ui.pending_player_name_input.clear();
              state.ui.option_labels[6] = "ENTER YOUR NAME.";
              state.ui.option_labels[7] = "HIT (ESC) TO ABORT";
              state.ui.selected_option_index = target_slot;
            }
            return true;
          }
          const std::string name = state.ui.pending_player_name_input.empty()
                                       ? "CAPTAIN"
                                       : state.ui.pending_player_name_input;
          ui_enter_new_player(state, name);
          return true;
        }
        if (state.ui.selected_option_index == 7U) {
          state.ui.retire_player_mode = true;
          ui_init_player_slot_menu(state);
          return true;
        }
        if (state.ui.selected_option_index < 5U &&
            !state.dos_config.player_names[state.ui.selected_option_index]
                 .empty()) {
          state.ui.active_player_slot =
              static_cast<std::uint8_t>(state.ui.selected_option_index + 1U);
          state.ui.player_slot_menu_active = false;
          state.ui.menu_state = MenuState::GameSelect;
          state.ui.option_labels = {"NATURE", "MAGIC",  "TIME",
                                    "ICE",    "TECHNO", "DREAMS"};
          bool loaded_save = false;
          if (!state.ui.persistence_dir.empty()) {
            loaded_save = savegame_read_slot_file(
                state, state.ui.persistence_dir, state.ui.active_player_slot);
          } else if (!state.assets_root.empty()) {
            loaded_save = savegame_read_slot_file(state, state.assets_root,
                                                  state.ui.active_player_slot);
          }
          // DOS game entry checkpoint resolution (1000:1761..17BC, 1000:18D8,
          // 1000:22A1..231F): regardless of saved [0x210]/[0x212], DOS selects
          // the spawn level, room, and (x, y) from signed DS:0x0220
          // (savegame_tail_bytes[16]) and saved DS:0x0214/DS:0x0216
          // (savegame_tail_bytes[4..7]).
          std::int16_t ds_0214 = 0;
          std::int16_t ds_0216 = 0;
          std::int8_t ds_0220 = -1;
          if (loaded_save && state.savegame_tail_bytes.size() >= 17U) {
            ds_0214 = static_cast<std::int16_t>(
                state.savegame_tail_bytes[4] |
                (static_cast<std::uint16_t>(state.savegame_tail_bytes[5])
                 << 8U));
            ds_0216 = static_cast<std::int16_t>(
                state.savegame_tail_bytes[6] |
                (static_cast<std::uint16_t>(state.savegame_tail_bytes[7])
                 << 8U));
            ds_0220 = static_cast<std::int8_t>(state.savegame_tail_bytes[16]);
          }

          std::uint16_t spawn_level = 0U;
          std::uint16_t spawn_room = 0U;
          std::int16_t spawn_x = 568; // 0x0238
          std::int16_t spawn_y = 80;  // 0x0050

          if (ds_0220 >= 6) {
            // 1000:1768..1781: endgame checkpoint (Level 0, Room 7)
            spawn_level = 0U;
            spawn_room = 7U;
            spawn_x = 152; // 0x0098
            spawn_y = 80;  // 0x0050
          } else if (ds_0220 >= 4 &&
                     (ds_0214 > 5 || (ds_0214 == 5 && ds_0216 >= 3))) {
            // 1000:1783..17A8: Stage 5 Room 3 temple hub checkpoint
            spawn_level = 5U;
            spawn_room = 3U;
            spawn_x = 648; // 0x0288
            spawn_y = 112; // 0x0070
          }

          state.current_level = spawn_level;
          state.current_room = spawn_room;
          state.level_data = get_level_runtime_data(state.current_level);
          state.player.x = spawn_x;
          state.player.y = spawn_y;
          state.comic_x = spawn_x;
          state.comic_y = spawn_y;
          state.room_entrance_x = spawn_x;
          state.room_entrance_y = spawn_y;
          state.player.is_swimming = false; // 1000:18D8: mov byte [0x219], 0
          if (!loaded_save) {
            state.player.facing_right = true;
          }
          state.story_script_progress =
              (ds_0220 < 0) ? 0U : static_cast<std::uint8_t>(ds_0220);
          // Authentic post-load player setup (1000:182C & 1000:227B..22F6):
          // hud_draw_digits (1000:3aa0) sets [0x8ea]=0, hud_draw_keys
          // (1000:3a92) sets [0x8eb]=0, and 1000:2281 sets [0x8ed]=12.
          state.player.fireball_meter_counter = 0U;
          state.player.shield_meter_subbars = 0U;
          state.player.shield_fill_countdown = 12U;
          state.player.hp = 12U;
          if (state.player.fuel < 25U) {
            state.player.fuel = 25U;
          }
          if (state.player.lives == 0U) {
            state.player.lives = 4U;
          }
          state.player.x_vel = 0;
          state.player.y_vel = 0;
          state.player.is_airborne = false;
          state.player.animation_state = 0U;
          state.player.invuln_ticks = 0U;
          if (!state.assets_root.empty()) {
            load_room_tilemap_from_asset_root(state, state.assets_root,
                                              state.current_level,
                                              state.current_room);
            const std::int32_t vp_w =
                state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
            const std::int32_t vp_h =
                state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
            camera_update_x_follow_comic_clamped(
                state, vp_w,
                static_cast<std::int32_t>(state.room_grid.tile_w) * 16,
                kCameraCenterOffsetX);
            camera_update_y_follow_comic_clamped(
                state, vp_h,
                static_cast<std::int32_t>(state.room_grid.tile_h) * 16,
                kCameraCenterOffsetY);
            ent_build_room_monster_slots_for_viewport(state);
          }
          if (state.bezel_frame.has_value()) {
            // Display FRPAK.001 game UI + HUD for 1 tick first (1000:16F9..18DF
            // + timer_delay_ticks(1) at 1000:170E), then blit the 208x160
            // gameplay window with Comic at the starting position (1000:227B ->
            // 1000:2300 spr_render_player).
            state.ui.gameplay_ui_pre_blit_ticks = 1U;
            state.ui.gameplay_initial_spawn_pending = true;
          }
          return transition_game_lifecycle(state, GameLifecycleState::Gameplay);
        }
      }
      return true;
    }

    if (input.left_pressed) {
      ui_select_prev_valid_option(state);
    }
    if (input.right_pressed) {
      ui_select_next_valid_option(state);
    }
    if (input.jump_pressed || input.fire_pressed) {
      ui_select_world_or_save_slot(state, state.ui.selected_option_index);
      return transition_game_lifecycle(state, GameLifecycleState::Gameplay);
    }
    return true;

  case GameLifecycleState::Gameplay: {
    InputState gameplay_input = input;
    bool resumed_from_pause = false;
    if (state.ui.gameplay_paused) {
      const bool esc_pressed =
          (input.last_dos_scancode == 0x01U) ||
          (!input.sdl_keyboard_active && input.pause_pressed);
      const bool quit_pressed = (input.last_dos_scancode == 0x10U);
      if (quit_pressed) {
        state.ui.gameplay_paused = false;
        state.ui.modal_active = false;
        state.ui.modal_prompt.clear();
        state.ui.modal_lines.clear();
        state.ui.modal_width_cells = 0U;
        state.ui.modal_height_cells = 0U;

        const std::uint16_t earned = compute_dos_medal_count(state);
        const std::size_t slot_idx = active_player_award_slot(state);
        const std::uint16_t saved_awards =
            state.dos_config.player_awards[slot_idx];
        const std::uint16_t delta =
            earned > saved_awards
                ? static_cast<std::uint16_t>(earned - saved_awards)
                : 0U;
        state.ui.quit_save_prompt_active = true;
        state.ui.quit_earned_medals = earned;
        state.ui.quit_medal_delta = delta;
        state.ui.save_option_index = 0U;
        return transition_game_lifecycle(state, GameLifecycleState::Save);
      }
      if (!esc_pressed) {
        return true;
      }
      // DOS 1000:39D4..39DA -> 1000:2728: clearing [cs:0x61] and returning from
      // pause continues the same gameplay frame through the update/render tick.
      state.ui.gameplay_paused = false;
      state.ui.modal_active = false;
      state.ui.modal_prompt.clear();
      state.ui.modal_lines.clear();
      state.ui.modal_width_cells = 0U;
      state.ui.modal_height_cells = 0U;
      gameplay_input.last_dos_scancode = 0U;
      gameplay_input.pause_pressed = false;
      resumed_from_pause = true;
    }

    auto should_transition_to_save = [](const RuntimeState &s) {
      return s.flags.room_event_triggered || s.ui.room_event_modal_active ||
             s.ui.pending_event_message == "Room Event Triggered" ||
             (s.ui.modal_active && s.ui.modal_prompt == "Room Event Triggered");
    };

    if (should_transition_to_save(state)) {
      return transition_game_lifecycle(state, GameLifecycleState::Save);
    }
    if (state.boss_victory || (state.progression.flags & 0x80U) != 0U) {
      return transition_game_lifecycle(state, GameLifecycleState::Victory);
    }
    if (state.player.hp == 0 && state.player.lives == 0) {
      return transition_game_lifecycle(state, GameLifecycleState::GameOver);
    }
    if (state.ui.gameplay_initial_spawn_pending) {
      state.ui.gameplay_initial_spawn_pending = false;
      return true;
    }

    if (!resumed_from_pause) {
      // In DOS, death freeze (1000:237A) and NPC dialog (1000:2384) jump past
      // the ESC check at 1000:2714, while door/room transitions (1000:20FE,
      // 1000:3C13) run outside game_main_loop.
      const bool can_pause =
          !state.ui.npc_dialog_active && !state.ui.inventory_bar_active &&
          !state.ui.teleporter_panel_active && !state.finale_cutscene.active &&
          !state.door_animation.active() && !state.transition_state.active &&
          state.player.death_freeze_ticks == 0U && !state.ui.modal_active;
      const bool esc_pressed =
          (input.last_dos_scancode == 0x01U) ||
          (!input.sdl_keyboard_active && input.pause_pressed);
      if (can_pause && esc_pressed) {
        state.ui.gameplay_paused = true;
        state.ui.modal_active = true;
        state.ui.modal_prompt = "   GAME PAUSED   \nPRESS (Q) TO QUIT";
        state.ui.modal_width_cells = 19U;
        state.ui.modal_height_cells = 4U;
        state.ui.modal_lines = {"   GAME PAUSED   ", "PRESS (Q) TO QUIT"};
        state.ui.modal_game_over = false;
        state.ui.level_complete_modal = false;
        state.ui.room_event_modal_active = false;
        queue_audio_event(state, AudioEvent::ModalPrompt);
        return true;
      }
    }
    if (dispatcher != nullptr) {
      state.input = gameplay_input;
      dispatcher->run_tick(state);
    }
    if (should_transition_to_save(state)) {
      return transition_game_lifecycle(state, GameLifecycleState::Save);
    }
    if (state.boss_victory || (state.progression.flags & 0x80U) != 0U) {
      return transition_game_lifecycle(state, GameLifecycleState::Victory);
    }
    if (state.player.hp == 0 && state.player.lives == 0) {
      return transition_game_lifecycle(state, GameLifecycleState::GameOver);
    }
    return true;
  }

  case GameLifecycleState::Save:
    if (state.ui.quit_save_prompt_active) {
      // Exact DOS 1000:615C..61C7 option-list input handling: bound
      // up/down/jump/fire ([cs:0x25A..0x25D]), raw Enter (0x1C), raw ESC
      // (0x01).
      const bool move_up =
          input.sdl_keyboard_active
              ? (input.last_dos_scancode == state.key_bindings.up)
              : input.up_pressed;
      const bool move_down =
          input.sdl_keyboard_active
              ? (input.last_dos_scancode == state.key_bindings.down)
              : input.down_pressed;
      const bool cancel = input.sdl_keyboard_active
                              ? (input.last_dos_scancode == 0x01U)
                              : input.pause_pressed;
      const bool confirm =
          input.sdl_keyboard_active
              ? (input.last_dos_scancode == 0x1CU ||
                 input.last_dos_scancode == state.key_bindings.jump ||
                 input.last_dos_scancode == state.key_bindings.fire)
              : (input.jump_pressed || input.fire_pressed);

      if (move_up) {
        state.ui.save_option_index = 0U;
      } else if (move_down) {
        state.ui.save_option_index = 1U;
      }
      if (cancel) {
        state.ui.quit_save_prompt_active = false;
        state.ui.player_slot_menu_active = true;
        return transition_game_lifecycle(state, GameLifecycleState::Menu);
      }
      if (confirm) {
        if (state.ui.save_option_index == 0U) {
          const std::size_t slot_idx = active_player_award_slot(state);
          state.dos_config.player_awards[slot_idx] =
              state.ui.quit_earned_medals;
          state.dos_config.records[4U + slot_idx] = state.ui.quit_earned_medals;
          savegame_write_snapshot(state, state.saved_snapshot_bytes);
          if (!state.ui.persistence_dir.empty()) {
            std::filesystem::create_directories(state.ui.persistence_dir);
            // Match DOS 1000:64E9 -> 1000:64EF write order: FR.CFG, then
            // GAME.00x.
            cfg_save_options_file(state, state.ui.persistence_dir / "FR.CFG");
            savegame_write_slot_file(state, state.ui.persistence_dir,
                                     state.ui.active_player_slot);
          }
        }
        state.ui.quit_save_prompt_active = false;
        state.ui.player_slot_menu_active = true;
        return transition_game_lifecycle(state, GameLifecycleState::Menu);
      }
      return true;
    }
    if (input.left_pressed || input.right_pressed || input.down_pressed) {
      state.ui.save_option_index = (state.ui.save_option_index == 0U) ? 1U : 0U;
    }
    if (input.jump_pressed || input.fire_pressed || input.pause_pressed) {
      if (state.ui.save_option_index == 0U) {
        savegame_write_snapshot(state, state.saved_snapshot_bytes);
        if (!state.ui.persistence_dir.empty()) {
          std::filesystem::create_directories(state.ui.persistence_dir);
          savegame_write_slot_file(state, state.ui.persistence_dir,
                                   state.ui.active_player_slot);
          cfg_save_options_file(state, state.ui.persistence_dir / "FR.CFG");
          keys_save_file(state.key_bindings,
                         state.ui.persistence_dir / "KEYS.DEF");
        }
      }
      if (state.boss_victory || (state.progression.flags & 0x80U) != 0U) {
        return transition_game_lifecycle(state, GameLifecycleState::Victory);
      }
      return transition_game_lifecycle(state, GameLifecycleState::Gameplay);
    }
    return true;

  case GameLifecycleState::Victory:
    if (input.jump_pressed || input.fire_pressed || input.pause_pressed) {
      return transition_game_lifecycle(state, GameLifecycleState::Menu);
    }
    return true;

  case GameLifecycleState::GameOver:
    if (input.jump_pressed || input.fire_pressed || input.pause_pressed) {
      return transition_game_lifecycle(state, GameLifecycleState::Menu);
    }
    return true;

  case GameLifecycleState::Quit:
    return false;
  }

  return true;
}

void render_game_lifecycle_frame(EgaPlanarSurface &surface,
                                 RuntimeState &state) {
  switch (state.ui.lifecycle_state) {
  case GameLifecycleState::Title:
    render_startup_demo_and_backstory(surface, state);
    render_debug_overlay(surface, state);
    break;
  case GameLifecycleState::Intro:
    render_title_config_options_screen(surface, state);
    render_debug_overlay(surface, state);
    break;
  case GameLifecycleState::Menu:
    load_ega_palette_table(state, make_default_ega_palette());
    ui_render_game_selection_panel(surface, state);
    render_debug_overlay(surface, state);
    break;
  case GameLifecycleState::Gameplay:
    if (state.ui.gameplay_ui_pre_blit_ticks > 0U) {
      --state.ui.gameplay_ui_pre_blit_ticks;
      if (state.bezel_frame.has_value() &&
          state.bezel_frame->width_bytes <= surface.row_stride_bytes() &&
          state.bezel_frame->height_rows <=
              static_cast<std::uint16_t>(surface.height_rows())) {
        load_ega_palette_table(state, make_default_ega_palette());
        gfx_rle_blit_opaque_4plane(surface, 0, 0, *state.bezel_frame);
        hud_render_overlay(surface, state);
        render_debug_overlay(surface, state);
        break;
      }
    }
    render_bootstrap_surface(surface, state);
    break;
  case GameLifecycleState::Save:
    if (state.ui.quit_save_prompt_active) {
      load_ega_palette_table(state, make_default_ega_palette());
      ui_render_quit_save_prompt(surface, state);
      render_debug_overlay(surface, state);
      break;
    }
    render_bootstrap_surface(surface, state);
    ui_render_modal_prompt(surface, state);
    break;
  case GameLifecycleState::Victory:
    load_ega_palette_table(state, make_ega_palette_ds_0024());
    event_finale_transition_sequence(surface, state);
    render_debug_overlay(surface, state);
    break;
  case GameLifecycleState::GameOver:
    render_bootstrap_surface(surface, state);
    ui_render_modal_prompt(surface, state);
    break;
  case GameLifecycleState::Quit:
    surface.clear(0x00);
    break;
  }
}

} // namespace comic2
