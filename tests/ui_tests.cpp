#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "comic2/bootstrap.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/default_handlers.hpp"
#include "comic2/dispatcher.hpp"
#include "comic2/game_state.hpp"
#include "comic2/input_handler.hpp"
#include "comic2/persistence.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/renderer.hpp"
#include "comic2/resource_loader.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"
#include "comic2/ui.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void set_env_var(const char *name, const char *value) {
#ifdef _WIN32
  _putenv_s(name, value == nullptr ? "" : value);
#else
  if (value == nullptr) {
    unsetenv(name);
  } else {
    setenv(name, value, 1);
  }
#endif
}

struct ScopedEnvVar {
  std::string name;
  std::optional<std::string> prior;

  ScopedEnvVar(const char *var_name, const char *new_value) : name(var_name) {
    if (const char *existing = std::getenv(var_name); existing != nullptr) {
      prior = existing;
    }
    set_env_var(name.c_str(), new_value);
  }
  ~ScopedEnvVar() {
    if (prior.has_value()) {
      set_env_var(name.c_str(), prior->c_str());
    } else {
      set_env_var(name.c_str(), nullptr);
    }
  }
};

std::filesystem::path find_reference_original_dir() {
  const std::vector<std::filesystem::path> candidates = {
      "reference/original",
      "../reference/original",
      "../../reference/original",
  };
  const auto it = std::find_if(
      candidates.begin(), candidates.end(), [](const std::filesystem::path &p) {
        return std::filesystem::exists(p / "FRPAK.002");
      });
  if (it != candidates.end()) {
    return *it;
  }
  return {};
}

void test_bcd_counter_helpers() {
  using comic2::bcd_decrement;
  using comic2::bcd_increment;

  expect(bcd_increment(0x00) == 0x01, "BCD increment should advance 00->01");
  expect(bcd_increment(0x09) == 0x10, "BCD increment should carry 09->10");
  expect(bcd_increment(0x99) == 0x99, "BCD increment should clamp at 99");
  expect(bcd_decrement(0x10) == 0x09, "BCD decrement should carry 10->09");
  expect(bcd_decrement(0x00) == 0x00, "BCD decrement should clamp at 00");
}

void test_hud_renders_counters_and_icons() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.score = 0x1234;
  state.player.gems = 0x07;
  state.player.lives = 0x03;
  state.ui.active_mode_mask = 0x01;
  state.ui.inventory_mask = 0x03;

  comic2::EgaPlanarSurface frame(320, 200);
  frame.clear(0x00);
  comic2::hud_render_overlay(frame, state);

  bool saw_pixels = false;
  for (std::size_t y = 0; y < frame.height_rows(); ++y) {
    for (std::size_t x = 0; x < frame.width_pixels(); ++x) {
      if (frame.get_plane_byte(0, x / 8, y) != 0x00) {
        saw_pixels = true;
        break;
      }
    }
    if (saw_pixels) {
      break;
    }
  }

  expect(saw_pixels, "HUD overlay should draw visible pixels");
}

void test_modal_prompt_overlay_is_rendered() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.modal_active = true;
  state.ui.modal_prompt = "Continue?";
  state.ui.modal_game_over = false;

  comic2::EgaPlanarSurface frame(320, 200);
  frame.clear(0x00);
  comic2::ui_render_modal_prompt(frame, state);

  expect(
      frame.get_plane_byte(0, 8, 80) != 0x00,
      "modal prompt overlay should draw visible pixels inside the prompt box");
}

void test_hud_renders_mode_and_inventory_labels() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.active_mode_mask = 0x01;
  state.ui.inventory_mask = 0x03;

  comic2::EgaPlanarSurface frame(320, 200);
  frame.clear(0x00);
  comic2::hud_render_overlay(frame, state);

  bool saw_mode_label = false;
  bool saw_inventory_label = false;
  for (std::size_t y = 184; y < 192; ++y) {
    for (std::size_t x = 0; x < 320; ++x) {
      const auto byte = frame.get_plane_byte(0, x / 8, y);
      if ((x >= 144 && x < 168) && byte != 0x00) {
        saw_mode_label = true;
      }
      if ((x >= 168 && x < 200) && byte != 0x00) {
        saw_inventory_label = true;
      }
    }
  }

  expect(saw_mode_label, "HUD should draw a visible mode label strip");
  expect(saw_inventory_label,
         "HUD should draw a visible inventory label strip");
}

void test_hud_renders_mode_inventory_bits() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.progression.mode_inventory_mask = 0x01;
  state.ui.active_mode_mask = 0x00;
  state.ui.inventory_mask = 0x00;

  comic2::EgaPlanarSurface frame(320, 200);
  frame.clear(0x00);
  comic2::hud_render_overlay(frame, state);

  bool saw_mode_inventory_pixel = false;
  for (std::size_t y = 184; y < 192; ++y) {
    for (std::size_t x = 160; x < 176; ++x) {
      if (frame.get_plane_byte(0, x / 8, y) != 0x00) {
        saw_mode_inventory_pixel = true;
        break;
      }
    }
    if (saw_mode_inventory_pixel) {
      break;
    }
  }

  expect(saw_mode_inventory_pixel,
         "HUD should render a visible icon when a mode is collected");
}

void test_menu_state_machine_and_option_navigation() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.menu_state = comic2::MenuState::Pause;
  state.ui.option_labels = {"Resume", "Save", "Quit"};
  state.ui.selected_option_index = 0;

  comic2::ui_select_next_valid_option(state);
  expect(state.ui.selected_option_index == 1,
         "next valid option should advance the selection");

  comic2::ui_option_list_input_loop(state,
                                    comic2::InputState{.pause_pressed = true});
  expect(state.ui.menu_state == comic2::MenuState::Pause,
         "pause input should keep the menu active");
}

void test_frpak002_title_screen_decode_and_render() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto title = comic2::load_frpak_fullscreen(dir / "FRPAK.002");
  expect(title.has_value(), "FRPAK.002 must decode successfully");
  expect(title->width_bytes == 40,
         "Title image must have width_bytes == 40 (320 pixels)");
  expect(title->height_rows == 200, "Title image must have height_rows == 200");
  expect(title->row_span_bytes == 8000,
         "Title image row span must be 8000 bytes");
  for (std::size_t p = 0; p < 4; ++p) {
    expect(title->planes[p].size() == 8000, "Each plane must have 8000 bytes");
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.title_screen = *title;

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);
  const bool rendered = comic2::render_title_screen(surface, state);
  expect(rendered,
         "render_title_screen should return true with authentic title asset");

  bool saw_pixels = false;
  for (std::size_t y = 0; y < 200; ++y) {
    for (std::size_t x = 0; x < 320; ++x) {
      if (surface.get_plane_byte(0, x / 8, y) != 0x00 ||
          surface.get_plane_byte(1, x / 8, y) != 0x00 ||
          surface.get_plane_byte(2, x / 8, y) != 0x00 ||
          surface.get_plane_byte(3, x / 8, y) != 0x00) {
        saw_pixels = true;
        break;
      }
    }
    if (saw_pixels) {
      break;
    }
  }
  expect(saw_pixels, "render_title_screen must blit visible pixels");

  // Fallback test
  state.title_screen.reset();
  surface.clear(0x00);
  const bool fallback_rendered = comic2::render_title_screen(surface, state);
  expect(!fallback_rendered,
         "render_title_screen should return false in fallback mode");
}

void test_frpak_intro_cutscenes_decode_and_progression() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  for (int i = 3; i <= 6; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "FRPAK.00%d", i);
    auto slide = comic2::load_frpak_fullscreen(dir / name);
    expect(slide.has_value(), "Each intro slide FRPAK.003..006 must decode");
    expect(slide->width_bytes == 40 && slide->height_rows == 200,
           "Intro slide must be 320x200");
    state.intro_screens.push_back(std::move(*slide));
  }
  expect(state.intro_screens.size() == 4,
         "Must have exactly 4 intro screens loaded");

  comic2::EgaPlanarSurface surface(320, 200);
  state.ui.cinematic_frame = 0;

  // Slide 1
  expect(!comic2::play_intro_cinematic(surface, state),
         "Slide 1 should not finish cinematic");
  expect(state.ui.cinematic_frame == 1, "Cinematic frame should advance to 1");

  // Slide 2
  expect(!comic2::play_intro_cinematic(surface, state),
         "Slide 2 should not finish cinematic");
  expect(state.ui.cinematic_frame == 2, "Cinematic frame should advance to 2");

  // Slide 3
  expect(!comic2::play_intro_cinematic(surface, state),
         "Slide 3 should not finish cinematic");
  expect(state.ui.cinematic_frame == 3, "Cinematic frame should advance to 3");

  // Slide 4 (final)
  expect(comic2::play_intro_cinematic(surface, state),
         "Slide 4 should finish cinematic");
  expect(state.ui.cinematic_frame == 4, "Cinematic frame should be 4");

  // Fallback test
  state.intro_screens.clear();
  state.ui.cinematic_frame = 0;
  expect(!comic2::play_intro_cinematic(surface, state),
         "Fallback slide 1 in progress");
  expect(!comic2::play_intro_cinematic(surface, state),
         "Fallback slide 2 in progress");
  expect(!comic2::play_intro_cinematic(surface, state),
         "Fallback slide 3 in progress");
  expect(comic2::play_intro_cinematic(surface, state),
         "Fallback slide 4 completes");
}

void test_frpak007_victory_screen_decode_and_render() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto victory = comic2::load_frpak_fullscreen(dir / "FRPAK.007");
  expect(victory.has_value(), "FRPAK.007 must decode successfully");
  expect(victory->width_bytes == 40 && victory->height_rows == 200,
         "Victory screen must be 320x200");

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.victory_screen = *victory;
  state.progression.flags = 0;

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);
  const bool done = comic2::event_finale_transition_sequence(surface, state);
  expect(done, "event_finale_transition_sequence must return true");
  expect((state.progression.flags & 0x80) != 0,
         "Victory flag 0x80 must be set in progression flags");
}

void test_frdata0_menu_panel_decode() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto bytes = comic2::load_file_bytes(dir / "FRDATA.0");
  expect(bytes.has_value(), "FRDATA.0 must be loaded");
  const auto panel = comic2::decode_frdata0_panel(*bytes);
  expect(panel.has_value(), "FRDATA.0 must decode successfully");
  expect(panel->width_bytes == 26,
         "FRDATA.0 width_bytes must be 26 (208 pixels)");
  expect(panel->height_rows == 160, "FRDATA.0 height_rows must be 160");
  expect(panel->row_span_bytes == 4160, "FRDATA.0 row_span_bytes must be 4160");
  for (std::size_t p = 0; p < 4; ++p) {
    expect(panel->planes[p].size() == 4160, "Plane size must match 4160 bytes");
    const bool has_data =
        std::any_of(panel->planes[p].begin(), panel->planes[p].end(),
                    [](std::uint8_t b) { return b != 0; });
    expect(has_data, "Plane must contain non-zero graphical data");
  }

  // Malformed / overflowing tests
  std::vector<std::uint8_t> tiny = {0x10, 0x00};
  expect(!comic2::decode_frdata0_panel(tiny).has_value(),
         "Payload < 4 bytes must be rejected");

  std::vector<std::uint8_t> zero_dim = {0x00, 0x00, 0x10, 0x00};
  expect(!comic2::decode_frdata0_panel(zero_dim).has_value(),
         "Zero dimensions must be rejected");

  // Plane size overflow: width = 64000 pixels (8000 bytes), height = 10 rows ->
  // 80000 bytes > 65535
  std::vector<std::uint8_t> overflow(4, 0);
  overflow[0] = static_cast<std::uint8_t>(64000 & 0xFF);
  overflow[1] = static_cast<std::uint8_t>((64000 >> 8) & 0xFF);
  overflow[2] = 10;
  overflow[3] = 0;
  expect(!comic2::decode_frdata0_panel(overflow).has_value(),
         "Overflowing plane size must be rejected");
}

void test_frdata1_menu_buttons_decode() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  const auto bytes = comic2::load_file_bytes(dir / "FRDATA.1");
  expect(bytes.has_value(), "FRDATA.1 must be loaded");
  const auto buttons = comic2::decode_frdata1_sprites(*bytes);
  expect(buttons.has_value(), "FRDATA.1 must decode successfully");
  expect(buttons->size() == 2,
         "FRDATA.1 must contain exactly 2 masked button sprites");

  for (const auto &btn : *buttons) {
    expect(btn.width_pixels == 48, "Button sprite width must be 48 pixels");
    expect(btn.height_rows == 40, "Button sprite height must be 40 rows");
    expect(btn.mask_bytes.size() == 240,
           "Button sprite mask must be 240 bytes (6 * 40)");
    for (std::size_t p = 0; p < 4; ++p) {
      expect(btn.planes[p].size() == 240,
             "Each plane of button sprite must be 240 bytes");
    }
    const auto img = comic2::make_masked_sprite_image(btn);
    expect(img.width_bytes == 6,
           "make_masked_sprite_image width_bytes must be 6");
    expect(img.height_rows == 40,
           "make_masked_sprite_image height_rows must be 40");
  }
}

