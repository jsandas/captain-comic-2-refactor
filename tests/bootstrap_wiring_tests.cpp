#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "comic2/bootstrap.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/game_state.hpp"
#include "comic2/renderer.hpp"
#include "comic2/renderer_validation.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/ui.hpp"

namespace {

void set_test_env(const char *name, const char *value, int overwrite) {
#ifdef _WIN32
  // Windows doesn't have setenv; use _putenv_s instead.
  (void)overwrite;
  _putenv_s(name, value);
#else
  if (value == nullptr || *value == '\0') {
    unsetenv(name);
  } else {
    setenv(name, value, overwrite);
  }
#endif
}

void check(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

bool require_original_assets() {
  const char *value = std::getenv("COMIC2_REQUIRE_ORIGINAL_ASSETS");
  if (value == nullptr || *value == '\0') {
    return false;
  }

  std::string normalized(value);
  std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                 [](unsigned char c) { return std::tolower(c); });

  return normalized == "1" || normalized == "true" || normalized == "yes" ||
         normalized == "on";
}

std::optional<std::filesystem::path> find_reference_assets_root() {
  std::vector<std::filesystem::path> seeds;

  const std::filesystem::path file_path(__FILE__);
  if (file_path.is_absolute()) {
    seeds.push_back(file_path.parent_path().parent_path());
  }

  seeds.push_back(std::filesystem::current_path());

  if (const char *github_workspace = std::getenv("GITHUB_WORKSPACE");
      github_workspace != nullptr && *github_workspace != '\0') {
    seeds.emplace_back(github_workspace);
  }

  for (const auto &seed : seeds) {
    std::filesystem::path cursor = seed;
    for (;;) {
      const auto candidate = cursor / "reference" / "original";
      if (std::filesystem::exists(candidate) &&
          std::filesystem::is_directory(candidate)) {
        for (const auto &entry :
             std::filesystem::directory_iterator(candidate)) {
          const auto name = entry.path().filename().string();
          if (name.rfind("FRDATA.", 0) == 0 && entry.is_regular_file()) {
            return candidate;
          }
        }
      }

      const auto parent = cursor.parent_path();
      if (parent == cursor || parent.empty()) {
        break;
      }
      cursor = parent;
    }
  }

  return std::nullopt;
}

std::vector<std::uint8_t>
make_test_room_resource_bytes(std::uint16_t level, std::uint16_t room,
                              std::uint16_t tile_w, std::uint16_t tile_h,
                              std::uint8_t seed = 0x00) {
  std::vector<std::uint8_t> decoded_room_bytes(0x2D2, 0x00);
  decoded_room_bytes[0] = seed;
  decoded_room_bytes[0x2A0] = 0x00;
  decoded_room_bytes[0x2A1] = 0x00;
  decoded_room_bytes[0x2A2] = 0x04;
  decoded_room_bytes[0x2A3] = 0x00;
  decoded_room_bytes[0x2A4] = 0x08;
  decoded_room_bytes[0x2A5] = 0x00;
  decoded_room_bytes[0x2B0] = 0x00;
  decoded_room_bytes[0x2B1] = 0x00;

  std::vector<std::uint8_t> encoded;
  std::size_t offset = 0;
  while (offset < decoded_room_bytes.size()) {
    const std::size_t chunk =
        std::min<std::size_t>(127U, decoded_room_bytes.size() - offset);
    encoded.push_back(static_cast<std::uint8_t>(chunk));
    encoded.insert(encoded.end(),
                   decoded_room_bytes.begin() +
                       static_cast<std::ptrdiff_t>(offset),
                   decoded_room_bytes.begin() +
                       static_cast<std::ptrdiff_t>(offset + chunk));
    offset += chunk;
  }
  encoded.push_back(0x00);

  std::vector<std::uint8_t> resource_bytes(0x20 + encoded.size(), 0x00);
  resource_bytes[2] = static_cast<std::uint8_t>(level & 0xFFU);
  resource_bytes[3] = static_cast<std::uint8_t>((level >> 8) & 0xFFU);
  resource_bytes[0x04] = static_cast<std::uint8_t>(tile_w & 0xFFU);
  resource_bytes[0x05] = static_cast<std::uint8_t>((tile_w >> 8) & 0xFFU);
  resource_bytes[0x06] = static_cast<std::uint8_t>(tile_h & 0xFFU);
  resource_bytes[0x07] = static_cast<std::uint8_t>((tile_h >> 8) & 0xFFU);
  resource_bytes[0x08] = 0x20;
  resource_bytes[0x09] = 0x00;
  std::copy(encoded.begin(), encoded.end(), resource_bytes.begin() + 0x20);
  (void)room;
  return resource_bytes;
}

struct RecordingPresenter : comic2::IFramePresenter {
  int last_width = 0;
  int last_height = 0;
  int present_calls = 0;

  void present(const comic2::EgaPlanarSurface &frame) override {
    ++present_calls;
    last_width = frame.width_pixels();
    last_height = frame.height_rows();
  }
};

std::uint8_t read_color_index(const comic2::EgaPlanarSurface &frame,
                              std::size_t x, std::size_t y) {
  const std::size_t x_byte = x / 8;
  const std::uint8_t bit = static_cast<std::uint8_t>(7 - (x % 8));
  std::uint8_t index = 0;
  for (std::size_t plane = 0; plane < comic2::EgaPlanarSurface::kPlaneCount;
       ++plane) {
    const auto value = frame.get_plane_byte(plane, x_byte, y);
    if (value & static_cast<std::uint8_t>(1U << bit)) {
      index = static_cast<std::uint8_t>(index | (1U << plane));
    }
  }
  return index;
}

comic2::Ega4PlaneImage make_asset_fixture_image() {
  comic2::Ega4PlaneImage image;
  image.row_span_bytes = 0x1F40;
  image.width_bytes = 40;
  image.height_rows = 200;
  for (auto &plane : image.planes) {
    plane.assign(8000, 0x00);
  }

  // Tile 0 (x bytes 0..1): color index 1 (plane 0 set)
  for (std::size_t row = 0; row < 16; ++row) {
    image.planes[0][row * 40] = 0xFF;
    image.planes[0][row * 40 + 1] = 0xFF;
  }

  // Tile 1 (x bytes 2..3): color index 2 (plane 1 set)
  for (std::size_t row = 0; row < 16; ++row) {
    image.planes[1][row * 40 + 2] = 0xFF;
    image.planes[1][row * 40 + 3] = 0xFF;
  }

  return image;
}

void test_bootstrap_entry_runs_without_crashing() {
  const auto empty_root =
      std::filesystem::temp_directory_path() / "comic2_bootstrap_empty";
  std::filesystem::remove_all(empty_root);
  std::filesystem::create_directories(empty_root);

  set_test_env("COMIC2_BOOTSTRAP_TICKS", "1", 1);
  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "0", 1);
  set_test_env("COMIC2_INPUT_LEFT", "0", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "0", 1);
  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);

  const int exit_code = comic2::run_bootstrap_entry(empty_root);

  check(exit_code == 0, "bootstrap entry should continue even when bootstrap "
                        "resources are missing");

  std::filesystem::remove_all(empty_root);
}

void test_bootstrap_tick_wires_input_dispatch_and_render() {
  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "0", 1);
  set_test_env("COMIC2_INPUT_LEFT", "1", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "1", 1);
  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);

  auto state = comic2::make_default_runtime_state();
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  auto dispatcher = comic2::make_default_game_dispatcher();
  RecordingPresenter presenter;

  const auto summary = comic2::run_bootstrap_tick(state, dispatcher, presenter);

  check(summary.input_captured, "bootstrap tick should capture input flags");
  check(summary.stage == comic2::DispatchStage::GroundedPhysics,
        "bootstrap tick should enter grounded physics stage when grounded");
  check(summary.frame_presented, "bootstrap tick should render a frame");
  check(presenter.present_calls == 1,
        "bootstrap tick should invoke the presenter once");
  check(state.input.left_pressed, "left input should be captured");
  check(state.input.right_pressed, "right input should be captured");
  check(!state.input.jump_pressed,
        "jump input should remain false when env says 0");
}

void test_bootstrap_frame_interval_defaults_to_original_tick_rate() {
  set_test_env("COMIC2_BOOTSTRAP_FRAME_MS", "", 1);

  const auto interval = comic2::read_bootstrap_frame_interval();

  check(interval == std::chrono::milliseconds(110),
        "bootstrap frame interval should default to the original 110 ms tick "
        "pacing");
}

