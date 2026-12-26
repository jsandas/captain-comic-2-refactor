# Captain Comic II: Fractured Reality — Game Reference Tables

Auto-generated cross-reference mapping levels/rooms, enemies/NPCs/behaviors, and player items/tools/keys to the exact numbers and memory addresses used in the original DOS executable (`unpacked.exe`) and this C++ reimplementation.

Sources: `tools/extracted_level_data.json`, `reference/original/unpacked.exe`, `src/level_data.cpp`, `src/entity_runtime.cpp`, `src/player_controller.cpp`, `src/ui.cpp`, `src/cheats.cpp`, `reference/original/ComicFAQ.txt`.

---

## 1. Levels & Rooms

### 1.1 Level Overview (`level_id` 0–14)

| Level ID | Resource Prefix | Rooms | Area / World Name | Stage Selector (`DS:0x0990`) | Boss Archetype |
| ---: | :--- | ---: | :--- | :--- | :--- |
| `0` | `FR000.*` | `8` (0–7) | Planet Ogron Surface / Overworld | — | — |
| `1` | `FR001.*` | `9` (0–8) | Skrejgib Research Base | — | — |
| `2` | `FR002.*` | `4` (0–3) | The Mines | — | — |
| `3` | `FR003.*` | `2` (0–1) | Crystal Caverns (Green Ghost Passage) | — | — |
| `4` | `FR004.*` | `3` (0–2) | Endgame Base / Time Machine | — | — |
| `5` | `FR005.*` | `4` (0–3) | The Temple (6-World Hub) | — | — |
| `6` | `FR006.*` | `4` (0–3) | Magic — Forest & Castle | 1 (`MAGIC`) | — |
| `7` | `FR007.*` | `3` (0–2) | Magic — Castle Throne / Boss | — | `0x9D32` (Wizard on Throne, 15 HP) |
| `8` | `FR008.*` | `4` (0–3) | Techno — Park & Factory | 4 (`TECHNO`) | `0xA319` (Techno Boss, 10 HP) |
| `9` | `FR009.*` | `4` (0–3) | Ice — Mountains & Bobsled Run | 3 (`ICE`) | `0xA93A` (Ice Boss, 25 HP) |
| `10` | `FR010.*` | `9` (0–8) | Nature — Stormy Plains & Houses | 0 (`NATURE`) | `0xAFEB` (Nature Storm Boss, 20 HP) |
| `11` | `FR011.*` | `8` (0–7) | Time — Ancient Metropolis (Senots) | 2 (`TIME`) | — |
| `12` | `FR012.*` | `7` (0–6) | Time — 2028 Earthquake (Senots) | — | `0xBF7B` (Time Flaming Madman, 10 HP) |
| `13` | `FR013.*` | `2` (0–1) | Dreams — Star Ascent & Approach | 5 (`DREAMS`) | — |
| `14` | `FR014.*` | `12` (0–11) | Dreams — Castle, Wargames & Boss | — | `0xCE97` (Dreams Trophy Boss, 32 HP) |

**Total:** `15` levels, `83` rooms.

> **Note:** Level `0` (`FR000`) is the initial starting world (spawn: Room `0`, `x=568 / 0x0238`, `y=80 / 0x0050`). In `GAME.00x` save files, `DS:0x0214` holds the level ID and `DS:0x0216` holds the room ID.

### 1.2 Complete Room-by-Room Map (All 83 Rooms)