void test_ui_render_game_selection_panel_with_authentic_assets() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::load_ui_assets(state, dir);
  expect(state.menu_panel.has_value(), "load_ui_assets must load menu_panel");
  expect(state.menu_buttons.size() == 2,
         "load_ui_assets must load menu_buttons");

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);

  state.ui.selected_option_index = 2; // TIME
  comic2::ui_render_game_selection_panel(surface, state);

  // Check that pixels exist at button locations
  bool saw_button_pixel = false;
  for (std::size_t y = 24; y < 64; ++y) {
    for (std::size_t x = 24; x < 72; ++x) {
      if (surface.get_plane_byte(0, x / 8, y) != 0x00 ||
          surface.get_plane_byte(1, x / 8, y) != 0x00 ||
          surface.get_plane_byte(2, x / 8, y) != 0x00 ||
          surface.get_plane_byte(3, x / 8, y) != 0x00) {
        saw_button_pixel = true;
        break;
      }
    }
    if (saw_button_pixel) {
      break;
    }
  }
  expect(saw_button_pixel, "Button at (24, 24) must have visible pixels");
}

void test_load_ui_assets_helper() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::load_ui_assets(state, dir);

  expect(state.title_screen.has_value(), "Title screen must be populated");
  expect(state.intro_screens.size() == 4, "4 intro slides must be populated");
  expect(state.victory_screen.has_value(), "Victory screen must be populated");
  expect(state.menu_panel.has_value(), "Menu panel must be populated");
  expect(state.menu_buttons.size() == 2, "2 menu buttons must be populated");

  // Re-calling with an empty or non-existent path must clear all UI assets
  comic2::load_ui_assets(state, "/nonexistent/path");
  expect(!state.title_screen.has_value(), "Title screen must be cleared");
  expect(state.intro_screens.empty(), "Intro screens must be cleared");
  expect(!state.victory_screen.has_value(), "Victory screen must be cleared");
  expect(!state.menu_panel.has_value(), "Menu panel must be cleared");
  expect(state.menu_buttons.empty(), "Menu buttons must be cleared");
}

void test_game_lifecycle_state_machine_transitions() {
  using comic2::GameLifecycleState;
  comic2::RuntimeState state = comic2::make_default_runtime_state();

  expect(comic2::get_game_lifecycle_state(state) == GameLifecycleState::Title,
         "Initial lifecycle state must be Title");

  comic2::set_game_lifecycle_state(state, GameLifecycleState::Menu);
  expect(comic2::get_game_lifecycle_state(state) == GameLifecycleState::Menu,
         "set_game_lifecycle_state must update lifecycle state");
  comic2::set_game_lifecycle_state(state, GameLifecycleState::Title);

  // Invalid transition from Title to Victory should be rejected
  expect(!comic2::can_transition_game_lifecycle(GameLifecycleState::Title,
                                                GameLifecycleState::Victory),
         "Title directly to Victory must be disallowed");
  expect(!comic2::transition_game_lifecycle(state, GameLifecycleState::Victory),
         "transition_game_lifecycle(Title -> Victory) must return false");
  expect(state.ui.lifecycle_state == GameLifecycleState::Title,
         "State must remain Title after failed transition");

  // 1. Title -> Intro
  expect(comic2::can_transition_game_lifecycle(GameLifecycleState::Title,
                                               GameLifecycleState::Intro),
         "Title to Intro must be allowed");
  expect(comic2::transition_game_lifecycle(state, GameLifecycleState::Intro),
         "Transition Title -> Intro must succeed");
  expect(state.ui.lifecycle_state == GameLifecycleState::Intro,
         "State must be Intro");

  // 2. Intro -> Menu
  expect(comic2::can_transition_game_lifecycle(GameLifecycleState::Intro,
                                               GameLifecycleState::Menu),
         "Intro to Menu must be allowed");
  expect(comic2::transition_game_lifecycle(state, GameLifecycleState::Menu),
         "Transition Intro -> Menu must succeed");
  expect(state.ui.lifecycle_state == GameLifecycleState::Menu,
         "State must be Menu");
  expect(state.ui.menu_state == comic2::MenuState::GameSelect,
         "Menu state must be GameSelect");

  // 3. Menu -> Gameplay
  expect(comic2::can_transition_game_lifecycle(GameLifecycleState::Menu,
                                               GameLifecycleState::Gameplay),
         "Menu to Gameplay must be allowed");
  expect(comic2::transition_game_lifecycle(state, GameLifecycleState::Gameplay),
         "Transition Menu -> Gameplay must succeed");
  expect(state.ui.lifecycle_state == GameLifecycleState::Gameplay,
         "State must be Gameplay");
  expect(state.ui.menu_state == comic2::MenuState::None,
         "Menu state must be None in Gameplay");

  // 4. Gameplay -> Save
  expect(comic2::can_transition_game_lifecycle(GameLifecycleState::Gameplay,
                                               GameLifecycleState::Save),
         "Gameplay to Save must be allowed");
  expect(comic2::transition_game_lifecycle(state, GameLifecycleState::Save),
         "Transition Gameplay -> Save must succeed");
  expect(state.ui.lifecycle_state == GameLifecycleState::Save,
         "State must be Save");
  expect(state.saved_snapshot_bytes.size() == comic2::kDosSavegameSize,
         "Save state entry must serialize authentic DOS snapshot");

  // 5. Save -> Victory
  expect(comic2::can_transition_game_lifecycle(GameLifecycleState::Save,
                                               GameLifecycleState::Victory),
         "Save to Victory must be allowed");
  expect(comic2::transition_game_lifecycle(state, GameLifecycleState::Victory),
         "Transition Save -> Victory must succeed");
  expect(state.ui.lifecycle_state == GameLifecycleState::Victory,
         "State must be Victory");
  expect((state.progression.flags & 0x80U) != 0,
         "Victory flag 0x80 must be set on Victory entry");

  // 6. Victory -> Menu
  expect(comic2::can_transition_game_lifecycle(GameLifecycleState::Victory,
                                               GameLifecycleState::Menu),
         "Victory to Menu must be allowed");
  expect(comic2::transition_game_lifecycle(state, GameLifecycleState::Menu),
         "Transition Victory -> Menu must succeed");
  expect(state.ui.lifecycle_state == GameLifecycleState::Menu,
         "State must be Menu");
}

void test_game_lifecycle_update_and_rendering() {
  using comic2::GameLifecycleState;
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::EgaPlanarSurface surface(320, 200);

  // Starts at Title
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.ui.lifecycle_state == GameLifecycleState::Title,
         "Should start in Title");

  // Title input triggers transition to Intro
  comic2::InputState input{};
  input.jump_pressed = true;
  comic2::update_game_lifecycle(state, input);
  expect(state.ui.lifecycle_state == GameLifecycleState::Intro,
         "Title input must advance to Intro");

  // Stepping through intro slides
  input = comic2::InputState{};
  state.ui.cinematic_frame = 4; // Complete intro
  comic2::update_game_lifecycle(state, input);
  expect(state.ui.lifecycle_state == GameLifecycleState::Menu,
         "Intro completion must advance to Menu");

  // Menu navigation and selection
  input.left_pressed = true;
  comic2::update_game_lifecycle(state, input);
  input = comic2::InputState{};
  input.fire_pressed = true;
  comic2::update_game_lifecycle(state, input);
  expect(state.ui.lifecycle_state == GameLifecycleState::Gameplay,
         "Menu confirmation must advance to Gameplay");

  // Gameplay render
  comic2::render_game_lifecycle_frame(surface, state);

  // Trigger Save from gameplay
  state.flags.room_event_triggered = true;
  comic2::update_game_lifecycle(state, comic2::InputState{});
  expect(state.ui.lifecycle_state == GameLifecycleState::Save,
         "Room event trigger must transition to Save");
  expect(!state.saved_snapshot_bytes.empty(),
         "Saved snapshot must be generated");

  // Save confirm to Victory
  state.progression.flags |= 0x80U;
  input = comic2::InputState{.fire_pressed = true};
  comic2::update_game_lifecycle(state, input);
  expect(state.ui.lifecycle_state == GameLifecycleState::Victory,
         "Save completion with victory flag must advance to Victory");

  // Victory render
  comic2::render_game_lifecycle_frame(surface, state);
}

void test_game_lifecycle_gameplay_to_save_via_dispatcher_tick() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  state.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;

  // Place player overlapping a proximity room event trigger
  state.player.x = 100;
  state.player.y = 100;
  state.player.is_physics_active = false;
  state.mapped_objects.push_back(comic2::MappedObject12{
      .room_x = 0,
      .room_y = 0,
      .descriptor_ptr = 0x1234,
      .state_flags = 0x0001,
      .world_x = 90,
      .world_y = 90,
  });

  expect(!state.flags.room_event_triggered,
         "Room event trigger flag initially clear");
  expect(state.ui.pending_event_message.empty(),
         "Pending event message initially empty");

  // In normal tick flow, update_game_lifecycle executes
  // dispatcher->run_tick(state) where proximity triggers room_event_triggered,
  // which is queued to pending_event_message. Gameplay must transition to Save.
  comic2::update_game_lifecycle(state, comic2::InputState{}, &dispatcher);

  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Save,
         "Normal tick flow must transition Gameplay to Save on room event "
         "trigger");
  expect(!state.saved_snapshot_bytes.empty(),
         "Save state must produce a saved snapshot");
  expect(state.ui.modal_active, "Save state modal prompt should be active");
  expect(state.ui.modal_prompt == "Room Event Triggered",
         "Save state modal prompt should match room event");

  // Acknowledging Save prompt transitions back to Gameplay
  const comic2::InputState confirm_input{.fire_pressed = true};
  comic2::update_game_lifecycle(state, confirm_input, &dispatcher);

  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
         "Acknowledging Save prompt must transition back to Gameplay");
  expect(!state.ui.modal_active,
         "Modal prompt should be deactivated upon returning to Gameplay");
  expect(state.ui.modal_prompt.empty(),
         "Modal prompt should be cleared upon returning to Gameplay");
  expect(!state.transition_state.player_frozen,
         "Player should be unfrozen upon returning to Gameplay");
}

void test_game_lifecycle_gameplay_to_save_via_anchor_trigger() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();
  state.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;

  state.player.x = 100;
  state.player.y = 100;
  state.player.is_physics_active = false;
  state.room_event_anchor.active = true;
  state.room_event_anchor.x = 96;
  state.room_event_anchor.y = 100;

  comic2::update_game_lifecycle(state, comic2::InputState{}, &dispatcher);

  expect(
      state.ui.lifecycle_state == comic2::GameLifecycleState::Save,
      "Normal tick flow must transition Gameplay to Save on room event anchor");
  expect(!state.saved_snapshot_bytes.empty(),
         "Save state must produce a saved snapshot");
}

void test_game_lifecycle_gameplay_renders_scene_and_menu_navigation() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::transition_game_lifecycle(state, comic2::GameLifecycleState::Menu);
  expect(state.ui.selected_option_index == 0,
         "Menu entry should initialize selected_option_index to 0");

  // Navigate right in Menu without manually populating option_labels
  comic2::update_game_lifecycle(state,
                                comic2::InputState{.right_pressed = true});
  expect(state.ui.selected_option_index == 1,
         "Right input in Menu should advance world selection index to 1");

  comic2::update_game_lifecycle(state,
                                comic2::InputState{.left_pressed = true});
  expect(state.ui.selected_option_index == 0,
         "Left input in Menu should return world selection index to 0");

  // Transition to Gameplay and verify render_game_lifecycle_frame draws scene
  comic2::update_game_lifecycle(state,
                                comic2::InputState{.fire_pressed = true});
  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
         "Fire input in Menu should transition to Gameplay");

  state.player.x = 32;
  state.player.y = 48;
  state.player.is_airborne = false;
  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);

  // Verify the player marker/scene was rendered at (32, 48)
  bool saw_player_pixel = false;
  for (std::size_t plane = 0; plane < comic2::EgaPlanarSurface::kPlaneCount;
       ++plane) {
    if (surface.get_plane_byte(plane, 32 / 8, 48) != 0x00) {
      saw_player_pixel = true;
      break;
    }
  }
  expect(saw_player_pixel,
         "render_game_lifecycle_frame in Gameplay must render the gameplay "
         "scene onto the surface");
}

void test_ui_render_game_selection_panel_rejects_oversized_or_malformed_bezel() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.menu_state = comic2::MenuState::GameSelect;

  // Oversized bezel_frame (width_bytes > surface.row_stride_bytes())
  comic2::Ega4PlaneImage oversized_bezel{};
  oversized_bezel.width_bytes = 50U;
  oversized_bezel.height_rows = 220U;
  oversized_bezel.row_span_bytes = 11000U;
  for (auto &plane : oversized_bezel.planes) {
    plane.assign(11000U, 0xFFU);
  }
  state.bezel_frame = oversized_bezel;

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);
  comic2::ui_render_game_selection_panel(surface, state);

  expect(surface.get_plane_byte(0, 0, 0) == 0x00,
         "oversized bezel_frame must be skipped and not blitted at (0, 0)");
  expect(surface.get_plane_byte(1, 80 / 8, 70) == 0xFF,
         "fallback game selection panel must still render");

  // Direct call to gfx_rle_blit_opaque_4plane with oversized image must throw
  bool caught_out_of_range = false;
  try {
    comic2::gfx_rle_blit_opaque_4plane(surface, 0, 0, oversized_bezel);
  } catch (const std::out_of_range &) {
    caught_out_of_range = true;
  }
  expect(caught_out_of_range,
         "gfx_rle_blit_opaque_4plane must throw std::out_of_range when image "
         "exceeds destination bounds");
}