void test_bootstrap_frame_interval_can_be_overridden() {
  set_test_env("COMIC2_BOOTSTRAP_FRAME_MS", "33", 1);

  const auto interval = comic2::read_bootstrap_frame_interval();

  check(interval == std::chrono::milliseconds(33),
        "bootstrap frame interval should accept an override for calibration");
  set_test_env("COMIC2_BOOTSTRAP_FRAME_MS", "", 1);
}

void test_scene_bootstrap_discovers_reference_assets_from_repo_subdirectory() {
  const auto repo_root =
      std::filesystem::temp_directory_path() / "comic2_repo_root_resolution";
  const auto subdir = repo_root / "nested" / "launch";
  const auto asset_root = repo_root / "reference" / "original";

  std::filesystem::remove_all(repo_root);
  std::filesystem::create_directories(subdir);
  std::filesystem::create_directories(asset_root);

  const auto room_bytes = make_test_room_resource_bytes(0, 0, 4, 3, 0x7AU);
  std::ofstream(asset_root / "FRDATA.0", std::ios::binary)
      .write(reinterpret_cast<const char *>(room_bytes.data()),
             static_cast<std::streamsize>(room_bytes.size()));

  const auto previous_cwd = std::filesystem::current_path();
  std::filesystem::current_path(subdir);

  try {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    const auto summary = comic2::initialize_runtime_scene(state, subdir);
    const auto canonical_asset_root =
        std::filesystem::weakly_canonical(asset_root);
    const auto canonical_summary_root =
        std::filesystem::weakly_canonical(summary.assets_root_used);

    check(summary.room_grid_loaded,
          "bootstrap should load the repo-root original asset directory from a "
          "nested launch path");
    check(
        canonical_summary_root == canonical_asset_root,
        "bootstrap should resolve the canonical reference/original directory");
    check(std::filesystem::weakly_canonical(state.assets_root) ==
              canonical_asset_root,
          "runtime state should preserve the canonical asset root");
  } catch (...) {
    std::filesystem::current_path(previous_cwd);
    std::filesystem::remove_all(repo_root);
    throw;
  }

  std::filesystem::current_path(previous_cwd);
  std::filesystem::remove_all(repo_root);
}

void test_integrated_loop_exits_cleanly_when_quit_is_requested() {
  const auto empty_root =
      std::filesystem::temp_directory_path() / "comic2_integrated_quit";
  std::filesystem::remove_all(empty_root);
  std::filesystem::create_directories(empty_root);

  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "1", 1);
  set_test_env("COMIC2_INPUT_LEFT", "0", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "0", 1);
  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);

  RecordingPresenter presenter;
  const auto summary = comic2::run_integrated_bootstrap_loop(
      empty_root, presenter, 5, std::chrono::milliseconds(0));

  check(
      !summary.bootstrap.room_grid_loaded,
      "integrated loop should stay in placeholder mode when assets are absent");
  check(summary.loop.quit_requested,
        "integrated loop should report a quit request");
  check(summary.loop.frames_rendered == 0,
        "integrated loop should stop before rendering frames when quit is "
        "requested");

  std::filesystem::remove_all(empty_root);
}

void test_dispatcher_moves_player_when_left_input_is_active() {
  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "0", 1);
  set_test_env("COMIC2_INPUT_LEFT", "1", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "0", 1);
  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);

  auto state = comic2::make_default_runtime_state();
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  auto dispatcher = comic2::make_default_game_dispatcher();
  comic2::poll_bootstrap_input(state);
  const auto result = dispatcher.run_tick(state);

  check(result.stage == comic2::DispatchStage::GroundedPhysics,
        "dispatcher should run the grounded physics stage for the player");
  check(!state.player.facing_right,
        "first left tick while facing right should turn in place");
  check(state.player.x == 64,
        "turn-in-place tick should not displace player x");
  check(state.player.x_vel < 0,
        "left input should set a negative horizontal velocity");

  state.player.is_physics_active = true;
  dispatcher.run_tick(state);
  check(state.player.x < 64,
        "second left input tick should move the player left");
}

void test_render_loop_renders_multiple_frames() {
  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "0", 1);
  set_test_env("COMIC2_INPUT_LEFT", "0", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "0", 1);
  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);

  auto state = comic2::make_default_runtime_state();
  auto dispatcher = comic2::make_default_game_dispatcher();
  RecordingPresenter presenter;

  const auto summary = comic2::run_render_loop(state, dispatcher, presenter, 3,
                                               std::chrono::milliseconds(0));

  check(summary.frames_rendered == 3,
        "render loop should render the requested frame count");
  check(summary.ticks_processed == 3,
        "render loop should process one dispatcher tick per frame");
  check(presenter.present_calls == 3,
        "render loop should invoke the presenter for each frame");
}

void test_render_loop_updates_state_while_presenting_frames() {
  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "0", 1);
  set_test_env("COMIC2_INPUT_LEFT", "0", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "1", 1);
  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);

  auto state = comic2::make_default_runtime_state();
  state.player.is_airborne = false;
  state.player.is_physics_active = true;
  const std::int16_t initial_x = state.player.x;

  auto dispatcher = comic2::make_default_game_dispatcher();
  RecordingPresenter presenter;

  const auto summary = comic2::run_render_loop(state, dispatcher, presenter, 4,
                                               std::chrono::milliseconds(0));

  check(summary.frames_rendered == 4,
        "render loop should render continuously until frame budget is reached");
  check(summary.ticks_processed == 4,
        "render loop should process one game tick per presented frame");
  check(presenter.present_calls == 4,
        "render loop should present each frame while running continuously");
  check(state.player.x > initial_x,
        "runtime state should update while frames are being presented");
}

void test_render_bootstrap_frame_uses_room_tile_data() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 300;
  state.player.y = 180;
  state.room_grid.tile_w = 1;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data = {0x0A};

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(), "render should present a frame");
  const auto &frame_a = presenter.last_frame();
  const auto color_a = read_color_index(frame_a, 8, 8);

  state.room_grid.tile_data = {0x02};
  comic2::render_bootstrap_frame(presenter, state);
  const auto &frame_b = presenter.last_frame();
  const auto color_b = read_color_index(frame_b, 8, 8);

  check(color_a != color_b,
        "rendered tile color should change when room tile data changes");

  const auto top_left_edge = read_color_index(frame_b, 0, 0);
  const auto center_fill = read_color_index(frame_b, 8, 8);
  const auto bottom_right_edge = read_color_index(frame_b, 15, 15);

  check(top_left_edge == 0x04,
        "tile border should use the accent color derived from tile data");
  check(center_fill == 0x02,
        "tile interior should use the base color derived from tile data");
  check(bottom_right_edge == 0x04,
        "tile border should remain accented at the far edge");
}

void test_render_bootstrap_frame_uses_level_tileset_bytes_when_available() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 300;
  state.player.y = 180;
  state.room_grid.tile_w = 1;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data = {0x00};

  comic2::Ega4PlaneImage tile;
  tile.width_bytes = 2;
  tile.height_rows = 16;
  tile.row_span_bytes = 32;
  for (std::size_t plane = 0; plane < tile.planes.size(); ++plane) {
    tile.planes[plane].assign(32, 0x00);
  }
  for (std::size_t row = 0; row < 16; ++row) {
    tile.planes[0][row * 2] = 0xFF;
    tile.planes[0][row * 2 + 1] = 0xFF;
  }
  state.level_tileset = {tile};

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  const auto &frame = presenter.last_frame();
  const auto color = read_color_index(frame, 8, 8);

  check(color == 0x01,
        "bootstrap should render the level tileset tile bytes instead of the "
        "diagnostic per-tile color fallback");
}

void set_bezel_pixel(comic2::Ega4PlaneImage &image, std::size_t x,
                     std::size_t y, std::uint8_t color_index) {
  const auto x_byte = x / 8U;
  const auto bit = static_cast<std::uint8_t>(7U - (x % 8U));
  const auto mask = static_cast<std::uint8_t>(1U << bit);
  const auto row_offset = y * image.width_bytes;

  for (std::size_t plane = 0; plane < image.planes.size(); ++plane) {
    auto &plane_data = image.planes[plane];
    auto value = plane_data[row_offset + x_byte];
    if ((color_index >> plane) & 0x1U) {
      value |= mask;
    } else {
      value &= static_cast<std::uint8_t>(~mask);
    }
    plane_data[row_offset + x_byte] = value;
  }
}

void test_render_bootstrap_frame_uses_bezel_canvas_when_available() {
  auto state = comic2::make_default_runtime_state();
  state.bezel_frame = comic2::Ega4PlaneImage{};
  auto &bezel = *state.bezel_frame;
  bezel.width_bytes = 40U;
  bezel.height_rows = 200U;
  bezel.row_span_bytes = 0x1F40U;
  for (auto &plane : bezel.planes) {
    plane.assign(8000U, 0x00U);
  }
  set_bezel_pixel(bezel, 10U, 20U, 0x05U);

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(),
        "bezel-backed renders should still present a frame");
  const auto &frame = presenter.last_frame();
  const auto color = read_color_index(frame, 10U, 20U);

  check(color == 0x05U,
        "render should start from the decoded bezel canvas when available");
}

