# Captain Comic II: Original Assembly Player Movement Analysis & C++ Implementation Plan

This document provides a complete reverse-engineering specification of Captain Comic II's player movement, physics, collision, camera, and action systems from the 16-bit 8086 disassembly ([`reference/comic2/comic2_standalone.asm`](../reference/comic2/comic2_standalone.asm), verified against [`reference/original/unpacked.exe`](../reference/original/unpacked.exe)), compares it against the current C++ reimplementation, and breaks down the engineering work required to achieve 1:1 behavioral parity.

---

## Executive Summary

The current C++ player movement subsystem diverges substantially from the original DOS engine. Two historical reverse-engineering errors in earlier notes caused these divergences:

1. **Misidentified subroutines in [`PLAN.md`](../PLAN.md) (line 47):** `sub_2EDC` (`1000:2edc`, `player_process_controls`, actually **`handle_swimming_movement`**) was mistaken for general airborne movement, while `sub_2A10` (`1000:2a10`, `player_update_physics`, which is **jumping and falling**) was mistaken for grounded physics.
2. **Mislabeled `DS` variable comments in [`reference/comic2/comic2_data.asm`](../reference/comic2/comic2_data.asm):** Early heuristic comments assigned wrong names to `DS:0x0892..0x08B6` (for example, labeling `ds:0x0892` as `ds_invuln_ticks` instead of `comic_x_vel`, `ds:0x0898` as `ds_lives_remaining` instead of `comic_jump_counter`, `ds:0x089a` as `ds_shield_power` instead of `drop_through_ticks`, `ds:0x08ae` as `ds_boots_equipped` instead of `comic_state`, `ds:0x08b0` as `ds_lantern_equipped` instead of `tile_trigger_arm`, and `ds:0x08b2` as `ds_corkscrew_equipped` instead of `transient_slots`). Several of those mislabeled `DS` annotations were copied into [`include/comic2/game_state.hpp`](../include/comic2/game_state.hpp).

### Five Highest-Impact Divergences Breaking Gameplay Today

1. **Jump velocity is overwritten (`y_vel = -7`) instead of accumulated (`y_vel -= 7`):**
   - In DOS, holding Jump subtracts `7` from `comic_y_vel` on each jump-thrust tick while gravity adds `+5`, producing a **51 px (3.19-tile)** jump peak without boots and **70 px (4.375-tile)** with boots.
   - Current C++ overwrites `y_vel = -7` each tick and skips integration on the initiation tick, reaching only **30 px (1.875 tiles)** without boots—making standard 3-tile platforms unreachable.
2. **Horizontal movement in DOS is strictly 8-pixel grid-locked (`comic_x` is always a multiple of 8):**
   - In DOS, `comic_x_vel` (`ds:0x0892`, clamped to `[-5, +5]`) is a **momentum/inertia tick counter**, *not* a pixel-per-tick displacement. Every horizontal move—grounded, airborne, swimming, jetpack, ice, carrier, or minecart—steps `comic_x` by **`±8` px** with lateral wall collision (`1000:2d61` / `1000:309d`), room-edge transition checks (`1000:35de`), and horizontal camera deadzone scrolling.
   - Current C++ adds raw `x_vel` (`±1..±5`) directly to `player.x`, has **no horizontal wall collision at all**, and allows Comic to walk through walls and off the 8-pixel grid.
3. **Core movement modes and mechanics are missing:**
   - Swimming (`ds:0x089d`), Jetpack/Hover (`ds:0x08a6`), Down+Jump platform drop-through (`ds:0x089a`), one-way platform pass-through latch (`ds:0x089b`), grounded 1-tick turn-in-place, Stage 9 slippery/ice floor (`ds:0x9628`), Stage 2 carrier (`ds:0x0924`), Stage 9 minecart (`ds:0x092c`), and bouncer monster impulses (`1000:4e29..4f14`) are absent or stubbed out.
4. **Water vs. lethal hazard tile semantics are inverted/fabricated:**
   - In DOS, tiles in `(ds:0x0294, ds:0x0296]` (signed comparison; `0xFFFF` = `-1` disables water) are **water** that transition Comic into the 32×16 swimming state (`1000:2dc6`).
   - Current C++ ignores `ds:0x0296` and instead invents lethal `0xF0..0xFF` spike hazards that immediately kill Comic.
5. **Dispatcher, config, input, camera, and animation mismatches:**
   - `kDefaultMotion` in [`src/default_handlers.cpp`](../src/default_handlers.cpp) uses `PlayerMotionConfig{}` with `truncate_jump_on_release = false` and `accumulate_air_drift = false`.
   - `InputState` lacks `up_pressed` and conflates `Up` with Jump / Mode-Activate and `Down` with mode cycling.
   - Camera rigidly centers on Comic every tick instead of using the DOS horizontal (`[0x50, 0x70]` / `[0x50, 0x60]`) and vertical (`[0x30, 0x50]`) deadzones.
   - Walk animation advances every 8 ticks instead of every frame tick, and Y bounds clamp to `168` px instead of triggering pit death at `comic_y > room_height_pixels`.

---

## Part 1: Original 8086 Assembly Analysis (`comic2_standalone.asm`)

> **Label note:** Many function labels in `comic2_standalone.asm` come from an early heuristic naming pass and do not match their bodies (e.g., `player_check_ceiling_collision` at `1000:2bdc` is `move_player_left`; `player_do_jump` at `1000:2d61` is `tile_check_horizontal_step_clear`; `player_stop_jump` at `1000:2dc6` is `handle_water_entry_or_hazard`; `player_process_controls` at `1000:2edc` is `handle_swimming_movement`). Both the ASM label and verified role are listed throughout.

### 1.1 Timing, Hitbox Geometry, Viewport, and Tile Classification

* **Frame Rate (`isr_timer_sound_int08`, `1000:0683`, lines 866–905; `timer_delay_ticks`, `1000:027a`, line 385):**
  * Hardware PIT timer `INT 08h` fires at **18.2065 Hz** (~54.925 ms).
  * `cs:0x0246` increments each tick; when `cs:0x0246 >= 2`, `cs:0x0245` (`game_tick_flag`) is set to `1`, yielding a **~9.103 Hz** (~109.85 ms/frame) game tick.
  * `game_main_loop` ends with `timer_delay_ticks(1)` (`1000:2a07..2a0a`).
* **Playfield Viewport (`map_draw_background`, `1000:1d2c`; `vid_blit_planar_block`, `1000:7dbb`):**
  * **208 × 160 pixels** (`0xD0 × 0xA0`, 13 × 10 tiles of 16 × 16 px).
* **Player Hitbox Geometry:**
  * **On land / airborne / jetpack:** **16 × 32 pixels** (`[comic_x, comic_x + 15] × [comic_y, comic_y + 31]`).
  * **Swimming (`ds:0x089d == 1`):** **32 × 16 pixels** horizontal body. Water entry (`1000:2dc6`) transforms `(comic_x - 8, comic_y + 16)` (nudging `±8` if overlapping walls); water exit (`1000:2e4f` / `1000:2e96`) restores `(comic_x + 8, comic_y - 16)`.
* **Tile Lookup (`map_get_tile_at`, `1000:1cfe..1d2b`, lines 2011–2034):**
  * Converts pixel `(AX, BX)` to tile `(AX >> 4, BX >> 4)` (unsigned 16-bit shifts).
  * If `tile_y >= room_height_tiles` (`ds:0x029a`), returns `AX = 0x0100` (256), which is greater than all thresholds (passable open space) so Comic can fall out the bottom of a room.
  * Otherwise reads byte from `[tilemap_row_ptrs[tile_y] + tile_x]` (`ds:0x02a0`) into `AX` (zero-extended) and returns tile pointer in `BX`.
