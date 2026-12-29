#include "comic2/audio.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <vector>

#include "comic2/game_state.hpp"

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

namespace {

struct SoundTableRecord {
  std::uint16_t offset = 0;
  std::uint8_t priority = 0;
  std::vector<std::uint16_t> words;
};

const std::array<SoundTableRecord, kAuthenticSoundStreamCount> &
get_authentic_sound_table() {
  static const std::array<SoundTableRecord, kAuthenticSoundStreamCount> kTable =
      {{
          // [ 0] DS:0x00DB (data_0:0x17AEB) - TitleAndIntroTheme (priority 1)
          SoundTableRecord{
              0x00DBu,
              1u,
              {0x1FBEu, 0x0003u, 0x1C48u, 0x0003u, 0x1AB1u, 0x0006u, 0x1530u,
               0x0003u, 0x1530u, 0x0006u, 0x1530u, 0x0003u, 0x1530u, 0x0003u,
               0x1530u, 0x0003u, 0x17C8u, 0x0006u, 0x1AB1u, 0x0006u, 0x1C48u,
               0x0006u, 0x1FBEu, 0x0003u, 0x1C48u, 0x0003u, 0x1AB1u, 0x0006u,
               0x17C8u, 0x0003u, 0x17C8u, 0x0005u, 0x17C8u, 0x0003u, 0x17C8u,
               0x0003u, 0x17C8u, 0x0003u, 0x1AB1u, 0x0006u, 0x1C48u, 0x0006u,
               0x1FBEu, 0x0006u, 0x1FBEu, 0x0003u, 0x1C48u, 0x0003u, 0x1AB1u,
               0x0006u, 0x1530u, 0x0003u, 0x1530u, 0x0005u, 0x1530u, 0x0003u,
               0x1530u, 0x0003u, 0x1530u, 0x0003u, 0x17C8u, 0x0006u, 0x1AB1u,
               0x0007u, 0x1C48u, 0x000Cu, 0x1530u, 0x0006u, 0x17C8u, 0x0003u,
               0x1AB1u, 0x0006u, 0x1C48u, 0x0003u, 0x1FBEu, 0x0009u, 0x1AB1u,
               0x0003u, 0x1C48u, 0x0006u, 0x1FBEu, 0x000Cu, 0x1530u, 0x000Eu,
               0x17C8u, 0x0003u, 0x1AB1u, 0x0003u, 0x1C48u, 0x0003u, 0x1AB1u,
               0x000Du, 0x1FBEu, 0x000Du, 0x17C8u, 0x000Fu, 0x1AB1u, 0x0003u,
               0x1C48u, 0x0003u, 0x1FBEu, 0x0003u, 0x1C48u, 0x000Du, 0x23A1u,
               0x000Du, 0x1530u, 0x0010u, 0x17C8u, 0x0003u, 0x1AB1u, 0x0003u,
               0x1C48u, 0x0003u, 0x1AB1u, 0x000Du, 0x1FBEu, 0x000Bu, 0x1530u,
               0x0006u, 0x17C8u, 0x0003u, 0x1AB1u, 0x0006u, 0x1C48u, 0x0003u,
               0x1FBEu, 0x000Au, 0x1AB1u, 0x0003u, 0x1C48u, 0x0006u, 0x1FBEu,
               0x000Au, 0x0000u, 0x0000u}},
          // [ 1] DS:0x93CC (data_0:0x20DDC) - LevelTransitionWave (priority 9)
          SoundTableRecord{0x93CCu,
                           9u,
                           {0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0D59u,
                            0x0006u, 0x0D59u, 0x0006u, 0x0BE4u, 0x0003u,
                            0x0A98u, 0x0006u, 0x0BE4u, 0x0006u, 0x0000u,
                            0x0000u}},
          // [ 2] DS:0x965E (data_0:0x2106E) - RoomTransitionStart (priority 5)
          SoundTableRecord{0x965Eu,
                           5u,
                           {0x0BA7u, 0x0001u, 0x0C44u, 0x0001u, 0x0CF2u,
                            0x0001u, 0x1632u, 0x0001u, 0x174Eu, 0x0002u,
                            0x0000u, 0x0000u}},
          // [ 3] DS:0x9676 (data_0:0x21086) - LadderClimbStep (priority 5)
          SoundTableRecord{0x9676u,
                           5u,
                           {0x174Eu, 0x0001u, 0x1632u, 0x0001u, 0x0CF2u,
                            0x0001u, 0x0C44u, 0x0001u, 0x0BA7u, 0x0002u,
                            0x0000u, 0x0000u}},
          // [ 4] DS:0x968E (data_0:0x2109E) - TransientBreak (priority 5)
          SoundTableRecord{
              0x968Eu,
              5u,
              {0x33CAu, 0x0001u, 0x7486u, 0x0002u, 0x0000u, 0x0000u}},
          // [ 5] DS:0x969A (data_0:0x210AA) - PlayerDeath (priority 10)
          SoundTableRecord{0x969Au,
                           10u,
                           {0x23DAu, 0x0005u, 0x1FECu, 0x0005u, 0x23DAu,
                            0x0005u, 0x1D21u, 0x000Au, 0x0000u, 0x0000u}},
          // [ 6] DS:0x96AE (data_0:0x210BE) - TimedOverlayStart (priority 5)
          SoundTableRecord{0x96AEu, 5u, {0x2710u, 0x0005u, 0x0000u, 0x0000u}},
          // [ 7] DS:0x96B6 (data_0:0x210C6) - VictoryFanfare (priority 10)
          SoundTableRecord{0x96B6u, 10u, {0x12E0u, 0x0002u, 0x11D1u, 0x0004u,
                                          0x0FDFu, 0x0002u, 0x0E24u, 0x0006u,
                                          0x0BE4u, 0x0007u, 0x0C99u, 0x0005u,
                                          0x0E24u, 0x0002u, 0x0FDFu, 0x0004u,
                                          0x0E24u, 0x000Fu, 0x0000u, 0x0000u}},
          // [ 8] DS:0x96DE (data_0:0x210EE) - JumpStart (priority 0)
          SoundTableRecord{0x96DEu,
                           0u,
                           {0x19E5u, 0x0001u, 0x174Eu, 0x0001u, 0x1530u,
                            0x0001u, 0x136Cu, 0x0001u, 0x11EDu, 0x0001u,
                            0x0000u, 0x0000u}},
          // [ 9] DS:0x96F6 (data_0:0x21106) - JumpTruncate (priority 0)
          SoundTableRecord{0x96F6u,
                           0u,
                           {0x11EDu, 0x0001u, 0x136Cu, 0x0001u, 0x1530u,
                            0x0001u, 0x174Eu, 0x0001u, 0x19E5u, 0x0001u,
                            0x0000u, 0x0000u}},
          // [10] DS:0x973C (data_0:0x2114C) - RevealWipeStep (priority 9)
          SoundTableRecord{0x973Cu, 9u, {0x0F00u, 0x0001u, 0x0D00u, 0x0001u,
                                         0x0C00u, 0x0001u, 0x0B00u, 0x0001u,
                                         0x0A00u, 0x0001u, 0x0B00u, 0x0001u,
                                         0x0C00u, 0x0001u, 0x0D00u, 0x0001u,
                                         0x0F00u, 0x0001u, 0x0000u, 0x0000u}},
          // [11] DS:0x9764 (data_0:0x21174) - DoorEnter (priority 9)
          SoundTableRecord{
              0x9764u,
              9u,
              {0x174Eu, 0x0001u, 0x12A5u, 0x0001u, 0x0F89u, 0x0001u, 0x0D51u,
               0x0001u, 0x0BA7u, 0x0001u, 0x0A5Cu, 0x0001u, 0x0952u, 0x0001u,
               0x07C5u, 0x0001u, 0x06A9u, 0x0001u, 0x05D3u, 0x0001u, 0x052Eu,
               0x0001u, 0x04A9u, 0x0001u, 0x03E2u, 0x0001u, 0x0354u, 0x0001u,
               0x021Eu, 0x0001u, 0x0238u, 0x0001u, 0x0354u, 0x0001u, 0x0255u,
               0x0001u, 0x01F1u, 0x0001u, 0x043Du, 0x0001u, 0x01DDu, 0x0001u,
               0x0396u, 0x0001u, 0x01CBu, 0x0001u, 0x031Bu, 0x0001u, 0x0354u,
               0x0001u, 0x0000u, 0x0000u}},
          // [12] DS:0x97CC (data_0:0x211DC) - DoorExit (priority 9)
          SoundTableRecord{
              0x97CCu,
              9u,
              {0x0354u, 0x0001u, 0x031Bu, 0x0001u, 0x01CBu, 0x0001u, 0x0396u,
               0x0001u, 0x01DDu, 0x0001u, 0x043Du, 0x0001u, 0x01F1u, 0x0001u,
               0x0255u, 0x0001u, 0x0354u, 0x0001u, 0x0238u, 0x0001u, 0x021Eu,
               0x0001u, 0x0354u, 0x0001u, 0x03E2u, 0x0001u, 0x04A9u, 0x0001u,
               0x052Eu, 0x0001u, 0x05D3u, 0x0001u, 0x06A9u, 0x0001u, 0x07C5u,
               0x0001u, 0x0952u, 0x0001u, 0x0A5Cu, 0x0001u, 0x0BA7u, 0x0001u,
               0x0D51u, 0x0001u, 0x0F89u, 0x0001u, 0x12A5u, 0x0001u, 0x174Eu,
               0x0001u, 0x0000u, 0x0000u}},
          // [13] DS:0x9834 (data_0:0x21244) - TeleportWave (priority 9)
          SoundTableRecord{
              0x9834u,
              9u,
              {0x2E9Cu, 0x0001u, 0x5D38u, 0x0001u, 0x2E9Cu, 0x0001u, 0x5D38u,
               0x0001u, 0x2E9Cu, 0x0001u, 0x5D38u, 0x0001u, 0x2E9Cu, 0x0001u,
               0x5D38u, 0x0001u, 0x2E9Cu, 0x0001u, 0x5D38u, 0x0001u, 0x2E9Cu,
               0x0001u, 0x5D38u, 0x0001u, 0x2E9Cu, 0x0001u, 0x5D38u, 0x0001u,
               0x2E9Cu, 0x0001u, 0x5D38u, 0x0001u, 0x2E9Cu, 0x0001u, 0x5D38u,
               0x0001u, 0x0BA7u, 0x0001u, 0x0F89u, 0x0001u, 0x174Eu, 0x0001u,
               0x2E9Cu, 0x0001u, 0x7486u, 0x0001u, 0x0000u, 0x0000u}},
          // [14] DS:0x9894 (data_0:0x212A4) - StackedSpriteRise (priority 9)
          SoundTableRecord{0x9894u, 9u, {0x0F89u, 0x0001u, 0x174Eu, 0x0001u,
                                         0x2E9Cu, 0x0001u, 0x3A43u, 0x0001u,
                                         0x7486u, 0x0001u, 0x0255u, 0x0001u,
                                         0x01AAu, 0x0001u, 0x021Eu, 0x0001u,
                                         0x01BAu, 0x0001u, 0x0255u, 0x0001u,
                                         0x01AAu, 0x0001u, 0x0000u, 0x0000u}},
          // [15] DS:0x98D0 (data_0:0x212E0) - LowToneStep (priority 3)
          SoundTableRecord{0x98D0u,
                           3u,
                           {0x3000u, 0x0002u, 0x3800u, 0x0002u, 0x4000u,
                            0x0002u, 0x0000u, 0x0000u}},
          // [16] DS:0x98E0 (data_0:0x212F0) - ItemPickup (priority 3)
          SoundTableRecord{0x98E0u,
                           3u,
                           {0x0FDAu, 0x0002u, 0x0C90u, 0x0002u, 0x0A91u,
                            0x0002u, 0x0800u, 0x0002u, 0x0000u, 0x0000u}},
          // [17] DS:0x98F4 (data_0:0x21304) - InventoryFull (priority 3)
          SoundTableRecord{0x98F4u, 3u, {0x2710u, 0x0005u, 0x0000u, 0x0000u}},
          // [18] DS:0x98FC (data_0:0x2130C) - ItemActivate (priority 4)
          SoundTableRecord{0x98FCu, 4u, {0x0BB8u, 0x0001u, 0x0000u, 0x0000u}},
          // [19] DS:0x9904 (data_0:0x21314) - ExtraLife (priority 9)
          SoundTableRecord{0x9904u,
                           9u,
                           {0x0974u, 0x0005u, 0x07F1u, 0x0006u, 0x0974u,
                            0x0002u, 0x08E9u, 0x0005u, 0x07F1u, 0x0005u,
                            0x0000u, 0x0000u}},
          // [20] DS:0x99A4 (data_0:0x213B4) - SpecialRoomItem (priority 9)
          SoundTableRecord{
              0x99A4u,
              9u,
              {0x4DAEu, 0x0001u, 0x3A43u, 0x0001u, 0x2E9Cu, 0x0001u,
               0x26D7u, 0x0001u, 0x214Bu, 0x0001u, 0x1D21u, 0x0001u,
               0x19E5u, 0x0001u, 0x174Eu, 0x0001u, 0x1530u, 0x0001u,
               0x174Eu, 0x0001u, 0x1530u, 0x0001u, 0x174Eu, 0x0001u,
               0x1530u, 0x0001u, 0x174Eu, 0x0001u, 0x1530u, 0x0001u,
               0x174Eu, 0x0001u, 0x1530u, 0x0001u, 0x0000u, 0x0000u}},
          // [21] DS:0x99EC (data_0:0x213FC) - SpecialEventTrigger (priority 9)
          SoundTableRecord{0x99ECu, 9u, {0x174Eu, 0x0001u, 0x1530u, 0x0001u,
                                         0x174Eu, 0x0001u, 0x1530u, 0x0001u,
                                         0x174Eu, 0x0001u, 0x1530u, 0x0001u,
                                         0x174Eu, 0x0001u, 0x1D21u, 0x0001u,
                                         0x26D7u, 0x0001u, 0x3A43u, 0x0001u,
                                         0x7486u, 0x0001u, 0x0000u, 0x0000u}},
          // [22] DS:0x9A25 (data_0:0x21435) - EnemyDefeat (priority 2)
          SoundTableRecord{
              0x9A25u,
              2u,
              {0x0800u, 0x0001u, 0x0400u, 0x0001u, 0x0000u, 0x0000u}},
          // [23] DS:0x9A31 (data_0:0x21441) - EnemyHit (priority 2)
          SoundTableRecord{
              0x9A31u,
              2u,
              {0x1000u, 0x0001u, 0x0800u, 0x0001u, 0x0000u, 0x0000u}},
          // [24] DS:0x9A3D (data_0:0x2144D) - PlayerHurt (priority 8,
          // 1000:4DD5)
          SoundTableRecord{0x9A3Du,
                           8u,
                           {0x3000u, 0x0002u, 0x3800u, 0x0002u, 0x4000u,
                            0x0002u, 0x0000u, 0x0000u}},
          // [25] DS:0x9A4D (data_0:0x2145D) - PlayerDematerialize (priority 9,
          // 1000:4E05 / 1000:38F5)
          SoundTableRecord{0x9A4Du, 9u, {0x3000u, 0x0001u, 0x3800u, 0x0001u,
                                         0x4000u, 0x0001u, 0x0800u, 0x0001u,
                                         0x1000u, 0x0001u, 0x1800u, 0x0001u,
                                         0x2000u, 0x0001u, 0x2800u, 0x0001u,
                                         0x3000u, 0x0001u, 0x0000u, 0x0000u}},
          // [26] DS:0x9A80 (data_0:0x21490) - PlayerShoot (priority 1)
          SoundTableRecord{
              0x9A80u,
              1u,
              {0x2000u, 0x0001u, 0x1E00u, 0x0001u, 0x0000u, 0x0000u}},
          // [27] DS:0x9D3F (data_0:0x2174F) - MainMenuTheme (priority 1)
          SoundTableRecord{
              0x9D3Fu,
              1u,
              {0x1C48u, 0x0002u, 0x17C8u, 0x0005u, 0x12E0u, 0x0002u, 0x0FDFu,
               0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x1C48u, 0x0002u,
               0x17C8u, 0x0004u, 0x12E0u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u,
               0x0007u, 0x12E0u, 0x0005u, 0x1530u, 0x0002u, 0x17C8u, 0x0004u,
               0x1530u, 0x000Eu, 0x1AB1u, 0x0005u, 0x1C48u, 0x0002u, 0x1FBEu,
               0x0004u, 0x1C48u, 0x000Fu, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u,
               0x17C8u, 0x0002u, 0x1530u, 0x0006u, 0x17C8u, 0x0005u, 0x1AB1u,
               0x0007u, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0003u,
               0x1530u, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u,
               0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Fu, 0x11D1u, 0x0005u,
               0x12E0u, 0x0002u, 0x1530u, 0x0004u, 0x1530u, 0x0006u, 0x12E0u,
               0x0003u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0002u,
               0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu,
               0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u,
               0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u,
               0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u,
               0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u,
               0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u,
               0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu,
               0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au,
               0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [28] DS:0xAAC0 (data_0:0x224D0) - ModalPromptBeep (priority 9)
          SoundTableRecord{0xAAC0u,
                           9u,
                           {0x03E8u, 0x0001u, 0x0001u, 0x0001u, 0x03E8u,
                            0x0001u, 0x0001u, 0x0001u, 0x03E8u, 0x0001u,
                            0x0000u, 0x0000u}},
          // [29] DS:0xAC3A (data_0:0x2264A) - IntroFlashA (priority 9)
          SoundTableRecord{
              0xAC3Au,
              9u,
              {0x03E8u, 0x0001u, 0x000Au, 0x0001u, 0x03E8u, 0x0001u, 0x000Au,
               0x0007u, 0x03E8u, 0x0001u, 0x000Au, 0x0001u, 0x03E8u, 0x0001u,
               0x000Au, 0x0007u, 0x03E8u, 0x0001u, 0x000Au, 0x0001u, 0x03E8u,
               0x0001u, 0x000Au, 0x0007u, 0x03E8u, 0x0001u, 0x000Au, 0x0001u,
               0x03E8u, 0x0001u, 0x0000u, 0x0000u}},
          // [30] DS:0xAC7A (data_0:0x2268A) - IntroOverlay (priority 9)
          SoundTableRecord{0xAC7Au,
                           9u,
                           {0x03E8u, 0x0001u, 0x0001u, 0x0001u, 0x03E8u,
                            0x0001u, 0x0001u, 0x0001u, 0x03E8u, 0x0001u,
                            0x0000u, 0x0000u}},
          // [31] DS:0xAC92 (data_0:0x226A2) - IntroFlashB (priority 8)
          SoundTableRecord{
              0xAC92u,
              8u,
              {0x4DAEu, 0x0001u, 0x000Au, 0x0001u, 0x54BEu, 0x0001u, 0x000Au,
               0x0001u, 0x54BEu, 0x0001u, 0x000Au, 0x0001u, 0x54BEu, 0x0001u,
               0x000Au, 0x0001u, 0x4DAEu, 0x0001u, 0x000Au, 0x0001u, 0x3E25u,
               0x0001u, 0x000Au, 0x0001u, 0x4DAEu, 0x0001u, 0x54BEu, 0x0001u,
               0x000Au, 0x0001u, 0x0000u, 0x0000u}},
          // [32] DS:0x00E7 (data_0:0x17AF7) - TitleAndIntroThemePhrase01
          // (priority 1)
          SoundTableRecord{
              0x00E7u,
              1u,
              {0x1530u, 0x0003u, 0x1530u, 0x0006u, 0x1530u, 0x0003u, 0x1530u,
               0x0003u, 0x1530u, 0x0003u, 0x17C8u, 0x0006u, 0x1AB1u, 0x0006u,
               0x1C48u, 0x0006u, 0x1FBEu, 0x0003u, 0x1C48u, 0x0003u, 0x1AB1u,
               0x0006u, 0x17C8u, 0x0003u, 0x17C8u, 0x0005u, 0x17C8u, 0x0003u,
               0x17C8u, 0x0003u, 0x17C8u, 0x0003u, 0x1AB1u, 0x0006u, 0x1C48u,
               0x0006u, 0x1FBEu, 0x0006u, 0x1FBEu, 0x0003u, 0x1C48u, 0x0003u,
               0x1AB1u, 0x0006u, 0x1530u, 0x0003u, 0x1530u, 0x0005u, 0x1530u,
               0x0003u, 0x1530u, 0x0003u, 0x1530u, 0x0003u, 0x17C8u, 0x0006u,
               0x1AB1u, 0x0007u, 0x1C48u, 0x000Cu, 0x1530u, 0x0006u, 0x17C8u,
               0x0003u, 0x1AB1u, 0x0006u, 0x1C48u, 0x0003u, 0x1FBEu, 0x0009u,
               0x1AB1u, 0x0003u, 0x1C48u, 0x0006u, 0x1FBEu, 0x000Cu, 0x1530u,
               0x000Eu, 0x17C8u, 0x0003u, 0x1AB1u, 0x0003u, 0x1C48u, 0x0003u,
               0x1AB1u, 0x000Du, 0x1FBEu, 0x000Du, 0x17C8u, 0x000Fu, 0x1AB1u,
               0x0003u, 0x1C48u, 0x0003u, 0x1FBEu, 0x0003u, 0x1C48u, 0x000Du,
               0x23A1u, 0x000Du, 0x1530u, 0x0010u, 0x17C8u, 0x0003u, 0x1AB1u,
               0x0003u, 0x1C48u, 0x0003u, 0x1AB1u, 0x000Du, 0x1FBEu, 0x000Bu,
               0x1530u, 0x0006u, 0x17C8u, 0x0003u, 0x1AB1u, 0x0006u, 0x1C48u,
               0x0003u, 0x1FBEu, 0x000Au, 0x1AB1u, 0x0003u, 0x1C48u, 0x0006u,
               0x1FBEu, 0x000Au, 0x0000u, 0x0000u}},
          // [33] DS:0x9D4B (data_0:0x2175B) - MainMenuThemePhrase01 (priority
          // 1)
          SoundTableRecord{
              0x9D4Bu,
              1u,
              {0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x1C48u,
               0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0003u, 0x0FDFu, 0x0006u,
               0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u, 0x0002u, 0x17C8u,
               0x0004u, 0x1530u, 0x000Eu, 0x1AB1u, 0x0005u, 0x1C48u, 0x0002u,
               0x1FBEu, 0x0004u, 0x1C48u, 0x000Fu, 0x1C48u, 0x0002u, 0x1AB1u,
               0x0004u, 0x17C8u, 0x0002u, 0x1530u, 0x0006u, 0x17C8u, 0x0005u,
               0x1AB1u, 0x0007u, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u,
               0x0003u, 0x1530u, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u,
               0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Fu, 0x11D1u,
               0x0005u, 0x12E0u, 0x0002u, 0x1530u, 0x0004u, 0x1530u, 0x0006u,
               0x12E0u, 0x0003u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u,
               0x0002u, 0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u,
               0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u,
               0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u,
               0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u,
               0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u,
               0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u,
               0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u,
               0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu,
               0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [34] DS:0x9D57 (data_0:0x21767) - MainMenuThemePhrase02 (priority
          // 1)
          SoundTableRecord{
              0x9D57u,
              1u,
              {0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0003u, 0x0FDFu,
               0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u, 0x0002u,
               0x17C8u, 0x0004u, 0x1530u, 0x000Eu, 0x1AB1u, 0x0005u, 0x1C48u,
               0x0002u, 0x1FBEu, 0x0004u, 0x1C48u, 0x000Fu, 0x1C48u, 0x0002u,
               0x1AB1u, 0x0004u, 0x17C8u, 0x0002u, 0x1530u, 0x0006u, 0x17C8u,
               0x0005u, 0x1AB1u, 0x0007u, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u,
               0x17C8u, 0x0003u, 0x1530u, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u,
               0x0005u, 0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Fu,
               0x11D1u, 0x0005u, 0x12E0u, 0x0002u, 0x1530u, 0x0004u, 0x1530u,
               0x0006u, 0x12E0u, 0x0003u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0006u,
               0x11D1u, 0x0002u, 0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u,
               0x0003u, 0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u,
               0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u,
               0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u,
               0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u,
               0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u,
               0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u,
               0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du,
               0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [35] DS:0x9D63 (data_0:0x21773) - MainMenuThemePhrase03 (priority
          // 1)
          SoundTableRecord{
              0x9D63u,
              1u,
              {0x0FDFu, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u,
               0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Eu, 0x1AB1u, 0x0005u,
               0x1C48u, 0x0002u, 0x1FBEu, 0x0004u, 0x1C48u, 0x000Fu, 0x1C48u,
               0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0002u, 0x1530u, 0x0006u,
               0x17C8u, 0x0005u, 0x1AB1u, 0x0007u, 0x1C48u, 0x0002u, 0x1AB1u,
               0x0004u, 0x17C8u, 0x0003u, 0x1530u, 0x0006u, 0x11D1u, 0x0007u,
               0x12E0u, 0x0005u, 0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u,
               0x000Fu, 0x11D1u, 0x0005u, 0x12E0u, 0x0002u, 0x1530u, 0x0004u,
               0x1530u, 0x0006u, 0x12E0u, 0x0003u, 0x11D1u, 0x0003u, 0x0FDFu,
               0x0006u, 0x11D1u, 0x0002u, 0x12E0u, 0x0003u, 0x12E0u, 0x0006u,
               0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu,
               0x0003u, 0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u,
               0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u,
               0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u,
               0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu,
               0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u,
               0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u,
               0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [36] DS:0x9D6F (data_0:0x2177F) - MainMenuThemePhrase04 (priority
          // 1)
          SoundTableRecord{
              0x9D6Fu,
              1u,
              {0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Eu, 0x1AB1u,
               0x0005u, 0x1C48u, 0x0002u, 0x1FBEu, 0x0004u, 0x1C48u, 0x000Fu,
               0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0002u, 0x1530u,
               0x0006u, 0x17C8u, 0x0005u, 0x1AB1u, 0x0007u, 0x1C48u, 0x0002u,
               0x1AB1u, 0x0004u, 0x17C8u, 0x0003u, 0x1530u, 0x0006u, 0x11D1u,
               0x0007u, 0x12E0u, 0x0005u, 0x1530u, 0x0002u, 0x17C8u, 0x0004u,
               0x1530u, 0x000Fu, 0x11D1u, 0x0005u, 0x12E0u, 0x0002u, 0x1530u,
               0x0004u, 0x1530u, 0x0006u, 0x12E0u, 0x0003u, 0x11D1u, 0x0003u,
               0x0FDFu, 0x0006u, 0x11D1u, 0x0002u, 0x12E0u, 0x0003u, 0x12E0u,
               0x0006u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0E24u, 0x0006u,
               0x0FDFu, 0x0003u, 0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu,
               0x0002u, 0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u,
               0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u,
               0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u,
               0x0FDFu, 0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u,
               0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu,
               0x1C48u, 0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u,
               0x0000u}},
          // [37] DS:0x9D7B (data_0:0x2178B) - MainMenuThemePhrase05 (priority
          // 1)
          SoundTableRecord{
              0x9D7Bu,
              1u,
              {0x1AB1u, 0x0005u, 0x1C48u, 0x0002u, 0x1FBEu, 0x0004u, 0x1C48u,
               0x000Fu, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0002u,
               0x1530u, 0x0006u, 0x17C8u, 0x0005u, 0x1AB1u, 0x0007u, 0x1C48u,
               0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0003u, 0x1530u, 0x0006u,
               0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u, 0x0002u, 0x17C8u,
               0x0004u, 0x1530u, 0x000Fu, 0x11D1u, 0x0005u, 0x12E0u, 0x0002u,
               0x1530u, 0x0004u, 0x1530u, 0x0006u, 0x12E0u, 0x0003u, 0x11D1u,
               0x0003u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0002u, 0x12E0u, 0x0003u,
               0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0E24u,
               0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u, 0x11D1u, 0x0006u,
               0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u,
               0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u,
               0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u,
               0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u,
               0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u,
               0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u,
               0x0000u, 0x0000u}},
          // [38] DS:0x9D87 (data_0:0x21797) - MainMenuThemePhrase06 (priority
          // 1)
          SoundTableRecord{
              0x9D87u,
              1u,
              {0x1C48u, 0x000Fu, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u,
               0x0002u, 0x1530u, 0x0006u, 0x17C8u, 0x0005u, 0x1AB1u, 0x0007u,
               0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0003u, 0x1530u,
               0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u, 0x0002u,
               0x17C8u, 0x0004u, 0x1530u, 0x000Fu, 0x11D1u, 0x0005u, 0x12E0u,
               0x0002u, 0x1530u, 0x0004u, 0x1530u, 0x0006u, 0x12E0u, 0x0003u,
               0x11D1u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0002u, 0x12E0u,
               0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0003u,
               0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u, 0x11D1u,
               0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u, 0x000Eu,
               0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu,
               0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u,
               0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u, 0x0BE4u,
               0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u,
               0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au, 0x1C48u,
               0x0009u, 0x0000u, 0x0000u}},
          // [39] DS:0x9D93 (data_0:0x217A3) - MainMenuThemePhrase07 (priority
          // 1)
          SoundTableRecord{
              0x9D93u,
              1u,
              {0x17C8u, 0x0002u, 0x1530u, 0x0006u, 0x17C8u, 0x0005u, 0x1AB1u,
               0x0007u, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u, 0x0003u,
               0x1530u, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u, 0x1530u,
               0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Fu, 0x11D1u, 0x0005u,
               0x12E0u, 0x0002u, 0x1530u, 0x0004u, 0x1530u, 0x0006u, 0x12E0u,
               0x0003u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0002u,
               0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu,
               0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u,
               0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u,
               0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u,
               0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u,
               0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u,
               0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu,
               0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au,
               0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [40] DS:0x9D9F (data_0:0x217AF) - MainMenuThemePhrase08 (priority
          // 1)
          SoundTableRecord{
              0x9D9Fu,
              1u,
              {0x1AB1u, 0x0007u, 0x1C48u, 0x0002u, 0x1AB1u, 0x0004u, 0x17C8u,
               0x0003u, 0x1530u, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u, 0x0005u,
               0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Fu, 0x11D1u,
               0x0005u, 0x12E0u, 0x0002u, 0x1530u, 0x0004u, 0x1530u, 0x0006u,
               0x12E0u, 0x0003u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u,
               0x0002u, 0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u,
               0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u,
               0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u,
               0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u,
               0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u,
               0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u,
               0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u,
               0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu,
               0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [41] DS:0x9DAB (data_0:0x217BB) - MainMenuThemePhrase09 (priority
          // 1)
          SoundTableRecord{
              0x9DABu,
              1u,
              {0x17C8u, 0x0003u, 0x1530u, 0x0006u, 0x11D1u, 0x0007u, 0x12E0u,
               0x0005u, 0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u, 0x000Fu,
               0x11D1u, 0x0005u, 0x12E0u, 0x0002u, 0x1530u, 0x0004u, 0x1530u,
               0x0006u, 0x12E0u, 0x0003u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0006u,
               0x11D1u, 0x0002u, 0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u,
               0x0003u, 0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u,
               0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u,
               0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u,
               0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u,
               0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u,
               0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u,
               0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du,
               0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [42] DS:0x9DB7 (data_0:0x217C7) - MainMenuThemePhrase10 (priority
          // 1)
          SoundTableRecord{
              0x9DB7u,
              1u,
              {0x12E0u, 0x0005u, 0x1530u, 0x0002u, 0x17C8u, 0x0004u, 0x1530u,
               0x000Fu, 0x11D1u, 0x0005u, 0x12E0u, 0x0002u, 0x1530u, 0x0004u,
               0x1530u, 0x0006u, 0x12E0u, 0x0003u, 0x11D1u, 0x0003u, 0x0FDFu,
               0x0006u, 0x11D1u, 0x0002u, 0x12E0u, 0x0003u, 0x12E0u, 0x0006u,
               0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu,
               0x0003u, 0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u,
               0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u,
               0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u,
               0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu,
               0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u,
               0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u,
               0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [43] DS:0x9DC3 (data_0:0x217D3) - MainMenuThemePhrase11 (priority
          // 1)
          SoundTableRecord{
              0x9DC3u,
              1u,
              {0x1530u, 0x000Fu, 0x11D1u, 0x0005u, 0x12E0u, 0x0002u, 0x1530u,
               0x0004u, 0x1530u, 0x0006u, 0x12E0u, 0x0003u, 0x11D1u, 0x0003u,
               0x0FDFu, 0x0006u, 0x11D1u, 0x0002u, 0x12E0u, 0x0003u, 0x12E0u,
               0x0006u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0E24u, 0x0006u,
               0x0FDFu, 0x0003u, 0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu,
               0x0002u, 0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u,
               0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u,
               0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u,
               0x0FDFu, 0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u,
               0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu,
               0x1C48u, 0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u,
               0x0000u}},
          // [44] DS:0x9DCF (data_0:0x217DF) - MainMenuThemePhrase12 (priority
          // 1)
          SoundTableRecord{
              0x9DCFu,
              1u,
              {0x1530u, 0x0004u, 0x1530u, 0x0006u, 0x12E0u, 0x0003u, 0x11D1u,
               0x0003u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0002u, 0x12E0u, 0x0003u,
               0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0003u, 0x0E24u,
               0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u, 0x11D1u, 0x0006u,
               0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u,
               0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u,
               0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u,
               0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u,
               0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u,
               0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u,
               0x0000u, 0x0000u}},
          // [45] DS:0x9DDB (data_0:0x217EB) - MainMenuThemePhrase13 (priority
          // 1)
          SoundTableRecord{
              0x9DDBu,
              1u,
              {0x11D1u, 0x0003u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0002u, 0x12E0u,
               0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu, 0x0003u,
               0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u, 0x11D1u,
               0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u, 0x000Eu,
               0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu,
               0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u,
               0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u, 0x0BE4u,
               0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u,
               0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au, 0x1C48u,
               0x0009u, 0x0000u, 0x0000u}},
          // [46] DS:0x9DE7 (data_0:0x217F7) - MainMenuThemePhrase14 (priority
          // 1)
          SoundTableRecord{
              0x9DE7u,
              1u,
              {0x12E0u, 0x0003u, 0x12E0u, 0x0006u, 0x11D1u, 0x0003u, 0x0FDFu,
               0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u, 0x0003u,
               0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u, 0x0D59u,
               0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u, 0x0002u,
               0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u,
               0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u,
               0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu,
               0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au,
               0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [47] DS:0x9DF3 (data_0:0x21803) - MainMenuThemePhrase15 (priority
          // 1)
          SoundTableRecord{
              0x9DF3u,
              1u,
              {0x0FDFu, 0x0003u, 0x0E24u, 0x0006u, 0x0FDFu, 0x0003u, 0x11D1u,
               0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0004u,
               0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u, 0x12E0u,
               0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u, 0x0007u,
               0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u,
               0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u,
               0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu,
               0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [48] DS:0x9DFF (data_0:0x2180F) - MainMenuThemePhrase16 (priority
          // 1)
          SoundTableRecord{
              0x9DFFu,
              1u,
              {0x11D1u, 0x0003u, 0x11D1u, 0x0006u, 0x0FDFu, 0x0002u, 0x0E24u,
               0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u, 0x0004u,
               0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u, 0x12E0u,
               0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u,
               0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u,
               0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du,
               0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [49] DS:0x9E0B (data_0:0x2181B) - MainMenuThemePhrase17 (priority
          // 1)
          SoundTableRecord{
              0x9E0Bu,
              1u,
              {0x0E24u, 0x0004u, 0x0D59u, 0x000Eu, 0x1C48u, 0x0002u, 0x17C8u,
               0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u, 0x11D1u, 0x0004u,
               0x12E0u, 0x0007u, 0x12E0u, 0x0002u, 0x11D1u, 0x0004u, 0x0FDFu,
               0x0002u, 0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u, 0x0005u,
               0x0E24u, 0x0002u, 0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u,
               0x000Du, 0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [50] DS:0x9E17 (data_0:0x21827) - MainMenuThemePhrase18 (priority
          // 1)
          SoundTableRecord{
              0x9E17u,
              1u,
              {0x17C8u, 0x0004u, 0x12E0u, 0x0002u, 0x0FDFu, 0x0006u,
               0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u, 0x0002u,
               0x11D1u, 0x0004u, 0x0FDFu, 0x0002u, 0x0E24u, 0x0006u,
               0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u,
               0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du,
               0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [51] DS:0x9E23 (data_0:0x21833) - MainMenuThemePhrase19 (priority
          // 1)
          SoundTableRecord{
              0x9E23u, 1u, {0x11D1u, 0x0004u, 0x12E0u, 0x0007u, 0x12E0u,
                            0x0002u, 0x11D1u, 0x0004u, 0x0FDFu, 0x0002u,
                            0x0E24u, 0x0006u, 0x0BE4u, 0x0007u, 0x0C99u,
                            0x0005u, 0x0E24u, 0x0002u, 0x0FDFu, 0x0004u,
                            0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu,
                            0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [52] DS:0x9E2F (data_0:0x2183F) - MainMenuThemePhrase20 (priority
          // 1)
          SoundTableRecord{0x9E2Fu, 1u, {0x11D1u, 0x0004u, 0x0FDFu, 0x0002u,
                                         0x0E24u, 0x0006u, 0x0BE4u, 0x0007u,
                                         0x0C99u, 0x0005u, 0x0E24u, 0x0002u,
                                         0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu,
                                         0x1C48u, 0x000Du, 0x1FBEu, 0x000Au,
                                         0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [53] DS:0x9E3B (data_0:0x2184B) - MainMenuThemePhrase21 (priority
          // 1)
          SoundTableRecord{
              0x9E3Bu,
              1u,
              {0x0BE4u, 0x0007u, 0x0C99u, 0x0005u, 0x0E24u, 0x0002u, 0x0FDFu,
               0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu, 0x000Au,
               0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [54] DS:0x9E47 (data_0:0x21857) - MainMenuThemePhrase22 (priority
          // 1)
          SoundTableRecord{
              0x9E47u,
              1u,
              {0x0FDFu, 0x0004u, 0x0E24u, 0x000Fu, 0x1C48u, 0x000Du, 0x1FBEu,
               0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
          // [55] DS:0x9E53 (data_0:0x21863) - MainMenuThemePhrase23 (priority
          // 1)
          SoundTableRecord{
              0x9E53u,
              1u,
              {0x1FBEu, 0x000Au, 0x1C48u, 0x0009u, 0x0000u, 0x0000u}},
      }};
  return kTable;
}

bool read_env_bool(const char *name) {
  const char *value = std::getenv(name);
  return value != nullptr && (*value == '1' || *value == 't' || *value == 'T' ||
                              *value == 'y' || *value == 'Y');
}

#ifdef COMIC2_USE_SDL2
class Sdl2ToneAudioBackend final : public IAudioBackend {
public:
  bool initialize() override {
    if (available_) {
      return true;
    }
    if (read_env_bool("COMIC2_DISABLE_AUDIO")) {
      return false;
    }

    if (SDL_WasInit(SDL_INIT_AUDIO) == 0) {
      if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        return false;
      }
      owns_sdl_audio_subsystem_ = true;
    }

    SDL_AudioSpec desired{};
    desired.freq = 44100;
    desired.format = AUDIO_S16SYS;
    desired.channels = 1;
    desired.samples = 1024;
    desired.callback = nullptr;

    device_id_ = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained_spec_, 0);
    if (device_id_ == 0) {
      return false;
    }

    SDL_PauseAudioDevice(device_id_, 0);
    available_ = true;
    return true;
  }

  void enqueue_event(AudioEvent event) override {
    ++events_enqueued_;
    if (event == AudioEvent::StartupChime || event == AudioEvent::MenuTheme ||
        event == AudioEvent::VictoryFanfare) {
      sound_driver_.stop();
    }
    const SoundStream stream = make_stream_for_event(event);
    const std::uint8_t prev_priority = sound_driver_.current_priority();
    const bool was_playing = sound_driver_.is_playing();
    sound_driver_.play(stream, stream.priority);
    if (!available_ || device_id_ == 0) {
      return;
    }
    if (!was_playing || stream.priority >= prev_priority) {
      SDL_ClearQueuedAudio(device_id_);
      phase_ = 0.0;
    }
  }

  void stop() override {
    sound_driver_.stop();
    phase_ = 0.0;
    if (available_ && device_id_ != 0) {
      SDL_ClearQueuedAudio(device_id_);
    }
  }

  void update() override {
    if (!available_ || device_id_ == 0) {
      return;
    }

    // Keep queued data bounded to avoid unbounded audio backlog.
    const int sample_rate =
        obtained_spec_.freq > 0 ? obtained_spec_.freq : 44100;
    const Uint32 queued = SDL_GetQueuedAudioSize(device_id_);
    const Uint32 max_queued_bytes =
        static_cast<Uint32>(sample_rate * sizeof(std::int16_t));
    if (queued > max_queued_bytes) {
      SDL_ClearQueuedAudio(device_id_);
    }

    // Each game frame tick is ~110 ms, corresponding to 2 PIT timer ticks at
    // ~18.2 Hz (isr_timer_sound_int08 divides 18.2 Hz by 2 for game_tick_flag).
    // Continuously advance SoundDriver::tick() at the 18.2 Hz PIT cadence.
    for (int step = 0; step < 2 && sound_driver_.is_playing(); ++step) {
      pump_pit_tick();
    }
  }

  void shutdown() override {
    sound_driver_.stop();
    phase_ = 0.0;
    if (device_id_ != 0) {
      SDL_CloseAudioDevice(device_id_);
      device_id_ = 0;
    }
    available_ = false;

    if (owns_sdl_audio_subsystem_) {
      SDL_QuitSubSystem(SDL_INIT_AUDIO);
      owns_sdl_audio_subsystem_ = false;
    }
  }

  bool is_available() const override { return available_; }
  std::size_t events_enqueued() const override { return events_enqueued_; }

  ~Sdl2ToneAudioBackend() override { shutdown(); }

private:
  void pump_pit_tick() {
    if (!sound_driver_.is_playing()) {
      return;
    }
    const std::uint16_t divisor = sound_driver_.tick();
    if (divisor == 0U) {
      phase_ = 0.0;
      return;
    }
    const int sample_rate =
        obtained_spec_.freq > 0 ? obtained_spec_.freq : 44100;
    const int total_sample_count = std::max(
        1, static_cast<int>(std::lround(static_cast<double>(sample_rate) /
                                        (1193180.0 / 65536.0))));
    std::vector<std::int16_t> pcm(static_cast<std::size_t>(total_sample_count),
                                  0);
    if (divisor < 0x0040U) {
      phase_ = 0.0;
      SDL_QueueAudio(device_id_, pcm.data(),
                     static_cast<Uint32>(pcm.size() * sizeof(std::int16_t)));
      return;
    }
    const double frequency = 1193180.0 / static_cast<double>(divisor);
    const double phase_step = frequency / static_cast<double>(sample_rate);
    constexpr std::int16_t kAmplitude = 12000;
    for (int i = 0; i < total_sample_count; ++i) {
      pcm[static_cast<std::size_t>(i)] =
          (phase_ < 0.5) ? kAmplitude : static_cast<std::int16_t>(-kAmplitude);
      phase_ += phase_step;
      phase_ -= std::floor(phase_);
    }
    SDL_QueueAudio(device_id_, pcm.data(),
                   static_cast<Uint32>(pcm.size() * sizeof(std::int16_t)));
  }

  bool available_ = false;
  bool owns_sdl_audio_subsystem_ = false;
  std::size_t events_enqueued_ = 0;
  double phase_ = 0.0;
  SoundDriver sound_driver_;
  SDL_AudioDeviceID device_id_ = 0;
  SDL_AudioSpec obtained_spec_{};
};
#endif

std::uint8_t get_sound_priority_for_event(AudioEvent event,
                                          std::uint8_t table_priority) {
  if (event == AudioEvent::WaterfallDoor) {
    return 9U;
  }
  return table_priority;
}

} // namespace

std::size_t get_authentic_sound_table_size() {
  return get_authentic_sound_table().size();
}

SoundStream get_authentic_sound_stream_by_index(std::size_t index) {
  const auto &table = get_authentic_sound_table();
  if (index >= table.size()) {
    return SoundStream{};
  }
  return SoundStream{table[index].words, table[index].priority};
}

std::uint16_t get_authentic_sound_offset_by_index(std::size_t index) {
  const auto &table = get_authentic_sound_table();
  if (index >= table.size()) {
    return 0U;
  }
  return table[index].offset;
}

SoundStream make_stream_from_offset(std::uint16_t stream_offset) {
  const auto &table = get_authentic_sound_table();
  const auto it = std::find_if(table.begin(), table.end(),
                               [stream_offset](const auto &entry) {
                                 return entry.offset == stream_offset;
                               });
  if (it != table.end()) {
    return SoundStream{it->words, it->priority};
  }
  return SoundStream{{0x01C0u, 0x0003u, 0x0000u, 0x0000u}, 1U};
}

std::uint16_t get_sound_offset_for_event(AudioEvent event) {
  switch (event) {
  case AudioEvent::StartupChime:
    return kSoundOffsetTitleTheme;
  case AudioEvent::Jump:
    return kSoundOffsetJumpStart;
  case AudioEvent::JumpTruncate:
    return kSoundOffsetJumpTruncate;
  case AudioEvent::Hazard:
    return kSoundOffsetPlayerHurt;
  case AudioEvent::Shoot:
    return kSoundOffsetPlayerShoot;
  case AudioEvent::Hit:
    return kSoundOffsetPlayerHurt;
  case AudioEvent::PlayerDematerialize:
    return kSoundOffsetPlayerDematerialize;
  case AudioEvent::EnemyHit:
    return kSoundOffsetEnemyHit;
  case AudioEvent::EnemyDefeat:
    return kSoundOffsetEnemyDefeat;
  case AudioEvent::BossDamage:
    return kSoundOffsetBossDamage;
  case AudioEvent::Pickup:
    return kSoundOffsetItemPickup;
  case AudioEvent::ExtraLife:
    return kSoundOffsetExtraLife;
  case AudioEvent::Death:
    return kSoundOffsetPlayerDeath;
  case AudioEvent::LevelStart:
    return kSoundOffsetLevelWave;
  case AudioEvent::DoorOpen:
    return kSoundOffsetRevealWipe;
  case AudioEvent::Teleport:
    return kSoundOffsetTeleportWave;
  case AudioEvent::MenuTheme:
    return kSoundOffsetMainMenuTheme;
  case AudioEvent::VictoryFanfare:
    return kSoundOffsetVictoryFanfare;
  case AudioEvent::ModalPrompt:
    return kSoundOffsetModalPromptBeep;
  case AudioEvent::IntroFlash:
    return kSoundOffsetIntroFlashA;
  case AudioEvent::IntroOverlay:
    return kSoundOffsetIntroOverlay;
  case AudioEvent::IntroFlashB:
    return kSoundOffsetIntroFlashB;
  case AudioEvent::ItemActivate:
    return kSoundOffsetItemActivate;
  case AudioEvent::TimedOverlayStart:
    return kSoundOffsetTimedOverlay;
  case AudioEvent::WaterSplashIn:
    return kSoundOffsetRoomTransition;
  case AudioEvent::WaterSplashOut:
    return kSoundOffsetLadderClimb;
  case AudioEvent::WaterfallDoor:
    return kSoundOffsetRoomTransition;
  case AudioEvent::TeleportBeamIn:
    return kSoundOffsetDoorEnter;
  case AudioEvent::TeleportBeamOut:
    return kSoundOffsetDoorExit;
  case AudioEvent::TransientBreak:
    return kSoundOffsetTransientBreak;
  case AudioEvent::InventoryFull:
    return kSoundOffsetInventoryFull;
  case AudioEvent::SpecialRoomItem:
    return kSoundOffsetSpecialRoomItem;
  case AudioEvent::SpecialEvent:
    return kSoundOffsetSpecialEvent;
  case AudioEvent::CrystalShatter:
    return kSoundOffsetStackedSpriteRise;
  }
  return kSoundOffsetLevelWave;
}

SoundStream make_stream_for_event(AudioEvent event) {
  SoundStream stream =
      make_stream_from_offset(get_sound_offset_for_event(event));
  stream.priority = get_sound_priority_for_event(event, stream.priority);
  if (stream.priority == 0U) {
    stream.priority = 1U;
  }
  return stream;
}

AudioSynthesizer::AudioSynthesizer(int sample_rate)
    : sample_rate_(sample_rate > 0 ? sample_rate : 44100) {}

std::vector<std::int16_t>
AudioSynthesizer::synthesize(const SoundStream &stream,
                             int sample_count) const {
  if (sample_count <= 0 || stream.words.empty()) {
    return {};
  }

  std::vector<std::int16_t> output(static_cast<std::size_t>(sample_count), 0);
  int written = 0;
  double phase = 0.0;
  constexpr std::int16_t kAmplitude = 12000;
  constexpr double kPitTickRateHz = 1193180.0 / 65536.0;

  for (std::size_t idx = 0;
       idx + 1 < stream.words.size() && written < sample_count; idx += 2) {
    const std::uint16_t divisor = stream.words[idx];
    const std::uint16_t duration_ticks =
        stream.words[idx + 1] == 0U ? 1U : stream.words[idx + 1];
    if (divisor == 0U) {
      break;
    }
    const double frequency = 1193180.0 / static_cast<double>(divisor);
    if (frequency <= 0.0) {
      break;
    }
    const double phase_step = frequency / static_cast<double>(sample_rate_);
    const int note_sample_count =
        std::max(1, static_cast<int>(std::lround(
                        static_cast<double>(sample_rate_) *
                        static_cast<double>(duration_ticks) / kPitTickRateHz)));
    const int to_write =
        std::min<int>(sample_count - written, note_sample_count);
    for (int i = 0; i < to_write; ++i) {
      output[static_cast<std::size_t>(written + i)] =
          (phase < 0.5) ? kAmplitude : static_cast<std::int16_t>(-kAmplitude);
      phase += phase_step;
      phase -= std::floor(phase);
    }
    written += to_write;
  }

  if (written == 0) {
    return {};
  }
  return output;
}

std::vector<std::int16_t>
AudioSynthesizer::synthesize(std::uint16_t divisor,
                             std::uint16_t duration_ticks) const {
  return synthesize_pit_samples(divisor, duration_ticks, sample_rate_);
}

void SoundDriver::play(const SoundStream &stream, std::uint8_t priority) {
  if (playing_ && priority < priority_) {
    return;
  }

  stream_ = stream;
  priority_ = std::max<std::uint8_t>(priority, stream.priority);

  current_divisor_ = 0;
  tick_remaining_ = 0;
  stream_index_ = 0;
  pending_initial_tick_ = false;
  playing_ = !stream_.words.empty();
  if (playing_) {
    load_next_pair();
  }
}

void SoundDriver::stop() {
  stream_ = SoundStream{};
  priority_ = 0;
  current_divisor_ = 0;
  tick_remaining_ = 0;
  stream_index_ = 0;
  pending_initial_tick_ = false;
  playing_ = false;
}

std::uint16_t SoundDriver::tick() {
  if (!playing_) {
    current_divisor_ = 0;
    return 0;
  }

  if (pending_initial_tick_) {
    pending_initial_tick_ = false;
    if (tick_remaining_ > 0) {
      --tick_remaining_;
    }
    return current_divisor_;
  }

  if (tick_remaining_ == 0) {
    load_next_pair();
    if (!playing_) {
      return 0;
    }
    pending_initial_tick_ = false;
  }

  if (tick_remaining_ > 0) {
    --tick_remaining_;
  }

  return current_divisor_;
}

bool SoundDriver::is_playing() const { return playing_; }

std::uint8_t SoundDriver::current_priority() const { return priority_; }

std::uint16_t SoundDriver::current_divisor() const { return current_divisor_; }

void SoundDriver::load_next_pair() {
  if (!playing_ || stream_.words.empty()) {
    current_divisor_ = 0;
    playing_ = false;
    return;
  }

  if (stream_index_ >= stream_.words.size()) {
    stop();
    return;
  }

  const std::uint16_t divisor = stream_.words[stream_index_];
  const std::size_t duration_index = stream_index_ + 1U;
  const std::uint16_t duration_ticks = duration_index < stream_.words.size()
                                           ? stream_.words[duration_index]
                                           : 0U;
  stream_index_ = duration_index + 1U;

  if (divisor == 0U) {
    stop();
    return;
  }

  current_divisor_ = divisor;
  tick_remaining_ = duration_ticks == 0U ? 1U : duration_ticks;
  pending_initial_tick_ = true;
}

std::vector<std::int16_t> synthesize_pit_samples(std::uint16_t divisor,
                                                 std::uint16_t duration_ticks,
                                                 int sample_rate) {
  if (sample_rate <= 0 || divisor == 0U) {
    return {};
  }

  const int frequency = static_cast<int>(1193180 / divisor);
  if (frequency <= 0) {
    return {};
  }

  const double cycle_samples = static_cast<double>(sample_rate) / frequency;
  const int cycle_length =
      std::max(1, static_cast<int>(std::lround(cycle_samples)));
  const int half_cycle =
      std::max(1, static_cast<int>(std::lround(cycle_samples / 2.0)));
  const int total_sample_count =
      std::max(1, static_cast<int>(std::lround(
                      static_cast<double>(sample_rate) *
                      std::max<std::uint16_t>(1U, duration_ticks) / 18.2)));

  std::vector<std::int16_t> samples(
      static_cast<std::size_t>(total_sample_count));
  constexpr int kAmplitude = 12000;

  for (int i = 0; i < total_sample_count; ++i) {
    const int phase = i % cycle_length;
    const bool high = phase < half_cycle;
    samples[static_cast<std::size_t>(i)] =
        high ? static_cast<std::int16_t>(kAmplitude)
             : static_cast<std::int16_t>(-kAmplitude);
  }

  return samples;
}

SoundPlaybackResult handle_sound_command(SoundPlaybackState &state,
                                         SoundCommand command,
                                         std::uint16_t stream_offset,
                                         std::uint16_t stream_segment,
                                         std::uint8_t priority) {
  SoundPlaybackResult result{.playing = state.is_playing,
                             .priority = state.priority};
  switch (command) {
  case SoundCommand::SetGateOn:
    state.gate_enabled = true;
    state.is_enabled = true;
    break;
  case SoundCommand::Play: {
    const SoundStream stream = make_stream_from_offset(stream_offset);
    const std::uint8_t effective_priority =
        priority > 0U ? priority : stream.priority;
    const bool replace =
        !state.is_playing || effective_priority >= state.priority;
    if (replace) {
      state.is_playing = true;
      state.is_enabled = true;
      state.priority = effective_priority;
      state.stream_offset = stream_offset;
      state.stream_segment = stream_segment;
      state.tick_remaining = 0;
      state.stream_index = 0;
      state.stream_words = stream.words;
    }
    break;
  }
  case SoundCommand::SetGateOff:
    state.gate_enabled = false;
    state.is_enabled = false;
    break;
  case SoundCommand::Stop:
    state.stop_requested = true;
    state.is_playing = false;
    state.priority = 0;
    state.tick_remaining = 0;
    state.stream_index = 0;
    break;
  case SoundCommand::Query:
    break;
  }

  result.playing = state.is_playing && state.is_enabled;
  result.priority = state.priority;
  return result;
}

std::vector<std::int16_t> synthesize_sound_samples(const SoundStream &stream,
                                                   int sample_rate,
                                                   int sample_count) {
  AudioSynthesizer synth(sample_rate);
  return synth.synthesize(stream, sample_count);
}

void advance_sound_stream(SoundPlaybackState &state, int sample_rate) {
  (void)sample_rate;
  if (!state.is_playing || !state.is_enabled) {
    return;
  }

  if (state.tick_remaining == 0) {
    if (state.stream_index + 1 >= state.stream_words.size()) {
      state.is_playing = false;
      state.priority = 0;
      state.tick_remaining = 0;
      return;
    }

    const std::uint16_t divisor = state.stream_words[state.stream_index];
    const std::uint16_t duration = state.stream_words[state.stream_index + 1];
    state.stream_index += 2;
    if (divisor == 0) {
      state.is_playing = false;
      state.priority = 0;
      state.tick_remaining = 0;
      return;
    }
    state.tick_remaining = duration == 0 ? 1 : duration;
    return;
  }

  if (state.tick_remaining > 0) {
    --state.tick_remaining;
  }
}

const char *to_string(AudioEvent event) noexcept {
  switch (event) {
  case AudioEvent::StartupChime:
    return "StartupChime";
  case AudioEvent::Jump:
    return "Jump";
  case AudioEvent::Hazard:
    return "Hazard";
  case AudioEvent::Shoot:
    return "Shoot";
  case AudioEvent::Hit:
    return "Hit";
  case AudioEvent::Pickup:
    return "Pickup";
  case AudioEvent::Death:
    return "Death";
  case AudioEvent::PlayerDematerialize:
    return "PlayerDematerialize";
  case AudioEvent::LevelStart:
    return "LevelStart";
  case AudioEvent::DoorOpen:
    return "DoorOpen";
  case AudioEvent::Teleport:
    return "Teleport";
  case AudioEvent::JumpTruncate:
    return "JumpTruncate";
  case AudioEvent::EnemyHit:
    return "EnemyHit";
  case AudioEvent::EnemyDefeat:
    return "EnemyDefeat";
  case AudioEvent::BossDamage:
    return "BossDamage";
  case AudioEvent::ExtraLife:
    return "ExtraLife";
  case AudioEvent::MenuTheme:
    return "MenuTheme";
  case AudioEvent::VictoryFanfare:
    return "VictoryFanfare";
  case AudioEvent::ModalPrompt:
    return "ModalPrompt";
  case AudioEvent::IntroFlash:
    return "IntroFlash";
  case AudioEvent::IntroOverlay:
    return "IntroOverlay";
  case AudioEvent::IntroFlashB:
    return "IntroFlashB";
  case AudioEvent::ItemActivate:
    return "ItemActivate";
  case AudioEvent::TimedOverlayStart:
    return "TimedOverlayStart";
  case AudioEvent::WaterSplashIn:
    return "WaterSplashIn";
  case AudioEvent::WaterSplashOut:
    return "WaterSplashOut";
  case AudioEvent::WaterfallDoor:
    return "WaterfallDoor";
  case AudioEvent::TeleportBeamIn:
    return "TeleportBeamIn";
  case AudioEvent::TeleportBeamOut:
    return "TeleportBeamOut";
  case AudioEvent::TransientBreak:
    return "TransientBreak";
  case AudioEvent::InventoryFull:
    return "InventoryFull";
  case AudioEvent::SpecialRoomItem:
    return "SpecialRoomItem";
  case AudioEvent::SpecialEvent:
    return "SpecialEvent";
  case AudioEvent::CrystalShatter:
    return "CrystalShatter";
  }
  return "Unknown";
}

void queue_audio_event(RuntimeState &state, AudioEvent event) {
  if (state.audio.mute || !state.audio.audio_enabled) {
    return;
  }
  state.audio.pending_events.push_back(event);
  const bool force_stop =
      (event == AudioEvent::StartupChime || event == AudioEvent::MenuTheme ||
       event == AudioEvent::VictoryFanfare);
  const std::uint16_t offset = get_sound_offset_for_event(event);
  const SoundStream stream = make_stream_from_offset(offset);
  const std::uint8_t priority =
      get_sound_priority_for_event(event, stream.priority);
  const bool accepted = force_stop || !state.audio.sound.is_playing ||
                        priority >= state.audio.sound.priority;
  state.audio.event_log.push_back(AudioEventLogEntry{
      .stream_offset = offset,
      .priority = priority,
      .event = event,
      .tick = state.cheats.tick_counter,
      .accepted = accepted,
  });
  if (state.audio.event_log.size() >
      AudioDispatchState::kMaxAudioEventLogEntries) {
    state.audio.event_log.erase(state.audio.event_log.begin());
  }
  if (state.cheats.debug_enabled && state.cheats.log_audio_to_stderr) {
    std::cerr << "[audio] tick=" << state.cheats.tick_counter
              << " event=" << to_string(event) << " offset=0x" << std::hex
              << std::uppercase << std::setw(4) << std::setfill('0') << offset
              << std::dec << " prio=" << static_cast<unsigned>(priority)
              << " accepted=" << (accepted ? 1 : 0) << "\n";
  }
  if (force_stop) {
    handle_sound_command(state.audio.sound, SoundCommand::Stop, 0U, 0U, 0U);
  }
  handle_sound_command(state.audio.sound, SoundCommand::Play, offset, 0x0000U,
                       priority);
}

void flush_audio_events(RuntimeState &state, IAudioBackend *backend) {
  if (backend == nullptr) {
    state.audio.pending_events.clear();
    return;
  }

  if (state.audio.sound.stop_requested) {
    state.audio.sound.stop_requested = false;
    backend->stop();
  }

  for (const auto event : state.audio.pending_events) {
    backend->enqueue_event(event);
  }
  state.audio.pending_events.clear();
}

bool NullAudioBackend::initialize() { return true; }

void NullAudioBackend::enqueue_event(AudioEvent event) {
  (void)event;
  ++events_enqueued_;
}

void NullAudioBackend::update() {}

void NullAudioBackend::shutdown() {}

bool NullAudioBackend::is_available() const { return false; }

std::size_t NullAudioBackend::events_enqueued() const {
  return events_enqueued_;
}

std::unique_ptr<IAudioBackend> make_default_audio_backend() {
#ifdef COMIC2_USE_SDL2
  auto sdl_backend = std::make_unique<Sdl2ToneAudioBackend>();
  if (sdl_backend->initialize()) {
    return sdl_backend;
  }
#endif
  auto null_backend = std::make_unique<NullAudioBackend>();
  null_backend->initialize();
  return null_backend;
}

std::uint8_t get_sound_priority_for_event(AudioEvent event,
                                          std::uint8_t table_priority) {
  if (event == AudioEvent::WaterfallDoor) {
    return 9U;
  }
  return table_priority;
}

} // namespace comic2