std::uint8_t read_surface_pixel_color(const comic2::EgaPlanarSurface &surface,
                                      std::size_t x, std::size_t y) {
  const std::size_t x_byte = x / 8U;
  const std::uint8_t bit = static_cast<std::uint8_t>(7U - (x % 8U));
  std::uint8_t color = 0U;
  for (std::size_t plane = 0; plane < comic2::EgaPlanarSurface::kPlaneCount;
       ++plane) {
    if ((surface.get_plane_byte(plane, x_byte, y) &
         static_cast<std::uint8_t>(1U << bit)) != 0U) {
      color |= static_cast<std::uint8_t>(1U << plane);
    }
  }
  return color;
}

void test_phase16_fr_script_loading_and_message_extraction() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  expect(comic2::load_room_tilemap_from_asset_root(state, dir, 1, 1),
         "Level 1 Room 1 must load from original assets");
  expect(state.level_script_bytes.size() == comic2::kLevelScriptBlockSize,
         "try_load_level_tileset_for_root must cache 3072-byte decoded FR001.3 "
         "script");

  const auto msg0 =
      comic2::extract_level_script_message(state.level_script_bytes, 0);
  expect(msg0.has_value(), "FR001.3 message 0 must decode");
  expect(msg0->width_cells == 26 && msg0->height_cells == 13,
         "FR001.3 message 0 dimensions must be 26x13 cells");
  expect(msg0->lines.size() == 11,
         "FR001.3 message 0 must have 11 interior text lines");
  expect(msg0->lines[0] == "THANK YOU FOR ANSWERING ",
         "FR001.3 message 0 line 0 must match decrypted string");
  expect(msg0->lines[10] == "OF THESE STAIRS.        ",
         "FR001.3 message 0 line 10 must match decrypted string");
}

void test_phase16_ent_process_interaction_script_and_multi_step_dialog() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  expect(comic2::load_room_tilemap_from_asset_root(state, dir, 1, 1),
         "Level 1 Room 1 must load from original assets");

  // Place player overlapping NPC 0x8976 as an interactive object (state_flags
  // 0x0002)
  state.player.x = 100;
  state.player.y = 100;
  state.mapped_objects.clear();
  state.mapped_objects.push_back(comic2::MappedObject12{
      .room_x = 1,
      .room_y = 1,
      .descriptor_ptr = 0x8976,
      .state_flags = 0x0002,
      .world_x = 100,
      .world_y = 100,
  });

  // Step 0 of 0x8976 -> message index 0
  comic2::handle_input_fallback(state);
  expect(state.ui.modal_active, "NPC interaction must activate modal prompt");
  expect(state.ui.modal_width_cells == 26 && state.ui.modal_height_cells == 13,
         "Modal dimensions must match FR001.3 message 0 (26x13)");
  expect(state.ui.modal_prompt.find("THANK YOU FOR ANSWERING ") == 0,
         "First interaction with 0x8976 must display message 0");

  // Dismiss modal and interact again -> Step 1 of 0x8976 -> message index 9
  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  comic2::handle_input_fallback(state);
  expect(state.ui.modal_active,
         "Second NPC interaction must activate modal prompt");
  expect(state.story_script_progress == 1,
         "Second interaction with 0x8976 must advance story_script_progress to "
         "1");
  expect(state.ui.modal_prompt.find("OH, AND BE CAREFUL WITH ") == 0,
         "Second interaction with 0x8976 must display message 9");

  // Interact with leader 0x8C50 across 3 pages (messages 3, 4, 5)
  state.mapped_objects[0].descriptor_ptr = 0x8C50;
  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  comic2::handle_input_fallback(state);
  expect(state.ui.modal_prompt.find("WELCOME CAPTAIN, WE ARE ") == 0,
         "Leader 0x8C50 step 0 must display message 3");

  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  comic2::handle_input_fallback(state);
  expect(state.ui.modal_prompt.find("OUR TROUBLES HOWEVER,   ") == 0,
         "Leader 0x8C50 step 1 must display message 4");

  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  comic2::handle_input_fallback(state);
  expect(state.ui.modal_prompt.find("IT IS UP TO YOU CAPTAIN,") == 0,
         "Leader 0x8C50 step 2 must display message 5");
  expect(state.story_script_progress == 2,
         "Leader 0x8C50 step 2 must advance story_script_progress to 2");

  // Interact with pickaxe giver 0x8ABE -> awards corkscrew/pickaxe and shows
  // message 6
  state.mapped_objects[0].descriptor_ptr = 0x8ABE;
  state.ui.modal_active = false;
  state.ui.modal_prompt.clear();
  comic2::handle_input_fallback(state);
  expect(state.player.corkscrew_equipped && state.player.pickaxe_equipped &&
             state.progression.corkscrew_acquired,
         "0x8ABE interaction at story_script_progress >= 2 must award "
         "corkscrew/pickaxe");
  expect(state.ui.modal_prompt.find("HERE IS YOUR PICK AXE.") == 0,
         "0x8ABE interaction must display message 6");
}

void test_phase16_framed_8x8_font_modal_rendering() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.modal_active = true;
  state.ui.modal_prompt = "HELLO CAPTAIN\nSECOND LINE!";
  state.ui.modal_width_cells = 15; // 13 inner + 2 border
  state.ui.modal_height_cells = 4; // 2 inner + 2 border
  state.ui.modal_game_over = false;

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);
  comic2::ui_render_modal_prompt(surface, state);

  // Box dimensions: 15 * 8 = 120 px wide, 4 * 8 = 32 px high
  // x0 = (((208 - 120) >> 1) & ~7) + 8 = (44 & ~7) + 8 = 40 + 8 = 48
  // y0 = (((160 - 32) >> 1) & ~7) + 8 = (64 & ~7) + 8 = 64 + 8 = 72
  expect(read_surface_pixel_color(surface, 48, 72) == 0x09U,
         "Top-left border corner must be drawn in light blue (0x09)");

  // Interior text row 0 is at y = 80..87, x = 56..159
  // Verify at least one pixel in 'H' (x = 56..63, y = 80..87) and row 1 'S'
  // (x = 56..63, y = 88..95) is drawn in text color 0x07
  bool saw_row0_text = false;
  bool saw_row1_text = false;
  for (std::size_t y = 80; y < 88; ++y) {
    for (std::size_t x = 56; x < 160; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x07U) {
        saw_row0_text = true;
      }
    }
  }
  for (std::size_t y = 88; y < 96; ++y) {
    for (std::size_t x = 56; x < 160; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x07U) {
        saw_row1_text = true;
      }
    }
  }
  expect(saw_row0_text, "First line of modal text must render 0x07 glyphs");
  expect(saw_row1_text, "Second line of modal text must render 0x07 glyphs");
}

void test_phase16_hud_update_mode_icons_on_bezel() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::Ega4PlaneImage bezel{};
  bezel.width_bytes = 40U;
  bezel.height_rows = 200U;
  bezel.row_span_bytes = 8000U;
  for (auto &plane : bezel.planes) {
    plane.assign(8000U, 0x00U);
  }
  state.bezel_frame = bezel;

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);

  // Initially no equipment icons collected -> region x=240..255 (0xF0..0xFF)
  // at rows 0x5E, 0x77, 0x90, 0xA9 should remain blank
  comic2::hud_render_overlay(surface, state);
  for (std::size_t row_y : {0x5EU, 0x77U, 0x90U, 0xA9U}) {
    bool any_pixel = false;
    for (std::size_t y = row_y; y < row_y + 16U; ++y) {
      for (std::size_t x = 240U; x < 256U; ++x) {
        if (read_surface_pixel_color(surface, x, y) != 0U) {
          any_pixel = true;
        }
      }
    }
    expect(!any_pixel,
           "Uncollected mode icon slot must remain blank on bezel panel");
  }

  // Equip all 3 unlockable HUD tools: Pickaxe (0x77), Jetpack (0x90), Wand
  // (0xA9) Row 0 (0x5E) is Blastola Cola on FRPAK.001 and must NOT be
  // overwritten.
  state.player.pickaxe_equipped = true;
  state.player.jetpack_equipped = true;
  state.player.wand_equipped = true;
  state.ui.active_mode_mask = 0x02U;
  state.player.score = 1234U;
  state.player.hp = 12U;
  state.player.firepower = 3U;
  state.player.gems = 15U;
  state.player.fuel = 25U;
  state.player.lives = 4U;
  state.player.key_count = 2U;

  surface.clear(0x00);
  comic2::hud_render_overlay(surface, state);

  {
    bool row0_overwritten = false;
    for (std::size_t y = 0x5EU; y < 0x5EU + 16U; ++y) {
      for (std::size_t x = 240U; x < 256U; ++x) {
        if (read_surface_pixel_color(surface, x, y) != 0U) {
          row0_overwritten = true;
        }
      }
    }
    expect(!row0_overwritten,
           "Row 0 (0x5E) Blastola Cola bezel slot must not be overwritten");
  }

  for (std::size_t row_y : {0x77U, 0x90U, 0xA9U}) {
    bool saw_icon_pixel = false;
    for (std::size_t y = row_y; y < row_y + 16U; ++y) {
      for (std::size_t x = 240U; x < 256U; ++x) {
        if (read_surface_pixel_color(surface, x, y) != 0U) {
          saw_icon_pixel = true;
          break;
        }
      }
      if (saw_icon_pixel) {
        break;
      }
    }
    expect(saw_icon_pixel,
           "Collected equipment icon must blit visible 16x16 graphic at x=240");
  }

  // Verify 8x15 mode indicator bar at x=256..263 (0x100..0x107)
  bool saw_mode_bar = false;
  for (std::size_t y = 0x77U; y < 0x77U + 15U; ++y) {
    for (std::size_t x = 256U; x < 264U; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x0AU) {
        saw_mode_bar = true;
        break;
      }
    }
  }
  expect(saw_mode_bar,
         "Active mode selection bar must render bright green (0x0A) at x=256");

  // Verify 6-digit 8x16 red LED score digits inside the score box (x=240..287,
  // y=16..31) and ensure bezel art to the right (x=288..303, y=16..31) is not
  // overdrawn
  bool saw_score_led = false;
  bool overdrew_right_of_score = false;
  for (std::size_t y = 16U; y < 32U; ++y) {
    for (std::size_t x = 240U; x < 288U; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x0CU) {
        saw_score_led = true;
      }
    }
    for (std::size_t x = 288U; x < 304U; ++x) {
      if (read_surface_pixel_color(surface, x, y) != 0x00U) {
        overdrew_right_of_score = true;
      }
    }
  }
  expect(saw_score_led, "Score must render 6 8x16 red LED digits (0x0C) inside "
                        "score box at y=16");
  expect(!overdrew_right_of_score,
         "Score must not overdraw bezel art to the right of x=287 at y=16..31");

  // Verify Fireball meter (y=42..57) and Shield meter (y=67..82) light up
  // (0x0C)
  bool saw_lit_fireball_meter = false;
  bool saw_lit_shield_meter = false;
  for (std::size_t x = 256U; x < 304U; ++x) {
    if (read_surface_pixel_color(surface, x, 46U) == 0x0CU) {
      saw_lit_fireball_meter = true;
    }
    if (read_surface_pixel_color(surface, x, 71U) == 0x0CU) {
      saw_lit_shield_meter = true;
    }
  }
  expect(
      saw_lit_fireball_meter,
      "Fireball meter at x=256..303, y=42 must light up in bright red (0x0C)");
  expect(saw_lit_shield_meter,
         "Shield meter at x=256..303, y=67 must light up in bright red (0x0C)");

  // Verify 2-digit 8x16 LED counters at x=288..303 across all 4 rows
  for (std::size_t row_y : {0x5EU, 0x77U, 0x90U, 0xA9U}) {
    bool saw_counter_led = false;
    for (std::size_t y = row_y; y < row_y + 16U && !saw_counter_led; ++y) {
      for (std::size_t x = 288U; x < 304U && !saw_counter_led; ++x) {
        if (read_surface_pixel_color(surface, x, y) == 0x0CU) {
          saw_counter_led = true;
        }
      }
    }
    expect(saw_counter_led,
           "2-digit counter must render 8x16 red LED digits (0x0C) at x=288");
  }

  // Verify bottom inventory window at y=177 (0xB1), slots 0..1 populated
  bool saw_inv_key = false;
  for (std::size_t y = 177U; y < 193U && !saw_inv_key; ++y) {
    for (std::size_t x = 8U; x < 40U && !saw_inv_key; ++x) {
      if (read_surface_pixel_color(surface, x, y) != 0U) {
        saw_inv_key = true;
      }
    }
  }
  expect(saw_inv_key,
         "Bottom inventory window at y=177 must blit collected key icons");
}