void test_render_bootstrap_frame_falls_back_without_bezel_canvas() {
  auto state = comic2::make_default_runtime_state();
  state.bezel_frame.reset();
  state.room_grid.tile_w = 0;
  state.room_grid.tile_h = 0;

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(), "fallback render should still present a frame");
  const auto &frame = presenter.last_frame();
  const auto color = read_color_index(frame, 0U, 0U);

  check(color == 0x0FU,
        "render should keep the procedural fallback background when bezel data "
        "is unavailable");
}

void test_render_bootstrap_frame_renders_scrolled_right_edge_tiles() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 300;
  state.player.y = 180;
  state.room_grid.tile_w = 30;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data.assign(30, 0x00);
  state.camera_x = 16;

  // Tile index 20 should appear at the right edge when camera_x is 16.
  state.room_grid.tile_data[20] = 0x0A;

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(), "render should present a scrolled frame");
  const auto &frame = presenter.last_frame();
  const auto right_edge_center = read_color_index(frame, 312, 8);

  check(right_edge_center == 0x0A, "camera-aligned tile iteration should "
                                   "render the right-edge tile when scrolled");
}

void test_render_bootstrap_frame_renders_active_runtime_entities() {
  auto state_without_entities = comic2::make_default_runtime_state();
  state_without_entities.player.x = 128;
  state_without_entities.player.y = 128;
  state_without_entities.room_grid.tile_w = 0;
  state_without_entities.room_grid.tile_h = 0;
  state_without_entities.runtime_slots.clear();

  auto state_with_entities = state_without_entities;
  state_with_entities.runtime_slots.resize(1);
  state_with_entities.runtime_slots[0].mapped_object_ptr = 1;
  state_with_entities.runtime_slots[0].behavior_state = 0x0004;
  state_with_entities.runtime_slots[0].x = 8;
  state_with_entities.runtime_slots[0].y = 8;

  comic2::MemoryFramePresenter without_entities;
  comic2::render_bootstrap_frame(without_entities, state_without_entities);

  comic2::MemoryFramePresenter with_entities;
  comic2::render_bootstrap_frame(with_entities, state_with_entities);

  const auto &frame_without = without_entities.last_frame();
  const auto &frame_with = with_entities.last_frame();
  const auto color_without = read_color_index(frame_without, 8, 8);
  const auto color_with = read_color_index(frame_with, 8, 8);

  check(color_with != color_without,
        "active runtime entities should change the rendered frame at their "
        "sprite position");
}

void test_render_bootstrap_frame_distinguishes_pickups_from_enemies() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 64;
  state.player.y = 64;
  state.room_grid.tile_w = 0;
  state.room_grid.tile_h = 0;

  auto background_state = state;
  background_state.runtime_slots.clear();

  auto enemy_state = state;
  enemy_state.runtime_slots.clear();
  enemy_state.runtime_slots.resize(1);
  enemy_state.runtime_slots[0].mapped_object_ptr = 1;
  enemy_state.runtime_slots[0].behavior_state = 0x0001;
  enemy_state.runtime_slots[0].x = 0;
  enemy_state.runtime_slots[0].y = 0;

  auto gem_state = state;
  gem_state.runtime_slots.clear();
  gem_state.runtime_slots.resize(1);
  gem_state.runtime_slots[0].mapped_object_ptr = 1;
  gem_state.runtime_slots[0].behavior_state = 0x0004;
  gem_state.runtime_slots[0].x = 0;
  gem_state.runtime_slots[0].y = 0;

  auto powerup_state = state;
  powerup_state.runtime_slots.clear();
  powerup_state.runtime_slots.resize(1);
  powerup_state.runtime_slots[0].mapped_object_ptr = 1;
  powerup_state.runtime_slots[0].behavior_state = 0x0005;
  powerup_state.runtime_slots[0].x = 0;
  powerup_state.runtime_slots[0].y = 0;

  comic2::MemoryFramePresenter background_presenter;
  comic2::render_bootstrap_frame(background_presenter, background_state);

  comic2::MemoryFramePresenter enemy_presenter;
  comic2::render_bootstrap_frame(enemy_presenter, enemy_state);

  comic2::MemoryFramePresenter gem_presenter;
  comic2::render_bootstrap_frame(gem_presenter, gem_state);

  comic2::MemoryFramePresenter powerup_presenter;
  comic2::render_bootstrap_frame(powerup_presenter, powerup_state);

  const auto background_color =
      read_color_index(background_presenter.last_frame(), 8, 4);
  const auto enemy_sample =
      read_color_index(enemy_presenter.last_frame(), 8, 4);
  const auto gem_sample = read_color_index(gem_presenter.last_frame(), 8, 4);
  const auto powerup_sample =
      read_color_index(powerup_presenter.last_frame(), 7, 4);

  check(enemy_sample != background_color,
        "enemy placeholder sprites should change a sample pixel in the sprite");
  check(gem_sample != background_color,
        "gem pickups should render a visible compact sprite");
  check(powerup_sample != gem_sample,
        "powerups should render with a distinct pickup pattern from gems");
}

void test_render_bootstrap_frame_renders_active_projectiles() {
  auto state_without_projectiles = comic2::make_default_runtime_state();
  state_without_projectiles.player.x = 64;
  state_without_projectiles.player.y = 64;
  state_without_projectiles.room_grid.tile_w = 0;
  state_without_projectiles.room_grid.tile_h = 0;

  auto state_with_active_projectile = state_without_projectiles;
  state_with_active_projectile.projectiles.push_back(
      comic2::ProjectileState{.x = 8, .y = 8, .active = true});

  auto state_with_inactive_projectile = state_without_projectiles;
  state_with_inactive_projectile.projectiles.push_back(
      comic2::ProjectileState{.x = 8, .y = 8, .active = false});

  comic2::MemoryFramePresenter without_projectiles;
  comic2::render_bootstrap_frame(without_projectiles,
                                 state_without_projectiles);

  comic2::MemoryFramePresenter with_active_projectile;
  comic2::render_bootstrap_frame(with_active_projectile,
                                 state_with_active_projectile);

  comic2::MemoryFramePresenter with_inactive_projectile;
  comic2::render_bootstrap_frame(with_inactive_projectile,
                                 state_with_inactive_projectile);

  const auto &frame_without = without_projectiles.last_frame();
  const auto &frame_with_active = with_active_projectile.last_frame();
  const auto &frame_with_inactive = with_inactive_projectile.last_frame();

  // Probe the opaque core of the 8x8 fireball sprite at offset (3, 3) ->
  // (11, 11) (the sprite's (0, 0) corner is transparent padding).
  const auto color_without = read_color_index(frame_without, 11, 11);
  const auto color_with_active = read_color_index(frame_with_active, 11, 11);
  const auto color_with_inactive =
      read_color_index(frame_with_inactive, 11, 11);

  check(color_with_active != color_without,
        "active projectiles should change the rendered frame at their sprite "
        "position");
  check(color_with_inactive == color_without,
        "inactive projectiles should not alter the rendered frame");
}

void test_render_bootstrap_frame_hides_player_on_invuln_blink_frames() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 0;
  state.player.y = 0;
  state.player.invuln_ticks = 0;

  comic2::MemoryFramePresenter visible_presenter;
  comic2::render_bootstrap_frame(visible_presenter, state);
  // Probe a pixel inside Comic's sprite body (the sprite's very corner is
  // transparent padding).
  const auto visible_color =
      read_color_index(visible_presenter.last_frame(), 8, 8);

  state.player.invuln_ticks = 3;
  comic2::MemoryFramePresenter hidden_presenter;
  comic2::render_bootstrap_frame(hidden_presenter, state);
  const auto hidden_color =
      read_color_index(hidden_presenter.last_frame(), 8, 8);

  check(
      visible_color != hidden_color,
      "render should skip the player marker on hidden invulnerability frames");
}

void test_render_bootstrap_frame_renders_timed_overlay() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 12;
  state.player.y = 12;
  state.player.overlay_active = true;
  state.player.overlay_ticks = 6;
  state.player.overlay_sprite_frame = 2;
  state.player.frame_counter = 1U; // odd tick: visible (1000:2967)

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  const auto overlay_color =
      read_color_index(presenter.last_frame(), 12 + 4, 12 + 4);
  check(overlay_color != 0x00,
        "timed overlay should render a visible sprite over the player");
}

