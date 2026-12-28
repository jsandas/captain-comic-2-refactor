#include "comic2/cheats.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "asset_root_candidates.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/game_state.hpp"
#include "comic2/level_data.hpp"
#include "comic2/persistence.hpp"
#include "comic2/renderer.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/types.hpp"

namespace comic2 {
namespace {

constexpr std::uint8_t kStatusMessageTicks = 20U;
constexpr std::array<char, 4> kSnapshotMagic = {'C', '2', 'S', 'N'};
constexpr std::uint32_t kMinSnapshotVersion = 6U;
constexpr std::uint32_t kSnapshotVersion = 7U;
constexpr std::size_t kMaxSnapshotBytes = 8U * 1024U * 1024U;
constexpr std::size_t kMaxSerializedVectorCount = 65536U;

constexpr std::array<CheatItemKind, 12> kPromptItemList = {
    CheatItemKind::Boots,     CheatItemKind::Lantern,
    CheatItemKind::Corkscrew, CheatItemKind::Pinwheel,
    CheatItemKind::Jetpack,   CheatItemKind::Pickaxe,
    CheatItemKind::Wand,      CheatItemKind::Key,
    CheatItemKind::Firepower, CheatItemKind::FullShield,
    CheatItemKind::ExtraLife, CheatItemKind::AllEquipment,
};

// All 15 authentic door lock record pointers at DS:0x0253..0x028E.
constexpr std::array<std::uint16_t, 15> kAuthenticDoorLockPtrs = {
    0x0253U, 0x0257U, 0x025BU, 0x025FU, 0x0263U, 0x0267U, 0x026BU, 0x026FU,
    0x0273U, 0x0277U, 0x027BU, 0x027FU, 0x0283U, 0x0287U, 0x028BU,
};

struct AuthenticKeyDescriptor {
  const char *name;
  std::uint16_t lock_ptr_a;
  std::uint16_t lock_ptr_b;
  std::size_t world_rec_idx;
  std::uint16_t sprite_offset;
};

constexpr std::array<AuthenticKeyDescriptor, kAuthenticKeyCount>
    kAuthenticKeys = {{
        {"GREEN BASE KEY", 0x0253U, 0x0257U, 38U, 0xA64EU},
        {"BLUE MINES KEY", 0x0263U, 0x0267U, 91U, 0xAB64U},
        {"GREEN SKULL KEY", 0x025FU, 0x026BU, 93U, 0xACB0U},
        {"YELLOW TEMPLE KEY", 0x025BU, 0U, 100U, 0xAC0AU},
        {"RED CASTLE KEY", 0x026FU, 0U, 111U, 0xAD56U},
        {"KEY CARD", 0x0273U, 0U, 157U, 0xB1E0U},
        {"WHITE SNOW KEY", 0x0277U, 0U, 163U, 0xB32CU},
        {"YELLOW TIME KEY", 0x027BU, 0U, 191U, 0xB478U},
        {"RED CRYSTAL KEY", 0x027FU, 0U, 210U, 0xB66AU},
        {"TEDDY BEAR", 0x0283U, 0U, 207U, 0xB51EU},
        {"BLUE TEAM KEY", 0x0287U, 0x028BU, 221U, 0xB902U},
    }};

std::uint8_t popcount_key_mask(std::uint16_t mask) noexcept {
  std::uint8_t count = 0U;
  for (std::size_t i = 0; i < kAuthenticKeyCount; ++i) {
    if ((mask & (1U << i)) != 0U) {
      ++count;
    }
  }
  return count;
}

void unlock_door_ptr_unique(RuntimeState &state, std::uint16_t ptr) {
  if (ptr == 0U) {
    return;
  }
  if (std::find(state.unlocked_door_ptrs.begin(),
                state.unlocked_door_ptrs.end(),
                ptr) == state.unlocked_door_ptrs.end()) {
    state.unlocked_door_ptrs.push_back(ptr);
  }
}

void set_status(RuntimeState &state, std::string message) {
  state.cheats.status_message = std::move(message);
  state.cheats.status_message_ticks = kStatusMessageTicks;
}

std::optional<std::filesystem::path>
resolve_level_asset_root(const RuntimeState &state, std::uint16_t level_id) {
  const std::filesystem::path seed = state.assets_root.empty()
                                         ? std::filesystem::current_path()
                                         : state.assets_root;
  const auto candidates = detail::build_asset_root_candidates(seed);
  for (const auto &candidate : candidates) {
    const auto tuple = resolve_level_resource_tuple(level_id, candidate);
    if (!tuple.has_value()) {
      continue;
    }
    std::error_code ec;
    if (std::filesystem::exists(candidate / tuple->room_layout_filename, ec) &&
        std::filesystem::is_regular_file(
            candidate / tuple->room_layout_filename, ec)) {
      return candidate;
    }
  }
  return std::nullopt;
}

void clamp_player_within_room(RuntimeState &state, std::int32_t raw_x,
                              std::int32_t raw_y) {
  const bool has_grid =
      state.room_grid.tile_w > 0U && state.room_grid.tile_h > 0U;
  const std::int32_t max_y =
      has_grid
          ? std::max<std::int32_t>(
                0, static_cast<std::int32_t>(state.room_grid.tile_h) * 16 - 32)
          : 168;

  state.player.x =
      align_player_x_to_grid(raw_x, has_grid ? &state.room_grid : nullptr);
  state.player.y =
      static_cast<std::int16_t>(std::clamp<std::int32_t>(raw_y, 0, max_y));
  state.comic_x = state.player.x;
  state.comic_y = state.player.y;
  state.player.x_vel = 0;
  state.player.y_vel = 0;
  state.player.is_airborne = false;

  if (has_grid) {
    const std::int32_t vp_w =
        state.bezel_frame.has_value() ? kPlayfieldWidth : 320;
    const std::int32_t vp_h =
        state.bezel_frame.has_value() ? kPlayfieldHeight : 200;
    const std::int32_t room_w =
        static_cast<std::int32_t>(state.room_grid.tile_w) * 16;
    const std::int32_t room_h =
        static_cast<std::int32_t>(state.room_grid.tile_h) * 16;
    camera_update_x_follow_comic_clamped(state, vp_w, room_w);
    camera_update_y_follow_comic_clamped(state, vp_h, room_h);
  }
}

bool apply_warp_level_room(RuntimeState &state, std::uint16_t level,
                           std::uint16_t room) {
  if (level > 14U) {
    set_status(state, "WARP BAD LEVEL");
    return false;
  }

  const auto resolved_root = resolve_level_asset_root(state, level);
  if (!resolved_root.has_value()) {
    set_status(state, "WARP NO ASSETS");
    return false;
  }

  RuntimeState candidate = state;
  clear_frpak_decode_cache(candidate);
  if (!load_room_tilemap_from_asset_root(candidate, *resolved_root, level,
                                         room)) {
    set_status(state, "WARP FAILED");
    return false;
  }

  const CheatState preserved_cheats = state.cheats;
  state = std::move(candidate);
  state.cheats = preserved_cheats;
  state.assets_root = *resolved_root;
  state.level_data = get_level_runtime_data(level);
  state.grid = &state.room_grid;

  state.pending_room_transition.reset();
  state.flags.level_transition_pending = false;
  state.flags.tile_hazard_triggered = false;
  state.flags.room_event_triggered = false;
  state.flags.player_special_state_active = false;
  state.transition_state = RoomTransitionState{};
  state.door_animation = DoorAnimationState{};
  state.projectiles.clear();
  state.enemy_projectiles.fill(EnemyProjectileSlot{});
  state.player.death_timer_ticks = 0U;
  state.player.death_freeze_ticks = 0U;
  state.player.invuln_ticks = 0U;
  state.player.is_swimming = false;
  state.player.is_hover_active = false;
  state.player.wand_action_active = false;
  state.player.pickaxe_action_active = false;
  state.player.is_physics_active = true;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Idle);
  state.ui.modal_active = false;
  state.ui.room_event_modal_active = false;
  state.ui.npc_dialog_active = false;
  state.ui.game_over = false;
  state.ui.modal_game_over = false;
  if (state.player.hp == 0U) {
    state.player.hp = 12U;
  }
  state.comic_hp = state.player.hp;
  state.comic_shield = state.player.shield_power;

  const std::int32_t default_x = (level == 0U && room == 0U) ? 568 : 64;
  const std::int32_t default_y = 80;
  clamp_player_within_room(state, default_x, default_y);
  state.room_entrance_x = state.player.x;
  state.room_entrance_y = state.player.y;
  ent_build_room_monster_slots_for_viewport(state);

  state.is_dark_room = is_cavern_room_dark(level, room);
  update_room_lighting_palette(state);