void test_phase16_option_list_and_menu_panel_render_8x8_text_and_high_scores() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.dos_config.player_count = 2;
  state.dos_config.player_names[0] = "COMIC";
  state.dos_config.player_names[1] = "HERO";
  state.dos_config.player_awards[0] = 12;
  state.dos_config.player_awards[1] = 5;
  comic2::ui_init_player_slot_menu(state);

  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00);
  comic2::ui_render_option_list(surface, state);

  // Verify row 0 ("COMIC" at x=64..104, y=44..51) has selected text color 0x0A
  bool saw_player_text = false;
  for (std::size_t y = 44U; y < 52U; ++y) {
    for (std::size_t x = 64U; x < 104U; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x0AU) {
        saw_player_text = true;
      }
    }
  }
  expect(saw_player_text,
         "ui_render_option_list must render selected player name with 8x8 "
         "glyphs");

  // Verify awards column at x=200..216, y=44..51 has yellow (0x0E) digits
  bool saw_awards_text = false;
  for (std::size_t y = 44U; y < 52U; ++y) {
    for (std::size_t x = 200U; x < 216U; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x0EU) {
        saw_awards_text = true;
      }
    }
  }
  expect(saw_awards_text,
         "ui_render_option_list must render player awards from "
         "ds_high_scores_buffer");
}

void test_phase16_interactive_player_slot_management_and_world_save_loading() {
  const auto temp_dir =
      std::filesystem::temp_directory_path() / "test_comic2_phase16_slots";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.persistence_dir = temp_dir;
  comic2::ui_init_player_slot_menu(state);

  // Initially 0 players -> first selectable option is index 6 ("ENTER A NEW
  // PLAYER")
  expect(state.ui.selected_option_index == 6U,
         "Empty player list must select 'ENTER A NEW PLAYER' (index 6)");
  expect(!comic2::ui_is_option_selectable(state, 7U),
         "'RETIRE A PLAYER' must not be selectable when player_count == 0");

  // Enter two new players via live Menu lifecycle
  state.ui.lifecycle_state = comic2::GameLifecycleState::Menu;
  state.ui.pending_player_name_input = "comic one";
  comic2::update_game_lifecycle(state,
                                comic2::InputState{.fire_pressed = true});
  expect(state.dos_config.player_count == 1U,
         "Entering a new player must increment player_count to 1");
  expect(state.dos_config.player_names[0] == "COMIC ONE",
         "Player name must be uppercased and stored in slot 0");
  expect(std::filesystem::exists(temp_dir / "FR.CFG"),
         "Entering a new player must persist FR.CFG");
  expect(std::filesystem::exists(temp_dir / "GAME.001"),
         "Entering a new player must create initial GAME.001 snapshot");

  // Navigate to "ENTER A NEW PLAYER" (index 6) and add second player
  state.ui.selected_option_index = 6U;
  state.ui.pending_player_name_input = "hero two";
  comic2::update_game_lifecycle(state,
                                comic2::InputState{.fire_pressed = true});
  expect(state.dos_config.player_count == 2U,
         "Second player must increment player_count to 2");
  expect(state.dos_config.player_names[1] == "HERO TWO",
         "Second player must be stored in slot 1");

  // Navigate to "RETIRE A PLAYER" (index 7), activate retire mode, and retire
  // slot 0
  state.ui.selected_option_index = 7U;
  comic2::update_game_lifecycle(state,
                                comic2::InputState{.fire_pressed = true});
  expect(state.ui.retire_player_mode,
         "Selecting 'RETIRE A PLAYER' must enter retire_player_mode");
  expect(state.ui.option_labels[6] == "ERASE WHICH PLAYER?",
         "Retire mode must display 'ERASE WHICH PLAYER?' prompt");
  expect(state.ui.selected_option_index == 0U,
         "Retire mode must select first populated player slot 0");

  comic2::update_game_lifecycle(state,
                                comic2::InputState{.fire_pressed = true});
  expect(!state.ui.retire_player_mode,
         "Confirming slot in retire mode must exit retire_player_mode");
  expect(state.dos_config.player_count == 1U,
         "Retiring slot 0 must decrement player_count to 1");
  expect(state.dos_config.player_names[0].empty(),
         "Retired slot 0 name must be cleared");
  expect(state.dos_config.player_names[1] == "HERO TWO",
         "Remaining slot 1 must be preserved");

  // Prepare a customized save snapshot in GAME.004 and select slot 4 from Menu
  comic2::RuntimeState custom_slot = comic2::make_default_runtime_state();
  custom_slot.player.x = 416;
  custom_slot.player.y = 112;
  custom_slot.player.fuel = 43U;
  custom_slot.player.pickaxe_equipped = true;
  custom_slot.player.jetpack_equipped = true;
  custom_slot.current_level = 8;
  custom_slot.current_room = 2;
  expect(comic2::savegame_write_slot_file(custom_slot, temp_dir, 4U),
         "Writing GAME.004 must succeed");

  state.ui.player_slot_menu_active = false;
  state.ui.menu_state = comic2::MenuState::GameSelect;
  state.ui.option_labels = {"NATURE", "MAGIC",  "TIME",
                            "ICE",    "TECHNO", "DREAMS"};
  state.ui.selected_option_index = 4U; // TECHNO / slot 4
  comic2::update_game_lifecycle(state,
                                comic2::InputState{.fire_pressed = true});
  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
         "Confirming world/slot 4 must transition to Gameplay");
  expect(state.player.fuel == 43U && state.current_level == 8 &&
             state.player.pickaxe_equipped && state.player.jetpack_equipped,
         "Confirming slot 4 must load GAME.004 snapshot into runtime state");

  std::filesystem::remove_all(temp_dir);
}

void test_phase16_interactive_key_rebinding_ui_and_input_handler() {
  const auto temp_dir =
      std::filesystem::temp_directory_path() / "test_comic2_phase16_keys";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.persistence_dir = temp_dir;

  comic2::ui_begin_key_rebinding(state);
  expect(state.ui.key_rebinding_active && state.ui.modal_active,
         "ui_begin_key_rebinding must activate modal key-rebinding flow");

  // Bind Left = 0x1E ('A')
  expect(comic2::ui_submit_key_rebinding_scancode(state, 0x1EU),
         "Valid Left scancode 0x1E must be accepted");
  expect(state.ui.key_rebinding_step == 1U, "Step must advance to 1 (Right)");

  // Duplicate scancode 0x1E must be rejected!
  expect(!comic2::ui_submit_key_rebinding_scancode(state, 0x1EU),
         "Duplicate scancode 0x1E must be rejected");
  expect(state.ui.key_rebinding_step == 1U,
         "Step must remain 1 after duplicate rejection");

  // Bind Right = 0x20 ('D'), Up = 0x11 ('W'), Down = 0x1F ('S'),
  // Jump = 0x39 (Space), Fire = 0x2A (LShift)
  expect(comic2::ui_submit_key_rebinding_scancode(state, 0x20U),
         "Right scancode 0x20 must be accepted");
  expect(comic2::ui_submit_key_rebinding_scancode(state, 0x11U),
         "Up scancode 0x11 must be accepted");
  expect(comic2::ui_submit_key_rebinding_scancode(state, 0x1FU),
         "Down scancode 0x1F must be accepted");
  expect(comic2::ui_submit_key_rebinding_scancode(state, 0x39U),
         "Jump scancode 0x39 must be accepted");
  expect(comic2::ui_submit_key_rebinding_scancode(state, 0x2AU),
         "Fire scancode 0x2A must be accepted and complete rebinding");

  expect(!state.ui.key_rebinding_active,
         "Key rebinding must complete after 6 unique keys");
  expect(
      state.key_bindings.left == 0x1EU && state.key_bindings.right == 0x20U &&
          state.key_bindings.up == 0x11U && state.key_bindings.down == 0x1FU &&
          state.key_bindings.jump == 0x39U && state.key_bindings.fire == 0x2AU,
      "RuntimeState key_bindings must match newly bound scancodes");
  expect(std::filesystem::exists(temp_dir / "KEYS.DEF"),
         "Completed key rebinding must persist KEYS.DEF");

  // Verify apply_dos_scancode_to_input maps custom scancodes & mode/inventory
  // keys
  comic2::InputState mapped_input{};
  comic2::apply_dos_scancode_to_input(mapped_input, 0x2AU, state.key_bindings);
  expect(mapped_input.fire_pressed,
         "Custom Fire scancode 0x2A must map to fire_pressed");

  comic2::InputState up_input{};
  comic2::apply_dos_scancode_to_input(up_input, state.key_bindings.up,
                                      state.key_bindings);
  expect(up_input.up_pressed && !up_input.mode_activate_pressed,
         "DOS up binding must set up_pressed and not mode_activate_pressed");

  comic2::InputState mode_input{};
  comic2::apply_dos_scancode_to_input(mode_input, 0x49U, state.key_bindings);
  comic2::apply_dos_scancode_to_input(mode_input, 0x51U, state.key_bindings);
  comic2::apply_dos_scancode_to_input(mode_input, 0x47U, state.key_bindings);
  expect(mode_input.mode_prev_pressed && mode_input.mode_next_pressed &&
             mode_input.inventory_pressed,
         "PgUp/PgDn/Home scancodes must map to mode prev/next/inventory");

  std::filesystem::remove_all(temp_dir);
}

