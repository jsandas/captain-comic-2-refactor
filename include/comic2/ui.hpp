#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "comic2/game_state.hpp"
#include "comic2/renderer.hpp"

namespace comic2 {

std::uint8_t bcd_increment(std::uint8_t value);
std::uint8_t bcd_decrement(std::uint8_t value);

void hud_render_overlay(EgaPlanarSurface &surface, const RuntimeState &state);
void hud_update_mode_icons(EgaPlanarSurface &surface,
                           const RuntimeState &state);
void ui_draw_framed_text_box_and_text(EgaPlanarSurface &surface,
                                      const std::vector<std::string> &lines,
                                      std::uint8_t width_cells = 0,
                                      std::uint8_t height_cells = 0,
                                      std::uint8_t border_color = 0x09U,
                                      std::uint8_t text_color = 0x07U);
void ui_render_modal_prompt(EgaPlanarSurface &surface,
                            const RuntimeState &state);
std::uint16_t compute_dos_medal_count(const RuntimeState &state);
void ui_render_quit_save_prompt(EgaPlanarSurface &surface,
                                const RuntimeState &state);
void ui_render_option_list(EgaPlanarSurface &surface,
                           const RuntimeState &state);
void ui_render_game_selection_panel(EgaPlanarSurface &surface,
                                    const RuntimeState &state);
void step_teleporter_panel(RuntimeState &state);
void render_teleporter_panel(EgaPlanarSurface &surface, RuntimeState &state);

bool ui_show_modal_prompt_wait_key(RuntimeState &state,
                                   const std::string &prompt,
                                   std::uint8_t awaited_key);
void ui_option_list_input_loop(RuntimeState &state, const InputState &input);
void ui_edit_selected_option_text(RuntimeState &state, const std::string &text);
bool ui_is_option_selectable(const RuntimeState &state,
                             std::size_t option_index);
void ui_select_next_valid_option(RuntimeState &state);
bool ui_select_prev_valid_option(RuntimeState &state);

void ui_init_player_slot_menu(RuntimeState &state);
bool ui_enter_new_player(RuntimeState &state, const std::string &player_name);
bool ui_retire_player(RuntimeState &state, std::size_t slot_index);
std::uint16_t world_selection_to_level(std::size_t world_index);
bool ui_select_world_or_save_slot(RuntimeState &state, std::size_t slot_index);

void ui_begin_key_rebinding(RuntimeState &state);
bool ui_submit_key_rebinding_scancode(RuntimeState &state,
                                      std::uint8_t dos_scancode);

// Authentic 16x16 HUD key icon (SEG_STACK) for one of the 11 keys. Returns an
// empty image for an out-of-range index.
const Ega4PlaneImage &get_hud_key_icon_image(std::size_t key_index);

// DS lock record pointer whose sprite is the prohibited/no-entry icon
// (SEG_STACK:0xB7B6). Never opens (blocked doorways, level-14 jetpack hint).
inline constexpr std::uint16_t kProhibitedLockPtr = 0x0287U;

// Overlay sprite id for the empty-fuel jetpack hint. This is the authentic
// SEG_STACK sprite pointer DOS passes to ent_destroy (1000:23b3), not a DS
// lock record; it shares the timed-overlay sprite id field with lock ptrs.
inline constexpr std::uint16_t kEmptyFuelHintPtr = 0xAABEU;

// Maps the 14 authentic key-bearing door lock record pointers
// (DS:0x0253..0x0283, 0x028B) to their authentic key icon index (0..10).
// Returns nullopt for DS:0x0287 (which displays the prohibited/no-entry icon
// SEG_STACK:0xB7B6) and unknown pointers.
std::optional<std::uint8_t> key_index_for_door_lock_ptr(std::uint16_t lock_ptr);

// Authentic 16x16 overlay sprite (SEG_STACK) for any of the 15 door lock
// record pointers (SEG_STACK:0xB7B6 for DS:0x0287, key icons 0..10 for the
// remaining 14). Returns an empty image for unknown pointers.
const Ega4PlaneImage &get_door_lock_overlay_image(std::uint16_t lock_ptr);

bool render_title_screen(EgaPlanarSurface &surface, const RuntimeState &state);
bool render_startup_demo_and_backstory(EgaPlanarSurface &surface,
                                       RuntimeState &state);
bool render_title_config_options_screen(EgaPlanarSurface &surface,
                                        RuntimeState &state);
bool play_intro_cinematic(EgaPlanarSurface &surface, RuntimeState &state);
bool event_finale_transition_sequence(EgaPlanarSurface &surface,
                                      RuntimeState &state);

class GameDispatcher;

GameLifecycleState get_game_lifecycle_state(const RuntimeState &state);
void set_game_lifecycle_state(RuntimeState &state,
                              GameLifecycleState next_state);
bool can_transition_game_lifecycle(GameLifecycleState current,
                                   GameLifecycleState next);
bool transition_game_lifecycle(RuntimeState &state,
                               GameLifecycleState next_state);
bool update_game_lifecycle(RuntimeState &state, const InputState &input,
                           const GameDispatcher *dispatcher = nullptr);
void render_game_lifecycle_frame(EgaPlanarSurface &surface,
                                 RuntimeState &state);

} // namespace comic2