  if (state.ui.lifecycle_enabled &&
      state.ui.lifecycle_state != GameLifecycleState::Gameplay) {
    state.ui.lifecycle_state = GameLifecycleState::Gameplay;
    state.ui.menu_state = MenuState::None;
    state.ui.gameplay_ui_pre_blit_ticks = 0U;
    state.ui.gameplay_initial_spawn_pending = false;
  }

  std::ostringstream oss;
  oss << "WARP L" << level << " R" << room;
  set_status(state, oss.str());
  return true;
}

bool apply_grant_item(RuntimeState &state, CheatItemKind item,
                      std::uint8_t value) {
  switch (item) {
  case CheatItemKind::Boots:
    state.player.boots_equipped = true;
    state.progression.boots_acquired = true;
    state.player.jump_counter_max = 6U;
    state.player.jump_counter =
        std::max<std::uint8_t>(state.player.jump_counter, 6U);
    grant_world_collectible_to_inventory(state, 73U, 0xB094U);
    set_status(state, "GRANT BOOTS");
    return true;
  case CheatItemKind::Lantern:
    state.player.lantern_equipped = true;
    state.progression.lantern_acquired = true;
    grant_world_collectible_to_inventory(state, 171U, 0xA1E8U);
    update_room_lighting_palette(state);
    set_status(state, "GRANT LANTERN");
    return true;
  case CheatItemKind::Corkscrew:
    state.player.corkscrew_equipped = true;
    state.progression.corkscrew_acquired = true;
    grant_world_collectible_to_inventory(state, 110U);
    set_status(state, "GRANT CORKSCREW");
    return true;
  case CheatItemKind::Pinwheel:
    state.player.pinwheel_equipped = true;
    grant_world_collectible_to_inventory(state, 161U);
    set_status(state, "GRANT PINWHEEL");
    return true;
  case CheatItemKind::Jetpack:
    state.player.jetpack_equipped = true;
    state.player.fuel = std::max<std::uint8_t>(state.player.fuel, 99U);
    set_status(state, "GRANT JETPACK");
    return true;
  case CheatItemKind::Pickaxe:
    state.player.pickaxe_equipped = true;
    set_status(state, "GRANT PICKAXE");
    return true;
  case CheatItemKind::Wand:
    state.player.wand_equipped = true;
    state.progression.wand_acquired = true;
    set_status(state, "GRANT WAND");
    return true;
  case CheatItemKind::Key: {
    if (value >= kAuthenticKeyCount) {
      return false;
    }
    const std::uint16_t bit = static_cast<std::uint16_t>(1U << value);
    const bool already_owned = (state.player.key_mask & bit) != 0U;
    state.player.key_mask =
        static_cast<std::uint16_t>(state.player.key_mask | bit);
    const std::uint8_t mask_count = popcount_key_mask(state.player.key_mask);
    if (!already_owned) {
      state.player.key_count = std::min<std::uint8_t>(
          11U, static_cast<std::uint8_t>(state.player.key_count + 1U));
    }
    state.player.key_count =
        std::max<std::uint8_t>(state.player.key_count, mask_count);
    state.progression.keys_collected = state.player.key_count;
    const auto &desc = kAuthenticKeys[value];
    grant_world_collectible_to_inventory(state, desc.world_rec_idx,
                                         desc.sprite_offset);
    unlock_door_ptr_unique(state, desc.lock_ptr_a);
    unlock_door_ptr_unique(state, desc.lock_ptr_b);
    set_status(state, std::string("GRANT ") + desc.name);
    return true;
  }
  case CheatItemKind::AllKeys: {
    (void)value;
    state.player.key_mask = 0x07FFU;
    state.player.key_count =
        std::max<std::uint8_t>(state.player.key_count, 11U);
    state.progression.keys_collected = state.player.key_count;
    for (const auto &desc : kAuthenticKeys) {
      grant_world_collectible_to_inventory(state, desc.world_rec_idx,
                                           desc.sprite_offset);
    }
    for (const std::uint16_t ptr : kAuthenticDoorLockPtrs) {
      unlock_door_ptr_unique(state, ptr);
    }
    set_status(state, "GRANT ALL KEYS");
    return true;
  }
  case CheatItemKind::Firepower: {
    if (value >= 1U && value <= 5U) {
      state.player.firepower = value;
    } else {
      state.player.firepower = static_cast<std::uint8_t>(
          std::clamp<std::uint8_t>(state.player.firepower + 1U, 1U, 5U));
    }
    state.progression.firepower_unlocked = true;
    set_status(state, "FIREPOWER " + std::to_string(state.player.firepower));
    return true;
  }
  case CheatItemKind::FullShield:
    state.player.hp = 12U;
    state.comic_hp = 12U;
    state.player.shield_power = 8U;
    state.comic_shield = 8U;
    state.player.shield_meter_subbars = 12U;
    state.player.shield_fill_countdown = 0U;
    state.player.death_timer_ticks = 0U;
    state.player.death_freeze_ticks = 0U;
    state.transition_state.player_frozen = false;
    state.flags.player_special_state_active = false;
    state.ui.game_over = false;
    state.ui.modal_game_over = false;
    set_status(state, "FULL SHIELD");
    return true;
  case CheatItemKind::ExtraLife: {
    const std::uint8_t add = value > 0U ? value : 1U;
    const std::uint16_t sum =
        static_cast<std::uint16_t>(state.player.lives) + add;
    state.player.lives =
        static_cast<std::uint8_t>(std::min<std::uint16_t>(sum, 99U));
    state.progression.lives_available = true;
    set_status(state, "EXTRA LIFE");
    return true;
  }
  case CheatItemKind::AllEquipment:
    apply_grant_item(state, CheatItemKind::Boots, 0U);
    apply_grant_item(state, CheatItemKind::Lantern, 0U);
    apply_grant_item(state, CheatItemKind::Corkscrew, 0U);
    apply_grant_item(state, CheatItemKind::Pinwheel, 0U);
    apply_grant_item(state, CheatItemKind::Jetpack, 0U);
    apply_grant_item(state, CheatItemKind::Pickaxe, 0U);
    apply_grant_item(state, CheatItemKind::Wand, 0U);
    apply_grant_item(state, CheatItemKind::AllKeys, 0U);
    apply_grant_item(state, CheatItemKind::Firepower, 5U);
    apply_grant_item(state, CheatItemKind::FullShield, 0U);
    set_status(state, "GRANT ALL");
    return true;
  }
  return false;
}

class BinaryWriter {
public:
  void u8(std::uint8_t v) { buf_.push_back(v); }
  void b(bool v) { u8(v ? 1U : 0U); }
  void i8(std::int8_t v) { u8(static_cast<std::uint8_t>(v)); }
  void u16(std::uint16_t v) {
    u8(static_cast<std::uint8_t>(v & 0xFFU));
    u8(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
  }
  void i16(std::int16_t v) { u16(static_cast<std::uint16_t>(v)); }
  void u32(std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
      u8(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
    }
  }
  void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }
  void u64(std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
      u8(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
    }
  }
  void bytes(const std::vector<std::uint8_t> &v) {
    u32(static_cast<std::uint32_t>(v.size()));
    buf_.insert(buf_.end(), v.begin(), v.end());
  }
  void str(const std::string &s) {
    u32(static_cast<std::uint32_t>(s.size()));
    buf_.insert(buf_.end(), s.begin(), s.end());
  }

  std::vector<std::uint8_t> take() { return std::move(buf_); }

private:
  std::vector<std::uint8_t> buf_;
};

class BinaryReader {
public:
  explicit BinaryReader(std::span<const std::uint8_t> data) : data_(data) {}

  bool ok() const { return ok_; }
  bool at_end() const { return ok_ && pos_ == data_.size(); }