* **Signed 16-Bit Tile Thresholds (loaded from each stage's `.0` 6-byte header at `1000:1fa4`):**
  All tile comparisons use **signed** x86 branches (`jle`, `jg`, `jl`), which is critical because stages without water store `0xFFFF` (`-1` signed) in `ds:0x0296`:

| Threshold Range (Signed) | Classification | Behavior |
|---|---|---|
| `tile_id <= ds:0x0292` | **Solid wall / ceiling / non-droppable floor** | Blocks horizontal movement, ceiling rise, and landing; cannot be dropped through with `Down+Jump`. |
| `ds:0x0292 < tile_id <= ds:0x0294` | **One-way platform** | Blocks downward landing (`1000:2ae8`) and supports standing (`1000:2570`) when `can_land_on_platform == 1`; passable from below and sideways; droppable with `Down+Jump`. |
| `ds:0x0294 < tile_id <= ds:0x0296` | **Water** | Enters 32×16 swimming mode (`1000:2dc6`). When `ds:0x0296 == 0xFFFF` (`-1`), `(ds:0x0294, -1]` is empty (no water in stage). |
| `tile_id > ds:0x0296` (or `> ds:0x0294`) | **Passable air / background** | No collision. |

Verified `.0` thresholds across all shipped stage files (`reference/original/FR000.0`..`FR014.0`):

| Stage File | `ds:0x0292` (Wall/Ceil) | `ds:0x0294` (Floor) | `ds:0x0296` (Water Top) |
|---|---:|---:|---:|
| `FR000.0` | `28` (`0x1C`) | `42` (`0x2A`) | `51` (`0x33`) |
| `FR001.0` | `16` (`0x10`) | `19` (`0x13`) | `56` (`0x38`) |
| `FR002.0` | `17` (`0x11`) | `21` (`0x15`) | `-1` (`0xFFFF`, no water) |
| `FR003.0` | `24` (`0x18`) | `31` (`0x1F`) | `-1` (`0xFFFF`) |
| `FR005.0` | `3` (`0x03`) | `3` (`0x03`) | `7` (`0x07`) |
| `FR006.0` | `8` (`0x08`) | `31` (`0x1F`) | `-1` (`0xFFFF`) |
| `FR007.0` | `5` (`0x05`) | `5` (`0x05`) | `14` (`0x0E`) |
| `FR008.0` | `9` (`0x09`) | `12` (`0x0C`) | `-1` (`0xFFFF`) |
| `FR009.0` | `30` (`0x1E`) | `30` (`0x1E`) | `-1` (`0xFFFF`) |
| `FR010.0` | `16` (`0x10`) | `16` (`0x10`) | `23` (`0x17`) |
| `FR011.0` | `15` (`0x0F`) | `15` (`0x0F`) | `-1` (`0xFFFF`) |
| `FR012.0` | `13` (`0x0D`) | `13` (`0x0D`) | `-1` (`0xFFFF`) |
| `FR013.0` | `1` (`0x01`) | `6` (`0x06`) | `-1` (`0xFFFF`) |
| `FR014.0` | `11` (`0x0B`) | `13` (`0x0D`) | `-1` (`0xFFFF`) |

---

### 1.2 Verified `DS` / `CS` Movement State Table

Initial values below were verified directly from the `SEG_DATA` image inside `reference/original/unpacked.exe`.

| Address | Type / Init | Authentic Engine Role | Current C++ Status / Mislabeling |
|---|---|---|---|
| `cs:0x0245` | `u8` (`0`) | `game_tick_flag` (~9.1 Hz sync) | `read_bootstrap_frame_interval()` (~110 ms) |
| `cs:0x0258..0x025d` | `u8[6]` (`0`) | Live key/joystick states: Left (`258`), Right (`259`), Up (`25A`), Down (`25B`), Jump (`25C`), Fire (`25D`) | `InputState` missing `up_pressed`; `Up` conflated with Jump/ModeActivate |
| `cs:0x0061` | `u8` (`0`) | Last key-down scancode (edge events: Esc `250`, PgUp `255`, PgDn `256`, Home `257`, Enter `0x1c`) | Partial (`last_dos_scancode`) |
| `ds:0x021d..0x021f` | `u8[3]` (`0`) | Unlock flags: Wand (`21D`), Jetpack (`21E`), Pickaxe (`21F`) | `wand_equipped` exists; Jetpack/Pickaxe missing |
| `ds:0x0222` | `u16` (`0`) | Jetpack fuel in **packed BCD** (e.g., `0x0205` = 205; initialized/clamped to `>= 0x0205` at `1000:2286`) | `fuel` is binary `u8 = 25` |
| `ds:0x0291` | `u8` (`0`) | Stage 5 Room 3 teleport pedestal suppress flag | Not modeled |
| `ds:0x0292` | `i16` | Solid wall / ceiling tile threshold | `tile_ceiling_threshold` |
| `ds:0x0294` | `i16` | Solid floor / one-way platform threshold | `tile_hazard_bounds[0]` |
| `ds:0x0296` | `i16` | Water tile threshold (`-1` = none) | `tile_hazard_bounds[1]` (unused by movement) |
| `ds:0x0298..0x029e` | `u16[4]` | `room_w_tiles`, `room_h_tiles`, `room_w_px`, `room_h_px` | `room_grid.tile_w / tile_h` |
| `ds:0x06c2`, `0x06c4` | `i16[2]` | `scroll_x`, `scroll_y` (camera viewport origin in pixels) | `camera_x`, `camera_y` (wrong scroll logic) |
| `ds:0x06c6`, `0x06c8` | `i16[2]` | `comic_x`, `comic_y` (world position in pixels) | `player.x`, `player.y` |
| `ds:0x0892` | `i16` (`0`) | `comic_x_vel`: horizontal momentum counter (`-5..+5`) | **Mislabeled** in `game_state.hpp` comment as `invuln_ticks` (`[DS:0x0892]`); `x_vel` treated as raw pixels/tick |
| `ds:0x0894` | `i16` (`0`) | `comic_y_vel`: vertical velocity in pixels/tick (`-15..+23`) | `player.y_vel` |
| `ds:0x0896` | `u8` (`0`) | `active_action_mode`: `0`=Blaster, `1`=Wand, `2`=Jetpack, `3`=Pickaxe | Replaced with invented bitmask `active_mode_effect` (`0x01/0x02/0x04`) |
| `ds:0x0897` | `u8` (`0`) | `comic_is_physics_active` (1 when airborne/jumping/falling) | Split inconsistently across `is_airborne` & `is_physics_active` |
| `ds:0x0898` | `u8` (`0`) | `comic_jump_counter` (remaining jump-thrust ticks) | **Mislabeled** in `comic2_data.asm` as `lives_remaining`; exists as `jump_counter` |
| `ds:0x0899` | `u8` (`5`) | Base max jump capacity (`5`, verified in `unpacked.exe` at `DS:0x0899 = 0x05`) | `jump_counter_max` |
| `ds:0x089a` | `u8` (`0`) | `drop_through_ticks`: counts down `2 -> 0` during `Down+Jump` to ignore one-way floors | **Mislabeled** in `game_state.hpp` comment as `shield_power` (`[DS:0x089a]`) |
| `ds:0x089b` | `u8` (`1`) | `can_land_on_platform`: `1` once feet clear one-way floors, `0` while rising/overlapping inside a platform | **Missing** |
| `ds:0x089c` | `u8` (`0`) | `teleport_on_land_flag` (triggers `game_respawn_player` on landing) | **Missing** |
| `ds:0x089d` | `u8` (`0`) | `comic_is_swimming` (`1` = underwater 32×16 mode) | **Missing** |
| `ds:0x089e..0x08a2` | `u8`, `i16[2]` | Splash overlay timer (`0x89e`, 2 ticks) and `(x, y)` (`0x89f`, `0x8a1`) | **Missing** |
| `ds:0x08a3..0x08a5` | `u8[3]` | Wand action active (`0x8a3`), 3-tick lock (`0x8a4`), action dir (`0x8a5`: 1=R, 2=L) | **Missing** |
| `ds:0x08a6` | `u8` (`0`) | `comic_is_hover_active` (`1` = Jetpack flight active) | **Missing** |
| `ds:0x08a7` | `u8` (`0`) | Pickaxe action active (`0x8a7`, uses `0x8a4`/`0x8a5`) | **Missing** |
| `ds:0x08ad` | `u8` (`1`) | `comic_facing`: `1` = Right, `2` = Left | `player.facing_right` |
| `ds:0x08ae` | `u8` (`0`) | `comic_state`: `0`=Idle, `1`=Walk, `2`=Jump/Fall, `3`=Swim, `4`=Wand, `5`=Hover, `6`=Pickaxe | **Mislabeled** as `boots_equipped` (`[DS:0x08ae]`); `PlayerAnimationState` uses invented values |
| `ds:0x08af` | `u8` (`0`) | `comic_anim_frame`: cycles `1 -> 2 -> 3 -> 1` every frame | `animation_frame` wraps `% 3` every 8 ticks |
| `ds:0x08b0` | `u8` (`0`) | `tile_trigger_arm`: `0`=none, `1`=trigger range 1 (floor), `2`=trigger range 1+2 (ceiling) | **Mislabeled** as `lantern_equipped` (`[DS:0x08b0]`) |
| `ds:0x0924..0x092b` | struct | Stage 2 carrier state (`0x924`: 0/1/2), phase (`0x925`), `vel_x` (`0x926`), `(x,y)` (`0x928`,`0x92a`) | Partial (`RoomEventAnchorState`) |
| `ds:0x092c..0x0933` | struct | Stage 9 minecart state (`0x92c`: 0/1/2), `vel_y_dir` (`0x92d`), `vel_y` (`0x92e`), `(x,y)` (`0x930`,`0x932`) | **Missing** |
| `ds:0x9620` | `i16` (`0`) | `prev_y_vel`: pre-gravity `y_vel` used to decide falling vs. rising collision | **Missing** |
| `ds:0x9628` | `u8` (`0`) | `on_ice_flag` (`1` when standing on Stage 9 conveyor/ice tiles `0x1C..0x1E`) | **Missing** |
| `ds:0x9629` | `i8` (`0`) | `last_step_dir` (`-1` = left, `+1` = right; drives Stage 9 ice slide) | **Missing** |
| `ds:0x962a` | `u8` (`0`) | `door_cooldown` (set to `5` on doorway entry; blocks `Up` door check while `> 0`) | **Missing** |
| `ds:0x962b` | `u8` (`0`) | `frame_counter` (incremented once per loop iteration) | **Missing** |
| `cs:0x0e5c`/`0x0e64` | item hdr | Equipped **Gravity Boots** check (`word [cs:0xe5c] == -1 && word [cs:0xe64] == 0xb094` at `1000:269b`) | `boots_equipped` (wrongly adds `-2` impulse in C++) |
| `cs:0x12d0` | item hdr | Item flag disabling Stage 9 ice slide when `== -1` (`1000:25cd`) | **Missing** |
| `cs:0x14d4` | item hdr | Item flag disabling Jetpack fuel drain when `== -1` (`1000:3336`) | **Missing** |

---

### 1.3 Master Gameplay Loop & Priority State Machine (`game_main_loop`, `1000:2341..275c`)

Every tick (`~9.1 Hz`) executes:

1. **Per-frame prologue (`1000:2341..237a`, lines 2793–2813):**
   - Flush BIOS keyboard buffer (`0040:001A = 0040:001C`).
   - Increment `frame_counter` (`ds:0x962b`).
   - Save `SP` (`ds:0x08e8`).
   - Advance `comic_anim_frame` (`ds:0x08af`): `1 -> 2 -> 3 -> 1` **every single frame**.
   - Reset `comic_state` (`ds:0x08ae`) to `0` (`Idle`).
   - Decrement `door_cooldown` (`ds:0x962a`) if `> 0`.

2. **Mutually-exclusive state dispatch (`1000:237a..267f`):**
   1. **Freeze (`ds:0x08ec != 0` or `ds:0x0921 != 0`):** Death/teleport animation or modal dialog → jump straight to rendering (`loc_275c`).
   2. **Stage 2 Carrier Mounted (`ds:0x0924 > 1`):** Jump to `1000:3657` (`handle_stage2_carrier_mounted`).
   3. **Stage 9 Minecart Mounted (`ds:0x092c > 1`):** Jump to `1000:386f` (minecart update).
   4. **Swimming (`ds:0x089d != 0`):** Jump to `1000:2edc` (`handle_swimming_movement`).
   5. **Mode 2 No-Fuel / Stage-14 Hint (`ds:0x0896 == 2`):** If `jetpack_fuel == 0` or `current_stage == 14`, pressing `Up` or `Fire` triggers an 8-tick overhead icon (`1000:3610`, `0xaabe` for empty fuel, `0xb7b6` for Stage 14) and clears `key_up`. *(Does not exit loop.)*
   6. **Airborne Physics (`ds:0x0897 != 0`):** Jump to `1000:2a10` (`update_player_physics`).
   7. **Mode 1 Wand Lock (`ds:0x08a3 != 0`):** Jump to `1000:3107` (3-tick wand animation & tile transform).
   8. **Mode 3 Pickaxe Lock (`ds:0x08a7 != 0`):** Jump to `1000:34a9` (3-tick pickaxe animation & entity interaction).
   9. **Stage 9 Cart Proximity Mount (`ds:0x092c == 1` and `0 <= comic_x - cart_x <= 0x18`):** Jump to `1000:385f` to latch `ds:0x092c = 2`.
   10. **Grounded Water Entry (`1000:2416..2435`):** Probe tile at `(comic_x + 8, comic_y + 31)`. If `ds:0x0294 < tile <= ds:0x0296` (signed), jump to `1000:2dc6` (`handle_water_entry_or_hazard`).
   11. **Jetpack / Hover Active (`ds:0x08a6 != 0`):** Jump to `1000:330f` (`handle_jetpack_hover_mode`).
   12. **Grounded Input Handling (`1000:243f..267f`):** Jump/Drop-through → Doorways → Grounded Left/Right → Floor support check → Stage 9 ice → Respawn pedestal check.

3. **Shared post-movement epilogue (`loc_267f`, `1000:267f..275c`, lines 3079–3158):**
   - Every movement handler (grounded, airborne, swimming, jetpack, carrier, cart, wand, pickaxe) converges at `loc_267f`:
     - `1000:267f`: If `ds:0x0924 != 0`, advance Stage 2 carrier (`1000:36c0`).
     - `1000:2689..26b1`: **Jump counter replenishment** — if `is_physics_active != 1` **and** `key_jump != 1`, set `jump_counter = ds:0x0899 (5) + (boots_equipped ? 1 : 0)`.
     - `1000:26b1..2714`: Update Blaster C-energy meter (`ds:0x08ea`, `0..23`) and execute Fire (`cs:0x025d`) for Mode 0 (Blaster projectile `1000:5ceb` or empty-ammo thought `0xa09c`), Mode 1 (Wand `1000:30c6`), or Mode 3 (Pickaxe `1000:3468`).
     - `1000:2714..2754`: Check `Esc` pause (`1000:39ad`), `PgUp`/`I` mode prev (`1000:327d`, `AX = -1`), `PgDn`/`Q` mode next (`1000:327d`, `AX = +1`), and `Home`/`G` inventory (`1000:46e6`, gated by `is_physics_active == 0` at `1000:2657`).

4. **Rendering & Post-Frame Pit Death (`loc_275c..2a0d`, lines 3159–3410):**
   - Renders background, room entities, projectiles, monsters, player sprite, transient effects, overlays, and dialogs; flips EGA page (`1000:774e`).
   - **Pit death check (`1000:29da..2a07`, lines 3396–3406):** After page flip, compares signed `comic_y` against `room_height_pixels` (`ds:0x029e`). If `comic_y > room_height_pixels`, plays death SFX (`0x969a`), waits 20 ticks, decrements BCD lives (`ds:0x028f`), and respawns or triggers Game Over.
   - Delays `1` game tick (`1000:2a07..2a0a`) and loops to `game_main_loop`.

---

### 1.4 Grounded Controls & 8-Pixel Stepping (`1000:243f..2621`, `1000:2bdc..2c9c`)

#### A. Jump & Drop-Through Initiation (`1000:243f..24a2`, lines 2887–2916)
Executed **before** grounded walking clears `x_vel`, so a running jump enters `player_update_physics` with `x_vel = ±5` carried over from the prior tick, whereas a standing jump enters with `x_vel = 0`:

```c
if (key_jump && jump_counter != 0) {
    is_physics_active = 1;
    if (key_down) {
        // Drop-through jump (loc_247a)
        jump_counter = 0;
        y_vel = 5;
        x_vel = 0;
        drop_through_ticks = 2;  // ds:0x089a
        play_sfx(0x96f6);
        goto player_update_physics; // Executes SAME TICK!
    } else {
        if (on_ice_flag == 1) {
            jump_counter = (jump_counter >> 1) + 1; // Halved jump on Stage 9 ice (5 -> 3, 6 -> 4)
        }
        play_sfx(0x96de);
        goto player_update_physics; // Executes SAME TICK!
    }
}
```

#### B. Doorway Interaction (`1000:24a3..2547`, lines 2917–2977)
If `door_cooldown == 0` and `key_up == 1`:
- Checks Stage 5 Room 3 save/stage-select pedestal (`x in [0x270, 0x2a0]`, `y == 0x70`, `quest_progress < 5`).
- Iterates the room's 18-byte doorway table (`ds:0x06ee` count, `ds:0x06f0` ptr in `CS`). Match requires `door_x <= comic_x <= door_x + width` and `comic_y == door_y` (exact Y equality). Checks optional required item; if satisfied, sets `door_cooldown = 5` and jumps to `game_start_room` (`1000:20fe`).

#### C. Grounded Horizontal Walk & Turn-in-Place (`1000:2548..2570`, `1000:2bdc..2c9c`)
1. Resets `x_vel = 0`.
2. Checks `key_left` (`cs:0x0258`), then `key_right` (`cs:0x0259`) **sequentially** (not `else if`):
   - **If Left pressed (`1000:254e`):** sets `x_vel = -5`, calls `move_player_left` (`1000:2bdc`):
     - If `comic_facing != 2` (was facing Right): sets `comic_facing = 2` and **returns immediately without moving X** (1-tick turn-in-place, leaving `x_vel = -5`!).
     - Else if `on_ice_flag == 1`: sets `comic_state = 1` and returns (ice handler steps).
     - Else calls `move_left_step_grounded` (`1000:2bf7`).
   - **If Right pressed (`1000:255f`):** sets `x_vel = +5`, calls `move_player_right` (`1000:2c39`):
     - If `comic_facing != 1` (was facing Left): sets `comic_facing = 1` and **returns immediately without moving X**.
     - Else if `on_ice_flag == 1`: sets `comic_state = 1` and returns.
     - Else calls `move_right_step_grounded` (`1000:2c54`).
3. **`move_left_step_grounded` (`1000:2bf7..2c38`, lines 3614–3646):**
   - `last_step_dir = -1` (`ds:0x9629 = 0xFF`).
   - If `comic_x == 0`: calls `check_horizontal_room_edge_transition` (`1000:35de`), sets `x_vel = 0`, returns.
   - `cand_x = comic_x - 8`.
   - Calls `tile_check_horizontal_step_clear(cand_x)` (`1000:2d61`). If blocked (`CF == 1`), sets `x_vel = 0`, returns.
   - Commits `comic_x = cand_x`, sets `comic_state = 1` (`Walk`).
   - Camera scroll: if `(comic_x - scroll_x) < 0x50` and `scroll_x != 0`, `scroll_x -= 8`.
4. **`move_right_step_grounded` (`1000:2c54..2c9c`, lines 3669–3695):**
   - `last_step_dir = +1` (`ds:0x9629 = 1`).
   - If `comic_x + 16 >= room_w_px`: calls `check_horizontal_room_edge_transition` (`1000:35de`), sets `x_vel = 0`, returns.
   - `cand_x = comic_x + 8`; probes right edge `cand_x + 15` (`comic_x + 23`) via `tile_check_horizontal_step_clear` (`1000:2d61`). If blocked, sets `x_vel = 0`, returns.
   - Commits `comic_x = cand_x`, sets `comic_state = 1` (`Walk`).
   - Camera scroll: if `(comic_x - scroll_x) > 0x70` and `(scroll_x + 0xd0) != room_w_px`, `scroll_x += 8`.

#### D. Floor Support & Ledge Walk-Off (`1000:2570..25ba`, lines 2990–3011)
- Calls `check_floor_collision(comic_x, comic_y + 32, DI = ds:0x0294)` (`1000:2c9d`, with `ds:0x08b0 = 0`).
- **If unsupported (`CF == 0`):**
  - `is_physics_active = 1`
  - `jump_counter = 0`
  - `y_vel = 5`
  - **Clamps `x_vel` to `[-1, +1]`:** if `x_vel > 0`, `x_vel = 1`; if `x_vel < 0`, `x_vel = -1`; if `0`, `0`. *(Walking off a ledge gives only 1 tick = 8 px of air carry, NOT 5 ticks = 40 px!)*
- **If supported (`CF == 1`):**
  - If `ds:0x089c == 1`, jumps to `game_respawn_player` (`1000:21b8`).

#### E. Stage 9 Slippery / Ice Floor (`1000:25ba..2621`, lines 3013–3051)
- When `is_physics_active == 0`: clears `on_ice_flag = 0`.
- If `current_stage == 9` and `word [cs:0x12d0] != -1`:
  - Probes tile at `(comic_x, comic_y + 32)` (and `+1` tile right if `(comic_x & 8) != 0`).
  - If tile ID is in `[0x1c, 0x1e]`: sets `on_ice_flag = 1`, saves `comic_state`, calls `move_right_step_grounded` (`last_step_dir >= 0`) or `move_left_step_grounded` (`last_step_dir < 0`), and restores saved `comic_state`.

---

### 1.5 Airborne Physics (`player_update_physics`, `1000:2a10..2b8d`)

Exact execution sequence (`lines 3417–3550`):

1. **Variable-Height Jump Thrust (`1000:2a10..2a31`):**
   ```c
   if (jump_counter != 0) {
       --jump_counter;
       if (jump_counter != 0) {
           if (key_jump) {
               y_vel -= 7;
           } else {
               jump_counter = 0; // Early release truncates remainder of jump
           }
       }
   }
   ```
   > **Note on Boots (`cs:0x0e5c`):** High-jump boots do **not** change the `-7` impulse. They only add `+1` to `jump_counter` during replenishment (`5 -> 6` at `1000:269b..26ae`), adding one extra `-7` thrust tick.

2. **Vertical Integration & Gravity (`1000:2a31..2a53`):**
   ```c
   prev_y_vel = y_vel; // saved to ds:0x9620
   int16_t next_y = comic_y + y_vel;
   if (next_y < 0) next_y = 0; // clamped at top of room
   comic_y = next_y;
   y_vel = min(prev_y_vel + 5, 23); // gravity +5, terminal fall +23 (0x17)
   ```

3. **Horizontal Air Momentum & 8-px Stepping (`1000:2a54..2a9e`):**
   ```c
   if (key_left)  { comic_facing = 2; x_vel = max(x_vel - 1, -5); }
   if (key_right) { comic_facing = 1; x_vel = min(x_vel + 1, +5); }
   if (x_vel < 0) {
       ++x_vel;
       move_left_step_grounded();  // -8 px, wall check, edge transition, camera scroll
   } else if (x_vel > 0) {
       --x_vel;
       move_right_step_grounded(); // +8 px, wall check, edge transition, camera scroll
   }
   ```
   - **Standing jump:** `x_vel` starts at `0`. Pressing Left/Right sets `x_vel = ±1`, then immediately decrements/increments back to `0` while stepping `±8` px—so standing jumps move `±8` px/tick while held and stop immediately on release.
   - **Running jump:** `x_vel` starts at `±5`. Each tick decays by 1 toward 0 (`5 -> 4 -> 3 -> 2 -> 1 -> 0` = **5 ticks / 40 px** of coasting if released; holding the same direction keeps `x_vel` oscillating `5 -> 4 -> 5`, stepping every tick; holding the opposite direction decelerates by `2`/tick).

4. **Ceiling Collision (`1000:2a9e..2ad2`):**
   - Runs if **post-gravity** `y_vel <= 0`:
   - Arms `tile_trigger_arm = 2` (`ds:0x08b0 = 2`), calls `check_floor_collision(comic_x, comic_y, DI = ds:0x0292)`, disarms `tile_trigger_arm = 0`.
   - On hit (`CF == 1`): sets `y_vel = 0`, snaps `comic_y = (comic_y & 0xFFF0) + 10` (places head just below the 16×16 ceiling tile), and jumps to `loc_2b4c` (skipping landing checks).

5. **Falling / Landing & Anti-Tunneling (`1000:2ad2..2b8d`):**
   - Runs only if **pre-gravity** `prev_y_vel > 0`:
     1. **Stage 2 carrier catch (`1000:2ad9..2ae5`):** If `ds:0x0924 == 1`, calls `1000:362a`; if caught, snaps `comic_y += 8`, `comic_y &= 0xFFF0`, `is_physics_active = 0`, `y_vel = 0`.
     2. **Floor threshold selection:** If `drop_through_ticks > 0` (`ds:0x089a`), decrements it and uses `DI = ds:0x0292` (ignores one-way platforms); else `DI = ds:0x0294`.
     3. **Primary foot probe at `(comic_x, comic_y + 32)`** with `tile_trigger_arm = 1`:
        - **Hit (`CF == 1`):** If `can_land_on_platform == 1`, lands (`comic_y &= 0xFFF0`, `is_physics_active = 0`, `y_vel = 0`). If `can_land_on_platform == 0`, falls through to secondary probe.
        - **Miss (`CF == 0`):** If returned `AX` satisfies `ds:0x0294 < AX <= ds:0x0296` (signed), jumps to water entry (`1000:2dc6`). Otherwise sets `can_land_on_platform = 1`.
     4. **Secondary anti-tunneling probe at `(comic_x, comic_y + 40)`** with `tile_trigger_arm = 1`:
        - **Hit (`CF == 1`):** Advances `comic_y += 8` (`loc_2b73`), then lands (`comic_y &= 0xFFF0`, `is_physics_active = 0`, `y_vel = 0`). *(Prevents tunneling at terminal velocity `23` px/tick across 16-px tiles.)*

6. **Rising / Apex One-Way Platform Latch (`loc_2b4c`, `1000:2b4c..2b6b`):**
   - Reached when `prev_y_vel <= 0` (including ceiling bonks): probes `(comic_x, comic_y + 32)` against `DI = ds:0x0294` (`tile_trigger_arm = 0`).
   - If overlapping a floor/platform (`CF == 1`): sets `can_land_on_platform = 0` so Comic will not snap back down while rising/standing inside a one-way platform.
   - If clear (`CF == 0`): sets `can_land_on_platform = 1`.

7. **Finalize Airborne Frame (`1000:2b6b..2b8d`):**
   - If still airborne: sets `comic_state = 2`.
   - Calls `camera_update_y_follow_comic_clamped` (`1000:2b8e`).
   - Jumps to `loc_267f`.

#### Verified Jump Trajectory Comparison (Flat Floor at `y0 + 32`, Tile-Aligned `y0`)

| Tick | DOS Full Jump (No Boots, `jc=5`) `Δy / y_vel / jc` | DOS Full Jump (Boots, `jc=6`) `Δy / y_vel / jc` | DOS Short Hop (1-tick tap) `Δy / y_vel` | Current C++ (`kDefaultMotion`, no boots) `Δy / y_vel` |
|---:|---|---|---|---:|
| 1 | `y0 - 7` / `y_vel = -2` / `jc = 4` | `y0 - 7` / `y_vel = -2` / `jc = 5` | `y0 - 7` / `y_vel = -2` | `y0` / `y_vel = -7` |
| 2 | `y0 - 16` / `y_vel = -4` / `jc = 3` | `y0 - 16` / `y_vel = -4` / `jc = 4` | **`y0 - 9`** / `y_vel = +3` *(Peak)* | `y0 - 7` / `y_vel = -2` |
| 3 | `y0 - 27` / `y_vel = -6` / `jc = 2` | `y0 - 27` / `y_vel = -6` / `jc = 3` | `y0 - 6` -> `+40` probe hits -> **Land (`y0`)** | `y0 - 14` / `y_vel = -2` |
| 4 | `y0 - 40` / `y_vel = -8` / `jc = 1` | `y0 - 40` / `y_vel = -8` / `jc = 2` | — | `y0 - 21` / `y_vel = -2` |
| 5 | `y0 - 48` / `y_vel = -3` / `jc = 0` | `y0 - 55` / `y_vel = -10` / `jc = 1` | — | `y0 - 28` / `y_vel = -2` |
| 6 | **`y0 - 51`** / `y_vel = +2` *(Peak: 3.19 tiles)* | `y0 - 65` / `y_vel = -5` / `jc = 0` | — | **`y0 - 30`** / `y_vel = +3` *(Peak: 1.88 tiles)* |
| 7 | `y0 - 49` / `y_vel = +7` | **`y0 - 70`** / `y_vel = 0` *(Peak: 4.38 tiles)* | — | `y0 - 27` / `y_vel = +8` |
| 8–10 | `y0 - 42`, `y0 - 30`, `y0 - 13` | `y0 - 70`, `y0 - 65`, `y0 - 55` | — | `y0 - 19`, `y0 - 6`, **Land (`y0`)** |
| 11 | `y0 + 9` -> `+32` probe hits -> **Land (`y0`)** | `y0 - 40` / `y_vel = +20` | — | — |
| 12–13 | — | `y0 - 20` -> `y0 + 3` -> **Land (`y0`)** | — | — |

---

### 1.6 Tile Collision & Tile-Trigger Primitives

#### A. `check_floor_collision` (`1000:2c9d..2d05`, lines 3702–3748)
Called with `AX = probe_x`, `BX = probe_y`, `DI = threshold`, `ds:0x08b0 = tile_trigger_arm`.
1. Calls `map_get_tile_at(probe_x, probe_y)`. If `AX == 0x0100` (below room), returns `CF = 0`.
2. If `signed(AX) <= signed(DI)`: sets `hit = 1`; if `tile_trigger_arm >= 1`, calls `handle_tile_trigger_range_1` (`1000:2d06`).
3. If `tile_trigger_arm >= 2`, calls `handle_tile_trigger_range_2` (`1000:2d31`).
4. **Width straddle (`1000:2cd1`):** **Only if `(probe_x & 0x0C) != 0`** (i.e., `probe_x % 16 != 0` — on an 8-px grid this means `probe_x % 16 == 8`), also checks `[BX + 1]` at `(probe_x + 16, probe_y)` with the same threshold and trigger logic. *(Note: `handle_tile_trigger_range_2` forces `hit = 1` on match even if `tile_id > DI`.)*
5. Returns `CF = hit`.

#### B. `tile_check_horizontal_step_clear` (`1000:2d61..2dc5`, lines 3816–3861)
Called with `AX = probe_edge_x` (`comic_x - 8` when stepping left; `comic_x + 23` when stepping right).
1. `probe_y = comic_y + 13` (`0x0D` — lower torso/waist row, intentionally skipping the top 13 px of Comic's 32-px head sprite so Comic fits cleanly under 2-tile-high corridors).
2. Calls `map_get_tile_at(probe_edge_x, probe_y)`. Let `target_col = probe_edge_x >> 4`, `cur_col = comic_x >> 4`.
3. **Upper probe:** If `signed(tile_upper) <= signed(ds:0x0292)`, return `CF = 1` (**blocked**).
4. **Lower probe (`row + 1` → `comic_y + 29`):**
   - If `signed(tile_lower) <= signed(ds:0x0292)`:
     - Check Comic's current column at the same lower row `(cur_col, row + 1)`.
     - If `signed(cur_lower) <= signed(ds:0x0292)`: return `CF = 0` (**clear** — anti-stuck escape if already embedded in solid geometry!).
     - Else return `CF = 1` (**blocked**).
   - Else if `signed(tile_lower) <= signed(ds:0x0294)` (one-way platform edge):
     - Check Comic's current column `(cur_col, row + 1)`.
     - If `signed(cur_lower) > signed(ds:0x0294)`: set `can_land_on_platform = 0` (`ds:0x089b = 0`) so Comic can step sideways into a one-way platform without immediately snapping up onto it.
5. Return `CF = 0` (**clear**).

---

### 1.7 Swimming Mode (`1000:2dc6..30c5`)

#### A. Water Entry (`player_stop_jump` / `handle_water_entry_or_hazard`, `1000:2dc6..2e4e`, lines 3868–3880)
- Plays splash SFX `0x965e`.
- Transforms hitbox from 16×32 to 32×16: `comic_y += 16`, `comic_x = max(0, comic_x - 8)`.
- Sets splash overlay `(x = max(0, comic_x - 4), y = comic_y - 20, timer = 2)`.
- Probes `(comic_x, comic_y)` against `ds:0x0294` (nudges `comic_x += 8` if solid); probes `(comic_x + 31, comic_y)` against `ds:0x0294` (nudges `comic_x -= 8` if solid).
- Clears `is_physics_active = 0`, `is_hover_active = 0`; sets `is_swimming = 1`, resets `active_action_mode = 0` (updating HUD icons), sets `comic_state = 3` (`Swim`), calls `camera_update_y_follow_comic_clamped`, and jumps to `loc_267f`.

#### B. Underwater Physics (`player_process_controls` / `handle_swimming_movement`, `1000:2edc..2fed`, lines 3905–4011)
1. **Vertical buoyancy & swim-up (`1000:2edc..2f43`):**
   - `target_y = comic_y + y_vel - (key_up ? 2 : 0)`, clamped `>= 0`.
   - If `y_vel > 0`: probes `(comic_x, target_y + 15)` via `check_swim_vertical_clear` (`1000:2fee`, tests 2 tiles at `x, x+16`, plus 3rd tile `x+32` if `(x & 0x0c) != 0`, vs `ds:0x0292`); on hit snaps `comic_y = target_y & 0xFFF0`.
   - If `y_vel < 0`: probes `(comic_x, target_y)` via `1000:2fee` vs `ds:0x0292`; on hit snaps `comic_y = (target_y & 0xFFF0) + 16`.
   - Buoyancy acceleration: `y_vel = max(y_vel - 5, -4)`.
2. **Horizontal swimming (`1000:2f44..2f8d`, `1000:3026..30c5`):**
   - Same `x_vel ∈ [-5, +5]` momentum integration and `±8` px stepping via `move_left_step_airborne` (`1000:3026`) / `move_right_step_airborne` (`1000:305e`, right edge `cand_x + 31` for 32-px width, right camera deadzone `0x60`).
   - Lateral probe `check_airborne_side_clear` (`1000:309d`): tests `(edge_x, comic_y)` vs `ds:0x0294`, and if `(comic_y & 0x0F) > 4` also tests `(edge_x, comic_y + 16)` vs `ds:0x0294`.
3. **Dive (`1000:2f8e..2fa8`):** If `key_down`, `y_vel = min(y_vel + 7, +4)`.
4. **Surface float & water exit (`1000:2fa9..2feb`):**
   - Probes `(comic_x + 16, comic_y)`: if `signed(tile) > signed(ds:0x0296)` (emerged above water surface), snaps `comic_y = (comic_y & 0xFFF0) + 12`; if `key_jump`, jumps to `loc_2e4f` (water exit with jump: `y -= 16`, `x += 8`, `is_swimming = 0`, `is_physics_active = 1`, `jump_counter = ds:0x0899`, SFX `0x9676`).
   - Probes `(comic_x + 16, comic_y + 8)`: if `signed(tile) > signed(ds:0x0296)` (swam sideways out of water), jumps to `loc_2e96` (water exit without jump: `jump_counter = 0`).
   - Else sets `comic_state = 3` (`Swim`), updates vertical camera, jumps to `loc_267f`.

---

### 1.8 Jetpack / Hover Mode (`1000:327d..3467`, lines 4355–4533)

- **Mode Cycling (`1000:327d..330e`):**
  - Blocked while swimming (`ds:0x089d == 1`), on Stage 2 carrier (`ds:0x0924 == 2`), or on Stage 9 minecart (`ds:0x092c == 2`).
  - `PgUp`/`I` (`AX = -1`) or `PgDn`/`Q` (`AX = +1`) scans `ds:0x0896` across `0..3` skipping unowned tools (`ds:0x021d` Wand, `ds:0x021e` Jetpack, `ds:0x021f` Pickaxe).
  - Selecting Mode `2` (Jetpack) when `jetpack_fuel != 0` and `current_stage != 14` clears `is_physics_active = 0` and sets `is_hover_active = 1` (`ds:0x08a6 = 1`). Deselecting Mode `2` clears `is_hover_active = 0`, sets `is_physics_active = 1`, and clears `jump_counter = 0`.
- **Hover Physics (`1000:330f..3467`):**
  - If `current_stage == 14` or `jetpack_fuel == 0`: drops out of hover (`is_hover_active = 0`, `is_physics_active = 1`, `jump_counter = 0`) and falls through to `player_update_physics`.
  - **Fuel drain:** Every 4th frame (`(frame_counter & 3) == 0`), unless `word [cs:0x14d4] == -1`, decrements **packed BCD** `jetpack_fuel` (`ds:0x0222`) via `1000:48aa`.
  - **Thrust:** If `key_fire` or `key_up`, `y_vel = max(y_vel - 2, -12)`.
  - **Vertical integration & gravity:** `prev_y_vel = y_vel`; `comic_y = comic_y + y_vel` (if `< 0`, clamps both `comic_y = 0` and `prev_y_vel = 0`); `y_vel = min(prev_y_vel + 1, +8)`.
  - **Horizontal movement:** Identical `x_vel ∈ [-5, +5]` momentum + `±8` px stepping as `player_update_physics`.
  - **Ceiling collision (`y_vel <= 0`):** Same as `player_update_physics` (`ds:0x08b0 = 2`, snaps `(y & 0xFFF0) + 10`).
  - **Floor / Water / Room-Bottom (`prev_y_vel > 0`):** Uses `DI = (key_down ? ds:0x0292 : ds:0x0294)` at `(comic_x, comic_y + 32)`; lands via `comic_y &= 0xFFF0`, `y_vel = 0` (keeping `is_hover_active = 1`); transitions to swimming if water tile; clamps `comic_y + 40 >= room_h_px` to `room_h_px - 32`. Sets `comic_state = 5` (`Hover`).

---

### 1.9 Camera Scrolling, Transitions, Special Vehicles, Bouncers, and Animation

- **Camera Initial Centering (`setup_render_viewport`, `1000:18e0..1927`, lines 1581–1611):**
  - On room load / respawn: `scroll_x = clamp(comic_x - 0x60, 0, room_w_px - 0xD0)` and `scroll_y = clamp(comic_y - 0x40, 0, room_h_px - 0xA0)`.
- **Camera Deadzone Scrolling:**
  - **Horizontal (`1000:2c1b..2c30`, `2c81..2c9b`, `3040..3055`, `3081..309b`):** Scrolls `scroll_x` by `±8` only when `comic_x - scroll_x < 0x50` (left) or `> 0x70` (right on land/hover) / `> 0x60` (right while swimming), clamped to `[0, room_w_px - 0xD0]`.
  - **Vertical (`camera_update_y_follow_comic_clamped`, `1000:2b8e..2bdb`, lines 3557–3591):** Deadzone `rel_y = comic_y - scroll_y ∈ [0x30, 0x50]`; scrolls just enough to keep `rel_y` inside `[0x30, 0x50]`, clamped to `[0, room_h_px - 0xA0]`.
- **Horizontal Room-Edge Transitions (`1000:35de..360f` -> `1000:2205`, lines 4694–4715, 2685–2694):**
  - 12-byte records (`ds:0x06f2` count, `ds:0x06f4` ptr in `CS`). Matches `comic_x == record.x` and `record.y_min <= comic_y <= record.y_max`. Loads target stage/room/spawn `(x, y)`, centers camera, and clears `is_physics_active = 0`, `y_vel = 0`.
- **Stage 2 Carrier (`1000:362a..385e`) & Stage 9 Minecart (`1000:385f..39ac`):**
  - Carrier moves Comic horizontally along guide tiles `0x19..0x1b`, supports `Jump` dismount (`is_physics_active = 1`, `x_vel = +5`), and dismounts on wall contact (`x_vel = -5`).
  - Minecart rides rails (`0x1f`, `0x16`, `0x20` jump ramp), steps `+8` px/tick horizontally with `±16`/`+12` vertical follow, and lets Comic jump off.
- **Monster Bouncers / Springs (`1000:4e29..4f14`, lines 6704–6776):**
  - Enemy sub-types `0x7b`, `0x7d`, `0x7e`, `0x7f` modify `is_physics_active`, `jump_counter = 0`, `comic_x_vel`, and `comic_y_vel` directly on contact.
- **Wand (`1000:30c6..3180`) & Pickaxe (`1000:3468..35dd`) Action Locks:**
  - Set `ds:0x08a3 = 1` (Wand) or `ds:0x08a7 = 1` (Pickaxe), `ds:0x08a4 = 3`, `x_vel = 0`, freezing movement for 3 ticks while playing `comic_state = 4` / `6`.
- **Player Animation (`1000:2359..236e`, `1000:2874..2902`, lines 2802–2809, 3256–3321):**
  - `comic_anim_frame` (`ds:0x08af`) cycles `1 -> 2 -> 3 -> 1` **every tick**.
  - `comic_state` (`ds:0x08ae`) has 7 authentic values: `0`=Idle, `1`=Walk (`1..3`), `2`=Jump/Fall, `3`=Swim (`1..3`), `4`=Wand (`1..3`), `5`=Hover (`1..3`), `6`=Pickaxe (`1..3`). Tables at `0x4860` (Left) and `0x4882` (Right) in `cs:0x005e` select the sprite.

---

## Part 2: Detailed Gap Analysis Against Current C++ Implementation

### 2.1 `include/comic2/game_state.hpp`
- **Input gaps ([`game_state.hpp`](../include/comic2/game_state.hpp#L39-L53)):**
  - `InputState` has no `up_pressed` field (needed for swimming upward, jetpack thrust, and doorway entry), nor dedicated `mode_prev_pressed`, `mode_next_pressed`, or `inventory_pressed` inputs.
- **PlayerState gaps & mislabeled comments ([`game_state.hpp`](../include/comic2/game_state.hpp#L99-L161)):**
  - Missing fields: `is_swimming`, `is_hover_active`, `drop_through_ticks` (`ds:0x089a`), `can_land_on_platform` (`ds:0x089b`), `teleport_on_land` (`ds:0x089c`), `prev_y_vel` (`ds:0x9620`), `on_ice` (`ds:0x9628`), `last_step_dir` (`ds:0x9629`), `door_cooldown` (`ds:0x962a`), `frame_counter` (`ds:0x962b`), `active_action_mode` (`ds:0x0896` `0..3`), `action_lock_ticks` (`ds:0x08a4`), `action_dir` (`ds:0x08a5`), splash overlay state (`ds:0x089e..0x08a2`), and Stage 9 minecart state (`ds:0x092c..0x0933`).
  - Comments at lines 127–136 and 152–155 carry the bogus `comic2_data.asm` DS offsets (`[DS:0x0892]`, `[DS:0x089a]`, `[DS:0x08ae]`, `[DS:0x08b0]`, `[DS:0x08b2]`).
  - `PlayerAnimationState` (lines 55–77) defines invented values (`WallClimb = 4`, `Hurt = 7`, `Death = 8`) instead of authentic `comic_state` `0..6` (`4`=Wand, `5`=Hover, `6`=Pickaxe), and `is_animated_state` only returns `true` for `WalkCycle`.
- **Threshold storage ([`game_state.hpp`](../include/comic2/game_state.hpp#L302-L304)):**
  - `tile_hazard_bounds[1]` stores `ds:0x0296` as unsigned `uint16_t` (`0xFFFF`), so signed water comparison (`ds:0x0294 < tile <= ds:0x0296`) is not performed.

### 2.2 `include/comic2/player_controller.hpp` & `src/player_controller.cpp`
- **Motion config & unused DOS flags ([`player_controller.hpp`](../include/comic2/player_controller.hpp#L10-L66)):**
  - `PlayerMotionConfig{}` defaults `truncate_jump_on_release = false` and `accumulate_air_drift = false`.
  - `kModeSpeedBoost`, `kModeJumpBoost`, and `kModeInvulnerability` (`lines 10–12`) and `get_effective_motion_config` (`src/player_controller.cpp:131-153`) are invented mechanics; `boots_equipped` wrongly subtracts `2` from `jump_impulse` (`-7 -> -9`) instead of only adding `+1` to `jump_counter`.
- **Grounded movement ([`player_controller.cpp`](../src/player_controller.cpp#L18-L45), [`lines 175-261`](../src/player_controller.cpp#L175-L261)):**
  - `apply_horizontal_movement` adds `±walk_step` directly to `player.x` with **no wall collision**, **no room-boundary check**, **no 1-tick turn-in-place**, and **no camera deadzone scroll**.
  - Jump initiation is split across `apply_input_tick` (on tick N) and `apply_airborne_physics_tick` (on tick N+1), delaying vertical displacement by 1 tick; `Down + Jump` drop-through is missing.
  - `trigger_fall_if_no_support` leaves `x_vel` unchanged instead of clamping to `[-1, +1]`.
- **Airborne physics ([`player_controller.cpp`](../src/player_controller.cpp#L263-L374)):**
  - `y_vel = effective_motion.jump_impulse` **overwrites** `y_vel` instead of `y_vel -= 7`, cutting jump peak from 51 px to 30 px.
  - Adds raw `x_vel` (`±1..±5`) directly to `player.x` instead of momentum-driven `±8` px stepping with wall collision.
  - Gravity is added *before* landing check without saving `prev_y_vel` (`ds:0x9620`).
  - Ceiling collision (`lines 337–349`) probes only a single pixel `(x, y)` instead of width-straddling `check_floor_collision` (`(x, y)` and `(x+16, y)` when `(x & 0x0c) != 0`), uses `y_vel < 0` instead of `<= 0`, and lacks `tile_trigger_arm = 2`.
  - Missing: `drop_through_ticks` (`ds:0x089a`), `can_land_on_platform` (`ds:0x089b`), secondary `+40` anti-tunneling probe, water entry on fall, and `loc_2b4c` rising-platform latch.
- **Animation ([`player_controller.cpp`](../src/player_controller.cpp#L64-L129)):**
  - Cycles `animation_frame` every **8 ticks** (`if (animation_ticks >= 8)`) instead of every tick (`1..3`), and derives states from `weapon_cooldown` / `damage_recoil_ticks` instead of authentic `0..6`.

### 2.3 `include/comic2/tile_collision.hpp` & `src/tile_collision.cpp`
- **Hazards vs. water ([`tile_collision.hpp`](../include/comic2/tile_collision.hpp#L11-L23), [`tile_collision.cpp`](../src/tile_collision.cpp#L37-L58), [`141-166`](../src/tile_collision.cpp#L141-L166)):**
  - `hazard_tile_min = 0xF0 .. 0xFF` is fabricated; `ds:0x0296` water detection is unimplemented.
- **Floor & landing probes ([`tile_collision.cpp`](../src/tile_collision.cpp#L168-L221)):**
  - `has_floor_support` and `resolve_ground_contact` probe `x + 2` and `x + 13` (`kFootProbeInsetPixels = 2`) instead of `(x, y)` and `(x + 16, y)` gated by `(x & 0x0C) != 0`.
  - `resolve_ground_contact` lacks a `threshold_override` (needed for `ds:0x089a` drop-through and `key_down` hover pass-through), secondary `+40` check, and `tile_trigger_arm` transient tile swaps (`1000:2d06`, `1000:2d31`).
- **Missing probes:**
  - `tile_check_horizontal_step_clear` (`1000:2d61`), `check_swim_vertical_clear` (`1000:2fee`), and `check_swim_side_clear` (`1000:309d`) do not exist.

### 2.4 `src/dispatcher.cpp` & `src/default_handlers.cpp`
- **Non-DOS motion config ([`default_handlers.cpp`](../src/default_handlers.cpp#L20)):** `kDefaultMotion{}` leaves `truncate_jump_on_release = false` and `accumulate_air_drift = false`.
- **Broken stage split ([`dispatcher.cpp`](../src/dispatcher.cpp#L17-L59), [`default_handlers.cpp`](../src/default_handlers.cpp#L581-L646), [`1218-1294`](../src/default_handlers.cpp#L1218-L1294)):**
  - Grounded physics runs `apply_input_tick` in `InputHandling` (which also fires projectiles and moves horizontally) and only runs `apply_grounded_physics_tick` on ticks where `is_physics_active` was already latched—resulting in `apply_horizontal_movement` running in `InputHandling` AND `apply_grounded_physics_tick` running on subsequent ticks, while `apply_input_tick` sets `is_airborne = true` without running `apply_airborne_physics_tick` on that tick.
  - `update_player_mode_cycle` (`lines 1075–1119`) cycles on `down_pressed` and manipulates invented `mode_inventory_mask` bits.
  - `clamp_player_vertical_bounds` (`lines 47–57`) clamps `player.y <= 168` when grids lack rows instead of letting Comic fall to `comic_y > room_h_px` pit death.
  - `handle_tile_hazard` (`lines 930–940`) kills Comic on `tile_hazard_triggered` instead of entering swimming.
  - `handle_player_animation` (`lines 648–672`) wraps `% 4` and never runs Wand/Pickaxe tile/entity interactions.
  - `handle_airborne_physics` & `handle_grounded_physics` (`lines 581–646`) unconditionally call `camera_update_x_follow_comic_clamped` and `camera_update_y_follow_comic_clamped` every tick.

### 2.5 `src/input_handler.cpp`
- **Mismapped keys ([`input_handler.cpp`](../src/input_handler.cpp#L278-L301), [`425-500`](../src/input_handler.cpp#L425-L500)):**
  - `apply_dos_scancode_to_input` maps `bindings.up` to `mode_activate_pressed` instead of `up_pressed`.
  - SDL2 fallback maps `SDL_SCANCODE_UP` to `jump_pressed` (`line 487`) instead of `up_pressed`, preventing independent Up (swim/door/jetpack) vs. Jump (Space) control.
  - `PgUp`/`I`, `PgDn`/`Q`, and `Home`/`G` are not wired into `InputState`.

### 2.6 `src/renderer.cpp` & `src/bootstrap.cpp`
- **Camera ([`renderer.cpp`](../src/renderer.cpp#L1250-L1280)):** `camera_update_x_follow_comic_clamped` and `camera_update_y_follow_comic_clamped` overwrite `camera_x`/`camera_y` with `player - offset` every tick instead of only scrolling when outside the deadzone.
- **Clamping & sprite frames ([`bootstrap.cpp`](../src/bootstrap.cpp#L37-L67), [`188-214`](../src/bootstrap.cpp#L188-L214)):**
  - `clamp_player_to_room_bounds` clamps X to `<= 319` and Y to `<= 199` (breaking rooms wider than 320 px or taller than 200 px, and blocking pit death!).
  - `comic_pose_index` only selects from the 3-frame walk set (`kSegStackComicWalkSprites`) and cannot render jump, swim, wand, hover, or pickaxe frames from `level_sprites` / `0x4860`/`0x4882`.

### 2.7 `tests/player_controller_tests.cpp` & `tests/tile_collision_tests.cpp`
Existing unit tests enforce several non-authentic behaviors that will need updating as each phase lands:
- [`player_controller_tests.cpp`](../tests/player_controller_tests.cpp#L51-L160): expects `y` unchanged on `apply_input_tick` jump, `y_vel == -2` on tick 2 with `y_vel = -7` overwrite, and `x == ±8` without room grid / turn-in-place.
- [`player_controller_tests.cpp`](../tests/player_controller_tests.cpp#L239-L259), [`420-423`](../tests/player_controller_tests.cpp#L420-L423): tests invented `kModeSpeedBoost`/`kModeJumpBoost` and expects boots to change `jump_impulse` to `-9`.
- [`player_controller_tests.cpp`](../tests/player_controller_tests.cpp#L475-L542): tests `x += x_vel` off-grid fractional air drift (`+1..+5` pixels per tick).
- [`tile_collision_tests.cpp`](../tests/tile_collision_tests.cpp#L71-L188): tests `kFootProbeInsetPixels = 2` and `0xF0..0xFF` lethal hazards.

---

## Part 3: Prioritized C++ Implementation Plan

### Phase 1 (P0): State Model & Input Alignment
**Target files:** [`include/comic2/game_state.hpp`](../include/comic2/game_state.hpp), [`include/comic2/input_handler.hpp`](../include/comic2/input_handler.hpp), [`src/input_handler.cpp`](../src/input_handler.cpp)
1. **Expand `InputState`:** Add `up_pressed`, `mode_prev_pressed` (`PgUp`/`I`), `mode_next_pressed` (`PgDn`/`Q`), and `inventory_pressed` (`Home`/`G`).
2. **Fix key mapping in `input_handler.cpp`:** Map DOS `bindings.up` and `SDL_SCANCODE_UP` to `up_pressed`; keep `bindings.jump` / `SDL_SCANCODE_SPACE` (and optional `W` only if not conflicting) on `jump_pressed`; map `PgUp`/`PgDn`/`Home` (and `I`/`Q`/`G` per DOS).
3. **Update `PlayerState`:**
   - Add `is_swimming`, `is_hover_active`, `drop_through_ticks` (`ds:0x089a`), `can_land_on_platform` (`ds:0x089b`, init `true`), `teleport_on_land` (`ds:0x089c`), `prev_y_vel` (`ds:0x9620`), `on_ice` (`ds:0x9628`), `last_step_dir` (`ds:0x9629`), `door_cooldown` (`ds:0x962a`), `frame_counter` (`ds:0x962b`), `active_action_mode` (`ds:0x0896`), `action_lock_ticks` (`ds:0x08a4`), `action_dir` (`ds:0x08a5`), splash overlay fields, and `MinecartState` (`ds:0x092c..0x0933`).
   - Add `std::int16_t tile_water_threshold = -1` (signed cast of `ds:0x0296`) on `RuntimeState` and populate it in `room_loader.cpp` / `resource_loader.cpp`.
   - Correct misleading `DS:0x0892`, `DS:0x0898`, `DS:0x089a`, `DS:0x08ae`, `DS:0x08b0`, `DS:0x08b2` comments.
4. **Verify:** Build cleanly; existing unit tests pass with new fields defaulted.

### Phase 2 (P0): Authentic Tile Collision & Trigger Primitives
**Target files:** [`include/comic2/tile_collision.hpp`](../include/comic2/tile_collision.hpp), [`src/tile_collision.cpp`](../src/tile_collision.cpp), [`tests/tile_collision_tests.cpp`](../tests/tile_collision_tests.cpp)
1. **Signed threshold helpers:**
   - `is_solid_wall_tile(tile_id, state, config)` (`tile_id <= ds:0x0292`).
   - `is_floor_tile(tile_id, threshold)` (`tile_id <= threshold`).
   - `is_water_tile(tile_id, state)` (`ds:0x0294 < tile_id <= static_cast<int16_t>(ds:0x0296)`).
2. **`check_floor_collision(state, probe_x, probe_y, threshold, trigger_arm)` (`1000:2c9d`):**
   - Treat out-of-bounds Y (`>= tile_h * 16`) as `0x0100` (passable, `false`).
   - Probe `(probe_x, probe_y)` and, **only when `(probe_x & 0x0C) != 0`**, `(probe_x + 16, probe_y)`.
   - Invoke tile-trigger range 1 (`ds:0x06d6..0x06d8`) when `trigger_arm >= 1` and tile hit; range 2 (`ds:0x06e2..0x06e4`) when `trigger_arm >= 2` (forcing hit on match). Return both hit bool and queried `tile_id` (needed for water entry check at `1000:2b14`).
3. **`tile_check_horizontal_step_clear(state, probe_edge_x, current_x)` (`1000:2d61`):**
   - Implement exact dual-row probe at `comic_y + 13` (vs `ds:0x0292`) and `comic_y + 29` (vs `ds:0x0292` with anti-stuck current-column check, and vs `ds:0x0294` clearing `can_land_on_platform = false` on side entry into one-way platforms).
4. **Swimming collision probes:** Implement `check_swim_vertical_clear` (`1000:2fee`) and `check_swim_side_clear` (`1000:309d`).
5. **Verify:** Add dedicated unit tests for `(x & 0x0C) != 0` width straddling, `0xFFFF` signed `-1` water disablement, `comic_y + 13` / `comic_y + 29` wall probes, anti-stuck escape, and one-way platform side entry.

### Phase 3 (P0): Core Grounded & Airborne Movement Parity
**Target files:** [`include/comic2/player_controller.hpp`](../include/comic2/player_controller.hpp), [`src/player_controller.cpp`](../src/player_controller.cpp), [`src/dispatcher.cpp`](../src/dispatcher.cpp), [`src/default_handlers.cpp`](../src/default_handlers.cpp), [`tests/player_controller_tests.cpp`](../tests/player_controller_tests.cpp)
1. **Default to authentic DOS motion:** Use `make_original_dos_motion_config()` in `default_handlers.cpp` (`kDefaultMotion`). Remove `boots_equipped` `-2` impulse hack in `get_effective_motion_config` (boots add `+1` to `jump_counter` only).
2. **Match `game_main_loop` tick execution order:**
   - Run prologue every tick (`frame_counter++`, `anim_frame` `1..3`, `comic_state = 0`, `door_cooldown--`).
   - Unify grounded input + jump initiation so pressing Jump on the ground **transitions immediately into `player_update_physics` on the same tick** (preserving running `x_vel = ±5`, or setting `y_vel = +5, x_vel = 0, drop_through_ticks = 2` on `Down+Jump`).
   - Run jump-counter replenishment (`1000:2689`) in the post-movement epilogue whenever `!is_physics_active && !input.jump_pressed`.
3. **Implement 8-px horizontal stepping (`move_player_left` / `move_player_right`):**
   - 1-tick turn-in-place when `facing` differs from pressed direction.
   - Room-edge check (`x == 0` or `x + 16 >= room_w_px` → `check_horizontal_room_edge_transition` at `1000:35de` + `x_vel = 0`).
   - Lateral wall clearance via `tile_check_horizontal_step_clear`; commit `x ±= 8`, set `comic_state = Walk`, trigger horizontal camera deadzone scroll.
4. **Implement authentic `player_update_physics` (`1000:2a10`):**
   - Accumulative jump thrust (`--jump_counter; if (jump_counter > 0) { if (jump) y_vel -= 7; else jump_counter = 0; }`).
   - Save `prev_y_vel = y_vel`; clamp `comic_y = max(0, comic_y + y_vel)`; `y_vel = min(prev_y_vel + 5, 23)`.
   - Momentum counter `x_vel ∈ [-5, +5]` driving `move_left_step_grounded` / `move_right_step_grounded` with `±1` decay per step.
   - Ceiling probe when `y_vel <= 0` (`trigger_arm = 2`, snap `(y & 0xFFF0) + 10`).
   - Landing probes when `prev_y_vel > 0`: `drop_through_ticks` threshold override (`ds:0x0292` vs `ds:0x0294`), primary `+32` probe respecting `can_land_on_platform`, and secondary `+40` anti-tunneling probe.
   - Rising/apex `loc_2b4c` probe at `+32` updating `can_land_on_platform`.
   - Grounded ledge walk-off clamping `x_vel` to `[-1, +1]`, `y_vel = +5`, `jump_counter = 0`.
5. **Pit death & bounds:** Replace `clamp_player_vertical_bounds` / 320×200 clamping with post-frame `comic_y > room_height_pixels` death/respawn (`1000:29da`).
6. **Verify:** Migrate `player_controller_tests.cpp` and verify exact tick-by-tick trajectories against the Part 1 tables (51 px no boots, 70 px boots, 9 px short hop, 40 px running jump coast, 8 px ledge carry, drop-through, anti-tunneling, and turn-in-place).

### Phase 4 (P1): Camera Deadzone Scrolling & Animation Parity
**Target files:** [`include/comic2/renderer.hpp`](../include/comic2/renderer.hpp), [`src/renderer.cpp`](../src/renderer.cpp), [`src/bootstrap.cpp`](../src/bootstrap.cpp), [`src/default_handlers.cpp`](../src/default_handlers.cpp)
1. **Separate initial camera centering from per-tick deadzone scrolling:**
   - Keep `camera_update_x/y_follow_comic_clamped` (`0x60`/`0x40` centering) exclusively for room entry / respawn / transitions (`1000:18e0`).
   - Add `camera_scroll_x_deadzone` (scroll `±8` when `comic_x - camera_x` leaves `[0x50, 0x70]` or `[0x50, 0x60]` in swim, clamped to `[0, room_w_px - 0xD0]`) and `camera_scroll_y_deadzone` (`1000:2b8e`: keep `comic_y - camera_y` inside `[0x30, 0x50]`, clamped to `[0, room_h_px - 0xA0]`).
2. **Remove `clamp_player_to_room_bounds` 319×199 cap in `bootstrap.cpp`.**
3. **Fix animation cadence & state mapping:** Advance `comic_anim_frame` `1..3` every tick; map authentic `comic_state` `0..6` to the player sprite tables.
4. **Verify:** Camera stays still inside deadzones and steps cleanly at boundaries; room widths `> 320` px scroll smoothly.

### Phase 5 (P1): Swimming & Jetpack / Hover Modes
**Target files:** [`src/player_controller.cpp`](../src/player_controller.cpp), [`src/default_handlers.cpp`](../src/default_handlers.cpp), [`src/dispatcher.cpp`](../src/dispatcher.cpp), [`src/renderer.cpp`](../src/renderer.cpp)
1. **Water entry/exit & swimming (`1000:2dc6..30c5`):**
   - Grounded probe at `(x + 8, y + 31)` and airborne miss tile check at `(x, y + 32)` trigger `handle_water_entry`.
   - Implement 32×16 hitbox, splash overlay (`2` ticks), buoyancy `-5` (cap `-4`), `Up` `-2` px, `Down` `+7` (cap `+4`), 32-px horizontal stepping (`1000:3026`/`305e`), surface float, and Space/sideways water exit (`loc_2e4f`, `loc_2e96`).
2. **Authentic 4-tool mode system & Jetpack (`1000:327d..3467`):**
   - Replace invented `kModeSpeedBoost` / `kModeJumpBoost` / `kModeInvulnerability` and `down_pressed` cycling with `PgUp`/`PgDn` cycling over `0..3` gated by `has_wand`/`has_jetpack`/`has_pickaxe`.
   - Implement `handle_jetpack_hover_mode` (`1000:330f`) including packed-BCD fuel drain every 4th frame, Stage 14 lockout, thrust `-2` (cap `-12`), gravity `+1` (cap `+8`), ceiling snap, `Down` floor pass-through, and bottom clamp.
3. **Verify:** Unit tests covering water entry/exit geometry, surface jump-out, fuel drain, and hover thrust/gravity.

### Phase 6 (P2): Special Stage Mechanics, External Impulses, & Oracle Verification
**Target files:** [`src/player_controller.cpp`](../src/player_controller.cpp), [`src/default_handlers.cpp`](../src/default_handlers.cpp), [`src/entity_physics.cpp`](../src/entity_physics.cpp), [`tests/`](../tests/)
1. **Doorways (`1000:24a3`):** Wire `Up` + `door_cooldown == 0` doorway matching against extracted room doorway tables.
2. **Wand (`1000:30c6`) & Pickaxe (`1000:3468`) 3-tick locks:** Freeze movement for 3 ticks and run tile/entity transformation scripts.
3. **Stage 9 slippery/ice floor (`1000:25ba`), Stage 2 carrier (`1000:362a..385e`), Stage 9 minecart (`1000:385f..39ac`), and monster bouncers `0x7b..0x7f` (`1000:4e29..4f14`).**
4. **End-to-end oracle verification:** Record `(comic_x, comic_y, comic_x_vel, comic_y_vel, scroll_x, scroll_y)` traces from [`reference/run_dosbox.sh`](../reference/run_dosbox.sh) for standing jump, running jump, drop-through, ceiling bonk, wall collision, swimming, and jetpack flight, and assert frame-for-frame parity in `tests/`.