void test_render_bootstrap_frame_renders_room_event_anchor_sprite() {
  auto state_without_anchor = comic2::make_default_runtime_state();
  state_without_anchor.player.x = 200;
  state_without_anchor.player.y = 150;

  auto state_with_anchor = state_without_anchor;
  state_with_anchor.room_event_anchor.active = true;
  state_with_anchor.room_event_anchor.x = 16;
  state_with_anchor.room_event_anchor.y = 16;

  comic2::MemoryFramePresenter without_anchor;
  comic2::render_bootstrap_frame(without_anchor, state_without_anchor);

  comic2::MemoryFramePresenter with_anchor;
  comic2::render_bootstrap_frame(with_anchor, state_with_anchor);

  const auto color_without =
      read_color_index(without_anchor.last_frame(), 16, 16);
  const auto color_with = read_color_index(with_anchor.last_frame(), 16, 16);

  check(color_with != color_without,
        "room-event anchors should render a visible placeholder sprite");
}

void test_render_bootstrap_frame_asset_backed_hash_regression() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 16;
  state.player.y = 16;
  state.player.hp = 1;

  state.room_grid.tile_w = 2;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data = {0x00, 0x01};

  comic2::FrpakCatalogFile file;
  file.pak_id = 1;
  file.file_size = 1;
  file.blob_offset = 0;
  file.records.push_back(comic2::FrpakCatalogRecord{
      .pak_id = 1,
      .record_id = 0,
      .data_offset = 0,
      .data_size = 1,
      .row_span_bytes = 0x1F40,
  });
  state.frpak_catalog.files.push_back(file);
  state.frpak_decode_cache.push_back(comic2::FrpakDecodedRecordCacheEntry{
      .pak_id = 1,
      .record_id = 0,
      .image = make_asset_fixture_image(),
  });

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(),
        "asset-backed bootstrap render should present a frame");
  const auto hash =
      comic2::validation::hash_surface_planes(presenter.last_frame());
  // Golden hash updated after the player sprite fix: Idle now renders the
  // authentic SEG_STACK:0x4a6c Idle sprite from kSegStackComicPlayerSprites
  // instead of Walk frame 1.
  constexpr std::uint64_t kExpectedHash = 0x44456b44f7fa922aULL;
  check(hash == kExpectedHash,
        "asset-backed bootstrap frame hash regression mismatch");
}

void test_render_bootstrap_frame_falls_back_when_asset_decode_fails() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 300;
  state.player.y = 180;
  state.room_grid.tile_w = 1;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data = {0x02};

  comic2::FrpakCatalogFile file;
  file.pak_id = 1;
  file.file_size = 128;
  file.blob_offset = 5000;
  file.records.push_back(comic2::FrpakCatalogRecord{
      .pak_id = 1,
      .record_id = 0,
      .data_offset = 0,
      .data_size = 128,
      .row_span_bytes = 0x1F40,
  });
  state.frpak_catalog.files.push_back(file);

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(), "fallback render should still present a frame");
  const auto &frame = presenter.last_frame();
  check(read_color_index(frame, 8, 8) == 0x02,
        "render should fall back to procedural tile rendering when asset "
        "decode fails");
}

void test_bootstrap_loader_reads_reference_room_data() {
  const std::optional<std::filesystem::path> reference_root =
      find_reference_assets_root();
  if (!reference_root.has_value()) {
    if (require_original_assets()) {
      throw std::runtime_error(
          "COMIC2_REQUIRE_ORIGINAL_ASSETS is set, but reference/original "
          "assets containing FRDATA.* were not found");
    }
    std::cerr << "Skipping FRDATA bootstrap load test: reference/original "
                 "assets are not present.\n";
    return;
  }

  auto state = comic2::make_default_runtime_state();

  const auto summary =
      comic2::load_initial_bootstrap_resources(state, reference_root.value());

  check(summary.room_grid_loaded, "bootstrap loader should load the reference "
                                  "room grid from FRDATA assets");
  check(state.room_grid.tile_w > 0 && state.room_grid.tile_h > 0,
        "bootstrap loader should populate the room grid dimensions");
}

void test_scene_bootstrap_discovers_reference_assets_from_repo_root() {
  const std::optional<std::filesystem::path> reference_root =
      find_reference_assets_root();
  if (!reference_root.has_value()) {
    if (require_original_assets()) {
      throw std::runtime_error(
          "COMIC2_REQUIRE_ORIGINAL_ASSETS is set, but reference/original "
          "assets containing FRDATA.* were not found");
    }
    std::cerr << "Skipping scene bootstrap discovery test: reference/original "
                 "assets are not present.\n";
    return;
  }

  const std::filesystem::path repo_root =
      reference_root->parent_path().parent_path();
  auto state = comic2::make_default_runtime_state();
  state.player.x = 10000;
  state.player.y = 10000;

  const auto summary = comic2::initialize_runtime_scene(state, repo_root);

  check(summary.room_grid_loaded,
        "scene bootstrap should load room data from discovered asset roots");
  check(!summary.using_placeholder,
        "scene bootstrap should not use placeholder mode when assets exist");
  check(!summary.assets_root_used.empty(),
        "scene bootstrap should report the selected assets root");
  check(state.assets_root == summary.assets_root_used,
        "scene bootstrap should persist selected assets root into runtime "
        "state");
  check(state.room_grid.tile_w > 0 && state.room_grid.tile_h > 0,
        "scene bootstrap should populate room grid dimensions");
  const std::int32_t max_x = std::max<std::int32_t>(
      0, static_cast<std::int32_t>(state.room_grid.tile_w) * 16 - 16);
  const std::int32_t max_y = std::max<std::int32_t>(
      0, static_cast<std::int32_t>(state.room_grid.tile_h) * 16 - 32);
  check(state.player.x >= 0 && state.player.x <= max_x,
        "scene bootstrap should clamp player x into room bounds");
  check(state.player.y >= 0 && state.player.y <= max_y,
        "scene bootstrap should clamp player y into room bounds");
}

void test_scene_bootstrap_does_not_commit_failed_candidate_state() {
  const auto scratch_root =
      std::filesystem::temp_directory_path() / "comic2_scene_bootstrap_scratch";
  std::filesystem::remove_all(scratch_root);
  std::filesystem::create_directories(scratch_root);

  const std::vector<std::uint8_t> failing_sprite_bytes = {0xDE, 0xAD, 0xBE,
                                                          0xEF};
  {
    std::ofstream output(scratch_root / "FRPAK.001", std::ios::binary);
    output.write(reinterpret_cast<const char *>(failing_sprite_bytes.data()),
                 static_cast<std::streamsize>(failing_sprite_bytes.size()));
  }

  auto state = comic2::make_default_runtime_state();
  const auto summary = comic2::initialize_runtime_scene(state, scratch_root);

  check(!summary.room_grid_loaded,
        "scene bootstrap should remain in placeholder mode when no candidate "
        "succeeds");
  check(summary.using_placeholder,
        "scene bootstrap should explicitly mark placeholder fallback mode");
  check(
      state.sprite_resource_bytes.empty(),
      "failed candidate sprite bytes should not be committed to runtime state");
  check(state.level_metadata_bytes.empty(),
        "failed candidate metadata bytes should not be committed to runtime "
        "state");
  check(state.room_resource_bytes.empty(),
        "failed candidate room bytes should not be committed to runtime state");

  std::filesystem::remove_all(scratch_root);
}

void test_scene_bootstrap_falls_back_with_missing_assets() {
  const auto empty_root =
      std::filesystem::temp_directory_path() / "comic2_scene_bootstrap_empty";
  std::filesystem::remove_all(empty_root);
  std::filesystem::create_directories(empty_root);

  auto state = comic2::make_default_runtime_state();
  const auto summary = comic2::initialize_runtime_scene(state, empty_root);

  check(!summary.room_grid_loaded,
        "scene bootstrap should not report room load success without assets");
  check(summary.using_placeholder,
        "scene bootstrap should explicitly mark placeholder fallback mode");
  check(state.player.is_physics_active,
        "scene bootstrap fallback should keep physics stage active");

  std::filesystem::remove_all(empty_root);
}