| Level | Room | Edge Transitions (`L,R`) | Doorways (`L,R` + Lock Ptr) | Archetypes (`CS Ptr`) |
| ---: | ---: | :--- | :--- | :--- |
| `0` | `0` | `L0 R1` | `L0 R3`, `L0 R5`, `L1 R0` (lock `0x0253`: Green Base Key), `L0 R6`, `L1 R8` (lock `0x0257`: Green Base Key) | `0x8091` |
| `0` | `1` | `L0 R0`, `L0 R2`, `L1 R0` | `L0 R4`, `L5 R0` (lock `0x025B`: Yellow Temple Key) | `0x8091`, `0x80B1`, `0x80C1` |
| `0` | `2` | `L0 R1` | `L2 R0` | `0x80A1`, `0x80B1`, `0x80C1`, `0x80D1` |
| `0` | `3` | — | `L0 R0` | `0x80B1`, `0x80D1`, `0x80E1` |
| `0` | `4` | — | `L0 R1` | `0x80B1`, `0x80D1`, `0x80E1` |
| `0` | `5` | — | `L0 R0` | — |
| `0` | `6` | — | `L0 R0`, `L3 R0` (lock `0x025F`: Green Skull Key) | — |
| `0` | `7` | — | `L4 R2` | `0x80F1`, `0x8101` |
| `1` | `0` | `L0 R1`, `L1 R1` | `L0 R0` (lock `0x0253`: Green Base Key) | `0x8700`, `0x8720`, `0x8730`, `0x8740`, `0x8750` |
| `1` | `1` | `L1 R0`, `L1 R2`, `L1 R4`, `L1 R5`, `L1 R7` | — | `0x8710`, `0x8730` |
| `1` | `2` | `L1 R1`, `L1 R3` | — | `0x8700`, `0x8730` |
| `1` | `3` | `L1 R2`, `L1 R7` | `L1 R8` | `0x8700`, `0x8710` |
| `1` | `4` | `L1 R1` | — | `0x8700` |
| `1` | `5` | `L1 R1`, `L1 R6` | — | `0x8700` |
| `1` | `6` | `L1 R5`, `L1 R7` | — | `0x8760` |
| `1` | `7` | `L1 R1`, `L1 R3`, `L1 R6` | — | — |
| `1` | `8` | — | `L0 R0` (lock `0x0257`: Green Base Key), `L1 R3` | `0x8700` |
| `2` | `0` | `L2 R1` | `L0 R2`, `L2 R2` (lock `0x0263`: Blue Mines Key) | `0x8D98`, `0x8DA8` |
| `2` | `1` | `L2 R0`, `L2 R2` | — | `0x8D98`, `0x8DA8` |
| `2` | `2` | `L2 R1` | `L2 R0` (lock `0x0263`: Blue Mines Key), `L2 R3` (lock `0x0267`: Blue Mines Key), `L3 R0` (lock `0x026B`: Green Skull Key) | `0x8D98`, `0x8DA8` |
| `2` | `3` | — | `L2 R2` (lock `0x0267`: Blue Mines Key) | `0x8D98`, `0x8DA8` |
| `3` | `0` | `L3 R1` | `L2 R2` (lock `0x026B`: Green Skull Key), `L0 R6` (lock `0x025F`: Green Skull Key) | `0x90F3` |
| `3` | `1` | `L3 R0` | — | `0x90F3`, `0x9103` |
| `4` | `0` | `L0 R1` | `L0 R0` | `0x92DA` |
| `4` | `1` | — | `L0 R0` | — |
| `4` | `2` | — | `L0 R7`, Victory/Ending | `0x92EA` |
| `5` | `0` | — | `L5 R1`, `L5 R0`, `L0 R1` (lock `0x025B`: Yellow Temple Key), `L5 R3` | `0x94F1`, `0x9501` |
| `5` | `1` | — | `L5 R0`, `L5 R1`, `L5 R2` | `0x94F1`, `0x9501` |
| `5` | `2` | — | `L5 R1`, `L5 R2`, `L5 R3` | `0x94F1`, `0x9501` |
| `5` | `3` | — | `L5 R0` | `0x9511` |
| `6` | `0` | `L6 R1` | Blocked/Special, `L6 R2` | `0x9926`, `0x9936`, `0x9956` |
| `6` | `1` | `L6 R0`, `L6 R2` | — | `0x9926`, `0x9936`, `0x9946`, `0x9956` |
| `6` | `2` | `L6 R1` | `L6 R0`, `L7 R0` (lock `0x026F`: Red Castle Key) | `0x9946` |
| `6` | `3` | — | Blocked/Special | `0x9946` |
| `7` | `0` | `L7 R1` | `L7 R0`, `L6 R2` (lock `0x026F`: Red Castle Key) | `0x9D02`, `0x9D12`, `0x9D22` |
| `7` | `1` | `L7 R0` | `L7 R2` | `0x9CF2`, `0x9D02`, `0x9D12`, `0x9D22` |
| `7` | `2` | — | `L7 R1` | `0x9CF2`, `0x9D02`, `0x9D12`, `0x9D22`, `0x9D32` |
| `8` | `0` | — | Blocked/Special, `L8 R1` | `0xA2C9` |
| `8` | `1` | — | `L8 R0`, `L8 R1`, `L8 R2` | `0xA2D9`, `0xA2F9` |
| `8` | `2` | — | `L8 R1`, `L8 R2` (lock `0x0273`: Key Card), `L8 R3` | `0xA2D9` |
| `8` | `3` | — | `L8 R2`, `L8 R3` | `0xA2E9`, `0xA309`, `0xA319` |
| `9` | `0` | `L9 R1` | Blocked/Special, `L9 R2` (lock `0x0277`: White Snow Key), `L9 R3` | `0xA95A`, `0xA96A` |
| `9` | `1` | `L9 R0`, `L9 R2` | — | — |
| `9` | `2` | `L9 R1` | `L9 R0` (lock `0x0277`: White Snow Key) | `0xA93A`, `0xA94A`, `0xA95A`, `0xA96A`, `0xA97A` |
| `9` | `3` | — | `L9 R0` | `0xA95A`, `0xA96A` |
| `10` | `0` | `L10 R1` | Blocked/Special, `L10 R2` | `0xAF5B`, `0xAF6B` |
| `10` | `1` | `L10 R0` | `L10 R3`, `L10 R6` | `0xAF6B`, `0xAF7B`, `0xAF8B` |
| `10` | `2` | — | `L10 R0` | `0xAF9B` |
| `10` | `3` | — | `L10 R1` | `0xAF9B`, `0xAFAB` |
| `10` | `4` | `L10 R5` | `L10 R7` | `0xAFBB`, `0xAFCB` |
| `10` | `5` | `L10 R4` | — | `0xAFBB`, `0xAFCB`, `0xAFDB`, `0xAFEB` |
| `10` | `6` | — | `L10 R1`, `L10 R7`, `L10 R8` | `0xAFBB`, `0xAFCB` |
| `10` | `7` | — | `L10 R6`, `L10 R4` | `0xAF7B` |
| `10` | `8` | — | `L10 R6` | `0xAF7B` |
| `11` | `0` | `L11 R1` | Blocked/Special, `L11 R3`, `L11 R4` | `0xB918`, `0xB928`, `0xB938` |
| `11` | `1` | `L11 R0` | `L11 R5`, `L11 R6` | `0xB918`, `0xB928` |
| `11` | `2` | — | `L11 R4`, `L11 R7` | `0xB918`, `0xB928` |
| `11` | `3` | — | `L11 R0` | `0xB908` |
| `11` | `4` | — | `L11 R2`, `L11 R0` | `0xB908`, `0xB918` |
| `11` | `5` | — | `L11 R1` | `0xB918` |
| `11` | `6` | — | `L11 R1` | `0xB908`, `0xB918` |
| `11` | `7` | — | `L11 R2`, `L12 R0` (lock `0x027B`: Yellow Time Machine Key) | — |
| `12` | `0` | — | `L11 R7` (lock `0x027B`: Yellow Time Machine Key), `L12 R1` | `0xBF6B` |
| `12` | `1` | `L12 R2` | `L12 R0`, `L12 R3`, `L12 R4` | `0xBF1B`, `0xBF3B`, `0xBF6B` |
| `12` | `2` | `L12 R1` | `L12 R5`, `L12 R6` (lock `0x027F`: Red Crystal Chamber Key) | `0xBF1B`, `0xBF2B`, `0xBF3B`, `0xBF6B` |
| `12` | `3` | — | `L12 R1` | `0xBF1B`, `0xBF2B` |
| `12` | `4` | — | `L12 R1` | `0xBF1B`, `0xBF6B` |
| `12` | `5` | — | `L12 R2` | `0xBF1B`, `0xBF2B`, `0xBF4B`, `0xBF5B`, `0xBF6B`, `0xBF7B` |
| `12` | `6` | — | `L12 R2` (lock `0x027F`: Red Crystal Chamber Key) | `0xBF2B` |
| `13` | `0` | — | Blocked/Special, `L13 R1` (lock `0x0283`: Teddy Bear) | `0xC6CC`, `0xC6EC` |
| `13` | `1` | — | `L13 R0` (lock `0x0283`: Teddy Bear), `L14 R0` | `0xC6DC`, `0xC6FC`, `0xC70C`, `0xC71C` |
| `14` | `0` | `L14 R1` | `L13 R1` | `0xCDE7`, `0xCE07` |
| `14` | `1` | `L14 R0`, `L14 R8` | `L14 R2` | `0xCDD7`, `0xCE07` |
| `14` | `2` | — | `L14 R1`, `L14 R3`, `L14 R5` | `0xCDD7` |
| `14` | `3` | — | `L14 R2`, `L14 R4` | `0xCDF7` |
| `14` | `4` | — | `L14 R3` | `0xCDF7` |
| `14` | `5` | — | `L14 R2`, `L14 R6` | `0xCDF7`, `0xCE07`, `0xCE87` |
| `14` | `6` | — | `L14 R5`, Blocked/Special (lock `0x0287`: Prohibited / No-Entry Icon), `L14 R7` | `0xCDD7`, `0xCE07`, `0xCE87` |
| `14` | `7` | — | `L14 R6`, Blocked/Special (lock `0x0287`: Prohibited / No-Entry Icon), `L14 R8` | `0xCE07`, `0xCE77`, `0xCE87` |
| `14` | `8` | `L14 R1` | `L14 R7`, `L14 R9` (lock `0x028B`: Blue Team Key) | `0xCE87` |
| `14` | `9` | `L14 R10` | `L14 R8` (lock `0x028B`: Blue Team Key) | `0xCE17`, `0xCE27`, `0xCE37`, `0xCE47`, `0xCE57` |
| `14` | `10` | `L14 R9`, `L14 R11` | — | `0xCE87` |
| `14` | `11` | `L14 R10` | — | `0xCE67`, `0xCE97`, `0xCEA7` |