  std::uint8_t u8() {
    if (!ok_ || pos_ >= data_.size()) {
      ok_ = false;
      return 0U;
    }
    return data_[pos_++];
  }
  bool b() { return u8() != 0U; }
  std::int8_t i8() { return static_cast<std::int8_t>(u8()); }
  std::uint16_t u16() {
    const std::uint16_t lo = u8();
    const std::uint16_t hi = u8();
    return static_cast<std::uint16_t>(lo | (hi << 8U));
  }
  std::int16_t i16() { return static_cast<std::int16_t>(u16()); }
  std::uint32_t u32() {
    std::uint32_t v = 0U;
    for (int i = 0; i < 4; ++i) {
      v |= static_cast<std::uint32_t>(u8()) << (i * 8);
    }
    return v;
  }
  std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
  std::uint64_t u64() {
    std::uint64_t v = 0U;
    for (int i = 0; i < 8; ++i) {
      v |= static_cast<std::uint64_t>(u8()) << (i * 8);
    }
    return v;
  }
  std::vector<std::uint8_t> bytes() {
    const std::uint32_t len = u32();
    if (!ok_ || len > data_.size() - pos_) {
      ok_ = false;
      return {};
    }
    std::vector<std::uint8_t> out(
        data_.begin() + static_cast<std::ptrdiff_t>(pos_),
        data_.begin() + static_cast<std::ptrdiff_t>(pos_ + len));
    pos_ += len;
    return out;
  }
  std::string str() {
    const std::uint32_t len = u32();
    if (!ok_ || len > data_.size() - pos_) {
      ok_ = false;
      return {};
    }
    std::string out(reinterpret_cast<const char *>(data_.data() + pos_), len);
    pos_ += len;
    return out;
  }
  std::uint32_t count() {
    const std::uint32_t c = u32();
    if (c > kMaxSerializedVectorCount) {
      ok_ = false;
      return 0U;
    }
    return c;
  }

private:
  std::span<const std::uint8_t> data_;
  std::size_t pos_ = 0U;
  bool ok_ = true;
};

std::optional<char> scancode_to_digit(std::uint8_t scancode) {
  if (scancode >= 0x02U && scancode <= 0x0AU) {
    return static_cast<char>('1' + (scancode - 0x02U));
  }
  if (scancode == 0x0BU) {
    return '0';
  }
  return std::nullopt;
}

std::uint16_t parse_u16_or(const std::string &text, std::uint16_t fallback) {
  if (text.empty()) {
    return fallback;
  }
  unsigned int value = 0U;
  const char *begin = text.data();
  const char *end = begin + text.size();
  const auto res = std::from_chars(begin, end, value);
  if (res.ec != std::errc{} || res.ptr != end ||
      value > std::numeric_limits<std::uint16_t>::max()) {
    return fallback;
  }
  return static_cast<std::uint16_t>(value);
}

std::int32_t parse_i32_or(const std::string &text, std::int32_t fallback) {
  if (text.empty()) {
    return fallback;
  }
  std::int32_t value = 0;
  const char *begin = text.data();
  const char *end = begin + text.size();
  const auto res = std::from_chars(begin, end, value);
  if (res.ec != std::errc{} || res.ptr != end) {
    return fallback;
  }
  return value;
}

std::uint8_t resolve_cheat_fkey(const InputState &input) {
  if (input.cheat_function_key >= 1U && input.cheat_function_key <= 9U) {
    return input.cheat_function_key;
  }
  if (input.last_dos_scancode >= 0x3BU && input.last_dos_scancode <= 0x43U) {
    return static_cast<std::uint8_t>(1U + (input.last_dos_scancode - 0x3BU));
  }
  return 0U;
}

} // namespace

bool has_cheat_key_binding_conflict(const DosKeyBindings &bindings) {
  const std::array<std::uint8_t, 6> keys = {
      bindings.left, bindings.right, bindings.up,
      bindings.down, bindings.jump,  bindings.fire,
  };
  return std::any_of(keys.begin(), keys.end(), [](std::uint8_t sc) {
    return sc >= 0x3BU && sc <= 0x44U; // F1..F10
  });
}

void enqueue_cheat_command(RuntimeState &state, const CheatCommand &cmd) {
  if (!state.cheats.debug_enabled || cmd.kind == CheatCommandKind::None) {
    return;
  }
  state.cheats.pending_commands.push_back(cmd);
}

bool apply_cheat_command(RuntimeState &state, const CheatCommand &cmd) {
  if (!state.cheats.debug_enabled) {
    return false;
  }

  switch (cmd.kind) {
  case CheatCommandKind::None:
    return false;
  case CheatCommandKind::ToggleNoclip:
    state.cheats.noclip = !state.cheats.noclip;
    set_status(state, state.cheats.noclip ? "NOCLIP ON" : "NOCLIP OFF");
    return true;
  case CheatCommandKind::WarpLevelRoom:
    return apply_warp_level_room(state, cmd.level, cmd.room);
  case CheatCommandKind::ToggleDebugOverlay:
    state.cheats.overlay_enabled = !state.cheats.overlay_enabled;
    set_status(state,
               state.cheats.overlay_enabled ? "OVERLAY ON" : "OVERLAY OFF");
    return true;
  case CheatCommandKind::WarpPosition: {
    const std::int32_t px = cmd.coords_are_tiles ? cmd.x * 16 : cmd.x;
    const std::int32_t py = cmd.coords_are_tiles ? cmd.y * 16 : cmd.y;
    clamp_player_within_room(state, px, py);
    std::ostringstream oss;
    oss << "POS " << state.player.x << "," << state.player.y;
    set_status(state, oss.str());
    return true;
  }
  case CheatCommandKind::GrantItem:
    return apply_grant_item(state, cmd.item, cmd.value);
  case CheatCommandKind::ToggleGodMode:
    state.cheats.god_mode = !state.cheats.god_mode;
    set_status(state, state.cheats.god_mode ? "GOD ON" : "GOD OFF");
    return true;
  case CheatCommandKind::TogglePause:
    state.cheats.paused = !state.cheats.paused;
    state.cheats.step_one_tick = false;
    set_status(state, state.cheats.paused ? "PAUSED" : "RESUMED");
    return true;
  case CheatCommandKind::FrameStep:
    if (!state.cheats.paused) {
      return false;
    }
    state.cheats.step_one_tick = true;
    set_status(state, "STEP 1 TICK");
    return true;
  case CheatCommandKind::DumpState: {
    const std::filesystem::path target =
        cmd.snapshot_path.empty() ? resolve_default_snapshot_path(state)
                                  : cmd.snapshot_path;
    if (dump_runtime_state_to_file(state, target)) {
      state.cheats.snapshot_path = target;
      set_status(state, "STATE DUMPED");
      return true;
    }
    set_status(state, "DUMP FAILED");
    return false;
  }
  case CheatCommandKind::RestoreState: {
    const std::filesystem::path target =
        cmd.snapshot_path.empty() ? resolve_default_snapshot_path(state)
                                  : cmd.snapshot_path;
    if (restore_runtime_state_from_file(state, target)) {
      state.cheats.snapshot_path = target;
      set_status(state, "STATE RESTORED");
      return true;
    }
    set_status(state, "RESTORE FAILED");
    return false;
  }
  }
  return false;
}

std::size_t process_pending_cheat_commands(RuntimeState &state) {
  if (!state.cheats.debug_enabled) {
    state.cheats.pending_commands.clear();
    return 0U;
  }

  auto commands = std::move(state.cheats.pending_commands);
  state.cheats.pending_commands.clear();
  return static_cast<std::size_t>(std::count_if(
      commands.begin(), commands.end(), [&state](const CheatCommand &cmd) {
        return apply_cheat_command(state, cmd);
      }));
}