void test_render_bootstrap_frame_renders_level_sprite_with_tileset_and_bezel() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 16;
  state.player.y = 24;
  state.player.facing_right = true;
  state.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle);

  // Set up bezel canvas (all 0x00) so playfield offset (8, 8) is active.
  state.bezel_frame = comic2::Ega4PlaneImage{};
  auto &bezel = *state.bezel_frame;
  bezel.width_bytes = 40U;
  bezel.height_rows = 200U;
  bezel.row_span_bytes = 0x1F40U;
  for (auto &plane : bezel.planes) {
    plane.assign(8000U, 0x00U);
  }

  // Set up level tileset (1 all-black tile) and 1x1 room grid so
  // used_level_tileset_background is true and used_asset_background is false.
  state.room_grid.tile_w = 1;
  state.room_grid.tile_h = 1;
  state.room_grid.row_pointers = {0};
  state.room_grid.tile_data = {0};
  comic2::Ega4PlaneImage tile{};
  tile.width_bytes = 2U;
  tile.height_rows = 16U;
  tile.row_span_bytes = 32U;
  for (auto &plane : tile.planes) {
    plane.assign(32U, 0x00U);
  }
  state.level_tileset = {tile};

  // The player renders the EXE-embedded Comic frames (three facing right,
  // three facing left); level_sprites entries are monster/prop graphics and
  // are no longer used for the player, so none are populated here.
  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(), "frame must be presented");
  const auto &frame = presenter.last_frame();
  // Probe a pixel inside Comic's sprite body: the sprite's top-left corner is
  // transparent padding, so read 8px right / 16px down of the player origin.
  const auto sprite_pixel = read_color_index(
      frame, static_cast<std::size_t>(state.player.x + comic2::kPlayfieldX + 8),
      static_cast<std::size_t>(state.player.y + comic2::kPlayfieldY + 16));
  check(sprite_pixel != 0x00U,
        "player sprite should render with bezel viewport offset even "
        "when level_tileset background is active");
  const auto unoffset_pixel =
      read_color_index(frame, static_cast<std::size_t>(state.player.x + 8),
                       static_cast<std::size_t>(state.player.y + 16));
  check(unoffset_pixel == 0x00U,
        "player sprite should not render at unoffset coordinates when "
        "bezel is active");
}

void test_render_bootstrap_frame_ignores_level_sprites_for_player() {
  auto state = comic2::make_default_runtime_state();
  state.player.x = 16;
  state.player.y = 24;
  state.player.is_airborne = false;
  state.player.facing_right = true;
  state.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle);

  state.level_sprites.resize(16);
  for (auto &rec : state.level_sprites) {
    rec.width_pixels = 328U; // Larger than 320px frame width
    rec.height_rows = 208U;  // Larger than 200px frame height
    const auto mask_bytes = rec.mask_byte_count();
    rec.mask_bytes.assign(mask_bytes, 0xFFU);
    for (auto &plane : rec.planes) {
      plane.assign(mask_bytes, 0xFFU);
    }
  }

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_frame(),
        "oversized level sprite record should fall back without throwing or "
        "blitting out of bounds");
  const auto &frame = presenter.last_frame();
  // The player must render the embedded Comic sprite, not the oversized
  // level_sprites entry: probe a painted body pixel (8px right, 16px down of
  // the sprite origin; the sprite's top-left is transparent padding).
  const auto body_pixel =
      read_color_index(frame, static_cast<std::size_t>(state.player.x + 8),
                       static_cast<std::size_t>(state.player.y + 16));
  check(body_pixel != 0x00U,
        "player should render the embedded Comic sprite regardless of "
        "level_sprites contents");
}

void test_render_bootstrap_frame_forwards_dynamic_palette_to_presenter() {
  auto state = comic2::make_default_runtime_state();
  state.is_dark_room = true;
  state.player.lantern_equipped = false;

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);

  check(presenter.has_palette(),
        "render_bootstrap_frame should forward loaded palette to presenter");
  check(presenter.last_palette() == comic2::make_black_palette_mask(),
        "unlit dark room should forward black palette mask to presenter");

  state.player.lantern_equipped = true;
  comic2::render_bootstrap_frame(presenter, state);
  auto expected_palette = comic2::make_default_ega_palette();
  comic2::apply_level_palette_script(expected_palette, state.current_level,
                                     state.palette.cycle_ticks);
  check(presenter.last_palette() == expected_palette,
        "equipping lantern should forward standard EGA palette to presenter");
}

void test_render_loop_drives_live_frontend_lifecycle() {
  set_test_env("COMIC2_FORCE_ENV_INPUT", "1", 1);
  set_test_env("COMIC2_INPUT_QUIT", "0", 1);
  set_test_env("COMIC2_INPUT_LEFT", "0", 1);
  set_test_env("COMIC2_INPUT_RIGHT", "0", 1);
  set_test_env("COMIC2_INPUT_DOWN", "0", 1);
  set_test_env("COMIC2_INPUT_JUMP", "1", 1);
  set_test_env("COMIC2_INPUT_FIRE", "0", 1);

  auto state = comic2::make_default_runtime_state();
  state.ui.lifecycle_enabled = true;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;

  auto dispatcher = comic2::make_default_game_dispatcher();
  comic2::MemoryFramePresenter presenter;

  // Frame 1: Title -> Intro
  // Frame 2: Intro -> advances cinematic_frame (jump=1 + play_intro_cinematic)
  // Frame 3: Intro -> Menu
  // Frame 4: Menu -> Gameplay
  // Frame 5: Gameplay tick
  const auto summary = comic2::run_render_loop(state, dispatcher, presenter, 5,
                                               std::chrono::milliseconds(0));

  check(summary.frames_rendered == 5,
        "lifecycle-enabled render loop should render all 5 frames");
  check(state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
        "lifecycle-enabled render loop should advance Title -> Intro -> Menu "
        "-> Gameplay");
  check(presenter.has_frame(),
        "lifecycle-enabled render loop should present frames");

  set_test_env("COMIC2_INPUT_JUMP", "0", 1);
}

void test_render_bootstrap_frame_renders_fireball_in_scrolled_open_air_room() {
  auto state = comic2::make_default_runtime_state();
  state.bezel_frame = comic2::Ega4PlaneImage{};
  state.bezel_frame->width_bytes = 40U;
  state.bezel_frame->height_rows = 200U;
  state.bezel_frame->row_span_bytes = 0x1F40U;
  for (auto &plane : state.bezel_frame->planes) {
    plane.assign(8000U, 0x00U);
  }

  // Wide 64x16 room filled with non-zero open air (0x50), solid floor at
  // row 7 (y=112), and a solid wall column at col 40 (x=640..655).
  state.room_grid.tile_w = 64U;
  state.room_grid.tile_h = 16U;
  state.room_grid.tile_data.assign(64U * 16U, 0x50U);
  state.room_grid.row_pointers.resize(16U);
  for (std::size_t row = 0; row < 16U; ++row) {
    state.room_grid.row_pointers[row] = static_cast<std::uint16_t>(row * 64U);
    state.room_grid.tile_data[row * 64U + 40U] = 0x01U;
  }
  for (std::size_t col = 0; col < 64U; ++col) {
    state.room_grid.tile_data[7U * 64U + col] = 0x01U;
  }
  state.tile_ceiling_threshold = 28U;
  state.tile_hazard_bounds[0] = 42U;
  state.tile_water_threshold = -1;
  state.has_loaded_tile_thresholds = true;

  comic2::Ega4PlaneImage empty_tile{};
  empty_tile.width_bytes = 2U;
  empty_tile.height_rows = 16U;
  empty_tile.row_span_bytes = 32U;
  for (auto &plane : empty_tile.planes) {
    plane.assign(32U, 0x00U);
  }
  state.level_tileset.assign(0x51U, empty_tile);

  state.player.x = 568;
  state.player.y = 80;
  state.player.facing_right = true;
  state.player.firepower = 1U;
  state.player.is_airborne = false;
  state.player.is_physics_active = true;
  state.camera_x = 464;
  state.camera_y = 0;
  state.input.fire_pressed = true;

  auto dispatcher = comic2::make_default_game_dispatcher();
  dispatcher.run_tick(state);

  check(state.projectiles.size() == 1U && state.projectiles[0].active,
        "fireball must stay active in open-air scrolled room (x > 319)");
  check(state.projectiles[0].x == 588 && state.projectiles[0].y == 88 &&
            state.projectiles[0].y_vel == 0,
        "fireball must spawn at (568+4+16, 80+8) and fly horizontally");

  comic2::MemoryFramePresenter presenter;
  comic2::render_bootstrap_frame(presenter, state);
  const auto &frame = presenter.last_frame();
  const auto &fireball_sprites = comic2::get_embedded_fireball_sprites();
  check(!fireball_sprites.empty(), "embedded fireball sprites must be decoded");
  const auto &fb = fireball_sprites[0];

  const std::int32_t sx0 =
      state.projectiles[0].x - state.camera_x + comic2::kPlayfieldX;
  const std::int32_t sy0 =
      state.projectiles[0].y - state.camera_y + comic2::kPlayfieldY;
  for (std::size_t py = 0; py < fb.height_rows; ++py) {
    for (std::size_t px = 0; px < fb.width_pixels; ++px) {
      const std::size_t byte_idx = py * ((fb.width_pixels + 7U) / 8U) + px / 8U;
      const std::uint8_t bit = static_cast<std::uint8_t>(7U - (px % 8U));
      const bool keep_bg = ((fb.mask_bytes[byte_idx] >> bit) & 0x1U) != 0U;
      if (!keep_bg) {
        std::uint8_t expected = 0U;
        for (std::size_t plane = 0; plane < 4U; ++plane) {
          if (((fb.planes[plane][byte_idx] >> bit) & 0x1U) != 0U) {
            expected |= static_cast<std::uint8_t>(1U << plane);
          }
        }
        const std::uint8_t actual =
            read_color_index(frame, static_cast<std::size_t>(sx0 + px),
                             static_cast<std::size_t>(sy0 + py));
        check(actual == expected,
              "fireball opaque pixel must match embedded 8x8 fireball sprite");
      }
    }
  }

  // Advance until the fireball hits the solid wall at x=640 (tile <= 28).
  state.input.fire_pressed = false;
  for (int tick = 0; tick < 5 && state.projectiles[0].active; ++tick) {
    dispatcher.run_tick(state);
  }
  check(!state.projectiles[0].active,
        "fireball must deactivate upon hitting solid wall tile (<= 28)");
}