---

## 2. Enemies, Hazards & NPCs

### 2.1 AI Behavior Jump Table (`behavior_id` 1–33 at `CS:0x4AE3`)

| ID | ASM Addr | C++ Constant | Summary |
| ---: | :--- | :--- | :--- |
| `1` | `0x50E7` | `kBehaviorAsm01_LedgePatrol` | Patrols horizontally at 4 px/tick, reversing at walls or ledges |
| `2` | `0x5149` | `kBehaviorAsm02_ProximityHopper` | Sits idle until Comic is within 32 px X, then hops toward Comic (vy=-9) |
| `3` | `0x51BD` | `kBehaviorAsm03_OscillatingFloater` | Oscillates vertically (vy in -4..+4) while cruising horizontally at 4 px/tick |
| `4` | `0x51F9` | `kBehaviorAsm04_TimidFollower` | Walks toward Comic only when Comic faces away; hops over walls (vy=-9) |
| `5` | `0x5259` | `kBehaviorAsm05_Swooper` | Cruises horizontally at 4 px/tick; surges to 8 px/tick when |dy| <= 8 |
| `6` | `0x5273` | `kBehaviorAsm06_FlyingHomingChaser` | Flies homing toward Comic (vy=±2, vx=4, turn-only tick on X flip) |
| `7` | `0x52BF` | `kBehaviorAsm07_StaticSentry` | Stationary; turns horizontally to face Comic (used for NPCs & bosses) |
| `8` | `0x52CF` | `kBehaviorAsm08_ProximitySentry` | Ledge patrols until Comic is within 32 px X, then stops and holds facing |
| `9` | `0x5361` | `kBehaviorAsm09_HeavyLeaper` | 12-tick dive/leap cycle toward Comic with 3-tick ground pause |
| `10` | `0x53E9` | `kBehaviorAsm10_GhostPhaser` | Phases through solid tiles (thresholds disabled) chasing Comic |
| `11` | `0x5438` | `kBehaviorAsm11_HighBouncer` | Bounces continuously with initial vy=-8 and horizontal speed 8 |
| `12` | `0x5455` | `kBehaviorAsm12_CeilingDropHazard` | Drops from ceiling when Comic is below within 32 px X; otherwise patrols |
| `13` | `0x54EE` | `kBehaviorAsm13_FastLedgePatrol` | Patrols horizontally at 8 px/tick, reversing at walls or ledges |
| `14` | `0x5550` | `kBehaviorAsm14_DirectionLockedWalker` | Locks initial direction toward Comic, walks at 4 px/tick with gravity |
| `15` | `0x5570` | `kBehaviorAsm15_GroundPounder` | Vertical jumper/pounder; leaps (vy=-9) when Comic is within 8 px X |
| `16` | `0x5591` | `kBehaviorAsm16_DiagonalBouncer` | Bounces diagonally at vx=4, vy=±4 off walls, floors, and ceilings |
| `17` | `0x55B9` | `kBehaviorAsm17_TrampolineJumper` | High-arc jumper (vy=-12 on landing) aiming toward Comic at vx=4 |
| `18` | `0x55DA` | `kBehaviorAsm18_WallJumpingRunner` | Runs toward Comic at 4 px/tick; jumps (vy=-9) when hitting a wall |
| `19` | `0x561B` | `kBehaviorAsm19_DropTrap1` | Waits until dy >= 0 and dx <= dy, drops with gravity, resets on landing |
| `20` | `0x566A` | `kBehaviorAsm20_SpikeDropTrap2` | Drops immediately with gravity and resets on landing |
| `21` | `0x568C` | `kBehaviorAsm21_HovercraftOscillator` | Cruises left at 8 px/tick with wave oscillation and bounce |
| `22` | `0x56D3` | `kBehaviorAsm22_TwoPhaseDrone` | Phase 1 hovers 24 px above Comic; Phase 2 dives directly toward Comic |
| `23` | `0x576D` | `kBehaviorAsm23_FastRammer` | Rushes Comic at 8 px/tick; leaps when facing same dir or hitting walls |
| `24` | `0x57C3` | `kBehaviorAsm24_CeilingDropGhost` | Waits until dy >= 0 and dx <= dy, then drops through tiles (+2/tick grav) |
| `25` | `0x5814` | `kBehaviorAsm25_InvertedCeilingCrawler` | Moves vertically at ±4 px/tick, bouncing between floor and ceiling |
| `26` | `0x583F` | `kBehaviorAsm26_StraightHorizCruiser` | Cruises horizontally at 4 px/tick, bouncing off walls |
| `27` | `0x5852` | `kBehaviorAsm27_BossWalker` | Stage 13 scripted walker / descending star sequence |
| `28` | `0x58AD` | `kBehaviorAsm28_BossSwooper` | Stage 13 scripted swooper / horizontal exit sequence |
| `29` | `0x5901` | `kBehaviorAsm29_LeftwardDart` | Moves left at 4 px/tick; deactivates and resets on wall collision |
| `30` | `0x5920` | `kBehaviorAsm30_TorpedoSprinter` | Sprints right at 8 px/tick when Comic is within 16 px (tracks up to 48 px) |
| `31` | `0x596C` | `kBehaviorAsm31_HeavyStalactite` | Waits until Comic is below (dx <= dy - h), drops and resets on landing |
| `32` | `0x59C1` | `kBehaviorAsm32_LeftSwoopDiver` | Dives left at vx=12 toward Comic; deactivates on impact/wall |
| `33` | `0x59C9` | `kBehaviorAsm33_RightSwoopDiver` | Waits until Comic is 72 px right, then dives right at vx=12 |