bool handle_cheat_input(RuntimeState &state, const InputState &input) {
  if (!state.cheats.debug_enabled || state.ui.key_rebinding_active ||
      state.ui.editing_player_name) {
    return false;
  }

  const std::uint8_t sc = input.last_dos_scancode;

  if (state.cheats.active_prompt != CheatPromptKind::None) {
    if (sc == 0x01U) { // ESC
      state.cheats.active_prompt = CheatPromptKind::None;
      return true;
    }

    switch (state.cheats.active_prompt) {
    case CheatPromptKind::LevelRoomWarp: {
      if (sc == 0x0FU || sc == 0x48U || sc == 0x50U) {
        state.cheats.prompt_field = static_cast<std::uint8_t>(
            state.cheats.prompt_field == 0U ? 1U : 0U);
      } else if (sc == 0x0EU) {
        std::string &buf = (state.cheats.prompt_field == 0U)
                               ? state.cheats.prompt_buf_a
                               : state.cheats.prompt_buf_b;
        if (!buf.empty()) {
          buf.pop_back();
        }
      } else if (const auto digit = scancode_to_digit(sc); digit.has_value()) {
        std::string &buf = (state.cheats.prompt_field == 0U)
                               ? state.cheats.prompt_buf_a
                               : state.cheats.prompt_buf_b;
        if (buf.size() < 2U) {
          buf.push_back(*digit);
        }
      } else if (sc == 0x1CU) { // ENTER
        const std::uint16_t lvl =
            parse_u16_or(state.cheats.prompt_buf_a, state.current_level);
        const std::uint16_t rm = parse_u16_or(state.cheats.prompt_buf_b, 0U);
        state.cheats.active_prompt = CheatPromptKind::None;
        enqueue_cheat_command(state, CheatCommand::warp_level_room(lvl, rm));
      }
      return true;
    }
    case CheatPromptKind::PositionWarp: {
      if (sc == 0x0FU || sc == 0x48U || sc == 0x50U) {
        state.cheats.prompt_field = static_cast<std::uint8_t>(
            state.cheats.prompt_field == 0U ? 1U : 0U);
      } else if (sc == 0x14U || sc == 0x39U) { // T or SPACE
        state.cheats.prompt_use_tiles = !state.cheats.prompt_use_tiles;
      } else if (sc == 0x0EU) {
        std::string &buf = (state.cheats.prompt_field == 0U)
                               ? state.cheats.prompt_buf_a
                               : state.cheats.prompt_buf_b;
        if (!buf.empty()) {
          buf.pop_back();
        }
      } else if (const auto digit = scancode_to_digit(sc); digit.has_value()) {
        std::string &buf = (state.cheats.prompt_field == 0U)
                               ? state.cheats.prompt_buf_a
                               : state.cheats.prompt_buf_b;
        if (buf.size() < 4U) {
          buf.push_back(*digit);
        }
      } else if (sc == 0x1CU) {
        const std::int32_t x_val =
            parse_i32_or(state.cheats.prompt_buf_a, state.player.x);
        const std::int32_t y_val =
            parse_i32_or(state.cheats.prompt_buf_b, state.player.y);
        const bool use_tiles = state.cheats.prompt_use_tiles;
        state.cheats.active_prompt = CheatPromptKind::None;
        enqueue_cheat_command(
            state, CheatCommand::warp_position(x_val, y_val, use_tiles));
      }
      return true;
    }
    case CheatPromptKind::GrantItem: {
      if (sc == 0x48U) { // UP
        state.cheats.prompt_selection =
            (state.cheats.prompt_selection == 0U)
                ? (kPromptItemList.size() - 1U)
                : (state.cheats.prompt_selection - 1U);
      } else if (sc == 0x50U) { // DOWN
        state.cheats.prompt_selection =
            (state.cheats.prompt_selection + 1U) % kPromptItemList.size();
      } else if (kPromptItemList[state.cheats.prompt_selection] ==
                 CheatItemKind::Firepower) {
        if (sc == 0x4BU && state.cheats.prompt_firepower_value > 1U) {
          --state.cheats.prompt_firepower_value;
        } else if (sc == 0x4DU && state.cheats.prompt_firepower_value < 5U) {
          ++state.cheats.prompt_firepower_value;
        } else if (const auto digit = scancode_to_digit(sc);
                   digit.has_value() && *digit >= '1' && *digit <= '5') {
          state.cheats.prompt_firepower_value =
              static_cast<std::uint8_t>(*digit - '0');
        }
      }
      if (sc == 0x1CU) {
        const CheatItemKind item =
            kPromptItemList[state.cheats.prompt_selection];
        if (item == CheatItemKind::Key) {
          state.cheats.active_prompt = CheatPromptKind::GrantKey;
          state.cheats.prompt_selection = 0U;
          return true;
        }
        const std::uint8_t val = (item == CheatItemKind::Firepower)
                                     ? state.cheats.prompt_firepower_value
                                     : 0U;
        state.cheats.active_prompt = CheatPromptKind::None;
        enqueue_cheat_command(state, CheatCommand::grant_item(item, val));
      }
      return true;
    }
    case CheatPromptKind::GrantKey: {
      constexpr std::size_t kTotalKeyRows = kAuthenticKeyCount + 1U;
      if (sc == 0x48U) { // UP
        state.cheats.prompt_selection =
            (state.cheats.prompt_selection == 0U)
                ? (kTotalKeyRows - 1U)
                : (state.cheats.prompt_selection - 1U);
      } else if (sc == 0x50U) { // DOWN
        state.cheats.prompt_selection =
            (state.cheats.prompt_selection + 1U) % kTotalKeyRows;
      } else if (sc == 0x0EU) { // BACKSPACE
        state.cheats.active_prompt = CheatPromptKind::GrantItem;
        state.cheats.prompt_selection = 7U;
      } else if (sc == 0x1CU) { // ENTER
        const std::size_t sel = state.cheats.prompt_selection;
        state.cheats.active_prompt = CheatPromptKind::None;
        if (sel < kAuthenticKeyCount) {
          enqueue_cheat_command(
              state, CheatCommand::grant_item(CheatItemKind::Key,
                                              static_cast<std::uint8_t>(sel)));
        } else {
          enqueue_cheat_command(
              state, CheatCommand::grant_item(CheatItemKind::AllKeys));
        }
      }
      return true;
    }
    case CheatPromptKind::StateSnapshot: {
      if (sc == 0x48U || sc == 0x50U || sc == 0x4BU || sc == 0x4DU) {
        state.cheats.prompt_selection =
            (state.cheats.prompt_selection == 0U) ? 1U : 0U;
      } else if (sc == 0x20U) { // 'D'
        state.cheats.active_prompt = CheatPromptKind::None;
        enqueue_cheat_command(state, CheatCommand::dump_state());
      } else if (sc == 0x13U) { // 'R'
        state.cheats.active_prompt = CheatPromptKind::None;
        enqueue_cheat_command(state, CheatCommand::restore_state());
      } else if (sc == 0x1CU) {
        const bool do_dump = (state.cheats.prompt_selection == 0U);
        state.cheats.active_prompt = CheatPromptKind::None;
        enqueue_cheat_command(state, do_dump ? CheatCommand::dump_state()
                                             : CheatCommand::restore_state());
      }
      return true;
    }
    case CheatPromptKind::None:
      break;
    }
    return true;
  }

  const std::uint8_t fkey = resolve_cheat_fkey(input);
  if (fkey == 0U) {
    return false;
  }

  switch (fkey) {
  case 1U:
    enqueue_cheat_command(state, CheatCommand::toggle_noclip());
    return true;
  case 2U:
    state.cheats.active_prompt = CheatPromptKind::LevelRoomWarp;
    state.cheats.prompt_field = 0U;
    state.cheats.prompt_buf_a = std::to_string(state.current_level);
    state.cheats.prompt_buf_b = std::to_string(state.current_room);
    return true;
  case 3U:
    enqueue_cheat_command(state, CheatCommand::toggle_debug_overlay());
    return true;
  case 4U:
    state.cheats.active_prompt = CheatPromptKind::PositionWarp;
    state.cheats.prompt_field = 0U;
    state.cheats.prompt_use_tiles = false;
    state.cheats.prompt_buf_a = std::to_string(state.player.x);
    state.cheats.prompt_buf_b = std::to_string(state.player.y);
    return true;
  case 5U:
    state.cheats.active_prompt = CheatPromptKind::GrantItem;
    state.cheats.prompt_selection = 0U;
    state.cheats.prompt_firepower_value = 5U;
    return true;
  case 6U:
    enqueue_cheat_command(state, CheatCommand::toggle_god_mode());
    return true;
  case 7U:
    enqueue_cheat_command(state, CheatCommand::toggle_pause());
    return true;
  case 8U:
    enqueue_cheat_command(state, CheatCommand::frame_step());
    return true;
  case 9U:
    if (input.shift_held) {
      enqueue_cheat_command(state, CheatCommand::restore_state());
    } else {
      state.cheats.active_prompt = CheatPromptKind::StateSnapshot;
      state.cheats.prompt_selection = 0U;
    }
    return true;
  default:
    return false;
  }
}