void test_startup_demo_backstory_and_config_options_screens() {
  const auto dir = find_reference_original_dir();
  if (dir.empty()) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  comic2::load_ui_assets(state, dir);

  expect(state.starfield_screen.has_value(),
         "load_ui_assets must populate starfield_screen (SEG_PALETTE:0x1CD0)");
  expect(state.credits_overlay.has_value(),
         "load_ui_assets must populate credits_overlay (SEG_PALETTE:0x0000)");
  expect(state.config_prompt_overlay.has_value(),
         "load_ui_assets must populate config_prompt_overlay "
         "(SEG_PALETTE:0x0CDC)");
  expect(state.demo_ship_sprites.size() == 8U,
         "load_ui_assets must load 8 FRDEMO.0 ship sprites");
  expect(state.demo_flash_sprites.size() == 2U,
         "load_ui_assets must load 2 FRDEMO.1 flash sprites");
  expect(state.demo_overlay_images.size() == 4U,
         "load_ui_assets must load 4 FRDEMO.1 48x48 overlay images");
  expect(state.demo_beam_sprites.size() == 6U,
         "load_ui_assets must load 6 FRDEMO.2 beam sprites");
  expect(state.demo_walk_sprites.size() == 6U,
         "load_ui_assets must load 6 SEG_STACK Comic walk sprites");

  comic2::EgaPlanarSurface surface(320, 200);

  // Phase 0 (tick 0): Initial credits splash with palette DS:0x0013 and no
  // music yet
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.palette.entries == comic2::make_ega_palette_ds_0013(),
         "Startup Phase 0 must apply palette DS:0x0013");
  expect(!state.ui.title_music_started && state.audio.pending_events.empty(),
         "Title music must not play during startup credits splash");

  // Phase 1 (tick 25..119): Spaceship landing on Planet Ogron with palette
  // DS:0xABC0
  state.ui.startup_demo_tick = 70U;
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.palette.entries == comic2::make_ega_palette_ds_abc0(),
         "Startup Demo Part 1 must apply palette DS:0xABC0");

  // Phase 2 (tick 120..431): Planet Ogron surface (FRPAK.003/004 + FRDEMO.1)
  state.ui.startup_demo_tick =
      120U + 90U + 17U; // Flash 1 tick 1 -> IntroFlashB
  state.audio.pending_events.clear();
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(!state.audio.pending_events.empty() &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::IntroFlashB,
         "Demo Part 2 flash must queue IntroFlashB (DS:0xAC92)");

  // Phase 3 (tick 432..443): Comic beaming up through space (FRDEMO.2)
  state.ui.startup_demo_tick = 435U;
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.palette.entries == comic2::make_ega_palette_ds_abc0(),
         "Startup Demo Part 3 must apply palette DS:0xABC0");

  // Phase 4a (tick 444): Title Logo screen (SEG_PALETTE:0x1CD0 + FRPAK.005)
  // with green palette DS:0xABE2 and TitleAndIntroTheme (DS:0x00DB) starting!
  state.ui.startup_demo_tick = 444U;
  state.audio.pending_events.clear();
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.palette.entries == comic2::make_ega_palette_ds_abe2(),
         "Title logo phase 4a must apply green palette DS:0xABE2");
  expect(state.ui.title_music_started && !state.audio.pending_events.empty() &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::StartupChime,
         "Title logo phase 4a must start TitleAndIntroTheme (DS:0x00DB)");

  // Phase 4b (tick 484): Title Banner + Backstory screen
  // (SEG_PALETTE:0x1CD0 + FRPAK.006) with gold/yellow/red palette DS:0x0024
  state.ui.startup_demo_tick = 484U;
  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.palette.entries == comic2::make_ega_palette_ds_0024(),
         "Backstory phase 4b must apply gold/yellow/red palette DS:0x0024");
  // Verify both starfield (planes 0..1) and backstory text (planes 2..3) are
  // composited onto the surface
  bool saw_starfield_plane = false;
  bool saw_backstory_plane = false;
  for (std::size_t i = 0; i < 8000U; ++i) {
    if (surface.plane(0)[i] != 0U || surface.plane(1)[i] != 0U) {
      saw_starfield_plane = true;
    }
    if (surface.plane(2)[i] != 0U || surface.plane(3)[i] != 0U) {
      saw_backstory_plane = true;
    }
  }
  expect(saw_starfield_plane && saw_backstory_plane,
         "Backstory screen must composite FRPAK.006 over SEG_PALETTE:0x1CD0");

  // Pressing any key on the Title/Backstory screen transitions to Intro (the
  // Title Screen with Keyboard and Joystick Configuration Options)
  comic2::InputState any_key{};
  any_key.sdl_keyboard_active = true;
  any_key.any_key_pressed = true;
  any_key.last_dos_scancode = 0x39U; // Space
  state.audio.pending_events.clear();
  expect(comic2::update_game_lifecycle(state, any_key),
         "Pressing any key on Title/Backstory screen must succeed");
  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Intro,
         "Pressing any key on Title/Backstory must advance to Intro (Config "
         "screen)");
  expect(!state.audio.pending_events.empty() &&
             state.audio.pending_events.back() ==
                 comic2::AudioEvent::StartupChime,
         "Config screen entry must play TitleAndIntroTheme (DS:0x00DB)");

  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);
  expect(state.palette.entries == comic2::make_ega_palette_ds_0024(),
         "Keyboard/Joystick config screen must apply palette DS:0x0024");

  // Pressing 'J' (0x24) opens Calibrate Joystick screen; pressing any key
  // aborts back to Config screen
  comic2::InputState press_j{};
  press_j.sdl_keyboard_active = true;
  press_j.any_key_pressed = true;
  press_j.last_dos_scancode = 0x24U;
  comic2::update_game_lifecycle(state, press_j);
  expect(state.ui.joystick_calibration_active,
         "Pressing J on Config screen must enter Calibrate Joystick screen");
  comic2::render_game_lifecycle_frame(surface, state);
  comic2::update_game_lifecycle(state, any_key);
  expect(!state.ui.joystick_calibration_active &&
             state.ui.lifecycle_state == comic2::GameLifecycleState::Intro,
         "Pressing any key in Calibrate Joystick must abort back to Config "
         "screen");

  // Pressing 'K' (0x25) opens Define Keys screen; binding 6 keys returns to
  // Config screen
  const auto temp_dir = std::filesystem::temp_directory_path() /
                        "test_comic2_startup_player_menu";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);
  state.ui.persistence_dir = temp_dir;

  comic2::InputState press_k{};
  press_k.sdl_keyboard_active = true;
  press_k.any_key_pressed = true;
  press_k.last_dos_scancode = 0x25U;
  comic2::update_game_lifecycle(state, press_k);
  expect(state.ui.key_rebinding_active,
         "Pressing K on Config screen must enter Define Keys screen");
  comic2::render_game_lifecycle_frame(surface, state);
  for (std::uint8_t sc :
       {std::uint8_t(0x4B), std::uint8_t(0x4D), std::uint8_t(0x48),
        std::uint8_t(0x50), std::uint8_t(0x39), std::uint8_t(0x52)}) {
    comic2::InputState bind_key{};
    bind_key.sdl_keyboard_active = true;
    bind_key.any_key_pressed = true;
    bind_key.last_dos_scancode = sc;
    comic2::update_game_lifecycle(state, bind_key);
  }
  expect(!state.ui.key_rebinding_active &&
             state.ui.lifecycle_state == comic2::GameLifecycleState::Intro,
         "Completing 6 key bindings must finish Define Keys");

  // Pressing any other key on Config screen advances to Menu with the Player
  // Save Slot menu active (NOT the 6-world stage selection menu!)
  comic2::update_game_lifecycle(state, any_key);
  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Menu,
         "Pressing any other key on Config screen must advance to Menu");
  expect(state.ui.player_slot_menu_active,
         "Menu after Config screen must open the Player Save Slot menu");
  expect(state.ui.selected_option_index == 6U &&
             state.ui.option_labels[6] == "ENTER A NEW PLAYER",
         "Empty player roster must highlight 'ENTER A NEW PLAYER'");

  surface.clear(0x00);
  comic2::render_game_lifecycle_frame(surface, state);

  // Press Enter (0x1C) on 'ENTER A NEW PLAYER' to begin inline name entry, type
  // "COMIC", and press Enter (0x1C) to save the new player slot
  comic2::InputState press_enter{};
  press_enter.sdl_keyboard_active = true;
  press_enter.any_key_pressed = true;
  press_enter.last_dos_scancode = 0x1CU;
  comic2::update_game_lifecycle(state, press_enter);
  expect(state.ui.editing_player_name && state.ui.selected_option_index == 0U,
         "Confirming 'ENTER A NEW PLAYER' must start inline name editing on "
         "slot 0");

  for (std::uint8_t sc :
       {std::uint8_t(0x2E), std::uint8_t(0x18), std::uint8_t(0x32),
        std::uint8_t(0x17), std::uint8_t(0x2E)}) { // C-O-M-I-C
    comic2::InputState type_key{};
    type_key.sdl_keyboard_active = true;
    type_key.any_key_pressed = true;
    type_key.last_dos_scancode = sc;
    comic2::update_game_lifecycle(state, type_key);
  }
  comic2::update_game_lifecycle(state, press_enter);
  expect(!state.ui.editing_player_name &&
             state.dos_config.player_names[0] == "COMIC" &&
             state.ui.selected_option_index == 0U,
         "Pressing Enter after typing name must create player 'COMIC' in slot "
         "0");

  // Menu music (DS:0x9D3F) must be playing while in Menu
  expect(state.audio.sound.is_playing && state.audio.sound.stream_offset ==
                                             comic2::kSoundOffsetMainMenuTheme,
         "MainMenuTheme must be playing while in player selection Menu");

  // Confirming slot 0 ("COMIC") stops menu music, loads GAME.001 (Level 0
  // Room 0 at authentic spawn x=568, y=80, camera_x=472, camera_y=16), displays
  // the FRPAK.001 game UI first, and then blits the 208x160 gameplay window
  comic2::update_game_lifecycle(state, press_enter);
  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay &&
             state.current_level == 0U && state.current_room == 0U,
         "Selecting player slot 0 must enter Gameplay at Level 0 Room 0");
  expect(!state.audio.sound.is_playing,
         "Selecting a player save slot must stop the menu music (1000:5EEA)");
  expect(state.player.x == 568 && state.player.y == 80,
         "New player save slot must spawn at authentic Level 0 Room 0 position "
         "(568, 80)");
  expect(state.camera_x == 472 && state.camera_y == 16,
         "Initial camera must center on Comic starting position (camera_x = "
         "568 - 96 = 472, camera_y = 80 - 64 = 16)");
  expect(state.player.fireball_meter_counter == 0U &&
             state.player.shield_meter_subbars == 0U &&
             state.player.shield_fill_countdown == 12U,
         "Room entry must initialize [0x8ea]=0, [0x8eb]=0, and [0x8ed]=12 "
         "(1000:227b..2281)");
  expect(state.ui.gameplay_ui_pre_blit_ticks == 1U &&
             state.ui.gameplay_initial_spawn_pending,
         "Selecting player save slot must stage 1-tick FRPAK.001 UI pre-blit "
         "before gameplay window blit");

  // Frame 1 in Gameplay: displays the FRPAK.001 game UI + HUD before the room
  // tilemap/player overwrites the 208x160 playfield window
  comic2::EgaPlanarSurface ui_first_surface(320, 200);
  ui_first_surface.clear(0x00);
  comic2::render_game_lifecycle_frame(ui_first_surface, state);
  expect(state.ui.gameplay_ui_pre_blit_ticks == 0U,
         "First Gameplay frame must consume gameplay_ui_pre_blit_ticks");

  // Frame 2 in Gameplay: blits the 208x160 gameplay window with the player at
  // the starting position (568, 80) before physics moves the player
  comic2::update_game_lifecycle(state, comic2::InputState{});
  expect(!state.ui.gameplay_initial_spawn_pending && state.player.x == 568 &&
             state.player.y == 80,
         "Initial gameplay window blit frame must hold player at starting "
         "position (568, 80)");
  comic2::EgaPlanarSurface gameplay_surface(320, 200);
  gameplay_surface.clear(0x00);
  comic2::render_game_lifecycle_frame(gameplay_surface, state);

  bool playfield_changed = false;
  for (std::size_t y = comic2::kPlayfieldY;
       y < comic2::kPlayfieldY + comic2::kPlayfieldHeight && !playfield_changed;
       ++y) {
    for (std::size_t x_byte = comic2::kPlayfieldX / 8U;
         x_byte < (comic2::kPlayfieldX + comic2::kPlayfieldWidth) / 8U;
         ++x_byte) {
      for (std::size_t plane = 0; plane < comic2::EgaPlanarSurface::kPlaneCount;
           ++plane) {
        if (ui_first_surface.get_plane_byte(plane, x_byte, y) !=
            gameplay_surface.get_plane_byte(plane, x_byte, y)) {
          playfield_changed = true;
          break;
        }
      }
    }
  }
  expect(playfield_changed,
         "Second Gameplay frame must overwrite the 208x160 playfield cutout "
         "with the room tilemap and player at the starting position");

  std::filesystem::remove_all(temp_dir);
}

void test_player_slot_load_snaps_unaligned_x_to_8px_grid() {
  const auto temp_dir =
      std::filesystem::temp_directory_path() / "test_comic2_snap_unaligned_x";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);

  comic2::RuntimeState saved = comic2::make_default_runtime_state();
  saved.current_level = 0U;
  saved.current_room = 0U;
  saved.player.x = 727;
  saved.player.y = 240;
  expect(comic2::savegame_write_slot_file(saved, temp_dir, 1U),
         "writing legacy unaligned save slot must succeed");

  // Direct savegame load preserves and floor-snaps the saved coordinate.
  comic2::RuntimeState direct_loaded = comic2::make_default_runtime_state();
  expect(comic2::savegame_read_slot_file(direct_loaded, temp_dir, 1U),
         "direct savegame_read_slot_file must succeed");
  expect(direct_loaded.player.x == 720,
         "loading an unaligned savegame player.x (727) must floor-snap to "
         "8-px grid (720)");

  // Selecting a player slot via the Menu applies DOS 1000:1761..17BC spawn
  // checkpoint resolution instead of spawning at stale saved coordinates.
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.ui.lifecycle_enabled = true;
  state.ui.lifecycle_state = comic2::GameLifecycleState::Menu;
  state.ui.player_slot_menu_active = true;
  state.ui.persistence_dir = temp_dir;
  state.dos_config.player_count = 1U;
  state.dos_config.player_names[0] = "LEGACY";
  state.ui.selected_option_index = 0U;

  comic2::InputState press_enter{};
  press_enter.sdl_keyboard_active = true;
  press_enter.any_key_pressed = true;
  press_enter.last_dos_scancode = 0x1CU;
  expect(comic2::update_game_lifecycle(state, press_enter),
         "selecting legacy player slot must enter gameplay");
  expect(state.ui.lifecycle_state == comic2::GameLifecycleState::Gameplay,
         "lifecycle state must become Gameplay");
  expect(state.current_level == 0U && state.current_room == 0U &&
             state.player.x == 568 && state.player.y == 80 &&
             state.room_entrance_x == 568 && state.room_entrance_y == 80,
         "selecting an early player slot must spawn at authentic DOS "
         "checkpoint (Level 0 Room 0, x=568, y=80)");

  // Also verify ui_select_world_or_save_slot floor-snaps near right edge
  // (1015 -> 1008 so a 16-px hitbox stays within a 1024-wide room).
  comic2::RuntimeState edge_saved = comic2::make_default_runtime_state();
  edge_saved.current_level = 0U;
  edge_saved.current_room = 0U;
  edge_saved.player.x = 1015;
  edge_saved.player.y = 240;
  expect(comic2::savegame_write_slot_file(edge_saved, temp_dir, 2U),
         "writing slot 2 unaligned save must succeed");

  comic2::RuntimeState world_state = comic2::make_default_runtime_state();
  world_state.ui.persistence_dir = temp_dir;
  expect(comic2::ui_select_world_or_save_slot(world_state, 2U),
         "ui_select_world_or_save_slot must load slot 2 snapshot");
  expect(world_state.player.x == 1008,
         "ui_select_world_or_save_slot must floor-snap player.x (1015) to "
         "8-px grid (1008)");

  std::filesystem::remove_all(temp_dir);
}