### 2.2 All 85 Monster & NPC Archetypes

| # | CS Ptr (Hex) | CS Ptr (Dec) | W×H | `type_flags` | Decoded Role / Stats | Behavior ID | Spawn Rooms | Description |
| ---: | :--- | ---: | :---: | :--- | :--- | ---: | :--- | :--- |
| `0` | `0x8091` | `32913` | 16×24 | `0x0002` | Normal enemy (dmg 2) | `1` | L0 R0/1 | Waltzing flower / surface walker (L0) |
| `1` | `0x80A1` | `32929` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `2` | L0 R2 | Hopping ground bug (L0) |
| `2` | `0x80B1` | `32945` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `3` | L0 R1/2/3/4 | Floating creature (L0) |
| `3` | `0x80C1` | `32961` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `4` | L0 R1/2 | Shrub / potted plant (L0) |
| `4` | `0x80D1` | `32977` | 16×8 | `0x0001` | Normal enemy (dmg 1) | `5` | L0 R2/3/4 | Small green fish (L0) |
| `5` | `0x80E1` | `32993` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `6` | L0 R3/4 | Flying chaser / red fish (L0) |
| `6` | `0x80F1` | `33009` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L0 R7 | Endgame NPC (L0 R7) |
| `7` | `0x8101` | `33025` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L0 R7 | Endgame NPC (L0 R7) |
| `8` | `0x8700` | `34560` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `1` | L1 R0/2/3/4/5/8 | Base patrol unit / little tank (L1) |
| `9` | `0x8710` | `34576` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L1 R1/3 | Skrejgib NPC (L1 R1/R3) |
| `10` | `0x8720` | `34592` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `3` | L1 R0 | Floating creature (L1) |
| `11` | `0x8730` | `34608` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `4` | L1 R0/1/2 | Potted plant / shrub (L1) |
| `12` | `0x8740` | `34624` | 16×8 | `0x0001` | Normal enemy (dmg 1) | `5` | L1 R0 | Small green fish (L1) |
| `13` | `0x8750` | `34640` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `6` | L1 R0 | Flying chaser (L1) |
| `14` | `0x8760` | `34656` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L1 R6 | Skrejgib NPC — escape pod (L1 R6) |
| `15` | `0x8D98` | `36248` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `8` | L2 R0/1/2/3 | Mine Sentry / cave mouse (L2) |
| `16` | `0x8DA8` | `36264` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `9` | L2 R0/1/2/3 | Mine Leaper (L2) |
| `17` | `0x90F3` | `37107` | 16×32 | `0x8001` | Invulnerable enemy (dmg 1) | `10` | L3 R0/1 | Green Ghost (invulnerable, phases walls; L3) |
| `18` | `0x9103` | `37123` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L3 R1 | Native NPC — temple key keeper (L3 R1) |
| `19` | `0x92DA` | `37594` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L4 R0 | Endgame NPC (L4 R0) |
| `20` | `0x92EA` | `37610` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L4 R2 | Endgame NPC — time machine (L4 R2) |
| `21` | `0x94F1` | `38129` | 16×16 | `0x7F00` | Spring/platform (`0x7F`, dmg 0) | `11` | L5 R0/1/2 | Temple Bouncer / spring (harmless; L5) |
| `22` | `0x9501` | `38145` | 16×16 | `0x0003` | Normal enemy (dmg 3) | `6` | L5 R0/1/2 | Temple Flying Chaser (L5) |
| `23` | `0x9511` | `38161` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L5 R3 | Native NPC — 6-world device (L5 R3) |
| `24` | `0x9926` | `39206` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `12` | L6 R0/1 | Magic ceiling drop hazard (L6) |
| `25` | `0x9936` | `39222` | 32×16 | `0x0004` | Normal enemy (dmg 4) | `1` | L6 R0/1 | Giant ant / forest crawler (L6) |
| `26` | `0x9946` | `39238` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L6 R1/2/3 | Forest/castle native NPC (L6) |
| `27` | `0x9956` | `39254` | 8×32 | `0x0002` | Normal enemy (dmg 2) | `25` | L6 R0/1 | Vertical castle/forest crawler (L6) |
| `28` | `0x9CF2` | `40178` | 16×8 | `0x0002` | Normal enemy (dmg 2) | `3` | L7 R1/2 | Castle floater (L7) |
| `29` | `0x9D02` | `40194` | 16×8 | `0x7E00` | Spring/platform (`0x7E`, dmg 0) | `14` | L7 R0/1/2 | Castle horizontal hazard / mover (harmless `0x7E00`; L7) |
| `30` | `0x9D12` | `40210` | 16×16 | `0x7D00` | Spring/platform (`0x7D`, dmg 0) | `15` | L7 R0/1/2 | Green lifting/bouncing thing (harmless `0x7D00`; L7) |
| `31` | `0x9D22` | `40226` | 16×16 | `0x0003` | Normal enemy (dmg 3) | `7` | L7 R0/1/2 | Blue sparkly / castle hazard (L7) |
| `32` | `0x9D32` | `40242` | 24×32 | `0x010F` | Boss (15 HP) | `7` | L7 R2 | **BOSS:** Wizard on Throne (15 HP; L7 R2) |
| `33` | `0xA2C9` | `41673` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `16` | L8 R0 | Techno mechanical bird / bouncer (L8) |
| `34` | `0xA2D9` | `41689` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `17` | L8 R1/2 | Boingy jumper (L8) |
| `35` | `0xA2E9` | `41705` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `11` | L8 R3 | Techno high bouncer (L8) |
| `36` | `0xA2F9` | `41721` | 16×32 | `0x0004` | Normal enemy (dmg 4) | `13` | L8 R1 | Techno robot (L8) |
| `37` | `0xA309` | `41737` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `10` | L8 R3 | Techno phasing enemy (L8) |
| `38` | `0xA319` | `41753` | 24×32 | `0x010A` | Boss (10 HP) | `7` | L8 R3 | **BOSS:** Techno Boss (10 HP; L8 R3) |
| `39` | `0xA93A` | `43322` | 16×32 | `0x0119` | Boss (25 HP) | `7` | L9 R2 | **BOSS:** Ice Boss (25 HP; L9 R2) |
| `40` | `0xA94A` | `43338` | 16×16 | `0x0003` | Normal enemy (dmg 3) | `9` | L9 R2 | Ice heavy leaper (L9 R2) |
| `41` | `0xA95A` | `43354` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `18` | L9 R0/2/3 | Ice wall-jumping creature (L9) |
| `42` | `0xA96A` | `43370` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `19` | L9 R0/2/3 | Falling icicle trap (L9) |
| `43` | `0xA97A` | `43386` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `20` | L9 R2 | Falling icicle hazard 2 (L9 R2) |
| `44` | `0xAF5B` | `44891` | 16×16 | `0x7C00` | Invuln bouncer/entity (`0x7C`) | `21` | L10 R0 | Tornado (bouncer, invulnerable `0x7C00`; L10 R0) — *beh 21* |
| `45` | `0xAF6B` | `44907` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `21` | L10 R0/1 | Blowing bush / bird hazard (L10 R0–1) |
| `46` | `0xAF7B` | `44923` | 16×32 | `0x8004` | Invulnerable enemy (dmg 4) | `16` | L10 R1/7/8 | Nature invulnerable hazard (L10 R1/R7–8) |
| `47` | `0xAF8B` | `44939` | 16×16 | `0x0003` | Normal enemy (dmg 3) | `21` | L10 R1 | Blowing hazard (L10 R1) |
| `48` | `0xAF9B` | `44955` | 16×32 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L10 R2/3 | House NPC — farmer/family (L10 R2–3) |
| `49` | `0xAFAB` | `44971` | 16×24 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L10 R3 | House NPC — child (L10 R3) |
| `50` | `0xAFBB` | `44987` | 32×8 | `0x0002` | Normal enemy (dmg 2) | `6` | L10 R4/5/6 | Water snake / cave swimmer (L10 R4–6) |
| `51` | `0xAFCB` | `45003` | 16×32 | `0x0004` | Normal enemy (dmg 4) | `7` | L10 R4/5/6 | Red wiggly stationary hazard (L10 R4–6) |
| `52` | `0xAFDB` | `45019` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `22` | L10 R5 | Nature cave drone (L10 R5) |
| `53` | `0xAFEB` | `45035` | 16×32 | `0x0114` | Boss (20 HP) | `7` | L10 R5 | **BOSS:** Nature Storm Boss (20 HP; L10 R5) |
| `54` | `0xB908` | `47368` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `23` | L11 R3/4/6 | Metropolis rammer (L11) |
| `55` | `0xB918` | `47384` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `22` | L11 R0/1/2/4/5/6 | Blue flying bug / drone (L11) |
| `56` | `0xB928` | `47400` | 32×8 | `0x0003` | Normal enemy (dmg 3) | `13` | L11 R0/1/2 | Metropolis fast ground enemy (L11) |
| `57` | `0xB938` | `47416` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L11 R0 | Metropolis sign/NPC (L11 R0) |
| `58` | `0xBF1B` | `48923` | 16×32 | `0x8003` | Invulnerable enemy (dmg 3) | `24` | L12 R1/2/3/4/5 | Invulnerable falling brick/flame (L12) |
| `59` | `0xBF2B` | `48939` | 16×16 | `0x8003` | Invulnerable enemy (dmg 3) | `24` | L12 R2/3/5/6 | Invulnerable falling brick (L12) |
| `60` | `0xBF3B` | `48955` | 16×16 | `0x8001` | Invulnerable enemy (dmg 1) | `24` | L12 R1/2 | Invulnerable falling flame (L12) |
| `61` | `0xBF4B` | `48971` | 16×32 | `0x0004` | Normal enemy (dmg 4) | `24` | L12 R5 | Falling brick/flame (L12 R5) |
| `62` | `0xBF5B` | `48987` | 16×16 | `0x0001` | Normal enemy (dmg 1) | `21` | L12 R5 | Time flame hazard (L12 R5) |
| `63` | `0xBF6B` | `49003` | 16×32 | `0x7B00` | Invuln bouncer/entity (`0x7B`) | `13` | L12 R0/1/2/4/5 | Running native (bouncer/harmless `0x7B00`; L12) |
| `64` | `0xBF7B` | `49019` | 24×32 | `0x010A` | Boss (10 HP) | `7` | L12 R5 | **BOSS:** Flaming Madman (10 HP; L12 R5) |
| `65` | `0xC6CC` | `50892` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `27` | L13 R0 | Shooting star NPC (scripted walker; L13 R0) |
| `66` | `0xC6DC` | `50908` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `29` | L13 R1 | UFO / leftward dart (L13 R1) |
| `67` | `0xC6EC` | `50924` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `26` | L13 R0 | UFO cruiser (L13 R0) |
| `68` | `0xC6FC` | `50940` | 32×16 | `0x0004` | Normal enemy (dmg 4) | `21` | L13 R1 | UFO oscillator (L13 R1) |
| `69` | `0xC70C` | `50956` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `28` | L13 R1 | Star NPC (scripted swooper; L13 R1) |
| `70` | `0xC71C` | `50972` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L13 R1 | Star NPC (stationary; L13 R1) |
| `71` | `0xCDD7` | `52695` | 16×32 | `0x0004` | Normal enemy (dmg 4) | `17` | L14 R1/2/6 | Bouncing trophy / castle enemy (L14) |
| `72` | `0xCDE7` | `52711` | 16×16 | `0x8000` | Friendly NPC (harmless, invuln) | `30` | L14 R0 | Runaway crystal NPC (torpedo sprinter; L14 R0) |
| `73` | `0xCDF7` | `52727` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `1` | L14 R3/4/5 | Castle patrol enemy (L14 R3–5) |
| `74` | `0xCE07` | `52743` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `11` | L14 R0/1/5/6/7 | Bouncing crystal with face (L14) |
| `75` | `0xCE17` | `52759` | 8×16 | `0x0001` | Normal enemy (dmg 1) | `1` | L14 R9 | Wargames marching soldier (L14 R9) |
| `76` | `0xCE27` | `52775` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `1` | L14 R9 | Wargames patrol soldier (L14 R9) |
| `77` | `0xCE37` | `52791` | 32×16 | `0x0002` | Normal enemy (dmg 2) | `22` | L14 R9 | Wargames tank / drone (L14 R9) |
| `78` | `0xCE47` | `52807` | 16×16 | `0x8003` | Invulnerable enemy (dmg 3) | `32` | L14 R9 | Wargames diving helicopter / missile (left; L14 R9) |
| `79` | `0xCE57` | `52823` | 16×16 | `0x8003` | Invulnerable enemy (dmg 3) | `33` | L14 R9 | Wargames diving helicopter / missile (right; L14 R9) |
| `80` | `0xCE67` | `52839` | 16×16 | `0x0002` | Normal enemy (dmg 2) | `17` | L14 R11 | Boss arena bouncing trophy (L14 R11) |
| `81` | `0xCE77` | `52855` | 16×48 | `0x0004` | Normal enemy (dmg 4) | `31` | L14 R7 | Falling banner sword / stalactite (L14 R7) |
| `82` | `0xCE87` | `52871` | 16×48 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L14 R5/6/7/8/10 | Wargames native NPC (L14 R5–8/R10) |
| `83` | `0xCE97` | `52887` | 16×48 | `0x0120` | Boss (32 HP) | `7` | L14 R11 | **BOSS:** Trophy Boss (32 HP; L14 R11) |
| `84` | `0xCEA7` | `52903` | 16×48 | `0x8000` | Friendly NPC (harmless, invuln) | `7` | L14 R11 | Boss room NPC (L14 R11) |