void test_render_bootstrap_frame_player_sprite_not_occluded_by_world_tiles() {
  auto make_state_with_white_tiles_and_bezel = []() {
    auto state = comic2::make_default_runtime_state();
    state.bezel_frame = comic2::Ega4PlaneImage{};
    auto &bezel = *state.bezel_frame;
    bezel.width_bytes = 40U;
    bezel.height_rows = 200U;
    bezel.row_span_bytes = 0x1F40U;
    for (auto &plane : bezel.planes) {
      plane.assign(8000U, 0x00U);
    }
    // Paint bezel frame border with sentinel color 0x05.
    for (std::size_t y = 0; y < 200U; ++y) {
      for (std::size_t x = 0; x < 320U; ++x) {
        set_bezel_pixel(bezel, x, y, 0x05U);
      }
    }

    // Room grid filled with solid bright 0x0F (white) 16x16 tiles.
    state.room_grid.tile_w = 16;
    state.room_grid.tile_h = 12;
    state.room_grid.row_pointers.resize(state.room_grid.tile_h);
    state.room_grid.tile_data.assign(
        static_cast<std::size_t>(state.room_grid.tile_w) *
            state.room_grid.tile_h,
        0U);
    for (std::size_t row = 0; row < state.room_grid.tile_h; ++row) {
      state.room_grid.row_pointers[row] =
          static_cast<std::uint16_t>(row * state.room_grid.tile_w);
    }

    comic2::Ega4PlaneImage white_tile{};
    white_tile.width_bytes = 2U;
    white_tile.height_rows = 16U;
    white_tile.row_span_bytes = 32U;
    for (auto &plane : white_tile.planes) {
      plane.assign(32U, 0xFFU);
    }
    state.level_tileset = {white_tile};
    return state;
  };

  const auto &comic_sprites = comic2::get_embedded_comic_player_sprites();
  check(comic_sprites.size() >= 34U,
        "embedded Comic player sprites must be available");

  // Verify both byte-aligned (x=16) and shifted (x=20) positions, Idle /
  // WalkCycle / Jump poses, and both facing right and facing left, over bright
  // 0x0F world tiles.
  for (const std::int16_t player_x : {std::int16_t{16}, std::int16_t{20}}) {
    for (const bool facing_right : {true, false}) {
      for (const comic2::PlayerAnimationState pose : {
               comic2::PlayerAnimationState::Idle,
               comic2::PlayerAnimationState::WalkCycle,
               comic2::PlayerAnimationState::Jump,
           }) {
        auto state = make_state_with_white_tiles_and_bezel();
        state.player.x = player_x;
        state.player.y = 24;
        state.player.facing_right = facing_right;
        state.player.animation_state = static_cast<std::uint8_t>(pose);
        state.player.animation_frame = 1;

        comic2::MemoryFramePresenter presenter;
        comic2::render_bootstrap_frame(presenter, state);
        check(presenter.has_frame(), "player render must present a frame");

        const auto &frame = presenter.last_frame();
        const std::size_t sprite_index =
            comic2::select_player_sprite_frame(state);
        const auto &rec = comic_sprites[sprite_index];
        const std::size_t wb =
            (static_cast<std::size_t>(rec.width_pixels) + 7U) / 8U;

        for (std::size_t sy = 0; sy < rec.height_rows; ++sy) {
          for (std::size_t sx = 0; sx < rec.width_pixels; ++sx) {
            const std::size_t byte_idx = sy * wb + sx / 8U;
            const std::uint8_t bit = static_cast<std::uint8_t>(7U - (sx % 8U));
            const bool keep_bg =
                ((rec.mask_bytes[byte_idx] >> bit) & 0x1U) != 0U;

            std::uint8_t expected_sprite_color = 0U;
            for (std::size_t plane = 0; plane < 4U; ++plane) {
              if (((rec.planes[plane][byte_idx] >> bit) & 0x1U) != 0U) {
                expected_sprite_color |= static_cast<std::uint8_t>(1U << plane);
              }
            }

            const std::size_t fx =
                static_cast<std::size_t>(state.player.x + comic2::kPlayfieldX +
                                         static_cast<std::int32_t>(sx));
            const std::size_t fy =
                static_cast<std::size_t>(state.player.y + comic2::kPlayfieldY +
                                         static_cast<std::int32_t>(sy));
            const std::uint8_t actual = read_color_index(frame, fx, fy);

            if (!keep_bg) {
              check(actual == expected_sprite_color,
                    "opaque player sprite pixel must not be occluded by white "
                    "world tiles");
            } else {
              check(actual == 0x0FU,
                    "transparent player sprite pixel must preserve world tile");
            }
          }
        }
      }
    }
  }

  // Verify left-facing 24x32 Wand pose renders shifted -8 px left
  // (1000:28cf..28dc).
  {
    auto state = make_state_with_white_tiles_and_bezel();
    state.player.x = 32;
    state.player.y = 24;
    state.player.facing_right = false;
    state.player.action_dir = 2U;
    state.player.animation_state =
        static_cast<std::uint8_t>(comic2::PlayerAnimationState::Wand);
    state.player.animation_frame = 1;

    comic2::MemoryFramePresenter presenter;
    comic2::render_bootstrap_frame(presenter, state);
    check(presenter.has_frame(), "left wand render must present a frame");

    const auto &frame = presenter.last_frame();
    const std::size_t sprite_index = comic2::select_player_sprite_frame(state);
    const auto &rec = comic_sprites[sprite_index];
    check(rec.width_pixels == 24U && rec.height_rows == 32U,
          "left wand sprite must be 24x32");
    const std::size_t wb =
        (static_cast<std::size_t>(rec.width_pixels) + 7U) / 8U;

    for (std::size_t sy = 0; sy < rec.height_rows; ++sy) {
      for (std::size_t sx = 0; sx < rec.width_pixels; ++sx) {
        const std::size_t byte_idx = sy * wb + sx / 8U;
        const std::uint8_t bit = static_cast<std::uint8_t>(7U - (sx % 8U));
        const bool keep_bg = ((rec.mask_bytes[byte_idx] >> bit) & 0x1U) != 0U;

        std::uint8_t expected_sprite_color = 0U;
        for (std::size_t plane = 0; plane < 4U; ++plane) {
          if (((rec.planes[plane][byte_idx] >> bit) & 0x1U) != 0U) {
            expected_sprite_color |= static_cast<std::uint8_t>(1U << plane);
          }
        }

        const std::size_t fx =
            static_cast<std::size_t>(state.player.x - 8 + comic2::kPlayfieldX +
                                     static_cast<std::int32_t>(sx));
        const std::size_t fy =
            static_cast<std::size_t>(state.player.y + comic2::kPlayfieldY +
                                     static_cast<std::int32_t>(sy));
        const std::uint8_t actual = read_color_index(frame, fx, fy);

        if (!keep_bg) {
          check(
              actual == expected_sprite_color,
              "left-facing wand sprite must render shifted -8px horizontally");
        } else {
          check(actual == 0x0FU,
                "transparent left wand pixel must preserve world tile");
        }
      }
    }
  }

  // Verify player straddling the left bezel edge clips cleanly to kPlayfieldX
  // without overwriting the bezel border (0x05).
  {
    auto state = make_state_with_white_tiles_and_bezel();
    state.player.x = 0;
    state.player.y = 24;
    state.camera_x = 4; // px = 0 - 4 + kPlayfieldX(8) = 4
    state.player.facing_right = true;
    state.player.animation_state =
        static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle);

    comic2::MemoryFramePresenter presenter;
    comic2::render_bootstrap_frame(presenter, state);
    const auto &frame = presenter.last_frame();

    for (std::size_t fy = 24U + comic2::kPlayfieldY;
         fy < 24U + comic2::kPlayfieldY + 32U; ++fy) {
      for (std::size_t fx = 4U;
           fx < static_cast<std::size_t>(comic2::kPlayfieldX); ++fx) {
        check(read_color_index(frame, fx, fy) == 0x05U,
              "bezel border left of playfield must remain untouched when "
              "player straddles edge");
      }
    }
  }
}