bool serialize_runtime_state_snapshot(const RuntimeState &state,
                                      std::vector<std::uint8_t> &out) {
  BinaryWriter w;
  for (const char ch : kSnapshotMagic) {
    w.u8(static_cast<std::uint8_t>(ch));
  }
  w.u32(kSnapshotVersion);

  w.u16(state.current_level);
  w.u16(state.current_room);
  w.str(state.assets_root.string());
  w.u16(state.room_entry.tile_w);
  w.u16(state.room_entry.tile_h);
  w.u16(state.room_entry.rle_data_off);

  w.b(state.pending_room_transition.has_value());
  if (state.pending_room_transition.has_value()) {
    w.u16(state.pending_room_transition->target_room);
    w.i16(state.pending_room_transition->target_player_x);
    w.b(state.pending_room_transition->target_level.has_value());
    w.u16(state.pending_room_transition->target_level.value_or(0U));
    w.b(state.pending_room_transition->target_player_y.has_value());
    w.i16(state.pending_room_transition->target_player_y.value_or(0));
    w.b(state.pending_room_transition->play_level_start_audio);
    w.b(state.pending_room_transition->play_arrival_door_audio);
    w.b(state.pending_room_transition->has_source_door_anim);
    w.b(state.pending_room_transition->source_door_is_waterfall);
    w.i16(state.pending_room_transition->source_door_x);
    w.i16(state.pending_room_transition->source_door_y);
    w.u8(state.pending_room_transition->source_tile_tl);
    w.u8(state.pending_room_transition->source_tile_bl);
    w.u8(state.pending_room_transition->source_tile_tr);
    w.u8(state.pending_room_transition->source_tile_br);
    w.b(state.pending_room_transition->has_arrival_door_anim);
    w.i16(state.pending_room_transition->arrival_door_x);
    w.i16(state.pending_room_transition->arrival_door_y);
    w.u8(state.pending_room_transition->arrival_tile_tl);
    w.u8(state.pending_room_transition->arrival_tile_bl);
    w.u8(state.pending_room_transition->arrival_tile_tr);
    w.u8(state.pending_room_transition->arrival_tile_br);
  }

  w.u16(state.room_grid.tile_w);
  w.u16(state.room_grid.tile_h);
  w.u32(static_cast<std::uint32_t>(state.room_grid.row_pointers.size()));
  for (const auto rp : state.room_grid.row_pointers) {
    w.u16(rp);
  }
  w.bytes(state.room_grid.tile_data);

  w.u16(state.tile_hazard_bounds[0]);
  w.u16(state.tile_hazard_bounds[1]);
  w.u16(state.tile_ceiling_threshold);
  w.i16(state.tile_water_threshold);
  w.b(state.has_loaded_tile_thresholds);

  w.u8(state.minecart.state);
  w.i8(state.minecart.vel_y_dir);
  w.i16(state.minecart.vel_y);
  w.i16(state.minecart.x);
  w.i16(state.minecart.y);

  w.u8(state.carrier.state);
  w.u8(state.carrier.phase);
  w.i16(state.carrier.vel_x);
  w.i16(state.carrier.x);
  w.i16(state.carrier.y);

  for (const auto &eff : state.transient_tile_effects) {
    w.u8(eff.type);
    w.u8(eff.replacement_tile);
    w.u8(eff.frame);
    w.i16(eff.x);
    w.i16(eff.y);
  }

  w.u32(static_cast<std::uint32_t>(state.unlocked_door_ptrs.size()));
  for (const auto ptr : state.unlocked_door_ptrs) {
    w.u16(ptr);
  }

  const auto &p = state.player;
  w.i16(p.x);
  w.i16(p.y);
  w.i16(p.x_vel);
  w.i16(p.y_vel);
  w.b(p.is_airborne);
  w.b(p.is_physics_active);
  w.b(p.is_swimming);
  w.b(p.is_hover_active);
  w.b(p.is_animation_active);
  w.b(p.is_attack_active);
  w.b(p.facing_right);
  w.u8(p.drop_through_ticks);
  w.b(p.can_land_on_platform);
  w.b(p.teleport_on_land);
  w.i16(p.prev_y_vel);
  w.b(p.on_ice);
  w.i8(p.last_step_dir);
  w.u8(p.door_cooldown);
  w.u8(p.frame_counter);
  w.u8(p.active_action_mode);
  w.b(p.wand_action_active);
  w.b(p.pickaxe_action_active);
  w.u8(p.action_lock_ticks);
  w.u8(p.action_dir);
  w.u8(p.animation_state);
  w.u8(p.animation_frame);
  w.u8(p.animation_ticks);
  w.u8(p.attack_overlay_ticks);
  w.u8(p.death_timer_ticks);
  w.b(p.overlay_active);
  w.u8(p.overlay_ticks);
  w.u8(p.overlay_sprite_frame);
  w.u16(p.overlay_required_item_ptr);
  w.u8(p.active_mode_effect);
  w.u8(p.mode_effect_ticks);
  w.u8(p.splash_overlay.timer);
  w.i16(p.splash_overlay.x);
  w.i16(p.splash_overlay.y);
  w.u8(p.jump_counter);
  w.u8(p.jump_counter_max);
  w.u8(p.hp);
  w.u8(p.shield_power);
  w.u8(p.firepower);
  w.u8(p.gems);
  w.u8(p.fuel);
  w.u8(p.lives);
  w.u16(p.score);
  w.u16(p.score_high);
  w.u8(p.invuln_ticks);
  w.u8(p.damage_recoil_ticks);
  w.u8(p.weapon_cooldown);
  w.u8(p.fireball_meter_counter);
  w.u8(p.shield_meter_subbars);
  w.u8(p.shield_fill_countdown);
  w.b(p.boots_equipped);
  w.b(p.lantern_equipped);
  w.b(p.corkscrew_equipped);
  w.b(p.pinwheel_equipped);
  w.b(p.wand_equipped);
  w.b(p.jetpack_equipped);
  w.b(p.pickaxe_equipped);
  w.u8(p.fireball_wave_toggle);
  w.b(p.ice_cleats_equipped);
  w.b(p.jetpack_infinite_fuel);
  w.u8(p.death_freeze_ticks);
  w.u8(p.pickaxe_crystal_count);
  w.b(p.pedestal_suppress);
  w.u8(p.key_count);
  w.u16(p.key_mask);
  w.u8(p.wand_charges);

  w.b(state.flags.level_transition_pending);
  w.b(state.flags.special_logic1_active);
  w.b(state.flags.special_logic2_active);
  w.b(state.flags.timed_overlay_pending);
  w.b(state.flags.distance_interaction_active);
  w.b(state.flags.player_special_state_active);
  w.b(state.flags.tile_hazard_triggered);
  w.b(state.flags.room_event_triggered);

  w.u8(state.progression.flags);
  w.b(state.progression.gems_collected);
  w.b(state.progression.firepower_unlocked);
  w.b(state.progression.lives_available);
  w.u8(state.progression.mode_inventory_mask);
  w.b(state.progression.boots_acquired);
  w.b(state.progression.lantern_acquired);
  w.b(state.progression.corkscrew_acquired);
  w.b(state.progression.wand_acquired);
  w.u8(state.progression.keys_collected);

  w.u8(static_cast<std::uint8_t>(state.ui.lifecycle_state));
  w.b(state.ui.lifecycle_enabled);
  w.u8(static_cast<std::uint8_t>(state.ui.menu_state));
  w.u8(state.ui.active_mode_mask);
  w.u8(state.ui.inventory_mask);
  w.b(state.ui.modal_active);
  w.str(state.ui.modal_prompt);
  w.str(state.ui.pending_event_message);
  w.b(state.ui.room_event_consumed);
  w.b(state.ui.room_event_modal_active);
  w.b(state.ui.modal_confirmed);
  w.b(state.ui.modal_game_over);
  w.b(state.ui.game_over);
  w.b(state.ui.level_complete_modal);
  w.u8(state.ui.active_player_slot);

  w.b(state.is_dark_room);
  w.i16(state.room_entrance_x);
  w.i16(state.room_entrance_y);
  w.b(state.warp_beacon.has_value());
  w.i16(state.warp_beacon.has_value() ? state.warp_beacon->first : 0);
  w.i16(state.warp_beacon.has_value() ? state.warp_beacon->second : 0);
  w.b(state.level_complete);
  w.u8(state.level_completion_gems_required);
  w.i32(state.camera_x);
  w.i32(state.camera_y);

  w.b(state.palette.loaded);
  w.u32(state.palette.cycle_ticks);
  for (const auto &entry : state.palette.entries) {
    for (const auto ch : entry) {
      w.u8(ch);
    }
  }

  w.b(state.transition_state.active);
  w.b(state.transition_state.player_frozen);
  w.b(state.transition_state.completed);
  w.u16(state.transition_state.effect_type);
  w.u16(state.transition_state.frame_index);
  w.u16(state.transition_state.tick_count);
  w.u16(state.transition_state.target_room);
  w.i16(state.transition_state.target_player_x);

  w.b(state.room_event_anchor.active);
  w.i16(state.room_event_anchor.x);
  w.i16(state.room_event_anchor.y);
  w.i16(state.room_event_anchor.velocity_x);
  w.i16(state.room_event_anchor.velocity_y);
  w.u16(state.room_event_anchor.descriptor_ptr);

  w.u8(state.story_script_progress);
  w.u16(state.script_dialog_step);
  w.u16(state.last_interacted_descriptor);
  w.u16(state.triggered_event_descriptor);

  w.u32(static_cast<std::uint32_t>(state.mapped_objects.size()));
  for (const auto &obj : state.mapped_objects) {
    w.u16(obj.room_x);
    w.u16(obj.room_y);
    w.u16(obj.descriptor_ptr);
    w.u16(obj.state_flags);
    w.u16(obj.world_x);
    w.u16(obj.world_y);
  }

  w.u32(static_cast<std::uint32_t>(state.active_entities.size()));
  for (const auto &ent : state.active_entities) {
    w.i16(ent.x);
    w.i16(ent.y);
    w.u16(ent.flags_or_slot);
    w.u16(ent.sprite_or_obj);
  }

  w.u32(static_cast<std::uint32_t>(state.runtime_slots.size()));
  for (const auto &slot : state.runtime_slots) {
    w.u16(slot.hitbox_w);
    w.u16(slot.hitbox_h);
    w.u16(slot.type_flags);
    w.u16(slot.behavior_state);
    w.u16(slot.anim_span);
    w.u16(slot.anim_period);
    w.u16(slot.unknown_0c);
    w.u16(slot.unknown_0e);
    w.i16(slot.x);
    w.i16(slot.y);
    w.i16(slot.param_a);
    w.i16(slot.param_b);
    w.u16(slot.dir_toggle);
    w.u16(slot.anim_tick);
    w.u16(slot.unknown_1c);
    w.u16(slot.mapped_object_ptr);
  }

  w.u32(static_cast<std::uint32_t>(state.room_monsters.size()));
  for (const auto &m : state.room_monsters) {
    w.i16(m.orig_x);
    w.i16(m.orig_y);
    w.u16(m.archetype_ptr);
    w.u16(m.state_word);
    w.i16(m.cur_x);
    w.i16(m.cur_y);
    w.u16(m.desc_addr);
  }
  for (const auto alive : state.stage_boss_alive) {
    w.u8(alive);
  }
  w.u8(state.current_room_boss_alive);
  w.u8(state.boss_hp);
  w.u8(state.active_monster_count);

  w.u8(state.activation_state.first_active_slot);
  w.u8(state.activation_state.active_count);
  for (const auto sd : state.activation_state.slot_data) {
    w.u8(sd);
  }
  w.u16(state.activation_toggle);

  w.u32(static_cast<std::uint32_t>(state.projectiles.size()));
  for (const auto &proj : state.projectiles) {
    w.i16(proj.x);
    w.i16(proj.y);
    w.i16(proj.x_vel);
    w.i16(proj.y_vel);
    w.i16(proj.anim_frame);
    w.i16(proj.wave_phase);
    w.b(proj.active);
  }

  for (const auto &ep : state.enemy_projectiles) {
    w.b(ep.active);
    w.i16(ep.x);
    w.i16(ep.y);
    w.i16(ep.vx);
    w.i16(ep.vy);
    w.u8(ep.anim_frame);
    w.u8(ep.timer);
  }

  w.b(state.boss_victory);
  w.i16(state.comic_x);
  w.i16(state.comic_y);
  w.u8(state.comic_hp);
  w.u8(state.comic_shield);
  w.u8(state.comic_invulnerability_ticks);
  w.i16(state.threshold_up);
  w.i16(state.threshold_down);
  w.i16(state.threshold_range);

  w.u8(state.key_bindings.left);
  w.u8(state.key_bindings.right);
  w.u8(state.key_bindings.up);
  w.u8(state.key_bindings.down);
  w.u8(state.key_bindings.jump);
  w.u8(state.key_bindings.fire);

  w.bytes(state.savegame_mapped_objects_raw);
  w.bytes(state.savegame_tail_bytes);
  w.bytes(state.saved_snapshot_bytes);

  for (const auto &item : state.world_items) {
    w.u16(item.level);
    w.u16(item.room);
    w.i16(item.x);
    w.i16(item.y);
    w.u16(item.sprite_offset);
    w.u16(item.flags);
  }
  w.u32(static_cast<std::uint32_t>(state.room_items.size()));
  for (const auto &item : state.room_items) {
    w.i16(item.x);
    w.i16(item.y);
    w.u16(item.record_index);
    w.u16(item.sprite_offset);
  }
  for (const std::int16_t slot : state.inventory_slots) {
    w.i16(slot);
  }
  w.b(state.clock_placed);
  w.u8(state.dropped_item_timer);
  w.i16(state.dropped_item_x);
  w.u16(state.dropped_item_room_slot);
  w.b(state.ui.inventory_bar_active);
  w.u8(state.ui.inventory_cursor);
  w.b(state.crystal_shatter_effect.active);
  w.u8(state.crystal_shatter_effect.frame);
  w.i16(state.crystal_shatter_effect.x);
  w.i16(state.crystal_shatter_effect.y);
  w.u8(state.screen_shake_ticks);

  w.b(state.cheats.noclip);
  w.b(state.cheats.god_mode);
  w.b(state.cheats.overlay_enabled);
  w.b(state.cheats.paused);
  w.u64(state.cheats.tick_counter);

  auto serialized = w.take();
  if (serialized.size() > kMaxSnapshotBytes) {
    out.clear();
    return false;
  }
  out = std::move(serialized);
  return true;
}