**Total:** `85` archetypes across `33` behavior handlers.

> **Note:** Prior to the fireball collision fix, authentic monsters with `behavior_id & 0x0F` equal to `4` or `5` (Behaviors `4`, `5`, `20`, `21`) were mistakenly skipped as synthetic gem/powerup drops in `apply_projectile_entity_collisions`.

---

## 3. Player Items, Tools & Keys

### 3.1 Action Modes / HUD Tools (`DS:0x0896`)

| Mode ID | Tool | Unlock Flag / Var | HUD Row Y | Icon `SEG_STACK` | Acquisition |
| ---: | :--- | :--- | :--- | :--- | :--- |
| `0` | Blastola Cola (Fireball) | `DS:0x021C` (`firepower`, capped at `6` in DOS `1000:4637`, `5` for C++ active slots/cheats, `8` for legacy synthetic powerup drops in `src/entity_runtime.cpp`) | `0x5E` (94) | Baked in `FRPAK.001` | Collected from `0xA09C` pickups (L0 R0, L5 R1, L8 R1–2, L12 R3) |
| `1` | Pickaxe | `DS:0x021D` (`pickaxe_equipped`) | `0x77` (119) | `0x9EAA` | Given by Skrejgib NPC in L1 R6 (escape pod) |
| `2` | Jetpack | `DS:0x021E` (`jetpack_equipped`) | `0x90` (144) | `0x9F50` | L8 R2 (Techno hidden room) |
| `3` | Wand | `DS:0x021F` (`wand_equipped`) | `0xA9` (169) | `0x9FF6` | L7 R2 (Magic, behind Wizard throne) |