void test_render_bootstrap_frame_preserves_colors_during_active_transition() {
  auto make_transition_render_state = []() {
    auto state = comic2::make_default_runtime_state();
    state.bezel_frame = comic2::Ega4PlaneImage{};
    auto &bezel = *state.bezel_frame;
    bezel.width_bytes = 40U;
    bezel.height_rows = 200U;
    bezel.row_span_bytes = 0x1F40U;
    for (auto &plane : bezel.planes) {
      plane.assign(8000U, 0x00U);
    }
    for (std::size_t y = 0; y < 200U; ++y) {
      for (std::size_t x = 0; x < 320U; ++x) {
        set_bezel_pixel(bezel, x, y, 0x05U);
      }
    }

    state.room_grid.tile_w = 16;
    state.room_grid.tile_h = 12;
    state.room_grid.row_pointers.resize(state.room_grid.tile_h);
    state.room_grid.tile_data.assign(
        static_cast<std::size_t>(state.room_grid.tile_w) *
            state.room_grid.tile_h,
        0U);
    for (std::size_t row = 0; row < state.room_grid.tile_h; ++row) {
      state.room_grid.row_pointers[row] =
          static_cast<std::uint16_t>(row * state.room_grid.tile_w);
    }

    // Solid green (0x02: plane 1 set, others clear) 16x16 tile.
    comic2::Ega4PlaneImage green_tile{};
    green_tile.width_bytes = 2U;
    green_tile.height_rows = 16U;
    green_tile.row_span_bytes = 32U;
    for (std::size_t plane = 0; plane < 4U; ++plane) {
      green_tile.planes[plane].assign(32U, plane == 1U ? 0xFFU : 0x00U);
    }
    state.level_tileset = {green_tile};
    state.player.x = 32;
    state.player.y = 32;
    return state;
  };

  auto baseline_state = make_transition_render_state();
  baseline_state.transition_state.active = false;
  comic2::EgaPlanarSurface baseline_frame(320, 200);
  comic2::render_bootstrap_surface(baseline_frame, baseline_state);

  const std::array<std::pair<std::uint16_t, std::uint16_t>, 2> variants = {
      {{0U, 3U}, {1U, 5U}}};
  for (const auto &[effect_type, frame_index] : variants) {
    auto trans_state = make_transition_render_state();
    trans_state.transition_state.active = true;
    trans_state.transition_state.effect_type = effect_type;
    trans_state.transition_state.frame_index = frame_index;

    comic2::EgaPlanarSurface trans_frame(320, 200);
    comic2::render_bootstrap_surface(trans_frame, trans_state);

    for (std::size_t y = 0; y < 200U; ++y) {
      for (std::size_t x = 0; x < 320U; ++x) {
        check(read_color_index(trans_frame, x, y) ==
                  read_color_index(baseline_frame, x, y),
              "active room/level transition must preserve exact playfield "
              "and bezel colors without palette tint or wave overlays");
      }
    }
    check(trans_state.palette.entries == baseline_state.palette.entries,
          "active room/level transition must preserve authentic EGA palette");
  }
}

void test_render_bootstrap_frame_renders_locked_door_key_above_player() {
  auto read_icon_pixel = [](const comic2::Ega4PlaneImage &img, std::size_t x,
                            std::size_t y) -> std::uint8_t {
    const std::size_t byte_idx = y * img.width_bytes + (x / 8U);
    const std::uint8_t bit = static_cast<std::uint8_t>(7U - (x % 8U));
    std::uint8_t color = 0U;
    for (std::size_t p = 0; p < 4U; ++p) {
      if (((img.planes[p][byte_idx] >> bit) & 0x1U) != 0U) {
        color |= static_cast<std::uint8_t>(1U << p);
      }
    }
    return color;
  };

  auto check_key_case = [&](std::uint16_t lock_ptr, const char *label) {
    auto state = comic2::make_default_runtime_state();
    state.player.x = 40;
    state.player.y = 48;
    state.player.overlay_active = true;
    state.player.overlay_ticks = 8U;
    state.player.overlay_sprite_frame = 3U;
    state.player.overlay_required_item_ptr = lock_ptr;
    state.player.frame_counter = 1U; // odd tick: visible (1000:2967)

    auto base_state = state;
    base_state.player.overlay_active = false;
    base_state.player.overlay_ticks = 0U;
    base_state.player.overlay_required_item_ptr = 0U;

    comic2::MemoryFramePresenter base_presenter;
    comic2::render_bootstrap_frame(base_presenter, base_state);
    comic2::MemoryFramePresenter key_presenter;
    comic2::render_bootstrap_frame(key_presenter, state);

    const auto &icon = comic2::get_door_lock_overlay_image(lock_ptr);
    check(icon.width_bytes == 2U && icon.height_rows == 16U,
          "expected 16x16 door lock overlay image");

    bool saw_opaque = false;
    bool saw_transparent = false;
    for (std::size_t sy = 0; sy < 16U; ++sy) {
      for (std::size_t sx = 0; sx < 16U; ++sx) {
        const std::uint8_t expected = read_icon_pixel(icon, sx, sy);
        const std::uint8_t got =
            read_color_index(key_presenter.last_frame(), 40U + sx, 32U + sy);
        const std::uint8_t bg =
            read_color_index(base_presenter.last_frame(), 40U + sx, 32U + sy);
        if (expected != 0U) {
          saw_opaque = true;
          check(got == expected,
                (std::string(label) + " opaque pixel must match key sprite")
                    .c_str());
        } else {
          saw_transparent = true;
          check(got == bg, (std::string(label) +
                            " transparent pixel must preserve background")
                               .c_str());
        }
      }
    }
    check(saw_opaque && saw_transparent,
          "key icon test must cover both opaque and transparent pixels");

    // Must not draw the red fallback rectangle over the player.
    for (std::size_t py = 0; py < 16U; ++py) {
      for (std::size_t px = 0; px < 8U; ++px) {
        const std::uint8_t got =
            read_color_index(key_presenter.last_frame(), 40U + px, 48U + py);
        const std::uint8_t bg =
            read_color_index(base_presenter.last_frame(), 40U + px, 48U + py);
        check(got == bg, (std::string(label) +
                          " must not draw fallback marker over the player")
                             .c_str());
      }
    }
    // Even frame_counter tick hides the overlay (1000:2967 test [0x962b], 1).
    auto even_state = state;
    even_state.player.frame_counter = 2U;
    comic2::MemoryFramePresenter even_presenter;
    comic2::render_bootstrap_frame(even_presenter, even_state);
    for (std::size_t sy = 0; sy < 16U; ++sy) {
      for (std::size_t sx = 0; sx < 16U; ++sx) {
        const std::uint8_t got =
            read_color_index(even_presenter.last_frame(), 40U + sx, 32U + sy);
        const std::uint8_t bg =
            read_color_index(base_presenter.last_frame(), 40U + sx, 32U + sy);
        check(got == bg,
              (std::string(label) + " must blink off on even frame_counter")
                  .c_str());
      }
    }
  };

  check_key_case(0x0253U, "Green Base Key");
  check_key_case(0x0263U, "Blue Mines Key");
  check_key_case(0x0287U, "Prohibited Icon (DS:0x0287)");

  // Off-screen top clip (player.y == 0 -> key at y = -16) must not fall back
  // to drawing a red rectangle over the player.
  auto clipped_state = comic2::make_default_runtime_state();
  clipped_state.player.x = 40;
  clipped_state.player.y = 0;
  clipped_state.player.overlay_active = true;
  clipped_state.player.overlay_ticks = 8U;
  clipped_state.player.overlay_sprite_frame = 3U;
  clipped_state.player.overlay_required_item_ptr = 0x0253U;
  clipped_state.player.frame_counter = 1U;

  auto clipped_base = clipped_state;
  clipped_base.player.overlay_active = false;
  clipped_base.player.overlay_ticks = 0U;
  clipped_base.player.overlay_required_item_ptr = 0U;

  comic2::MemoryFramePresenter clipped_base_presenter;
  comic2::render_bootstrap_frame(clipped_base_presenter, clipped_base);
  comic2::MemoryFramePresenter clipped_key_presenter;
  comic2::render_bootstrap_frame(clipped_key_presenter, clipped_state);

  for (std::size_t py = 0; py < 16U; ++py) {
    for (std::size_t px = 0; px < 8U; ++px) {
      check(
          read_color_index(clipped_key_presenter.last_frame(), 40U + px, py) ==
              read_color_index(clipped_base_presenter.last_frame(), 40U + px,
                               py),
          "clipped above-viewport key overlay must not fall back to marker");
    }
  }
}