void test_authentic_game_entry_spawn_checkpoints() {
  const auto temp_dir = std::filesystem::temp_directory_path() /
                        "test_comic2_authentic_entry_spawn";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);

  auto make_saved_state =
      [](std::int16_t saved_x, std::int16_t saved_y, std::uint16_t saved_level,
         std::uint16_t saved_room, std::uint8_t story_progress,
         bool facing_right = true) {
        comic2::RuntimeState s = comic2::make_default_runtime_state();
        s.player.x = saved_x;
        s.player.y = saved_y;
        s.player.facing_right = facing_right;
        s.player.animation_state = 1U;
        s.current_level = saved_level;
        s.current_room = saved_room;
        s.story_script_progress = story_progress;
        return s;
      };

  auto run_slot_menu_entry = [&](const comic2::RuntimeState &saved_state) {
    expect(comic2::savegame_write_slot_file(saved_state, temp_dir, 1U),
           "writing checkpoint test save slot must succeed");
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.ui.lifecycle_enabled = true;
    state.ui.lifecycle_state = comic2::GameLifecycleState::Menu;
    state.ui.player_slot_menu_active = true;
    state.ui.persistence_dir = temp_dir;
    state.dos_config.player_count = 1U;
    state.dos_config.player_names[0] = "COMIC";
    state.ui.selected_option_index = 0U;
    state.player.is_swimming = true;

    comic2::InputState press_enter{};
    press_enter.sdl_keyboard_active = true;
    press_enter.any_key_pressed = true;
    press_enter.last_dos_scancode = 0x1CU;
    expect(comic2::update_game_lifecycle(state, press_enter),
           "selecting player slot must transition to Gameplay");
    return state;
  };

  // 1. Early save (x=728, y=240, level=0, room=0, progress=0 -> 0xFF on disk)
  // -> outside base: Level 0, Room 0, (568, 80)
  {
    const auto saved = make_saved_state(728, 240, 0U, 0U, 0U);
    const auto state = run_slot_menu_entry(saved);
    expect(state.current_level == 0U && state.current_room == 0U &&
               state.player.x == 568 && state.player.y == 80 &&
               state.room_entrance_x == 568 && state.room_entrance_y == 80 &&
               state.story_script_progress == 0U && !state.player.is_swimming,
           "early save must spawn at Level 0 Room 0 (568, 80) with "
           "story_script_progress=0 and swimming cleared");
  }

  // 2. Mid-early save (level=0, room=0, progress=2, facing left)
  // -> Level 0 Room 0 (568, 80), preserving progress=2 and facing
  {
    const auto saved = make_saved_state(568, 80, 0U, 0U, 2U, false);
    const auto state = run_slot_menu_entry(saved);
    expect(state.current_level == 0U && state.current_room == 0U &&
               state.player.x == 568 && state.player.y == 80 &&
               state.story_script_progress == 2U && !state.player.facing_right,
           "mid-early save (progress=2) must spawn at Level 0 Room 0 "
           "(568, 80) and preserve story_script_progress=2 and facing");
  }

  // 3. Stage 4-5 before Temple (Level 5 Room 3) -> Level 0 Room 0 (568, 80)
  {
    const auto s1 = run_slot_menu_entry(make_saved_state(320, 128, 5U, 2U, 4U));
    expect(s1.current_level == 0U && s1.current_room == 0U &&
               s1.player.x == 568 && s1.player.y == 80 &&
               s1.story_script_progress == 4U,
           "progress=4 at (5,2) must spawn at Level 0 Room 0 (568, 80)");

    const auto s2 = run_slot_menu_entry(make_saved_state(320, 128, 4U, 9U, 5U));
    expect(s2.current_level == 0U && s2.current_room == 0U &&
               s2.player.x == 568 && s2.player.y == 80 &&
               s2.story_script_progress == 5U,
           "progress=5 at (4,9) must spawn at Level 0 Room 0 (568, 80)");
  }

  // 4. Temple hub reached (Level 5 Room 3 or beyond, progress 4-5)
  // -> Level 5 Room 3 (648, 112)
  {
    const auto s1 = run_slot_menu_entry(make_saved_state(320, 128, 5U, 3U, 4U));
    expect(s1.current_level == 5U && s1.current_room == 3U &&
               s1.player.x == 648 && s1.player.y == 112 &&
               s1.room_entrance_x == 648 && s1.room_entrance_y == 112 &&
               s1.story_script_progress == 4U,
           "progress=4 at (5,3) must spawn at Level 5 Room 3 (648, 112)");

    const auto s2 = run_slot_menu_entry(make_saved_state(320, 128, 6U, 0U, 5U));
    expect(s2.current_level == 5U && s2.current_room == 3U &&
               s2.player.x == 648 && s2.player.y == 112 &&
               s2.room_entrance_x == 648 && s2.room_entrance_y == 112 &&
               s2.story_script_progress == 5U,
           "progress=5 at (6,0) must spawn at Level 5 Room 3 (648, 112)");
  }

  // 5. Endgame (progress >= 6) -> Level 0 Room 7 (152, 80)
  {
    const auto s = run_slot_menu_entry(make_saved_state(648, 112, 5U, 3U, 6U));
    expect(s.current_level == 0U && s.current_room == 7U && s.player.x == 152 &&
               s.player.y == 80 && s.room_entrance_x == 152 &&
               s.room_entrance_y == 80 && s.story_script_progress == 6U,
           "progress=6 must spawn at Level 0 Room 7 (152, 80)");
  }

  std::filesystem::remove_all(temp_dir);
}

void test_hud_key_icon_and_door_lock_ptr_mapping() {
  struct MappingCase {
    std::uint16_t lock_ptr;
    std::uint8_t expected_key;
  };
  constexpr std::array<MappingCase, 14> kCases = {{
      {0x0253U, 0U},
      {0x0257U, 0U},
      {0x0263U, 1U},
      {0x0267U, 1U},
      {0x025FU, 2U},
      {0x026BU, 2U},
      {0x025BU, 3U},
      {0x026FU, 4U},
      {0x0273U, 5U},
      {0x0277U, 6U},
      {0x027BU, 7U},
      {0x027FU, 8U},
      {0x0283U, 9U},
      {0x028BU, 10U},
  }};
  for (const auto &c : kCases) {
    const auto mapped = comic2::key_index_for_door_lock_ptr(c.lock_ptr);
    expect(mapped.has_value() && *mapped == c.expected_key,
           "door lock pointer must map to its authentic key index");
    expect(comic2::get_door_lock_overlay_image(c.lock_ptr) ==
               comic2::get_hud_key_icon_image(c.expected_key),
           "door lock overlay image must match key icon image");
  }
  expect(!comic2::key_index_for_door_lock_ptr(0x0287U).has_value(),
         "DS:0x0287 must not map to Blue Team Key (10)");
  expect(!comic2::key_index_for_door_lock_ptr(0U).has_value() &&
             !comic2::key_index_for_door_lock_ptr(0x1234U).has_value(),
         "unknown door lock pointers must return nullopt");

  const auto &prohibited = comic2::get_door_lock_overlay_image(0x0287U);
  expect(prohibited.width_bytes == 2U && prohibited.height_rows == 16U &&
             prohibited.planes[0].size() == 32U &&
             prohibited.planes[1].size() == 32U &&
             prohibited.planes[2].size() == 32U &&
             prohibited.planes[3].size() == 32U,
         "DS:0x0287 must return a 16x16 4-plane overlay image");
  expect(!(prohibited == comic2::get_hud_key_icon_image(10U)),
         "DS:0x0287 prohibited icon must be distinct from Blue Team Key");
  bool saw_red_pixel = false;
  for (std::size_t i = 0; i < 32U; ++i) {
    expect(prohibited.planes[0][i] == 0U && prohibited.planes[1][i] == 0U &&
               prohibited.planes[2][i] == prohibited.planes[3][i],
           "DS:0x0287 prohibited icon must use authentic bright red (0x0C)");
    if (prohibited.planes[2][i] != 0U) {
      saw_red_pixel = true;
    }
  }
  expect(saw_red_pixel, "DS:0x0287 prohibited icon must contain red pixels");

  const auto &bad0 = comic2::get_door_lock_overlay_image(0U);
  const auto &bad1 = comic2::get_door_lock_overlay_image(0x1234U);
  expect(bad0.width_bytes == 0U && bad0.height_rows == 0U &&
             bad1.width_bytes == 0U && bad1.height_rows == 0U,
         "unknown door lock pointers must return an empty overlay image");

  for (std::size_t i = 0; i < 11U; ++i) {
    const auto &img = comic2::get_hud_key_icon_image(i);
    expect(img.width_bytes == 2U && img.height_rows == 16U &&
               img.planes[0].size() == 32U && img.planes[1].size() == 32U &&
               img.planes[2].size() == 32U && img.planes[3].size() == 32U,
           "key icon index 0..10 must return a 16x16 4-plane image");
  }
  const auto &oob = comic2::get_hud_key_icon_image(11U);
  expect(oob.width_bytes == 0U && oob.height_rows == 0U,
         "out-of-range key icon index must return an empty image");
}

void test_hud_mode_indicator_lights_only_selected_tool() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.bezel_frame = comic2::Ega4PlaneImage{};
  state.player.pickaxe_equipped = true;
  state.player.jetpack_equipped = true;
  state.player.wand_equipped = true;

  constexpr std::array<std::size_t, 4> kRowY = {0x5EU, 0x77U, 0x90U, 0xA9U};
  for (std::uint8_t mode = 0U; mode < 4U; ++mode) {
    state.player.active_action_mode = mode;
    state.ui.active_mode_mask = static_cast<std::uint8_t>(1U << mode);
    state.player.active_mode_effect = 0U;

    comic2::EgaPlanarSurface surface(320, 200);
    surface.clear(0x00);
    comic2::hud_update_mode_icons(surface, state);

    for (std::size_t row = 0; row < 4U; ++row) {
      const std::uint8_t plane3 =
          surface.get_plane_byte(3U, 256U / 8U, kRowY[row]);
      const std::uint8_t expected = (row == mode) ? 0xBFU : 0xA0U;
      expect(plane3 == expected,
             "HUD mode indicator must light only the selected tool row");
    }

    // Also verify fallback to active_action_mode when masks are zero.
    state.ui.active_mode_mask = 0U;
    state.player.active_mode_effect = 0U;
    surface.clear(0x00);
    comic2::hud_update_mode_icons(surface, state);
    for (std::size_t row = 0; row < 4U; ++row) {
      const std::uint8_t plane3 =
          surface.get_plane_byte(3U, 256U / 8U, kRowY[row]);
      const std::uint8_t expected = (row == mode) ? 0xBFU : 0xA0U;
      expect(plane3 == expected,
             "HUD mode indicator must fall back to active_action_mode only");
    }
  }
}