> **Code note:** In `src/player_controller.cpp`, `kActionModePickaxe` is `1` and `kActionModeWand` is `3` matching `DS:0x021D` / `DS:0x021F`.

### 3.2 Pickup Handler Jump Table (`CS:0x4367`, when `(flags & 0x7FFF) < 0x80`)

When `(flags & 0x7FFF) >= 0x80` (bit 7 set), the object is an **inventory item** placed into one of the 13 bottom HUD slots (`DS:0x0239`, `X = 8 + 16*slot, Y = 0xB1`), and the high byte (bits 8–14, e.g., `0x04`, `0x05`, `0x06`, `0x08`) is added to the BCD score in tens of points (`1000:44B8`). Bit 15 (`0x8000`) marks the object as hidden until revealed.

| Handler ID | ASM Addr | Effect |
| :--- | :--- | :--- |
| `0x00` | `0x4655` | No-op (placeholder) |
| `0x01` | `0x4657` | Unlock Jetpack (`DS:0x021E = 1`), draw icon at `(0xF0, 0x90)`, score +80 |
| `0x02` | `0x467B` | Unlock Wand (`DS:0x021F = 1`), draw icon at `(0xF0, 0xA9)`, score +80 |
| `0x03` | `0x462F` | Blastola Cola: `DS:0x021C` +1 (cap 6 DOS), redraw `(0x120, 0x5E)`, score +10 |
| `0x04` | `0x469F` | Gem counter `DS:0x0224` +1 (wraps 100 -> extra life) |
| `0x05` | `0x46A8` | Gem counter `DS:0x0224` +5 (wraps 100 -> extra life) |
| `0x06` | `0x46B2` | Gem counter `DS:0x0224` +10, score +10 |
| `0x07` | `0x459B` | Extra Life (`DS:0x028F` +1 BCD, max 99), score +50 |
| `0x08` | `0x45D6` | Fuel Pack (`DS:0x0222` +25 BCD, max 99) |
| `0x09` | `0x4615` | Shield refill (`DS:0x08ED = 12`), score +10 |
| `0x0080` | — | Inventory item stored in `DS:0x0239` (13 bottom HUD slots, `X = 8 + 16*slot, Y = 0xB1`); high byte = score delta × 10 |