bool deserialize_runtime_state_snapshot(RuntimeState &state,
                                        std::span<const std::uint8_t> bytes) {
  if (bytes.size() < 8U || bytes.size() > kMaxSnapshotBytes) {
    return false;
  }

  BinaryReader r(bytes);
  if (std::any_of(kSnapshotMagic.begin(), kSnapshotMagic.end(), [&r](char ch) {
        return r.u8() != static_cast<std::uint8_t>(ch);
      })) {
    return false;
  }
  const std::uint32_t version = r.u32();
  if (version < kMinSnapshotVersion || version > kSnapshotVersion) {
    return false;
  }

  RuntimeState restored = state;
  restored.current_level = r.u16();
  restored.current_room = r.u16();
  if (restored.current_level > 14U) {
    return false;
  }
  const std::string assets_root_str = r.str();
  restored.assets_root = assets_root_str.empty()
                             ? std::filesystem::path{}
                             : std::filesystem::path(assets_root_str);
  restored.room_entry.tile_w = r.u16();
  restored.room_entry.tile_h = r.u16();
  restored.room_entry.rle_data_off = r.u16();

  if (r.b()) {
    PendingRoomTransition pending{};
    pending.target_room = r.u16();
    pending.target_player_x = r.i16();
    const bool has_lvl = r.b();
    const std::uint16_t tgt_lvl = r.u16();
    if (has_lvl) {
      pending.target_level = tgt_lvl;
    }
    const bool has_y = r.b();
    const std::int16_t tgt_y = r.i16();
    if (has_y) {
      pending.target_player_y = tgt_y;
    }
    pending.play_level_start_audio = r.b();
    pending.play_arrival_door_audio = r.b();
    pending.has_source_door_anim = r.b();
    pending.source_door_is_waterfall = r.b();
    pending.source_door_x = r.i16();
    pending.source_door_y = r.i16();
    pending.source_tile_tl = r.u8();
    pending.source_tile_bl = r.u8();
    pending.source_tile_tr = r.u8();
    pending.source_tile_br = r.u8();
    pending.has_arrival_door_anim = r.b();
    pending.arrival_door_x = r.i16();
    pending.arrival_door_y = r.i16();
    pending.arrival_tile_tl = r.u8();
    pending.arrival_tile_bl = r.u8();
    pending.arrival_tile_tr = r.u8();
    pending.arrival_tile_br = r.u8();
    restored.pending_room_transition = pending;
  } else {
    restored.pending_room_transition.reset();
  }

  restored.room_grid.tile_w = r.u16();
  restored.room_grid.tile_h = r.u16();
  const std::uint32_t rp_count = r.count();
  restored.room_grid.row_pointers.resize(rp_count);
  for (std::uint32_t i = 0; i < rp_count; ++i) {
    restored.room_grid.row_pointers[i] = r.u16();
  }
  restored.room_grid.tile_data = r.bytes();

  restored.tile_hazard_bounds[0] = r.u16();
  restored.tile_hazard_bounds[1] = r.u16();
  restored.tile_ceiling_threshold = r.u16();
  restored.tile_water_threshold = r.i16();
  restored.has_loaded_tile_thresholds = r.b();

  restored.minecart.state = r.u8();
  restored.minecart.vel_y_dir = r.i8();
  restored.minecart.vel_y = r.i16();
  restored.minecart.x = r.i16();
  restored.minecart.y = r.i16();

  restored.carrier.state = r.u8();
  restored.carrier.phase = r.u8();
  restored.carrier.vel_x = r.i16();
  restored.carrier.x = r.i16();
  restored.carrier.y = r.i16();

  for (auto &eff : restored.transient_tile_effects) {
    eff.type = r.u8();
    eff.replacement_tile = r.u8();
    eff.frame = r.u8();
    eff.x = r.i16();
    eff.y = r.i16();
  }

  const std::uint32_t unlocked_count = r.count();
  restored.unlocked_door_ptrs.resize(unlocked_count);
  for (std::uint32_t i = 0; i < unlocked_count; ++i) {
    restored.unlocked_door_ptrs[i] = r.u16();
  }

  auto &p = restored.player;
  p.x = r.i16();
  p.y = r.i16();
  p.x_vel = r.i16();
  p.y_vel = r.i16();
  p.is_airborne = r.b();
  p.is_physics_active = r.b();
  p.is_swimming = r.b();
  p.is_hover_active = r.b();
  p.is_animation_active = r.b();
  p.is_attack_active = r.b();
  p.facing_right = r.b();
  p.drop_through_ticks = r.u8();
  p.can_land_on_platform = r.b();
  p.teleport_on_land = r.b();
  p.prev_y_vel = r.i16();
  p.on_ice = r.b();
  p.last_step_dir = r.i8();
  p.door_cooldown = r.u8();
  p.frame_counter = r.u8();
  p.active_action_mode = r.u8();
  p.wand_action_active = r.b();
  p.pickaxe_action_active = r.b();
  p.action_lock_ticks = r.u8();
  p.action_dir = r.u8();
  p.animation_state = r.u8();
  p.animation_frame = r.u8();
  p.animation_ticks = r.u8();
  p.attack_overlay_ticks = r.u8();
  p.death_timer_ticks = r.u8();
  p.overlay_active = r.b();
  p.overlay_ticks = r.u8();
  p.overlay_sprite_frame = r.u8();
  p.overlay_required_item_ptr = r.u16();
  p.active_mode_effect = r.u8();
  p.mode_effect_ticks = r.u8();
  p.splash_overlay.timer = r.u8();
  p.splash_overlay.x = r.i16();
  p.splash_overlay.y = r.i16();
  p.jump_counter = r.u8();
  p.jump_counter_max = r.u8();
  p.hp = r.u8();
  p.shield_power = r.u8();
  p.firepower = r.u8();
  p.gems = r.u8();
  p.fuel = r.u8();
  p.lives = r.u8();
  p.score = r.u16();
  p.score_high = r.u16();
  p.invuln_ticks = r.u8();
  p.damage_recoil_ticks = r.u8();
  p.weapon_cooldown = r.u8();
  p.fireball_meter_counter = r.u8();
  p.shield_meter_subbars = r.u8();
  p.shield_fill_countdown = r.u8();
  p.boots_equipped = r.b();
  p.lantern_equipped = r.b();
  p.corkscrew_equipped = r.b();
  p.pinwheel_equipped = r.b();
  p.wand_equipped = r.b();
  p.jetpack_equipped = r.b();
  p.pickaxe_equipped = r.b();
  p.fireball_wave_toggle = r.u8();
  p.ice_cleats_equipped = r.b();
  p.jetpack_infinite_fuel = r.b();
  p.death_freeze_ticks = r.u8();
  p.pickaxe_crystal_count = r.u8();
  p.pedestal_suppress = r.b();
  p.key_count = r.u8();
  p.key_mask = r.u16();
  p.wand_charges = r.u8();

  restored.flags.level_transition_pending = r.b();
  restored.flags.special_logic1_active = r.b();
  restored.flags.special_logic2_active = r.b();
  restored.flags.timed_overlay_pending = r.b();
  restored.flags.distance_interaction_active = r.b();
  restored.flags.player_special_state_active = r.b();
  restored.flags.tile_hazard_triggered = r.b();
  restored.flags.room_event_triggered = r.b();

  restored.progression.flags = r.u8();
  restored.progression.gems_collected = r.b();
  restored.progression.firepower_unlocked = r.b();
  restored.progression.lives_available = r.b();
  restored.progression.mode_inventory_mask = r.u8();
  restored.progression.boots_acquired = r.b();
  restored.progression.lantern_acquired = r.b();
  restored.progression.corkscrew_acquired = r.b();
  restored.progression.wand_acquired = r.b();
  restored.progression.keys_collected = r.u8();

  const std::uint8_t lifecycle_raw = r.u8();
  if (lifecycle_raw > static_cast<std::uint8_t>(GameLifecycleState::Quit)) {
    return false;
  }
  restored.ui.lifecycle_state = static_cast<GameLifecycleState>(lifecycle_raw);
  restored.ui.lifecycle_enabled = r.b();
  const std::uint8_t menu_raw = r.u8();
  if (menu_raw > static_cast<std::uint8_t>(MenuState::GameSelect)) {
    return false;
  }
  restored.ui.menu_state = static_cast<MenuState>(menu_raw);
  restored.ui.active_mode_mask = r.u8();
  restored.ui.inventory_mask = r.u8();
  restored.ui.modal_active = r.b();
  restored.ui.modal_prompt = r.str();
  restored.ui.pending_event_message = r.str();
  restored.ui.room_event_consumed = r.b();
  restored.ui.room_event_modal_active = r.b();
  restored.ui.npc_dialog_active = false;
  restored.ui.modal_confirmed = r.b();
  restored.ui.modal_game_over = r.b();
  restored.ui.game_over = r.b();
  restored.ui.level_complete_modal = r.b();
  restored.ui.active_player_slot = r.u8();

  restored.is_dark_room = r.b();
  restored.room_entrance_x = r.i16();
  restored.room_entrance_y = r.i16();
  const bool has_beacon = r.b();
  const std::int16_t bx = r.i16();
  const std::int16_t by = r.i16();
  if (has_beacon) {
    restored.warp_beacon = {bx, by};
  } else {
    restored.warp_beacon.reset();
  }
  restored.level_complete = r.b();
  restored.level_completion_gems_required = r.u8();
  restored.camera_x = r.i32();
  restored.camera_y = r.i32();

  restored.palette.loaded = r.b();
  restored.palette.cycle_ticks = r.u32();
  for (auto &entry : restored.palette.entries) {
    std::generate(entry.begin(), entry.end(), [&r]() { return r.u8(); });
  }

  restored.transition_state.active = r.b();
  restored.transition_state.player_frozen = r.b();
  restored.transition_state.completed = r.b();
  restored.transition_state.effect_type = r.u16();
  restored.transition_state.frame_index = r.u16();
  restored.transition_state.tick_count = r.u16();
  restored.transition_state.target_room = r.u16();
  restored.transition_state.target_player_x = r.i16();
  restored.door_animation = DoorAnimationState{};

  restored.room_event_anchor.active = r.b();
  restored.room_event_anchor.x = r.i16();
  restored.room_event_anchor.y = r.i16();
  restored.room_event_anchor.velocity_x = r.i16();
  restored.room_event_anchor.velocity_y = r.i16();
  restored.room_event_anchor.descriptor_ptr = r.u16();

  restored.story_script_progress = r.u8();
  restored.script_dialog_step = r.u16();
  restored.last_interacted_descriptor = r.u16();
  restored.triggered_event_descriptor = r.u16();

  const std::uint32_t mapped_count = r.count();
  restored.mapped_objects.resize(mapped_count);
  for (auto &obj : restored.mapped_objects) {
    obj.room_x = r.u16();
    obj.room_y = r.u16();
    obj.descriptor_ptr = r.u16();
    obj.state_flags = r.u16();
    obj.world_x = r.u16();
    obj.world_y = r.u16();
  }

  const std::uint32_t active_count = r.count();
  restored.active_entities.resize(active_count);
  for (auto &ent : restored.active_entities) {
    ent.x = r.i16();
    ent.y = r.i16();
    ent.flags_or_slot = r.u16();
    ent.sprite_or_obj = r.u16();
  }

  const std::uint32_t slot_count = r.count();
  restored.runtime_slots.resize(slot_count);
  for (auto &slot : restored.runtime_slots) {
    slot.hitbox_w = r.u16();
    slot.hitbox_h = r.u16();
    slot.type_flags = r.u16();
    slot.behavior_state = r.u16();
    slot.anim_span = r.u16();
    slot.anim_period = r.u16();
    slot.unknown_0c = r.u16();
    slot.unknown_0e = r.u16();
    slot.x = r.i16();
    slot.y = r.i16();
    slot.param_a = r.i16();
    slot.param_b = r.i16();
    slot.dir_toggle = r.u16();
    slot.anim_tick = r.u16();
    slot.unknown_1c = r.u16();
    slot.mapped_object_ptr = r.u16();
  }

  const std::uint32_t monster_count = r.count();
  restored.room_monsters.resize(monster_count);
  for (auto &m : restored.room_monsters) {
    m.orig_x = r.i16();
    m.orig_y = r.i16();
    m.archetype_ptr = r.u16();
    m.state_word = r.u16();
    m.cur_x = r.i16();
    m.cur_y = r.i16();
    m.desc_addr = r.u16();
  }
  std::generate(restored.stage_boss_alive.begin(),
                restored.stage_boss_alive.end(), [&r]() { return r.u8(); });
  restored.current_room_boss_alive = r.u8();
  restored.boss_hp = r.u8();
  restored.active_monster_count = r.u8();

  restored.activation_state.first_active_slot = r.u8();
  restored.activation_state.active_count = r.u8();
  std::generate(std::begin(restored.activation_state.slot_data),
                std::end(restored.activation_state.slot_data),
                [&r]() { return r.u8(); });
  restored.activation_toggle = r.u16();

  const std::uint32_t proj_count = r.count();
  restored.projectiles.resize(proj_count);
  for (auto &proj : restored.projectiles) {
    proj.x = r.i16();
    proj.y = r.i16();
    proj.x_vel = r.i16();
    proj.y_vel = r.i16();
    proj.anim_frame = r.i16();
    proj.wave_phase = r.i16();
    proj.active = r.b();
  }

  for (auto &ep : restored.enemy_projectiles) {
    ep.active = r.b();
    ep.x = r.i16();
    ep.y = r.i16();
    ep.vx = r.i16();
    ep.vy = r.i16();
    ep.anim_frame = r.u8();
    ep.timer = r.u8();
  }

  restored.boss_victory = r.b();
  restored.comic_x = r.i16();
  restored.comic_y = r.i16();
  restored.comic_hp = r.u8();
  restored.comic_shield = r.u8();
  restored.comic_invulnerability_ticks = r.u8();
  restored.threshold_up = r.i16();
  restored.threshold_down = r.i16();
  restored.threshold_range = r.i16();

  restored.key_bindings.left = r.u8();
  restored.key_bindings.right = r.u8();
  restored.key_bindings.up = r.u8();
  restored.key_bindings.down = r.u8();
  restored.key_bindings.jump = r.u8();
  restored.key_bindings.fire = r.u8();

  restored.savegame_mapped_objects_raw = r.bytes();
  restored.savegame_tail_bytes = r.bytes();
  restored.saved_snapshot_bytes = r.bytes();

  if (version >= 7U) {
    for (auto &item : restored.world_items) {
      item.level = r.u16();
      item.room = r.u16();
      item.x = r.i16();
      item.y = r.i16();
      item.sprite_offset = r.u16();
      item.flags = r.u16();
    }
    const std::uint32_t room_item_count = r.u32();
    if (!r.ok() || room_item_count > 64U) {
      return false;
    }
    restored.room_items.resize(room_item_count);
    for (auto &item : restored.room_items) {
      item.x = r.i16();
      item.y = r.i16();
      item.record_index = r.u16();
      item.sprite_offset = r.u16();
    }
    std::generate(restored.inventory_slots.begin(),
                  restored.inventory_slots.end(), [&r]() { return r.i16(); });
    restored.clock_placed = r.b();
    restored.dropped_item_timer = r.u8();
    restored.dropped_item_x = r.i16();
    restored.dropped_item_room_slot = r.u16();
    restored.ui.inventory_bar_active = r.b();
    restored.ui.inventory_cursor = r.u8();
    restored.crystal_shatter_effect.active = r.b();
    restored.crystal_shatter_effect.frame = r.u8();
    restored.crystal_shatter_effect.x = r.i16();
    restored.crystal_shatter_effect.y = r.i16();
    restored.screen_shake_ticks = r.u8();
  } else {
    // Backward-compatible v6 snapshot load: initialize collectible fields to
    // legacy-derived defaults from raw savegame bytes if available.
    reset_world_collectibles(restored);
    if (restored.savegame_mapped_objects_raw.size() >= kDosMappedObjectsBytes) {
      const bool raw_all_zero = std::all_of(
          restored.savegame_mapped_objects_raw.begin(),
          restored.savegame_mapped_objects_raw.begin() + kDosMappedObjectsBytes,
          [](std::uint8_t b) { return b == 0U; });
      if (!raw_all_zero) {
        std::memcpy(restored.world_items.data(),
                    restored.savegame_mapped_objects_raw.data(),
                    kDosMappedObjectsBytes);
      }
    }
    if (restored.savegame_tail_bytes.size() == kDosSavegameTailBytes) {
      restored.clock_placed = (restored.savegame_tail_bytes[17] == 1U);
      for (std::size_t slot = 0; slot < restored.inventory_slots.size();
           ++slot) {
        const std::size_t off = 0x29U + slot * 2U;
        const std::uint16_t raw = static_cast<std::uint16_t>(
            restored.savegame_tail_bytes[off] |
            (static_cast<std::uint16_t>(restored.savegame_tail_bytes[off + 1U])
             << 8U));
        restored.inventory_slots[slot] = static_cast<std::int16_t>(raw);
      }
    }
    build_room_collectibles(restored);
    if (restored.current_room_boss_alive != 1U) {
      unhide_boss_room_collectibles(restored);
    }
    restored.crystal_shatter_effect = CrystalShatterEffect{};
    restored.screen_shake_ticks = 0U;
  }

  restored.cheats.noclip = r.b();
  restored.cheats.god_mode = r.b();
  restored.cheats.overlay_enabled = r.b();
  restored.cheats.paused = r.b();
  restored.cheats.tick_counter = r.u64();

  if (!r.ok() || !r.at_end()) {
    return false;
  }

  restored.level_data = get_level_runtime_data(restored.current_level);
  restored.grid = &restored.room_grid;

  if (!restored.assets_root.empty() &&
      (restored.current_level != state.current_level ||
       restored.level_tileset.empty())) {
    RuntimeState asset_probe;
    asset_probe.assets_root = restored.assets_root;
    if (load_room_tilemap_from_asset_root(asset_probe, restored.assets_root,
                                          restored.current_level,
                                          restored.current_room)) {
      restored.level_tileset = std::move(asset_probe.level_tileset);
      restored.level_sprites = std::move(asset_probe.level_sprites);
      restored.level_script_bytes = std::move(asset_probe.level_script_bytes);
      restored.room_resource_bytes = std::move(asset_probe.room_resource_bytes);
    }
  }

  restored.cheats.debug_enabled = state.cheats.debug_enabled;
  restored.cheats.log_audio_to_stderr = state.cheats.log_audio_to_stderr;
  restored.cheats.snapshot_path = state.cheats.snapshot_path;
  restored.cheats.active_prompt = CheatPromptKind::None;
  restored.cheats.step_one_tick = false;
  restored.cheats.pending_commands.clear();

  state = std::move(restored);
  return true;
}

