#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace comic2 {

struct DosKeyBindings;
struct InputState;
struct RuntimeState;

enum class CheatItemKind : std::uint8_t {
  Boots = 0,
  Lantern = 1,
  Corkscrew = 2,
  Pinwheel = 3,
  Jetpack = 4,
  Pickaxe = 5,
  Wand = 6,
  AllKeys = 7,
  Firepower = 8,
  FullShield = 9,
  ExtraLife = 10,
  AllEquipment = 11,
  Key = 12,
};

enum class CheatCommandKind : std::uint8_t {
  None = 0,
  ToggleNoclip = 1,
  WarpLevelRoom = 2,
  ToggleDebugOverlay = 3,
  WarpPosition = 4,
  GrantItem = 5,
  ToggleGodMode = 6,
  TogglePause = 7,
  FrameStep = 8,
  DumpState = 9,
  RestoreState = 10,
};

enum class CheatPromptKind : std::uint8_t {
  None = 0,
  LevelRoomWarp = 1,
  PositionWarp = 2,
  GrantItem = 3,
  StateSnapshot = 4,
  GrantKey = 5,
};

struct CheatCommand {
  CheatCommandKind kind = CheatCommandKind::None;
  std::uint16_t level = 0;
  std::uint16_t room = 0;
  std::int32_t x = 0;
  std::int32_t y = 0;
  bool coords_are_tiles = false;
  CheatItemKind item = CheatItemKind::Boots;
  std::uint8_t value = 0;
  std::filesystem::path snapshot_path{};

  bool operator==(const CheatCommand &) const = default;

  static CheatCommand toggle_noclip() {
    return CheatCommand{.kind = CheatCommandKind::ToggleNoclip};
  }
  static CheatCommand warp_level_room(std::uint16_t level_id,
                                      std::uint16_t room_id) {
    return CheatCommand{
        .kind = CheatCommandKind::WarpLevelRoom,
        .level = level_id,
        .room = room_id,
    };
  }
  static CheatCommand toggle_debug_overlay() {
    return CheatCommand{.kind = CheatCommandKind::ToggleDebugOverlay};
  }
  static CheatCommand warp_position(std::int32_t x_pos, std::int32_t y_pos,
                                    bool is_tiles = false) {
    return CheatCommand{
        .kind = CheatCommandKind::WarpPosition,
        .x = x_pos,
        .y = y_pos,
        .coords_are_tiles = is_tiles,
    };
  }
  static CheatCommand grant_item(CheatItemKind item_kind,
                                 std::uint8_t item_value = 0) {
    return CheatCommand{
        .kind = CheatCommandKind::GrantItem,
        .item = item_kind,
        .value = item_value,
    };
  }
  static CheatCommand toggle_god_mode() {
    return CheatCommand{.kind = CheatCommandKind::ToggleGodMode};
  }
  static CheatCommand toggle_pause() {
    return CheatCommand{.kind = CheatCommandKind::TogglePause};
  }
  static CheatCommand frame_step() {
    return CheatCommand{.kind = CheatCommandKind::FrameStep};
  }
  static CheatCommand dump_state(std::filesystem::path path = {}) {
    return CheatCommand{
        .kind = CheatCommandKind::DumpState,
        .snapshot_path = std::move(path),
    };
  }
  static CheatCommand restore_state(std::filesystem::path path = {}) {
    return CheatCommand{
        .kind = CheatCommandKind::RestoreState,
        .snapshot_path = std::move(path),
    };
  }
};

struct CheatState {
  bool debug_enabled = false;
  bool noclip = false;
  bool god_mode = false;
  bool overlay_enabled = false;
  bool paused = false;
  bool step_one_tick = false;
  bool log_audio_to_stderr = false;
  std::uint64_t tick_counter = 0;
  CheatPromptKind active_prompt = CheatPromptKind::None;
  std::uint8_t prompt_field = 0;
  std::string prompt_buf_a{};
  std::string prompt_buf_b{};
  bool prompt_use_tiles = false;
  std::size_t prompt_selection = 0;
  std::uint8_t prompt_firepower_value = 5;
  std::string status_message{};
  std::uint8_t status_message_ticks = 0;
  std::filesystem::path snapshot_path{};
  std::vector<CheatCommand> pending_commands{};

  bool operator==(const CheatState &) const = default;
};

// Returns true if any DOS gameplay key binding uses F1..F10 (0x3B..0x44).
bool has_cheat_key_binding_conflict(const DosKeyBindings &bindings);

void enqueue_cheat_command(RuntimeState &state, const CheatCommand &cmd);
bool apply_cheat_command(RuntimeState &state, const CheatCommand &cmd);
std::size_t process_pending_cheat_commands(RuntimeState &state);

// Processes debug F1..F9 keys and on-screen prompt editing.
// Returns true if a cheat prompt or cheat key consumed input for this frame.
bool handle_cheat_input(RuntimeState &state, const InputState &input);

bool serialize_runtime_state_snapshot(const RuntimeState &state,
                                      std::vector<std::uint8_t> &out);
bool deserialize_runtime_state_snapshot(RuntimeState &state,
                                        std::span<const std::uint8_t> bytes);
bool dump_runtime_state_to_file(const RuntimeState &state,
                                const std::filesystem::path &path);
bool restore_runtime_state_from_file(RuntimeState &state,
                                     const std::filesystem::path &path);
std::filesystem::path resolve_default_snapshot_path(const RuntimeState &state);

inline constexpr std::size_t kAuthenticKeyCount = 11U;
const char *authentic_key_name(std::uint8_t key_index) noexcept;
const char *to_string(CheatItemKind item) noexcept;

} // namespace comic2