void test_esc_pause_and_q_quit_save_prompt_flow() {
  const auto temp_dir =
      std::filesystem::temp_directory_path() / "test_comic2_esc_pause_quit";
  std::filesystem::remove_all(temp_dir);
  std::filesystem::create_directories(temp_dir);

  auto make_gameplay_state = [&]() {
    comic2::RuntimeState s = comic2::make_default_runtime_state();
    s.ui.lifecycle_enabled = true;
    s.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;
    s.ui.persistence_dir = temp_dir;
    s.ui.active_player_slot = 1U;
    s.dos_config.player_count = 1U;
    s.dos_config.player_names[0] = "COMIC";
    s.dos_config.player_awards[0] = 1U;
    s.dos_config.records[4] = 1U;
    s.player.firepower = 2U;
    s.player.pickaxe_equipped = true;
    s.player.key_mask = 1U; // Green Base Key
    for (auto &rec : s.world_items) {
      rec.flags = 0x0F00U; // mark uncollected
    }
    s.player.x = 128;
    s.player.y = 96;
    s.player.is_physics_active = true;
    return s;
  };

  comic2::GameDispatcher dispatcher = comic2::make_default_game_dispatcher();

  // 1. Medal calculation strictly matches DOS 1000:63AE..6474
  {
    auto s = make_gameplay_state();
    // Non-DOS equipped flags / key_mask must NOT award medals when the
    // persistent record table marks items uncollected.
    s.player.boots_equipped = true;
    s.player.corkscrew_equipped = true;
    s.player.ice_cleats_equipped = true;
    s.player.pinwheel_equipped = true;
    s.player.wand_equipped = true;
    expect(comic2::compute_dos_medal_count(s) == 3U,
           "Medal count should be firepower(2) + pickaxe(1) = 3 (no key_mask "
           "or equipped-bool fallbacks)");

    // Signed DS:0x0220 check (1000:643C..6441): 0xFF and 0x80 are negative.
    s.story_script_progress = 0xFFU;
    expect(comic2::compute_dos_medal_count(s) == 3U,
           "Negative story_script_progress (0xFF) must not award medal");
    s.story_script_progress = 0x80U;
    expect(comic2::compute_dos_medal_count(s) == 3U,
           "Negative story_script_progress (0x80) must not award medal");

    s.world_items[123].flags = 0x0080U;        // Magic crystal collected
    s.world_items[73].sprite_offset = 0xB094U; // Jumping boots transformed
    s.world_items[73].flags = 0x0080U;         // Jumping boots collected
    s.story_script_progress = 4U;
    s.player.jetpack_equipped = true;
    expect(comic2::compute_dos_medal_count(s) == 7U,
           "Medal count should include crystal(1), boots(1), jetpack(1), and "
           "progress>=4(1)");

    // Stale/all-zero raw save bytes must never override hydrated world_items.
    s.savegame_mapped_objects_raw.assign(comic2::kDosMappedObjectsBytes, 0U);
    expect(comic2::compute_dos_medal_count(s) == 7U,
           "compute_dos_medal_count must read canonical world_items, not "
           "all-zero raw save bytes");

    // Mutating world_items updates medals immediately even when mapped_objects
    // is cleared or stale.
    s.mapped_objects.clear();
    s.world_items[148].flags = 0x0080U;
    expect(comic2::compute_dos_medal_count(s) == 8U,
           "compute_dos_medal_count must reflect world_items mutations "
           "independently of mapped_objects");
  }

  // 2. ESC pauses gameplay, plays ModalPrompt, freezes dispatcher, ESC resumes
  // and runs that frame's tick (DOS 1000:39D4..39DA -> 1000:2728 -> 2794+)
  {
    auto s = make_gameplay_state();
    const std::uint8_t initial_fc = s.player.frame_counter;
    comic2::InputState esc{};
    esc.sdl_keyboard_active = true;
    esc.any_key_pressed = true;
    esc.last_dos_scancode = 0x01U;

    expect(comic2::update_game_lifecycle(s, esc, &dispatcher),
           "ESC in gameplay must keep game running");
    expect(s.ui.gameplay_paused && s.ui.modal_active,
           "ESC must pause gameplay and show pause modal");
    expect(s.ui.modal_prompt == "   GAME PAUSED   \nPRESS (Q) TO QUIT",
           "Pause modal text must match DOS DS:0x962C");
    expect(s.ui.modal_width_cells == 19U && s.ui.modal_height_cells == 4U,
           "Pause modal size must match DOS 19x4 box");
    expect(!s.audio.pending_events.empty() &&
               s.audio.pending_events.back() == comic2::AudioEvent::ModalPrompt,
           "Pause must queue AudioEvent::ModalPrompt (DS:0xAAC0)");
    expect(s.player.frame_counter == initial_fc,
           "Entering pause must not execute a gameplay tick");

    // Non-ESC / non-Q key while paused keeps game paused and frozen
    comic2::InputState other{};
    other.sdl_keyboard_active = true;
    other.any_key_pressed = true;
    other.right_pressed = true;
    other.last_dos_scancode = 0x4DU;
    comic2::update_game_lifecycle(s, other, &dispatcher);
    expect(s.ui.gameplay_paused && s.player.frame_counter == initial_fc,
           "Movement keys while paused must not advance gameplay");

    // ESC resumes gameplay and runs that frame's tick
    comic2::update_game_lifecycle(s, esc, &dispatcher);
    expect(!s.ui.gameplay_paused && !s.ui.modal_active &&
               s.player.frame_counter == initial_fc + 1U,
           "ESC while paused must resume gameplay and run that frame's tick");
  }

  // 2b. run_render_loop must not count the pause-enter frame as ticked
  {
    auto s = make_gameplay_state();
    s.ui.lifecycle_enabled = true;
    s.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;
    comic2::MemoryFramePresenter presenter;
    ScopedEnvVar force_env("COMIC2_FORCE_ENV_INPUT", "1");
    ScopedEnvVar scancode_env("COMIC2_INPUT_SCANCODE", "0x01");
    const auto summary = comic2::run_render_loop(
        s, dispatcher, presenter, 1, std::chrono::milliseconds(0), nullptr);
    expect(s.ui.gameplay_paused,
           "run_render_loop ESC frame must enter gameplay pause");
    expect(summary.ticks_processed == 0U && s.cheats.tick_counter == 0U,
           "run_render_loop must not count unticked pause-enter frame");
  }

  // 3. ESC -> Q -> DO NOT SAVE does not write disk and returns to Menu
  {
    auto s = make_gameplay_state();
    // Seed FR.CFG on disk just like ui_enter_new_player does (1000:5E6D reloads
    // FR.CFG when returning to the Game Selection menu).
    expect(comic2::cfg_save_options_file(s, temp_dir / "FR.CFG"),
           "Seeding initial FR.CFG must succeed");
    const auto initial_cfg_bytes = comic2::load_file_bytes(temp_dir / "FR.CFG");
    expect(initial_cfg_bytes.has_value(), "Seeded FR.CFG must be readable");

    comic2::InputState esc{};
    esc.sdl_keyboard_active = true;
    esc.any_key_pressed = true;
    esc.last_dos_scancode = 0x01U;
    comic2::InputState press_q{};
    press_q.sdl_keyboard_active = true;
    press_q.any_key_pressed = true;
    press_q.last_dos_scancode = 0x10U;

    comic2::update_game_lifecycle(s, esc, &dispatcher);
    comic2::update_game_lifecycle(s, press_q, &dispatcher);
    expect(s.ui.lifecycle_state == comic2::GameLifecycleState::Save &&
               s.ui.quit_save_prompt_active && !s.ui.gameplay_paused,
           "Q from pause must enter quit save prompt");
    expect(s.ui.quit_earned_medals == 3U && s.ui.quit_medal_delta == 2U,
           "Quit save prompt must compute earned medals and delta");
    expect(s.ui.save_option_index == 0U,
           "Default quit save selection must be SAVE GAME (0)");
    expect(!std::filesystem::exists(temp_dir / "GAME.001"),
           "Entering quit save prompt must NOT write GAME.001 yet");
    expect(comic2::load_file_bytes(temp_dir / "FR.CFG") == initial_cfg_bytes,
           "Entering quit save prompt must NOT modify FR.CFG");

    // Render quit save prompt and verify border (0x09), medal banner (0x0E),
    // text (0x07), and selected highlight (0x0A) are present.
    comic2::EgaPlanarSurface surface(320, 200);
    comic2::render_game_lifecycle_frame(surface, s);
    bool saw_border = false, saw_medal = false, saw_text = false,
         saw_sel = false;
    for (std::size_t y = 0; y < 200U; ++y) {
      for (std::size_t x = 0; x < 320U; ++x) {
        const std::size_t xb = x / 8U;
        const std::uint8_t bit = static_cast<std::uint8_t>(7U - (x % 8U));
        std::uint8_t c = 0U;
        for (std::size_t p = 0; p < 4U; ++p) {
          c |= static_cast<std::uint8_t>(
              ((surface.get_plane_byte(p, xb, y) >> bit) & 1U) << p);
        }
        saw_border = saw_border || (c == 0x09U);
        saw_medal = saw_medal || (c == 0x0EU);
        saw_text = saw_text || (c == 0x07U);
        saw_sel = saw_sel || (c == 0x0AU);
      }
    }
    expect(saw_border && saw_medal && saw_text && saw_sel,
           "Quit save prompt must render border, medal banner, text, and "
           "selected option");

    // Down selects DO NOT SAVE (1), Enter returns to Menu without writing
    comic2::InputState down{};
    down.sdl_keyboard_active = true;
    down.any_key_pressed = true;
    down.last_dos_scancode = 0x50U;
    comic2::update_game_lifecycle(s, down, &dispatcher);
    expect(s.ui.save_option_index == 1U, "Down must select DO NOT SAVE (1)");

    comic2::InputState enter{};
    enter.sdl_keyboard_active = true;
    enter.any_key_pressed = true;
    enter.last_dos_scancode = 0x1CU;
    comic2::update_game_lifecycle(s, enter, &dispatcher);
    expect(s.ui.lifecycle_state == comic2::GameLifecycleState::Menu &&
               s.ui.player_slot_menu_active && !s.ui.quit_save_prompt_active,
           "DO NOT SAVE must return to Game Selection menu");
    expect(s.dos_config.player_awards[0] == 1U,
           "DO NOT SAVE must not update player_awards");
    expect(!std::filesystem::exists(temp_dir / "GAME.001"),
           "DO NOT SAVE must not write GAME.001");
    expect(comic2::load_file_bytes(temp_dir / "FR.CFG") == initial_cfg_bytes,
           "DO NOT SAVE must not modify FR.CFG");
  }

  // 3b. Rebound keys on quit-save prompt follow DOS 1000:615C..61C7 strictly
  {
    auto s = make_gameplay_state();
    s.key_bindings.up = 0x11U;   // W
    s.key_bindings.down = 0x1FU; // S
    s.key_bindings.jump = 0x2CU; // Z
    s.key_bindings.fire = 0x2DU; // X

    auto send = [&](std::uint8_t sc) {
      comic2::InputState in{};
      in.sdl_keyboard_active = true;
      in.any_key_pressed = true;
      in.last_dos_scancode = sc;
      comic2::update_game_lifecycle(s, in, &dispatcher);
    };

    send(0x01U); // pause
    send(0x10U); // quit -> save prompt (default index 0)
    expect(s.ui.quit_save_prompt_active && s.ui.save_option_index == 0U,
           "Rebound-key test must start at SAVE GAME (0)");

    send(0x50U); // old raw Down must be ignored
    expect(s.ui.save_option_index == 0U,
           "Unbound raw Down (0x50) must be ignored after rebinding");
    send(0x39U); // old raw Space must be ignored
    send(0x52U); // old raw Ins must be ignored
    expect(s.ui.quit_save_prompt_active,
           "Unbound raw Space/Ins (0x39/0x52) must be ignored after rebinding");

    send(0x1FU); // rebound Down (S)
    expect(s.ui.save_option_index == 1U,
           "Rebound Down must select DO NOT SAVE (1)");
    send(0x48U); // old raw Up must be ignored
    expect(s.ui.save_option_index == 1U,
           "Unbound raw Up (0x48) must be ignored after rebinding");
    send(0x11U); // rebound Up (W)
    expect(s.ui.save_option_index == 0U,
           "Rebound Up must select SAVE GAME (0)");

    send(0x1FU); // rebound Down -> DO NOT SAVE so we don't write files
    send(0x2CU); // rebound Jump confirms
    expect(s.ui.lifecycle_state == comic2::GameLifecycleState::Menu &&
               !s.ui.quit_save_prompt_active,
           "Rebound Jump must confirm quit-save prompt");
  }

  // 4. ESC -> Q -> ESC cancels without saving and returns to Menu
  {
    auto s = make_gameplay_state();
    comic2::InputState esc{};
    esc.sdl_keyboard_active = true;
    esc.any_key_pressed = true;
    esc.last_dos_scancode = 0x01U;
    comic2::InputState press_q{};
    press_q.sdl_keyboard_active = true;
    press_q.any_key_pressed = true;
    press_q.last_dos_scancode = 0x10U;

    comic2::update_game_lifecycle(s, esc, &dispatcher);
    comic2::update_game_lifecycle(s, press_q, &dispatcher);
    comic2::update_game_lifecycle(s, esc, &dispatcher);
    expect(s.ui.lifecycle_state == comic2::GameLifecycleState::Menu &&
               s.ui.player_slot_menu_active && !s.ui.quit_save_prompt_active,
           "ESC in quit save prompt must return to Menu without saving");
    expect(!std::filesystem::exists(temp_dir / "GAME.001"),
           "ESC cancel must not write GAME.001");
  }

  // 5. ESC -> Q -> SAVE GAME updates awards, persists files, returns to Menu
  {
    auto s = make_gameplay_state();
    comic2::InputState esc{};
    esc.sdl_keyboard_active = true;
    esc.any_key_pressed = true;
    esc.last_dos_scancode = 0x01U;
    comic2::InputState press_q{};
    press_q.sdl_keyboard_active = true;
    press_q.any_key_pressed = true;
    press_q.last_dos_scancode = 0x10U;
    comic2::InputState enter{};
    enter.sdl_keyboard_active = true;
    enter.any_key_pressed = true;
    enter.last_dos_scancode = 0x1CU;

    comic2::update_game_lifecycle(s, esc, &dispatcher);
    comic2::update_game_lifecycle(s, press_q, &dispatcher);
    comic2::update_game_lifecycle(s, enter, &dispatcher);
    expect(s.ui.lifecycle_state == comic2::GameLifecycleState::Menu &&
               s.ui.player_slot_menu_active && !s.ui.quit_save_prompt_active,
           "SAVE GAME must return to Game Selection menu");
    expect(s.dos_config.player_awards[0] == 3U && s.dos_config.records[4] == 3U,
           "SAVE GAME must update player_awards and records[4]");
    expect(std::filesystem::exists(temp_dir / "GAME.001") &&
               std::filesystem::exists(temp_dir / "FR.CFG"),
           "SAVE GAME must write GAME.001 and FR.CFG");
    expect(!s.audio.pending_events.empty() &&
               s.audio.pending_events.back() == comic2::AudioEvent::MenuTheme,
           "Returning to Menu must queue AudioEvent::MenuTheme");
  }

  std::filesystem::remove_all(temp_dir);
}