### 3.3 All Mapped Object Items (`CS:0x0AF0`, 250 Records / 35 Distinct Sprites)

| Sprite `SEG_STACK` | Name | Count | Sample Rec # (`CS Addr`) | Sample Flags | Locations (`L,R`) | Transform (`DS:0x0946`) | Counts for Medal (`1000:63AE`) |
| :--- | :--- | ---: | :--- | :--- | :--- | :--- | :--- |
| `0x9C12` | Small Gem (+1) | `28` | `#11` (`0x0B74`) | `0x8004` | L0 R2/4/5, L1 R1/3/4, L2 R0, L11 R4 | — | No |
| `0x9CB8` | Medium Gem (+5) | `47` | `#2` (`0x0B08`) | `0x8005` | L0 R0/2/4/5, L1 R2/4, L2 R0/2, L8 R2, L11 R3/4/6, L12 R3/4 | → `0x9C12` (`0x0004`) | No |
| `0x9D5E` | Large Gem (+10) | `72` | `#1` (`0x0AFC`) | `0x8006` | L0 R0/4/5, L1 R2/4, L2 R2/3, L6 R0/1, L7 R0/1, L8 R0/1/2/3, L9 R0/3, L11 R3/4/6, L12 R3, L13 R1, L14 R3 | → `0xA28E` (`0x0009`) | No |
| `0x9E04` | Extra Life | `18` | `#6` (`0x0B38`) | `0x8007` | L0 R2/3, L1 R7, L2 R1, L3 R1, L6 R0, L7 R0, L8 R3, L9 R0/2, L10 R4, L11 R3 | — | No |
| `0x9F50` | Jetpack | `1` | `#140` (`0x1180`) | `0x0001` | L8 R2 | — | Yes (`DS:0x021E == 1`) |
| `0x9FF6` | Wand | `1` | `#124` (`0x10C0`) | `0x8002` | L7 R2 | — | No |
| `0xA09C` | Blastola Cola | `6` | `#0` (`0x0AF0`) | `0x8003` | L0 R0, L5 R1, L8 R1/2, L12 R3 | — | Indirect (`DS:0x021C`, base count; cap `6` DOS / `5` C++ cheats & active slots / `8` synthetic drop) |
| `0xA142` | Broken Lantern | `1` | `#73` (`0x0E5C`) | `0x8580` | L2 R0 | → `0xB094` (`0x0080`) | Yes (as `0xB094`, rec #73) |
| `0xA1E8` | Lantern (Nature House) | `1` | `#171` (`0x12F4`) | `0x0080` | L10 R3 | → `0x9CB8` (`0x0005`) | No |
| `0xA28E` | Shield | `36` | `#3` (`0x0B14`) | `0x8009` | L0 R0/2, L1 R0/5, L2 R0, L3 R0/1, L6 R0/1, L7 R0, L9 R2, L10 R2/3/4, L11 R0/3/4/6, L12 R4/5, L13 R1, L14 R4/6/9/10 | — | No |
| `0xA502` | Corkscrew | `1` | `#110` (`0x1018`) | `0x0880` | L6 R1 | — | Yes (`CS:0x1022`) |
| `0xA5A8` | Pinwheel | `1` | `#161` (`0x127C`) | `0x8880` | L9 R2 | — | Yes (`CS:0x1286`) |
| `0xA64E` | Green Base Key | `1` | `#38` (`0x0CB8`) | `0x0480` | L1 R0 | — | Yes (`CS:0x0CC2`) |
| `0xA8CC` | Hammer (Inventory) | `1` | `#48` (`0x0D30`) | `0x8080` | L1 R3 | — | No |
| `0xA972` | Screwdriver (Inventory) | `1` | `#49` (`0x0D3C`) | `0x8080` | L1 R3 | — | No |
| `0xAA18` | Tuning Fork (Inventory) | `1` | `#50` (`0x0D48`) | `0x8080` | L1 R3 | → `0x9E04` (`0x0007`) | No |
| `0xAABE` | Fuel Pack | `12` | `#53` (`0x0D6C`) | `0x8008` | L1 R3, L8 R2, L10 R8, L11 R0 | — | No |
| `0xAB64` | Blue Mines Key | `1` | `#91` (`0x0F34`) | `0x0480` | L2 R2 | — | Yes (`CS:0x0F3E`) |
| `0xAC0A` | Yellow Temple Key | `1` | `#100` (`0x0FA0`) | `0x0880` | L3 R1 | — | Yes (`CS:0x0FAA`) |
| `0xACB0` | Green Skull Key | `1` | `#93` (`0x0F4C`) | `0x0480` | L2 R3 | — | Yes (`CS:0x0F56`) |
| `0xAD56` | Red Castle Key | `1` | `#111` (`0x1024`) | `0x0480` | L6 R2 | — | No |
| `0xADFC` | Crystal Ball (Magic) | `1` | `#123` (`0x10B4`) | `0x8880` | L7 R2 | → `0xAFEE` (`0x0080`) | Yes (`CS:0x10BE`, rec #123) |
| `0xAEA2` | Necklace (Inventory) | `1` | `#121` (`0x109C`) | `0x0180` | L7 R1 | → `0x9D5E` (`0x0006`) | No |
| `0xAF48` | Mirror (Inventory) | `1` | `#122` (`0x10A8`) | `0x0180` | L7 R1 | → `0x9D5E` (`0x0006`) | No |
| `0xAFEE` | Power Crystal | `4` | `#148` (`0x11E0`) | `0x0880` | L8 R3, L9 R2, L10 R5, L12 R6 | — | Yes (`CS:0x11EA`, `0x12AA`, `0x132E`, `0x1502`) |
| `0xB13A` | Snow Boots / Ice Cleats | `1` | `#168` (`0x12D0`) | `0x0580` | L9 R3 | — | Yes (`CS:0x12DA`, rec #168) |
| `0xB286` | Snowman Head | `1` | `#157` (`0x124C`) | `0x0480` | L9 R1 | → `0xB1E0` (`0x0080`) | No |
| `0xB32C` | White Snow Key | `1` | `#163` (`0x1294`) | `0x0480` | L9 R2 | — | No |
| `0xB3D2` | Clock (Nature -> Time) | `1` | `#172` (`0x1300`) | `0x0580` | L10 R3 | — | No |
| `0xB478` | Yellow Time Machine Key | `1` | `#191` (`0x13E4`) | `0x8480` | L11 R6 | — | Yes (`CS:0x13EE`) |
| `0xB51E` | Teddy Bear | `1` | `#207` (`0x14A4`) | `0x8580` | L12 R4 | — | Yes (`CS:0x14AE`) |
| `0xB5C4` | Vial (Time 2028) | `1` | `#210` (`0x14C8`) | `0x0480` | L12 R5 | → `0xB66A` (`0x0080`) | No |
| `0xB710` | Infinite Fuel Pack | `1` | `#211` (`0x14D4`) | `0x8680` | L12 R5 | — | No |
| `0xB85C` | Trophy (Dreams) | `1` | `#222` (`0x1558`) | `0x0880` | L14 R11 | → `0xAFEE` (`0x0080`) | Yes (`CS:0x1562`, rec #222) |
| `0xB902` | Blue Team Key | `1` | `#221` (`0x154C`) | `0x0480` | L14 R4 | — | No |

**Total distinct item sprites:** `35`.

### 3.4 Keys & Door Lock Pointers (`DS:0x0253..0x028E`)

| Key Index | `key_mask` Bit | Name | Door Lock Pointer(s) | Icon `SEG_STACK` | Location |
| ---: | :--- | :--- | :--- | :--- | :--- |
| `0` | 1 << 0 (`0x0001`) | Green Base Key | `0x0253`, `0x0257` | `0xA64E` | L1 R0 (underwater passage) |
| `1` | 1 << 1 (`0x0002`) | Blue Mines Key | `0x0263`, `0x0267` | `0xAB64` | L2 R2 (end of minecart ride) |
| `2` | 1 << 2 (`0x0004`) | Green Skull Key | `0x025F`, `0x026B` | `0xACB0` | L2 R3 (Mines monoliths) |
| `3` | 1 << 3 (`0x0008`) | Yellow Temple Key | `0x025B` | `0xAC0A` | L3 R1 (end of Crystal Caverns) |
| `4` | 1 << 4 (`0x0010`) | Red Castle Key | `0x026F` | `0xAD56` | L6 R2 (under Magic castle) |
| `5` | 1 << 5 (`0x0020`) | Key Card | `0x0273` | `0xB1E0` | L9 R1 (Snowman head `0xB286` → Wand) |
| `6` | 1 << 6 (`0x0040`) | White Snow Key | `0x0277` | `0xB32C` | L9 R2 (end of bobsled run) |
| `7` | 1 << 7 (`0x0080`) | Yellow Time Machine Key | `0x027B` | `0xB478` | L11 R6 (Senots pot) |
| `8` | 1 << 8 (`0x0100`) | Red Crystal Chamber Key | `0x027F` | `0xB66A` | L12 R5 (Vial `0xB5C4` → Wand) |
| `9` | 1 << 9 (`0x0200`) | Teddy Bear | `0x0283` | `0xB51E` | L12 R4 (2028 Senots pot) |
| `10` | 1 << 10 (`0x0400`) | Blue Team Key | `0x028B` | `0xB902` | L14 R4 (Dreams chalk door) |
| — | — | Prohibited / No-Entry | `0x0287` | `0xB7B6` | Locked/blocked doorway & L14 mode-2 hint |

### 3.5 Debug Cheat Item IDs (`comic2::CheatItemKind` in `include/comic2/cheats.hpp`)

| Enum Value | Name | Effect |
| ---: | :--- | :--- |
| `0` | `CheatItemKind::Boots` | Equips Jumping Boots (`boots_equipped`) |
| `1` | `CheatItemKind::Lantern` | Equips Lantern (`lantern_equipped`) |
| `2` | `CheatItemKind::Corkscrew` | Equips Corkscrew (`corkscrew_equipped`) |
| `3` | `CheatItemKind::Pinwheel` | Equips Pinwheel (`pinwheel_equipped`) |
| `4` | `CheatItemKind::Jetpack` | Unlocks Jetpack (`jetpack_equipped`) |
| `5` | `CheatItemKind::Pickaxe` | Unlocks Pickaxe (`pickaxe_equipped`) |
| `6` | `CheatItemKind::Wand` | Unlocks Wand (`wand_equipped`) |
| `7` | `CheatItemKind::AllKeys` | Grants all 11 authentic keys (`key_mask = 0x07FF`) |
| `8` | `CheatItemKind::Firepower` | Sets firepower level (`1`–`5`) |
| `9` | `CheatItemKind::FullShield` | Refills shield meter |
| `10` | `CheatItemKind::ExtraLife` | Grants +1 life |
| `11` | `CheatItemKind::AllEquipment` | Grants all tools, upgrades, and keys |
| `12` | `CheatItemKind::Key` | Grants a single key by index (`0`–`10`) |