void test_render_bootstrap_frame_renders_water_splash_and_empty_fuel_sprites() {
  const auto &splash = comic2::get_embedded_water_splash_sprite();
  check(splash.width_pixels == 40U && splash.height_rows == 16U &&
            splash.mask_bytes.size() == 80U,
        "embedded water splash sprite must decode to 40x16 with 80 mask bytes");

  auto splash_base = comic2::make_default_runtime_state();
  splash_base.player.x = 80;
  splash_base.player.y = 64;
  splash_base.player.splash_overlay.timer = 0U;

  auto splash_active = splash_base;
  splash_active.player.splash_overlay.x = 60;
  splash_active.player.splash_overlay.y = 40;
  splash_active.player.splash_overlay.timer = 2U;

  comic2::MemoryFramePresenter splash_base_presenter;
  comic2::render_bootstrap_frame(splash_base_presenter, splash_base);
  comic2::MemoryFramePresenter splash_active_presenter;
  comic2::render_bootstrap_frame(splash_active_presenter, splash_active);

  bool saw_0f = false;
  bool saw_09 = false;
  bool saw_01 = false;
  bool saw_transparent = false;
  for (std::size_t sy = 0; sy < 16U; ++sy) {
    for (std::size_t sx = 0; sx < 40U; ++sx) {
      const std::size_t byte_idx = sy * 5U + (sx / 8U);
      const std::uint8_t bit = static_cast<std::uint8_t>(7U - (sx % 8U));
      const bool transparent =
          ((splash.mask_bytes[byte_idx] >> bit) & 0x1U) != 0U;
      std::uint8_t expected = 0U;
      for (std::size_t p = 0; p < 4U; ++p) {
        if (((splash.planes[p][byte_idx] >> bit) & 0x1U) != 0U) {
          expected |= static_cast<std::uint8_t>(1U << p);
        }
      }
      const std::uint8_t got = read_color_index(
          splash_active_presenter.last_frame(), 60U + sx, 40U + sy);
      const std::uint8_t bg = read_color_index(
          splash_base_presenter.last_frame(), 60U + sx, 40U + sy);
      if (transparent && expected == 0U) {
        saw_transparent = true;
        check(got == bg, "transparent splash pixel must preserve background");
      } else {
        check(got == expected,
              "opaque splash pixel must match SEG_STACK:0x48D6");
        saw_0f = saw_0f || (expected == 0x0FU);
        saw_09 = saw_09 || (expected == 0x09U);
        saw_01 = saw_01 || (expected == 0x01U);
      }
    }
  }
  check(saw_0f && saw_09 && saw_01 && saw_transparent,
        "water splash sprite must render colors 0x0F, 0x09, 0x01 and "
        "transparent pixels");

  // Empty-fuel hint (required_item_ptr == kEmptyFuelHintPtr) must
  // render SEG_STACK:0xAABE 16px above the player without fallback marker.
  const auto &empty_fuel = comic2::get_embedded_empty_fuel_sprite();
  check(empty_fuel.width_pixels == 16U && empty_fuel.height_rows == 16U &&
            empty_fuel.mask_bytes.size() == 32U,
        "embedded empty fuel sprite must decode to 16x16 with 32 mask bytes");

  auto fuel_base = comic2::make_default_runtime_state();
  fuel_base.player.x = 40;
  fuel_base.player.y = 48;
  fuel_base.player.frame_counter = 1U;

  auto fuel_state = fuel_base;
  fuel_state.player.overlay_active = true;
  fuel_state.player.overlay_ticks = 8U;
  fuel_state.player.overlay_sprite_frame = 1U;
  fuel_state.player.overlay_required_item_ptr = comic2::kEmptyFuelHintPtr;

  comic2::MemoryFramePresenter fuel_base_presenter;
  comic2::render_bootstrap_frame(fuel_base_presenter, fuel_base);
  comic2::MemoryFramePresenter fuel_presenter;
  comic2::render_bootstrap_frame(fuel_presenter, fuel_state);

  bool saw_fuel_opaque = false;
  for (std::size_t sy = 0; sy < 16U; ++sy) {
    for (std::size_t sx = 0; sx < 16U; ++sx) {
      const std::size_t byte_idx = sy * 2U + (sx / 8U);
      const std::uint8_t bit = static_cast<std::uint8_t>(7U - (sx % 8U));
      std::uint8_t expected = 0U;
      for (std::size_t p = 0; p < 4U; ++p) {
        if (((empty_fuel.planes[p][byte_idx] >> bit) & 0x1U) != 0U) {
          expected |= static_cast<std::uint8_t>(1U << p);
        }
      }
      const std::uint8_t got =
          read_color_index(fuel_presenter.last_frame(), 40U + sx, 32U + sy);
      const std::uint8_t bg = read_color_index(fuel_base_presenter.last_frame(),
                                               40U + sx, 32U + sy);
      if (expected != 0U) {
        saw_fuel_opaque = true;
        check(got == expected,
              "empty fuel overlay opaque pixel must match SEG_STACK:0xAABE");
      } else {
        check(got == bg,
              "empty fuel overlay transparent pixel must preserve background");
      }
    }
  }
  check(saw_fuel_opaque, "empty fuel sprite test must cover opaque pixels");
  for (std::size_t py = 0; py < 16U; ++py) {
    for (std::size_t px = 0; px < 8U; ++px) {
      check(read_color_index(fuel_presenter.last_frame(), 40U + px, 48U + py) ==
                read_color_index(fuel_base_presenter.last_frame(), 40U + px,
                                 48U + py),
            "empty fuel overlay must not draw fallback marker over the player");
    }
  }
}

} // namespace

void run_bootstrap_wiring_tests() {
  test_bootstrap_entry_runs_without_crashing();
  test_bootstrap_tick_wires_input_dispatch_and_render();
  test_bootstrap_frame_interval_defaults_to_original_tick_rate();
  test_bootstrap_frame_interval_can_be_overridden();
  test_scene_bootstrap_discovers_reference_assets_from_repo_subdirectory();
  test_integrated_loop_exits_cleanly_when_quit_is_requested();
  test_dispatcher_moves_player_when_left_input_is_active();
  test_render_loop_renders_multiple_frames();
  test_render_loop_updates_state_while_presenting_frames();
  test_render_bootstrap_frame_uses_room_tile_data();
  test_render_bootstrap_frame_uses_level_tileset_bytes_when_available();
  test_render_bootstrap_frame_renders_scrolled_right_edge_tiles();
  test_render_bootstrap_frame_uses_bezel_canvas_when_available();
  test_render_bootstrap_frame_falls_back_without_bezel_canvas();
  test_render_bootstrap_frame_renders_active_runtime_entities();
  test_render_bootstrap_frame_distinguishes_pickups_from_enemies();
  test_render_bootstrap_frame_renders_active_projectiles();
  test_render_bootstrap_frame_hides_player_on_invuln_blink_frames();
  test_render_bootstrap_frame_renders_timed_overlay();
  test_render_bootstrap_frame_renders_room_event_anchor_sprite();
  test_render_bootstrap_frame_asset_backed_hash_regression();
  test_render_bootstrap_frame_falls_back_when_asset_decode_fails();
  test_bootstrap_loader_reads_reference_room_data();
  test_scene_bootstrap_discovers_reference_assets_from_repo_root();
  test_scene_bootstrap_does_not_commit_failed_candidate_state();
  test_scene_bootstrap_falls_back_with_missing_assets();
  test_render_bootstrap_frame_renders_level_sprite_with_tileset_and_bezel();
  test_render_bootstrap_frame_ignores_level_sprites_for_player();
  test_render_bootstrap_frame_forwards_dynamic_palette_to_presenter();
  test_render_bootstrap_frame_player_sprite_not_occluded_by_world_tiles();
  test_render_bootstrap_frame_preserves_colors_during_active_transition();
  test_render_loop_drives_live_frontend_lifecycle();
  test_render_bootstrap_frame_renders_fireball_in_scrolled_open_air_room();
  test_render_bootstrap_frame_renders_locked_door_key_above_player();
  test_render_bootstrap_frame_renders_water_splash_and_empty_fuel_sprites();
}