void test_empty_player_slot_hides_orphaned_awards_and_save_uses_zero_based_award_slot() {
  // 1. Orphaned awards/records in an empty player slot must not render
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.dos_config.player_count = 1U;
    state.dos_config.player_names[0] = "GG";
    state.dos_config.player_awards[0] = 0U;
    state.dos_config.records[4] = 0U;
    state.dos_config.player_names[1].clear();
    state.dos_config.player_awards[1] = 2U;
    state.dos_config.records[5] = 2U;
    comic2::ui_init_player_slot_menu(state);

    expect(!comic2::ui_is_option_selectable(state, 1U),
           "Empty player slot 1 must not be selectable");

    comic2::EgaPlanarSurface surface(320, 200);
    surface.clear(0x00U);
    comic2::ui_render_option_list(surface, state);

    bool saw_row0_awards = false;
    for (std::size_t y = 44U; y < 52U; ++y) {
      for (std::size_t x = 200U; x < 216U; ++x) {
        if (read_surface_pixel_color(surface, x, y) == 0x0EU) {
          saw_row0_awards = true;
        }
      }
    }
    expect(saw_row0_awards,
           "Populated player slot 0 must still render its award count");

    bool saw_row1_artifact = false;
    for (std::size_t y = 60U; y < 76U; ++y) {
      for (std::size_t x = 200U; x < 304U; ++x) {
        if (read_surface_pixel_color(surface, x, y) != 0x00U) {
          saw_row1_artifact = true;
        }
      }
    }
    expect(!saw_row1_artifact,
           "Empty player slot 1 must not render orphaned awards or medals");
  }

  // 2. Non-quit GameLifecycleState::Save must map 1-based active_player_slot
  // (1 -> slot 0) when updating player_awards and records[4..8], using
  // compute_dos_medal_count rather than an ad-hoc formula.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.ui.lifecycle_enabled = true;
    state.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;
    state.ui.quit_save_prompt_active = false;
    state.dos_config.player_count = 1U;
    state.dos_config.player_names[0] = "GG";
    for (std::size_t slot = 1U; slot < 5U; ++slot) {
      state.dos_config.player_names[slot].clear();
    }
    state.ui.active_player_slot = 1U;
    state.player.firepower = 1U;
    state.player.jetpack_equipped = true;
    state.current_level = 5U; // must NOT inflate ad-hoc medal count

    const std::uint16_t expected_medals =
        comic2::compute_dos_medal_count(state);
    expect(expected_medals == 2U,
           "expected DOS medals = firepower(1)+jetpack(1)");
    expect(comic2::transition_game_lifecycle(state,
                                             comic2::GameLifecycleState::Save),
           "Gameplay -> Save transition must succeed");
    expect(state.dos_config.player_awards[0] == expected_medals &&
               state.dos_config.records[4] == expected_medals,
           "Save must record compute_dos_medal_count in slot 0 for "
           "active_player_slot=1");
    expect(state.dos_config.player_awards[1] == 0U &&
               state.dos_config.records[5] == 0U,
           "Save must not spill awards into empty slot 1");
  }

  // 3. ESC while inventory_bar_active must NOT open the pause modal.
  {
    comic2::RuntimeState s = comic2::make_default_runtime_state();
    s.ui.lifecycle_enabled = true;
    s.ui.lifecycle_state = comic2::GameLifecycleState::Gameplay;
    s.ui.inventory_bar_active = true;
    comic2::InputState esc{};
    esc.sdl_keyboard_active = true;
    esc.any_key_pressed = true;
    esc.last_dos_scancode = 0x01U;
    comic2::update_game_lifecycle(s, esc, nullptr);
    expect(!s.ui.gameplay_paused && !s.ui.modal_active &&
               s.ui.inventory_bar_active,
           "ESC while inventory_bar_active must not open pause modal");
  }
}

void test_stage5_r3_teleporter_panel_and_pad() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.current_level = 5U;
  state.current_room = 3U;
  state.story_script_progress = 4U;
  state.player.x = 0x280;
  state.player.y = 0x70;
  state.input.up_pressed = true;

  // Pedestal opens teleporter panel when progress < 5.
  expect(comic2::try_enter_doorway(state) && state.ui.teleporter_panel_active,
         "Stage 5 R3 pedestal must open 6-zone teleporter panel");

  // 2x3 grid navigation: default 1 (MAGIC) -> Right=2 (TIME) -> Down=5
  // (DREAMS) -> Left=4 (TECHNO) -> Up=1 (MAGIC) -> Left=0 (NATURE).
  state.selected_teleporter_world = 1U;
  state.input = comic2::InputState{.right_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.selected_teleporter_world == 2U, "Right from 1 -> 2");
  state.input = comic2::InputState{.right_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.selected_teleporter_world == 2U, "Right from 2 clamps at 2");
  state.input = comic2::InputState{.down_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.selected_teleporter_world == 5U, "Down from 2 -> 5");
  state.input = comic2::InputState{.left_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.selected_teleporter_world == 4U, "Left from 5 -> 4");
  state.input = comic2::InputState{.up_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.selected_teleporter_world == 1U, "Up from 4 -> 1");
  state.input = comic2::InputState{.left_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.selected_teleporter_world == 0U, "Left from 1 -> 0");

  // Render teleporter panel (verifies realm icon at (96, 76) and color 0x09).
  comic2::EgaPlanarSurface surface(320, 200);
  surface.clear(0x00U);
  comic2::render_teleporter_panel(surface, state);
  bool saw_icon_pixel = false;
  for (std::size_t y = 76U; y < 92U; ++y) {
    for (std::size_t x = 96U; x < 128U; ++x) {
      if (read_surface_pixel_color(surface, x, y) != 0U) {
        saw_icon_pixel = true;
      }
    }
  }
  expect(saw_icon_pixel,
         "render_teleporter_panel must blit realm icon at (96, 76)");
  bool saw_blue_text = false;
  for (std::size_t y = 90U; y < 98U; ++y) {
    for (std::size_t x = 136U; x < 184U; ++x) {
      if (read_surface_pixel_color(surface, x, y) == 0x09U) {
        saw_blue_text = true;
      }
    }
  }
  expect(saw_blue_text,
         "render_teleporter_panel must draw world name in color 0x09");

  // pause_pressed must NOT confirm/close the teleporter panel
  // (1000:670C..6725).
  state.input = comic2::InputState{.pause_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(state.ui.teleporter_panel_active,
         "pause_pressed must not confirm/close the teleporter panel");

  // Seed dirty transient state + 6/6 crystals, then confirm with Jump and
  // verify full spr_set_player_frame -> spr_animate_player reset semantics.
  state.player.x_vel = 5;
  state.player.y_vel = -7;
  state.player.is_airborne = true;
  state.player.is_hover_active = true;
  state.dropped_item_timer = 15U;
  state.player.overlay_ticks = 6U;
  state.player.overlay_active = true;
  state.screen_shake_ticks = 9U;
  state.player.pedestal_suppress = true;
  state.player.teleport_on_land = true;
  state.player.active_action_mode = 2U;
  state.projectiles.push_back(
      comic2::ProjectileState{.x = 10, .y = 10, .active = true});
  state.transient_tile_effects[0].type = 1U;
  state.player.fuel = 10U;
  state.player.fireball_meter_counter = 20U;
  state.player.shield_meter_subbars = 12U;
  constexpr std::array<std::size_t, 6> kCrystals = {123U, 148U, 164U,
                                                    175U, 214U, 222U};
  for (std::size_t idx : kCrystals) {
    state.world_items[idx].level = comic2::kCollectibleLevelCollected;
  }

  state.input = comic2::InputState{.jump_pressed = true};
  comic2::step_teleporter_panel(state);
  expect(
      !state.ui.teleporter_panel_active && state.player.x == 0x288 &&
          state.player.y == 0x70 && state.player.x_vel == 0 &&
          state.player.y_vel == 0 && !state.player.is_airborne &&
          !state.player.is_hover_active && state.dropped_item_timer == 0U &&
          state.player.overlay_ticks == 0U && !state.player.overlay_active &&
          state.screen_shake_ticks == 0U && !state.player.pedestal_suppress &&
          !state.player.teleport_on_land &&
          state.player.active_action_mode == 0U && state.projectiles.empty() &&
          state.transient_tile_effects[0].type == 0U &&
          state.player.fuel == 25U &&
          state.player.shield_fill_countdown == 12U &&
          state.player.fireball_meter_counter == 0U &&
          state.player.shield_meter_subbars == 0U &&
          state.story_script_progress == 5U,
      "confirming teleporter panel must execute full spr_set_player_frame "
      "-> spr_animate_player reset at (0x288, 0x70)");
  // Restore story_script_progress = 4 for the pad warp check below.
  state.story_script_progress = 4U;

  // Standing on pad (0x28, 0x60) with pedestal_suppress does NOT warp.
  state.room_grid.tile_w = 8U;
  state.room_grid.tile_h = 8U;
  state.room_grid.row_pointers = {0, 8, 16, 24, 32, 40, 48, 56};
  state.room_grid.tile_data.assign(64U, 0x50U);
  comic2::set_tile_at_coords(state.room_grid, 2U, 8U - 1U, 0x05U);
  // Put floor directly under y=0x60 -> feet at y=0x80 (row 8); expand grid.
  state.room_grid.tile_h = 10U;
  state.room_grid.row_pointers = {0, 8, 16, 24, 32, 40, 48, 56, 64, 72};
  state.room_grid.tile_data.assign(80U, 0x50U);
  comic2::set_tile_at_coords(state.room_grid, 2U, 8U, 0x05U);
  comic2::set_tile_at_coords(state.room_grid, 3U, 8U, 0x05U);
  state.player.x = 0x28;
  state.player.y = 0x60;
  state.player.pedestal_suppress = true;
  state.selected_teleporter_world = 0U; // NATURE -> Level 10
  state.flags.level_transition_pending = false;
  comic2::apply_grounded_physics_tick(state,
                                      comic2::make_original_dos_motion_config(),
                                      comic2::TileCollisionConfig{});
  expect(!state.flags.level_transition_pending,
         "pedestal_suppress must prevent immediate re-warp on (0x28, 0x60)");

  // Stepping off clears pedestal_suppress; returning triggers blocking
  // 20-frame TeleportBeamOut (0x97CC at tick 10, no Teleport 0x9834).
  state.player.x = 0x38;
  comic2::apply_grounded_physics_tick(state,
                                      comic2::make_original_dos_motion_config(),
                                      comic2::TileCollisionConfig{});
  expect(!state.player.pedestal_suppress,
         "stepping off (0x28, 0x60) must clear pedestal_suppress");

  state.player.x = 0x28;
  state.player.y = 0x60;
  state.audio.pending_events.clear();
  comic2::apply_grounded_physics_tick(state,
                                      comic2::make_original_dos_motion_config(),
                                      comic2::TileCollisionConfig{});
  expect(state.flags.level_transition_pending &&
             state.pending_room_transition.has_value() &&
             state.pending_room_transition->target_level == 10U &&
             state.pending_room_transition->target_room == 0U &&
             state.pending_room_transition->has_source_teleport_beam_out,
         "Stage 5 R3 pad (0x28, 0x60) must queue TeleportBeamOut to L10 R0");
  expect(std::find(state.audio.pending_events.begin(),
                   state.audio.pending_events.end(),
                   comic2::AudioEvent::Teleport) ==
             state.audio.pending_events.end(),
         "Stage 5 R3 pad must not queue AudioEvent::Teleport (0x9834)");
  comic2::handle_level_transition(state);
  expect(state.door_animation.phase ==
             comic2::DoorAnimationPhase::TeleportBeamOut,
         "pad transition must start DoorAnimationPhase::TeleportBeamOut");
  for (int t = 1; t <= 10; ++t) {
    comic2::handle_level_transition(state);
  }
  expect(std::find(state.audio.pending_events.begin(),
                   state.audio.pending_events.end(),
                   comic2::AudioEvent::TeleportBeamOut) !=
             state.audio.pending_events.end(),
         "TeleportBeamOut must queue AudioEvent::TeleportBeamOut at tick 10");
  for (int t = 11; t <= 20; ++t) {
    comic2::handle_level_transition(state);
  }
  expect(state.door_animation.phase == comic2::DoorAnimationPhase::None &&
             !state.flags.level_transition_pending,
         "TeleportBeamOut must complete after 20 ticks and load destination");

  // Pedestal is locked out when story_script_progress >= 5.
  state.story_script_progress = 5U;
  state.player.x = 0x280;
  state.player.y = 0x70;
  state.input.up_pressed = true;
  state.ui.teleporter_panel_active = false;
  expect(!comic2::try_enter_doorway(state) && !state.ui.teleporter_panel_active,
         "Stage 5 R3 pedestal must be locked when progress >= 5");
}

} // namespace

void run_ui_tests() {
  test_bcd_counter_helpers();
  test_hud_renders_counters_and_icons();
  test_hud_renders_mode_and_inventory_labels();
  test_hud_renders_mode_inventory_bits();
  test_modal_prompt_overlay_is_rendered();
  test_menu_state_machine_and_option_navigation();
  test_frpak002_title_screen_decode_and_render();
  test_frpak_intro_cutscenes_decode_and_progression();
  test_frpak007_victory_screen_decode_and_render();
  test_frdata0_menu_panel_decode();
  test_frdata1_menu_buttons_decode();
  test_ui_render_game_selection_panel_with_authentic_assets();
  test_load_ui_assets_helper();
  test_game_lifecycle_state_machine_transitions();
  test_game_lifecycle_update_and_rendering();
  test_game_lifecycle_gameplay_to_save_via_dispatcher_tick();
  test_game_lifecycle_gameplay_to_save_via_anchor_trigger();
  test_game_lifecycle_gameplay_renders_scene_and_menu_navigation();
  test_ui_render_game_selection_panel_rejects_oversized_or_malformed_bezel();
  test_phase16_fr_script_loading_and_message_extraction();
  test_phase16_ent_process_interaction_script_and_multi_step_dialog();
  test_phase16_framed_8x8_font_modal_rendering();
  test_phase16_hud_update_mode_icons_on_bezel();
  test_phase16_option_list_and_menu_panel_render_8x8_text_and_high_scores();
  test_phase16_interactive_player_slot_management_and_world_save_loading();
  test_phase16_interactive_key_rebinding_ui_and_input_handler();
  test_startup_demo_backstory_and_config_options_screens();
  test_player_slot_load_snaps_unaligned_x_to_8px_grid();
  test_authentic_game_entry_spawn_checkpoints();
  test_hud_key_icon_and_door_lock_ptr_mapping();
  test_hud_mode_indicator_lights_only_selected_tool();
  test_esc_pause_and_q_quit_save_prompt_flow();
  test_empty_player_slot_hides_orphaned_awards_and_save_uses_zero_based_award_slot();
  test_stage5_r3_teleporter_panel_and_pad();
}