bool dump_runtime_state_to_file(const RuntimeState &state,
                                const std::filesystem::path &path) {
  std::vector<std::uint8_t> bytes;
  if (!serialize_runtime_state_snapshot(state, bytes)) {
    return false;
  }
  if (path.has_parent_path()) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
  }
  return save_file_bytes(path, bytes);
}

bool restore_runtime_state_from_file(RuntimeState &state,
                                     const std::filesystem::path &path) {
  const auto bytes = load_file_bytes(path);
  if (!bytes.has_value()) {
    return false;
  }
  return deserialize_runtime_state_snapshot(state, *bytes);
}

std::filesystem::path resolve_default_snapshot_path(const RuntimeState &state) {
  if (!state.cheats.snapshot_path.empty()) {
    return state.cheats.snapshot_path;
  }
  if (!state.ui.persistence_dir.empty()) {
    return state.ui.persistence_dir / "comic2_debug.snapshot";
  }
  if (!state.assets_root.empty()) {
    return state.assets_root / "comic2_debug.snapshot";
  }
  return std::filesystem::current_path() / "comic2_debug.snapshot";
}

const char *authentic_key_name(std::uint8_t key_index) noexcept {
  if (key_index >= kAuthenticKeyCount) {
    return "UNKNOWN KEY";
  }
  return kAuthenticKeys[key_index].name;
}

const char *to_string(CheatItemKind item) noexcept {
  switch (item) {
  case CheatItemKind::Boots:
    return "BOOTS";
  case CheatItemKind::Lantern:
    return "LANTERN";
  case CheatItemKind::Corkscrew:
    return "CORKSCREW";
  case CheatItemKind::Pinwheel:
    return "PINWHEEL";
  case CheatItemKind::Jetpack:
    return "JETPACK";
  case CheatItemKind::Pickaxe:
    return "PICKAXE";
  case CheatItemKind::Wand:
    return "WAND";
  case CheatItemKind::AllKeys:
    return "ALL KEYS";
  case CheatItemKind::Firepower:
    return "FIREPOWER";
  case CheatItemKind::FullShield:
    return "FULL SHIELD";
  case CheatItemKind::ExtraLife:
    return "EXTRA LIFE";
  case CheatItemKind::AllEquipment:
    return "ALL ITEMS";
  case CheatItemKind::Key:
    return "KEYS >";
  }
  return "UNKNOWN";
}

} // namespace comic2
