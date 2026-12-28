#include "comic2/entity_runtime.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

#include "comic2/audio.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/entity_physics.hpp"
#include "comic2/game_state.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"

namespace comic2 {

namespace {
constexpr std::uint8_t kInvulnerabilityTicks = 12;
[[maybe_unused]] constexpr std::uint16_t kBehaviorChaseValue = kBehaviorChase;
[[maybe_unused]] constexpr std::uint16_t kBehaviorBounceValue = kBehaviorBounce;
[[maybe_unused]] constexpr std::uint16_t kBehaviorJumpValue = kBehaviorJump;
[[maybe_unused]] constexpr std::uint16_t kBehaviorGravityValue =
    kBehaviorGravity;
[[maybe_unused]] constexpr std::uint16_t kBehaviorShootValue = kBehaviorShoot;

using BehaviorFn = void (*)(RuntimeEntitySlot32 &, const RuntimeState &,
                            const EntityPhysicsContext &);

void apply_chase_behavior(RuntimeEntitySlot32 &slot, const RuntimeState &state,
                          const EntityPhysicsContext &ctx) {
  if (ctx.grid == nullptr || ctx.grid->tile_w == 0) {
    if (state.player.x < slot.x) {
      slot.x -= 1;
    } else if (state.player.x > slot.x) {
      slot.x += 1;
    }
    return;
  }

  if (slot.dir_toggle == 0) {
    slot.dir_toggle = (state.player.x < slot.x) ? 2 : 1;
  }
  const std::int16_t speed = slot.param_a != 0 ? std::abs(slot.param_a) : 2;
  ent_move_x_and_bounce(ctx, slot, speed);
  ent_apply_gravity_and_move_y(ctx, slot);
}

void apply_bounce_behavior(RuntimeEntitySlot32 &slot, const RuntimeState &,
                           const EntityPhysicsContext &ctx) {
  if (ctx.grid == nullptr || ctx.grid->tile_w == 0) {
    slot.param_a = static_cast<std::int16_t>((slot.param_a + 1) % 2);
    if (slot.param_a == 0) {
      slot.y -= 1;
    } else {
      slot.y += 1;
    }
    return;
  }

  if (slot.param_b == 0) {
    slot.param_b = 4;
  }
  ent_move_y_and_bounce(ctx, slot);
}

void apply_jump_behavior(RuntimeEntitySlot32 &slot, const RuntimeState &state,
                         const EntityPhysicsContext &ctx) {
  if (ctx.grid == nullptr || ctx.grid->tile_w == 0) {
    if (slot.param_a == 0) {
      slot.param_a = 1;
      slot.y -= 3;
    } else {
      slot.y -= 1;
    }
    return;
  }

  const bool collided = ent_apply_gravity_and_move_y(ctx, slot);
  if (collided && slot.param_b == 0) {
    slot.param_b = -6;
    if (slot.dir_toggle == 0) {
      slot.dir_toggle = (state.player.x < slot.x) ? 2 : 1;
    }
  }
  const std::int16_t speed = slot.param_a != 0 ? std::abs(slot.param_a) : 2;
  ent_move_x_and_bounce(ctx, slot, speed);
}

void apply_gravity_behavior(RuntimeEntitySlot32 &slot, const RuntimeState &,
                            const EntityPhysicsContext &ctx) {
  if (ctx.grid == nullptr || ctx.grid->tile_w == 0) {
    slot.y += 1;
    return;
  }
  ent_apply_gravity_and_move_y(ctx, slot);
}

void apply_shoot_behavior(RuntimeEntitySlot32 &slot, const RuntimeState &state,
                          const EntityPhysicsContext &ctx) {
  if (ctx.grid == nullptr || ctx.grid->tile_w == 0) {
    if (state.player.x < slot.x) {
      slot.x -= 1;
    } else if (state.player.x > slot.x) {
      slot.x += 1;
    }
    if (state.player.y < slot.y) {
      slot.y -= 1;
    } else if (state.player.y > slot.y) {
      slot.y += 1;
    }
    return;
  }

  if (slot.dir_toggle == 0) {
    slot.dir_toggle = (state.player.x < slot.x) ? 2 : 1;
  }
  ent_move_x_and_bounce(ctx, slot, 1);
  if (slot.param_b == 0) {
    slot.param_b = (state.player.y < slot.y) ? -2 : 2;
  }
  ent_move_y_and_bounce(ctx, slot);
}

const std::array<BehaviorFn, 8> kBehaviorTable = {
    nullptr,
    apply_chase_behavior,
    apply_bounce_behavior,
    apply_jump_behavior,
    nullptr,
    nullptr,
    apply_gravity_behavior,
    apply_shoot_behavior,
};

bool collides_with_player(const RuntimeEntitySlot32 &slot,
                          const RuntimeState &state) {
  // Exact DOS player hitbox insets (1000:5031..508F):
  // Standing: [x+1, x+15) x [y+2, y+32)
  // Swimming: [x+2, x+30) x [y+1, y+15)
  const std::int16_t player_left = static_cast<std::int16_t>(
      state.player.x + (state.player.is_swimming ? 2 : 1));
  const std::int16_t player_right = static_cast<std::int16_t>(
      state.player.x + (state.player.is_swimming ? 30 : 15));
  const std::int16_t player_top = static_cast<std::int16_t>(
      state.player.y + (state.player.is_swimming ? 1 : 2));
  const std::int16_t player_bottom = static_cast<std::int16_t>(
      state.player.y + (state.player.is_swimming ? 15 : 32));

  const std::int16_t slot_w = slot.hitbox_w > 0 ? slot.hitbox_w : 16;
  const std::int16_t slot_h = slot.hitbox_h > 0 ? slot.hitbox_h : 16;
  const std::int16_t slot_left = slot.x;
  const std::int16_t slot_top = slot.y;
  const std::int16_t slot_right = static_cast<std::int16_t>(slot_left + slot_w);
  const std::int16_t slot_bottom = static_cast<std::int16_t>(slot_top + slot_h);

  return (slot_right > player_left) && (slot_left < player_right) &&
         (slot_bottom > player_top) && (slot_top < player_bottom);
}

bool is_monster_in_viewport(std::int16_t x, std::int16_t y, std::uint16_t w,
                            std::uint16_t h, std::int16_t cam_x,
                            std::int16_t cam_y) {
  // Exact DOS viewport intersection (1000:4A20..4A41, 4B92..4BB3, 4F4C..4F6D):
  // x >= cam_x && x + w <= cam_x + 0xD0 && y < cam_y + 0xA0 && y + h > cam_y
  const std::int16_t view_right =
      static_cast<std::int16_t>(cam_x + kEntityViewportWidth);
  const std::int16_t view_bottom =
      static_cast<std::int16_t>(cam_y + kEntityViewportHeight);
  return x >= cam_x && static_cast<std::int32_t>(x) + w <= view_right &&
         y<view_bottom &&static_cast<std::int32_t>(y) + h> cam_y;
}

RoomMonsterDescriptor *find_slot_descriptor(RuntimeState &state,
                                            const RuntimeEntitySlot32 &slot) {
  if (slot.mapped_object_ptr == 0U || slot.mapped_object_ptr == 0xFFFFU) {
    return nullptr;
  }
  const std::size_t idx = static_cast<std::size_t>(slot.mapped_object_ptr - 1U);
  if (idx >= state.room_monsters.size()) {
    return nullptr;
  }
  return &state.room_monsters[idx];
}

void dec_active_monster_count(RuntimeState &state) {
  if (state.active_monster_count > 0U) {
    --state.active_monster_count;
  }
}

std::optional<std::size_t>
resolve_npc_slot_script_message_index(RuntimeState &state,
                                      RuntimeEntitySlot32 &slot) {
  auto single_page = [&](std::size_t idx) -> std::optional<std::size_t> {
    if (slot.unknown_1c != 0U) {
      return std::nullopt;
    }
    slot.unknown_1c = 1U;
    return idx;
  };
  auto two_page = [&](std::size_t a,
                      std::size_t b) -> std::optional<std::size_t> {
    if (slot.unknown_1c > 1U) {
      return std::nullopt;
    }
    if (slot.unknown_1c == 0U) {
      slot.unknown_1c = 1U;
      return a;
    }
    slot.unknown_1c = 2U;
    return b;
  };

  switch (slot.unknown_0e) {
  case 0x8976U:
    if (state.story_script_progress == 0U) {
      if (slot.unknown_1c == 0U) {
        slot.unknown_1c = 1U;
        return 0U;
      }
      if (slot.unknown_1c == 1U) {
        state.story_script_progress = 1U;
        return 9U;
      }
      return std::nullopt;
    }
    if (slot.unknown_1c != 0U) {
      return std::nullopt;
    }
    slot.unknown_1c = 1U;
    if (state.story_script_progress >= 2U) {
      return std::nullopt;
    }
    return 1U;
  case 0x8ABEU:
  case 0x8ACAU:
  case 0x8AD6U:
    if (slot.unknown_1c != 0U) {
      return std::nullopt;
    }
    slot.unknown_1c = 1U;
    if (state.story_script_progress < 2U) {
      return 2U;
    }
    if (state.player.pickaxe_equipped) {
      return 7U;
    }
    // DOS 1000:4870..489d (mislabeled snd_play_chest_open): plays SFX 0x98E0
    // (AudioEvent::Pickup), sets DS:0x021D = 1 (Pickaxe, HUD row 1 / mode 1
    // at 1000:32c4), and adds +80 points to the 6-digit BCD score (1000:6d95
    // with AX = 8).
    queue_audio_event(state, AudioEvent::Pickup);
    state.player.pickaxe_equipped = true;
    {
      const std::uint32_t next_score =
          ((static_cast<std::uint32_t>(state.player.score_high) << 16U) |
           state.player.score) +
          80U;
      state.player.score = static_cast<std::uint16_t>(next_score & 0xFFFFU);
      state.player.score_high =
          static_cast<std::uint16_t>((next_score >> 16U) & 0xFFFFU);
    }
    return 6U;
  case 0x8C50U:
    // DOS 1000:69de..6a03 calls 1000:3610 (mislabeled ent_destroy), which is
    // actually the blinking overhead timed-overlay helper ([0x91e] = 8,
    // [0x91f] = 0xAC0A Yellow Temple Key, SFX 0x96ae = TimedOverlayStart).
    if (state.story_script_progress >= 2U) {
      if (slot.unknown_1c != 0U) {
        return std::nullopt;
      }
      slot.unknown_1c = 1U;
      start_timed_overlay_sprite(state, 3U, 0x025BU);
      return 8U;
    }
    if (slot.unknown_1c == 0U) {
      slot.unknown_1c = 1U;
      return 3U;
    }
    if (slot.unknown_1c == 1U) {
      slot.unknown_1c = 2U;
      return 4U;
    }
    state.story_script_progress = 2U;
    start_timed_overlay_sprite(state, 3U, 0x025BU);
    return 5U;
  case 0x921BU:
    if (state.story_script_progress >= 3U) {
      return single_page(5U);
    }
    if (slot.unknown_1c == 0U) {
      slot.unknown_1c = 1U;
      return 0U;
    }
    if (slot.unknown_1c == 1U) {
      slot.unknown_1c = 2U;
      return 1U;
    }
    if (slot.unknown_1c == 2U) {
      slot.unknown_1c = 3U;
      return 2U;
    }
    if (slot.unknown_1c == 3U) {
      slot.unknown_1c = 4U;
      return 3U;
    }
    // DOS 1000:6a5d..6a81: setting [0x220] = 3 activates the Level 0 Skrejgib
    // Base -> Level 4 doorway/zone remapping (cs:0x7ed5, 0x7ef9, 0x7efb,
    // 0x8067), applied in find_matching_doorway and check_room_transition_zone.
    state.story_script_progress = 3U;
    return 4U;
  case 0x930AU:
    return single_page(0U);
  case 0x980DU:
    if (slot.unknown_1c != 0U) {
      return std::nullopt;
    }
    slot.unknown_1c = 1U;
    if (state.story_script_progress < 4U) {
      state.story_script_progress = 4U;
      return 0U;
    }
    if (state.story_script_progress < 5U) {
      return 1U;
    }
    return 2U;
  case 0x9B42U:
    return single_page(0U);
  case 0x9B80U:
    return single_page(1U);
  case 0x9B98U:
    return single_page(2U);
  case 0x9B8CU:
    return single_page(3U);
  case 0x9BA6U:
    return single_page(4U);
  case 0xB37FU:
    return single_page(5U);
  case 0xB38DU:
    return single_page(6U);
  case 0xB399U:
    return single_page(7U);
  case 0xB3A5U:
    return single_page(8U);
  case 0xB98EU:
    return single_page(9U);
  case 0xC75CU:
    return single_page(0U);
  case 0xC8EAU:
    return single_page(1U);
  case 0xCAA6U:
    return single_page(2U);
  case 0xD227U:
    return two_page(3U, 4U);
  case 0xD2DDU:
    return single_page(5U);
  case 0xD2E9U:
    return single_page(6U);
  case 0xD393U:
    return single_page(7U);
  case 0xD3A1U:
    return single_page(8U);
  case 0xD3ADU:
    return single_page(9U);
  case 0xD59DU:
    return single_page(10U);
  case 0xD5C3U:
    return single_page(11U);
  case 0x8507U:
    return single_page(1U);
  case 0x8513U:
    return single_page(2U);
  case 0x851FU:
    return single_page(3U);
  case 0x8537U:
    return two_page(4U, 5U);
  case 0x931AU:
    return two_page(6U, 7U);
  default:
    return std::nullopt;
  }
}

bool ent_trigger_npc_slot_dialog(RuntimeState &state,
                                 RuntimeEntitySlot32 &slot) {
  const auto &script_bytes = !state.level_script_bytes.empty()
                                 ? state.level_script_bytes
                                 : state.room_event_script.decoded_script_bytes;
  if (script_bytes.empty()) {
    return false;
  }

  const auto msg_index = resolve_npc_slot_script_message_index(state, slot);
  if (!msg_index.has_value()) {
    return false;
  }

  const auto msg = extract_level_script_message(
      std::span<const std::uint8_t>(script_bytes), *msg_index);
  if (!msg.has_value() || msg->text.empty()) {
    return false;
  }

  state.ui.modal_active = true;
  state.ui.npc_dialog_active = true;
  state.ui.modal_confirmed = false;
  state.input.last_dos_scancode = 0U;
  state.ui.modal_prompt = msg->text;
  state.ui.modal_width_cells = msg->width_cells;
  state.ui.modal_height_cells = msg->height_cells;
  state.ui.modal_lines = msg->lines;
  state.ui.modal_game_over = false;
  state.ui.level_complete_modal = false;
  state.ui.room_event_modal_active = false;
  queue_audio_event(state, AudioEvent::ModalPrompt);
  return true;
}

bool is_authentic_monster_slot(const RuntimeState &,
                               const RuntimeEntitySlot32 &slot) {
  return slot.unknown_0c != 0U;
}

} // namespace

bool is_runtime_slot_active(const RuntimeEntitySlot32 &slot) {
  return slot.behavior_state != 0U || slot.mapped_object_ptr != 0U;
}

void deactivate_runtime_slot(RuntimeEntitySlot32 &slot) {
  slot.mapped_object_ptr = 0;
  slot.behavior_state = 0;
  slot.type_flags = 0;
}

void ent_deactivate_and_reset_descriptor(RuntimeState &state,
                                         RuntimeEntitySlot32 &slot) {
  // 1000:4C06..4C24
  slot.behavior_state = 0U;
  if (auto *desc = find_slot_descriptor(state, slot); desc != nullptr) {
    desc->state_word =
        static_cast<std::uint16_t>((desc->state_word & 0xFF00U) | 0x0002U);
    desc->cur_x = desc->orig_x;
    desc->cur_y = desc->orig_y;
  }
  slot.mapped_object_ptr = 0U;
}

void ent_normalize_runtime_y_magnitudes(RuntimeState &state) {
  // 1000:48D4..48EC: convert negative Y values in active room entities back
  // to positive magnitudes so boss reward items become visible.
  unhide_boss_room_collectibles(state);
  for (auto &ent : state.active_entities) {
    if (ent.y < 0) {
      ent.y = static_cast<std::int16_t>(-ent.y);
    }
  }
  for (auto &obj : state.mapped_objects) {
    if (obj.room_x == state.current_room && obj.room_y == state.current_level &&
        static_cast<std::int16_t>(obj.world_y) < 0) {
      obj.world_y =
          static_cast<std::uint16_t>(-static_cast<std::int16_t>(obj.world_y));
    }
  }
}

void spawn_monster_explosion_puffs(RuntimeState &state, std::uint8_t puff_type,
                                   std::int16_t x, std::int16_t y,
                                   std::uint16_t w, std::uint16_t h) {
  // 1000:4C2B..4C81 (type 2, fireball kill) & 1000:4D79..4DCF (type 3, contact)
  std::int16_t rem_h = static_cast<std::int16_t>(h);
  std::int16_t cur_y = y;
  const std::int16_t puff_x =
      static_cast<std::int16_t>(x + (static_cast<std::int16_t>(w) - 16) / 2);

  while (true) {
    auto it = std::find_if(
        state.transient_tile_effects.begin(),
        state.transient_tile_effects.end(),
        [](const TransientTileEffect &eff) { return eff.type == 0U; });
    if (it == state.transient_tile_effects.end()) {
      break;
    }
    it->type = puff_type;
    it->replacement_tile = 0U;
    it->frame = 0U;
    it->x = puff_x;
    it->y = cur_y;

    if (rem_h <= 16) {
      break;
    }
    rem_h = static_cast<std::int16_t>(rem_h - 16);
    cur_y = static_cast<std::int16_t>(cur_y + rem_h);
    if (rem_h > 16) {
      rem_h = 16;
    }
  }
}

void spawn_boss_impact_spark(RuntimeState &state, std::int16_t proj_x,
                             std::int16_t proj_y) {
  // 1000:4CC3..4CF2
  auto it = std::find_if(
      state.transient_tile_effects.begin(), state.transient_tile_effects.end(),
      [](const TransientTileEffect &eff) { return eff.type == 0U; });
  if (it == state.transient_tile_effects.end()) {
    return;
  }
  it->type = 2U;
  it->replacement_tile = 0U;
  it->frame = 2U;
  it->x = static_cast<std::int16_t>(proj_x - 4);
  it->y = static_cast<std::int16_t>(proj_y - 4);
}

void ent_copy_archetype_to_runtime_slot(RuntimeState &state,
                                        std::size_t desc_idx,
                                        RuntimeEntitySlot32 &slot) {
  // 1000:4A70..4AE2
  if (desc_idx >= state.room_monsters.size()) {
    return;
  }
  auto &desc = state.room_monsters[desc_idx];
  const auto *arch = find_monster_archetype(desc.archetype_ptr);
  if (arch == nullptr) {
    return;
  }

  slot.hitbox_w = arch->hitbox_w;
  slot.hitbox_h = arch->hitbox_h;
  slot.type_flags = arch->type_flags;
  slot.behavior_state = arch->behavior_id;
  slot.anim_span = arch->idle_frames;
  slot.anim_period = arch->move_frames;
  slot.unknown_0c = desc.archetype_ptr;
  slot.unknown_0e = desc.desc_addr;
  slot.x = desc.cur_x;
  slot.y = desc.cur_y;
  slot.param_a = 0;
  slot.param_b = 0;
  slot.anim_tick = 0U;
  slot.unknown_1c = 0U;
  slot.mapped_object_ptr = static_cast<std::uint16_t>(desc_idx + 1U);
  slot.dir_toggle = state.activation_toggle;
  state.activation_toggle ^= 3U;
  if (state.activation_toggle != 1U && state.activation_toggle != 2U) {
    state.activation_toggle = 1U;
  }
  desc.state_word =
      static_cast<std::uint16_t>((desc.state_word & 0xFF00U) | 0x0001U);

  if (((slot.type_flags >> 8U) & 0xFFU) == 1U) {
    if (state.current_room_boss_alive != 1U) {
      slot.x = -1;
    } else if (state.boss_hp == 0U) {
      state.boss_hp = static_cast<std::uint8_t>(slot.type_flags & 0xFFU);
    }
  }
  ++state.active_monster_count;
}

void ent_build_room_monster_slots_for_viewport(RuntimeState &state) {
  // 1000:49AD..4A6F
  state.boss_hp = 0U;
  state.active_monster_count = 0U;
  state.current_room_boss_alive =
      (state.current_level < state.stage_boss_alive.size())
          ? state.stage_boss_alive[state.current_level]
          : 0U;
  if (state.current_room_boss_alive != 1U) {
    ent_normalize_runtime_y_magnitudes(state);
  }

  for (auto &desc : state.room_monsters) {
    desc.state_word = static_cast<std::uint16_t>(desc.state_word & 0xFF00U);
    desc.cur_x = desc.orig_x;
    desc.cur_y = desc.orig_y;
  }

  state.runtime_slots.assign(6, RuntimeEntitySlot32{});
  const std::int16_t cam_x = static_cast<std::int16_t>(state.camera_x);
  const std::int16_t cam_y = static_cast<std::int16_t>(state.camera_y);

  std::size_t slot_index = 0U;
  for (std::size_t desc_idx = 0U;
       desc_idx < state.room_monsters.size() && slot_index < 6U; ++desc_idx) {
    const auto &desc = state.room_monsters[desc_idx];
    const auto *arch = find_monster_archetype(desc.archetype_ptr);
    if (arch == nullptr) {
      continue;
    }
    if (is_monster_in_viewport(desc.cur_x, desc.cur_y, arch->hitbox_w,
                               arch->hitbox_h, cam_x, cam_y)) {
      ent_copy_archetype_to_runtime_slot(state, desc_idx,
                                         state.runtime_slots[slot_index]);
      ++slot_index;
    }
  }

  state.activation_state.first_active_slot = 0U;
  state.activation_state.active_count = static_cast<std::uint8_t>(slot_index);
}

void prune_inactive_runtime_slots(std::vector<RuntimeEntitySlot32> &slots) {
  slots.erase(std::remove_if(slots.begin(), slots.end(),
                             [](const RuntimeEntitySlot32 &slot) {
                               return !is_runtime_slot_active(slot);
                             }),
              slots.end());
}

void ent_build_room_entity_list(
    const std::vector<MappedObject12> &mapped_objects, std::uint16_t room_x,
    std::uint16_t room_y, std::vector<ActiveEntity8> &active_entities,
    EntityActivationState &activation_state) {
  active_entities.clear();
  activation_state = EntityActivationState{};

  for (std::size_t i = 0; i < mapped_objects.size(); ++i) {
    const auto &obj = mapped_objects[i];
    if (obj.room_x == room_x && obj.room_y == room_y) {
      ActiveEntity8 entity;
      entity.x = static_cast<std::int16_t>(obj.world_x);
      entity.y = static_cast<std::int16_t>(obj.world_y);
      entity.flags_or_slot = obj.state_flags;
      entity.sprite_or_obj = static_cast<std::uint16_t>(i);
      active_entities.push_back(entity);
    }
  }

  std::memset(activation_state.slot_data, 0xFF,
              sizeof(activation_state.slot_data));
  activation_state.first_active_slot = 0;
  activation_state.active_count =
      static_cast<std::uint8_t>(active_entities.size());
}

void ent_build_runtime_slots_for_viewport(
    const std::vector<ActiveEntity8> &active_entities,
    const std::vector<MappedObject12> &mapped_objects,
    std::vector<RuntimeEntitySlot32> &runtime_slots,
    const EntityViewportBounds &viewport_bounds,
    EntityActivationState &activation_state, std::uint16_t &activation_toggle) {
  runtime_slots.clear();
  runtime_slots.resize(6, RuntimeEntitySlot32{});

  std::uint8_t slot_index = 0;

  for (const auto &entity : active_entities) {
    if (slot_index >= 6) {
      break;
    }

    const std::int16_t entity_min_x = entity.x;
    const std::int16_t entity_max_x = entity.x + 16;
    const std::int16_t entity_min_y = entity.y;
    const std::int16_t entity_max_y = entity.y + 16;

    const bool intersects_viewport = (entity_max_x > viewport_bounds.min_x) &&
                                     (entity_min_x < viewport_bounds.max_x) &&
                                     (entity_max_y > viewport_bounds.min_y) &&
                                     (entity_min_y < viewport_bounds.max_y);

    if (intersects_viewport) {
      const std::uint16_t descriptor_idx = entity.sprite_or_obj;
      if (descriptor_idx < mapped_objects.size()) {
        ent_copy_descriptor_to_runtime_slot(mapped_objects[descriptor_idx],
                                            runtime_slots[slot_index],
                                            descriptor_idx, activation_toggle);
        slot_index++;
      }
    }
  }

  for (std::size_t i = slot_index; i < 6; ++i) {
    runtime_slots[i].mapped_object_ptr = 0;
  }

  activation_state.first_active_slot = 0;
  activation_state.active_count = slot_index;
}

void ent_copy_descriptor_to_runtime_slot(const MappedObject12 &descriptor,
                                         RuntimeEntitySlot32 &slot,
                                         std::uint16_t behavior_ptr,
                                         std::uint16_t &activation_toggle) {
  slot.hitbox_w = descriptor.room_x;
  slot.hitbox_h = descriptor.room_y;
  slot.type_flags = descriptor.descriptor_ptr;
  slot.behavior_state = descriptor.state_flags;
  slot.anim_span = descriptor.world_x;
  slot.anim_period = descriptor.world_y;
  slot.unknown_0c = 0;
  slot.unknown_0e = 0;
  slot.x = static_cast<std::int16_t>(descriptor.world_x);
  slot.y = static_cast<std::int16_t>(descriptor.world_y);
  slot.param_a = 0;
  slot.param_b = 0;
  slot.dir_toggle = activation_toggle & 3;
  slot.anim_tick = 0;
  slot.unknown_1c = 0;
  slot.mapped_object_ptr = behavior_ptr;

  activation_toggle ^= 3;
}

void update_entity_behaviors(RuntimeState &state) {
  ent_update_object_behaviors(state);
}

std::uint16_t advance_entity_animation_tick(RuntimeEntitySlot32 &slot) {
  if ((slot.param_a != 0 || slot.param_b != 0) && slot.anim_period > 0) {
    slot.anim_tick =
        static_cast<std::uint16_t>((slot.anim_tick + 1) % slot.anim_period);
    return static_cast<std::uint16_t>(slot.anim_span + slot.anim_tick);
  }
  if (slot.anim_span > 0) {
    slot.anim_tick =
        static_cast<std::uint16_t>((slot.anim_tick + 1) % slot.anim_span);
    return slot.anim_tick;
  }
  slot.anim_tick = static_cast<std::uint16_t>(slot.anim_tick + 1);
  return 0;
}

std::uint16_t compute_entity_animation_frame(const RuntimeEntitySlot32 &slot) {
  if ((slot.param_a != 0 || slot.param_b != 0) && slot.anim_period > 0) {
    return static_cast<std::uint16_t>(slot.anim_span +
                                      (slot.anim_tick % slot.anim_period));
  }
  if (slot.anim_span > 0) {
    return static_cast<std::uint16_t>(slot.anim_tick % slot.anim_span);
  }
  return 0;
}

bool spawn_enemy_projectile(GameState &state, std::int16_t x, std::int16_t y,
                            std::int16_t vx, std::int16_t vy) {
  auto it = std::find_if(
      state.enemy_projectiles.begin(), state.enemy_projectiles.end(),
      [](const EnemyProjectileSlot &slot) { return !slot.active; });
  if (it != state.enemy_projectiles.end()) {
    it->active = true;
    it->x = x;
    it->y = y;
    it->vx = vx;
    it->vy = vy;
    it->anim_frame = 0;
    it->timer = 0;
    return true;
  }
  return false;
}

void trigger_player_death(GameState &state) {
  if (state.cheats.debug_enabled && state.cheats.god_mode) {
    return;
  }
  state.comic_hp = 0;
  state.player.hp = 0;
  state.player.death_timer_ticks = 3;
  state.player.animation_state =
      static_cast<std::uint8_t>(PlayerAnimationState::Death);
  state.player.is_animation_active = true;
  state.transition_state.player_frozen = true;
  queue_audio_event(state, AudioEvent::Death);
  state.flags.player_special_state_active = true;
}

void update_enemy_projectiles(GameState &state) {
  const auto *grid = state.grid != nullptr ? state.grid : &state.room_grid;
  const std::int16_t cam_x = static_cast<std::int16_t>(state.camera_x);
  constexpr std::int16_t kViewW = 240;
  constexpr std::int16_t kViewH = 160;
  constexpr std::uint8_t kDefaultInvulnTicks = 12;

  for (auto &proj : state.enemy_projectiles) {
    if (!proj.active) {
      continue;
    }

    proj.x = static_cast<std::int16_t>(proj.x + proj.vx);
    proj.y = static_cast<std::int16_t>(proj.y + proj.vy);
    ++proj.timer;
    proj.anim_frame = static_cast<std::uint8_t>(proj.timer & 1);

    const std::int16_t cam_y = static_cast<std::int16_t>(state.camera_y);
    if (proj.x < cam_x || proj.x >= cam_x + kViewW || proj.y < cam_y ||
        proj.y >= cam_y + kViewH) {
      proj.active = false;
      continue;
    }

    if (grid != nullptr && grid->tile_w > 0) {
      const auto tile = get_tile_at_pixels(*grid, proj.x, proj.y);
      const std::int16_t thresh =
          state.threshold_up != -1 ? state.threshold_up : 1;
      if (!tile.has_value() || static_cast<std::int16_t>(*tile) <= thresh) {
        proj.active = false;
        continue;
      }
    }

    const std::int16_t comic_w = 16;
    const std::int16_t comic_h = 32;
    const std::int16_t proj_w = 8;
    const std::int16_t proj_h = 8;

    const bool x_overlap =
        (proj.x + proj_w > state.comic_x) && (proj.x < state.comic_x + comic_w);
    const bool y_overlap =
        (proj.y + proj_h > state.comic_y) && (proj.y < state.comic_y + comic_h);

    if (x_overlap && y_overlap) {
      proj.active = false;

      if (state.cheats.debug_enabled && state.cheats.god_mode) {
        continue;
      }

      if (state.comic_invulnerability_ticks > 0 ||
          state.player.invuln_ticks > 0) {
        continue;
      }

      if (state.player.shield_fill_countdown > 0U) {
        --state.player.shield_fill_countdown;
      } else if (state.player.shield_meter_subbars > 0U) {
        --state.player.shield_meter_subbars;
      }
      if (state.comic_shield > 0 || state.player.shield_power > 0) {
        if (state.comic_shield > 0) {
          --state.comic_shield;
        }
        if (state.player.shield_power > 0) {
          --state.player.shield_power;
        }
        state.comic_invulnerability_ticks = kDefaultInvulnTicks;
        state.player.invuln_ticks = kDefaultInvulnTicks;
        queue_audio_event(state, AudioEvent::Hit);
      } else {
        if (state.comic_hp > 0) {
          --state.comic_hp;
          state.player.hp = state.comic_hp;
        }
        state.comic_invulnerability_ticks = kDefaultInvulnTicks;
        state.player.invuln_ticks = kDefaultInvulnTicks;
        if (state.comic_hp == 0) {
          trigger_player_death(state);
        } else {
          queue_audio_event(state, AudioEvent::Hit);
        }
      }
    }
  }
}

void handle_boss_behavior(GameState &state, RuntimeEntitySlot32 &slot) {
  if (slot.unknown_0e == 0) {
    slot.unknown_0e = kDefaultBossHP;
  }
  const std::uint8_t hp = static_cast<std::uint8_t>(slot.unknown_0e);

  std::uint8_t invuln =
      static_cast<std::uint8_t>((slot.unknown_1c >> 8) & 0xFF);
  if (invuln > 0) {
    --invuln;
  }

  std::uint8_t phase = 1;
  if (hp <= 2) {
    phase = 3;
  } else if (hp <= 4) {
    phase = 2;
  }
  slot.unknown_1c = static_cast<std::uint16_t>(
      phase | (static_cast<std::uint16_t>(invuln) << 8));

  ++slot.anim_tick;

  EntityPhysicsContext ctx;
  ctx.grid = state.grid != nullptr ? state.grid : &state.room_grid;
  ctx.threshold_up = state.threshold_up != -1 ? state.threshold_up : 1;
  ctx.threshold_down = state.threshold_down != -1 ? state.threshold_down : 1;
  ctx.threshold_range = state.threshold_range;
  ctx.camera_x = static_cast<std::int16_t>(state.camera_x);
  ctx.camera_y = static_cast<std::int16_t>(state.camera_y);

  if (phase == 1) {
    ent_move_x_and_bounce(ctx, slot, 4);
    const bool landed = ent_apply_gravity_and_move_y(ctx, slot);
    if (landed && (slot.anim_tick % 16 == 0)) {
      slot.param_b = -4;
    }
    if (slot.anim_tick % 20 == 0) {
      const std::int16_t vx = (state.comic_x < slot.x) ? -4 : 4;
      spawn_enemy_projectile(state, slot.x,
                             static_cast<std::int16_t>(slot.y + 4), vx, 0);
    }
  } else if (phase == 2) {
    ent_move_x_and_bounce(ctx, slot, 6);
    const bool landed = ent_apply_gravity_and_move_y(ctx, slot);
    if (landed && (slot.anim_tick % 12 == 0)) {
      slot.param_b = -9;
    }
    if (slot.anim_tick % 16 == 0) {
      const std::int16_t vx = (state.comic_x < slot.x) ? -5 : 5;
      spawn_enemy_projectile(state, slot.x, slot.y, vx, -2);
    }
  } else {
    ent_move_x_and_bounce(ctx, slot, 8);
    const bool landed = ent_apply_gravity_and_move_y(ctx, slot);
    if (landed && (slot.anim_tick % 8 == 0)) {
      slot.param_b = -12;
    }
    if (slot.anim_tick % 10 == 0) {
      const std::int16_t vx = (state.comic_x < slot.x) ? -6 : 6;
      spawn_enemy_projectile(state, slot.x, slot.y, vx, 0);
      spawn_enemy_projectile(state, slot.x, slot.y, vx, -3);
    }
  }
}

void ent_execute_authentic_asm_behavior(GameState &state,
                                        RuntimeEntitySlot32 &slot,
                                        std::uint16_t asm_handler_index) {
  EntityPhysicsContext ctx;
  ctx.grid = state.grid != nullptr ? state.grid : &state.room_grid;
  ctx.threshold_up = state.threshold_up != -1 ? state.threshold_up : 1;
  ctx.threshold_down = state.threshold_down != -1 ? state.threshold_down : 1;
  ctx.threshold_range = state.threshold_range;
  ctx.camera_x = static_cast<std::int16_t>(state.camera_x);
  ctx.camera_y = static_cast<std::int16_t>(state.camera_y);

  switch (asm_handler_index) {
  case 1: { // 1000:50E7 - Behavior 1: Ledge Patrol Walker
    const std::int16_t speed = 4;
    const std::int16_t dx = (slot.dir_toggle == 2) ? -speed : speed;
    slot.param_a = dx;
    const std::int16_t new_x = static_cast<std::int16_t>(slot.x + dx);
    const std::int16_t probe_x =
        (slot.dir_toggle == 2)
            ? new_x
            : static_cast<std::int16_t>(new_x + slot.hitbox_w - 1);
    const bool blocked = ent_probe_x_collision_strict(state, slot, probe_x);
    if (!blocked) {
      const std::int16_t foot_y =
          static_cast<std::int16_t>(slot.y + slot.hitbox_h);
      const std::uint16_t thresh =
          state.threshold_down != -1
              ? static_cast<std::uint16_t>(state.threshold_down)
              : 1U;
      if (!ent_probe_tile_above_threshold(state, probe_x, foot_y, thresh)) {
        slot.x = new_x;
        return;
      }
    }
    slot.dir_toggle = (slot.dir_toggle == 2) ? 1 : 2;
    slot.param_a = static_cast<std::int16_t>(-slot.param_a);
    break;
  }
  case 2: { // 1000:5149 - Behavior 2: Proximity Hopper
    const bool landed = ent_apply_gravity_and_move_y(state, slot);
    if (!landed || slot.param_b != 0) {
      const std::int16_t speed =
          slot.unknown_1c != 0 ? static_cast<std::int16_t>(slot.unknown_1c) : 2;
      ent_move_x_and_bounce(ctx, slot, speed);
    } else {
      const std::int16_t dx = static_cast<std::int16_t>(slot.x - state.comic_x);
      if (std::abs(dx) <= 32) {
        slot.param_b = -9;
        if (dx >= 0) {
          slot.unknown_1c = (slot.dir_toggle == 2) ? 1 : 2;
          slot.dir_toggle = 2;
        } else {
          slot.unknown_1c = (slot.dir_toggle == 1) ? 1 : 2;
          slot.dir_toggle = 1;
        }
      } else {
        slot.param_a = 0;
        slot.param_b = 0;
      }
    }
    break;
  }
  case 3: { // 1000:51BD - Behavior 3: Oscillating Floater
    std::int16_t vy = slot.param_b;
    if (slot.unknown_1c == 0) {
      --vy;
      if (vy < -4)
        vy = -4;
    } else {
      ++vy;
      if (vy > 4)
        vy = 4;
    }
    slot.param_b = vy;
    if (ent_move_y_with_probe_and_bounce(state, slot)) {
      slot.unknown_1c ^= 1;
      slot.param_b = 0;
    }
    ent_move_x_with_range_probe_and_bounce(state, slot, 4);
    break;
  }
  case 4: { // 1000:51F9 - Behavior 4: Timid Follower
    const bool landed = ent_apply_gravity_and_move_y(state, slot);
    if (!landed || slot.param_b != 0) {
      const std::uint16_t saved_dir = slot.dir_toggle;
      ent_move_x_and_bounce(ctx, slot, 4);
      slot.dir_toggle = saved_dir;
    } else {
      const std::int16_t dx = static_cast<std::int16_t>(slot.x - state.comic_x);
      if (dx > 0) {
        slot.dir_toggle = 2;
        if (!state.player.facing_right) {
          const std::uint16_t saved_dir = slot.dir_toggle;
          const bool hit = ent_move_x_and_bounce(ctx, slot, 4);
          slot.dir_toggle = saved_dir;
          if (hit) {
            slot.param_b = -9;
          }
        } else {
          slot.param_a = 0;
        }
      } else if (dx < 0) {
        slot.dir_toggle = 1;
        if (state.player.facing_right) {
          const std::uint16_t saved_dir = slot.dir_toggle;
          const bool hit = ent_move_x_and_bounce(ctx, slot, 4);
          slot.dir_toggle = saved_dir;
          if (hit) {
            slot.param_b = -9;
          }
        } else {
          slot.param_a = 0;
        }
      } else {
        slot.param_a = 0;
      }
    }
    break;
  }
  case 5: { // 1000:5259 - Behavior 5: Swooper
    std::int16_t speed = 4;
    if (std::abs(state.comic_y - slot.y) <= 8) {
      speed = 8;
    }
    ent_move_x_with_range_probe_and_bounce(state, slot, speed);
    break;
  }
  case 6: { // 1000:5273 - Behavior 6: Flying Homing Chaser
    std::int16_t vy = 2;
    if (state.comic_y < slot.y) {
      vy = -2;
    }
    if (state.comic_y != slot.y) {
      slot.param_b = vy;
      ent_move_y_with_probe_and_bounce(state, slot);
    }
    if (slot.x != state.comic_x) {
      const std::uint16_t target_dir = (slot.x > state.comic_x) ? 2U : 1U;
      if (slot.dir_toggle != target_dir) {
        // 1000:529C..52B1: turn-only tick when facing changes.
        slot.dir_toggle = target_dir;
        return;
      }
      const std::uint16_t saved_dir = slot.dir_toggle;
      ent_move_x_with_range_probe_and_bounce(state, slot, 4);
      slot.dir_toggle = saved_dir;
    }
    break;
  }
  case 7: { // 1000:52BF - Behavior 7: Static Sentry
    slot.param_a = 0;
    slot.param_b = 0;
    ent_set_horizontal_chase_direction_to_comic(state, slot);
    break;
  }
  case 8: { // 1000:52CF - Behavior 8: Proximity Sentry
    if (slot.unknown_1c == 0) {
      slot.unknown_1c = slot.dir_toggle;
    }
    if (std::abs(slot.x - state.comic_x) <= 32) {
      slot.param_a = 0;
      slot.dir_toggle = slot.unknown_1c;
    } else {
      ent_execute_authentic_asm_behavior(state, slot, 1);
    }
    break;
  }
  case 9: { // 1000:5361 - Behavior 9: Heavy Leaper
    std::int16_t timer = static_cast<std::int16_t>(slot.unknown_1c);
    if (timer <= 0) {
      if (timer == 0) {
        slot.unknown_1c = 12;
        return;
      }
      ++timer;
      slot.unknown_1c = static_cast<std::uint16_t>(timer);
      slot.param_a = 0;
      slot.param_b = 0;
      return;
    }
    if (timer > 1 && slot.y < state.comic_y) {
      slot.param_b = 7;
      ent_apply_gravity_and_move_y(state, slot);
      --slot.unknown_1c;
    } else if (timer > 1 && slot.y == state.comic_y) {
      // 1000:5378: jz 53AE (skip vertical dive, proceed to horizontal chase)
    } else {
      slot.param_b = -9;
      const bool landed = ent_apply_gravity_and_move_y(state, slot);
      if (landed && slot.unknown_1c == 1) {
        slot.param_a = 0;
        slot.param_b = 0;
        slot.unknown_1c = static_cast<std::uint16_t>(-3);
        return;
      }
    }
    slot.dir_toggle = (slot.x > state.comic_x) ? 2 : 1;
    if (slot.x != state.comic_x) {
      ent_move_x_and_bounce(ctx, slot, 4);
    }
    break;
  }
  case 10: { // 1000:53E9 - Behavior 10: Ghost Phaser
    // Temporarily disable solid tile thresholds (0xFFFF) per 1000:53F1..53F7.
    EntityPhysicsContext ghost_ctx = ctx;
    ghost_ctx.threshold_up = -1;
    ghost_ctx.threshold_down = -1;
    const std::int16_t dy = static_cast<std::int16_t>(slot.y - state.comic_y);
    if (dy < 0) {
      slot.param_b = 1;
      ent_apply_gravity_and_move_y(ghost_ctx, slot);
    } else if (dy > 1) {
      slot.param_b = -3;
      ent_apply_gravity_and_move_y(ghost_ctx, slot);
    }
    const std::int16_t abs_dx =
        ent_set_horizontal_chase_direction_to_comic(state, slot);
    if (abs_dx != 0) {
      ent_move_x_and_bounce(ghost_ctx, slot, 4);
    }
    break;
  }
  case 11: { // 1000:5438 - Behavior 11: High Bouncer
    if (slot.unknown_1c == 0) {
      slot.unknown_1c = 1;
      slot.param_b = -8;
    }
    ent_move_y_and_bounce(ctx, slot);
    ent_move_x_and_bounce(ctx, slot, 8);
    break;
  }
  case 12: { // 1000:5455 - Behavior 12: Ceiling Drop Hazard
    const bool landed = ent_apply_gravity_and_move_y(state, slot);
    if (landed) {
      if (slot.y < state.comic_y && std::abs(slot.x - state.comic_x) <= 32) {
        slot.y = static_cast<std::int16_t>(slot.y + 8);
        slot.param_b = 7;
        slot.param_a = 0;
        return;
      }
      ent_execute_authentic_asm_behavior(state, slot, 1);
      slot.param_a = 0;
      return;
    }
    slot.param_a = 0;
    break;
  }
  case 13: { // 1000:54EE - Behavior 13: Fast Ledge Patrol
    const std::int16_t speed = 8;
    const std::int16_t dx = (slot.dir_toggle == 2) ? -speed : speed;
    slot.param_a = dx;
    const std::int16_t new_x = static_cast<std::int16_t>(slot.x + dx);
    const std::int16_t probe_x =
        (slot.dir_toggle == 2)
            ? new_x
            : static_cast<std::int16_t>(new_x + slot.hitbox_w - 1);
    const bool blocked = ent_probe_x_collision_strict(state, slot, probe_x);
    if (!blocked) {
      const std::int16_t foot_y =
          static_cast<std::int16_t>(slot.y + slot.hitbox_h);
      const std::uint16_t thresh =
          state.threshold_down != -1
              ? static_cast<std::uint16_t>(state.threshold_down)
              : 1U;
      if (!ent_probe_tile_above_threshold(state, probe_x, foot_y, thresh)) {
        slot.x = new_x;
        return;
      }
    }
    slot.dir_toggle = (slot.dir_toggle == 2) ? 1 : 2;
    slot.param_a = static_cast<std::int16_t>(-slot.param_a);
    break;
  }
  case 14: { // 1000:5550 - Behavior 14: Direction Locked Walker
    if (slot.unknown_1c == 0) {
      slot.unknown_1c = 1;
      ent_set_horizontal_chase_direction_to_comic(state, slot);
    }
    slot.param_b = 0;
    ent_apply_gravity_and_move_y(state, slot);
    ent_move_x_and_bounce(ctx, slot, 4);
    break;
  }
  case 15: { // 1000:5570 - Behavior 15: Ground Pounder
    slot.param_a = 0;
    if (std::abs(slot.x - state.comic_x) <= 8) {
      slot.param_b = -9;
    }
    ent_apply_gravity_and_move_y(state, slot);
    break;
  }
  case 16: { // 1000:5591 - Behavior 16: Diagonal Bouncer
    if (slot.unknown_1c == 0) {
      slot.unknown_1c = 1;
      slot.param_b = (slot.dir_toggle == 2) ? 4 : -4;
    }
    ent_move_y_and_bounce(ctx, slot);
    ent_move_x_and_bounce(ctx, slot, 4);
    break;
  }
  case 17: { // 1000:55B9 - Behavior 17: Trampoline Jumper
    ++slot.param_b;
    const bool landed = ent_apply_gravity_and_move_y(state, slot);
    if (landed) {
      if (slot.param_b >= 0) {
        slot.param_b = -12;
        ent_set_horizontal_chase_direction_to_comic(state, slot);
      }
    } else {
      ent_move_x_and_bounce(ctx, slot, 4);
    }
    break;
  }
  case 18: { // 1000:55DA - Behavior 18: Wall Jumping Runner
    const bool landed = ent_apply_gravity_and_move_y(state, slot);
    if (!landed || slot.param_b != 0) {
      const std::uint16_t saved_dir = slot.dir_toggle;
      ent_move_x_and_bounce(ctx, slot, 4);
      slot.dir_toggle = saved_dir;
    } else {
      const std::int16_t abs_dx =
          ent_set_horizontal_chase_direction_to_comic(state, slot);
      if (abs_dx != 0) {
        const std::uint16_t saved_dir = slot.dir_toggle;
        const bool blocked = ent_move_x_and_bounce(ctx, slot, 4);
        slot.dir_toggle = saved_dir;
        if (blocked) {
          slot.param_b = -9;
        }
      } else {
        slot.param_a = 0;
      }
    }
    break;
  }
  case 19: { // 1000:561B - Behavior 19: Drop Trap 1
    if (slot.unknown_1c == 0) {
      const std::int16_t dx = std::abs(state.comic_x - slot.x);
      const std::int16_t dy = static_cast<std::int16_t>(state.comic_y - slot.y);
      if (dy < 0 || dx > dy) {
        slot.param_a = 4;
        return;
      }
      slot.unknown_1c = 1;
    }
    slot.param_a = 0;
    if (slot.unknown_1c == 2) {
      ent_deactivate_and_reset_descriptor(state, slot);
      return;
    }
    ++slot.param_b;
    if (ent_apply_gravity_and_move_y(state, slot)) {
      slot.unknown_1c = 2;
    }
    break;
  }
  case 20: { // 1000:566A - Behavior 20: Spike Drop Trap 2
    slot.param_a = 0;
    if (slot.unknown_1c == 2) {
      ent_deactivate_and_reset_descriptor(state, slot);
      return;
    }
    ++slot.param_b;
    if (ent_apply_gravity_and_move_y(state, slot)) {
      slot.unknown_1c = 2;
    }
    break;
  }
  case 21: { // 1000:568C - Behavior 21: Sine Oscillator Hovercraft
    slot.dir_toggle = 2;
    const bool hit = ent_move_x_and_bounce(ctx, slot, 8);
    if (hit) {
      // 1000:56A2: cmp ax, 8; jg skip (push left when within 8px of camera_x)
      if (slot.x - static_cast<std::int16_t>(state.camera_x) <= 8) {
        slot.x = static_cast<std::int16_t>(slot.x - 8);
      }
      slot.param_b = -9;
    } else {
      if ((slot.x & 4) != 0) {
        slot.param_b = static_cast<std::int16_t>(slot.param_b - 3);
      }
      // 1000:56C2: cmp [si+16h], 2; jl skip (clamp >= 2 back to 1)
      if (slot.param_b >= 2) {
        slot.param_b = 1;
      }
    }
    ent_apply_gravity_and_move_y(state, slot);
    break;
  }
  case 22: { // 1000:56D3 - Behavior 22: Two-Phase Drone
    if (slot.unknown_1c == 0) {
      ent_set_horizontal_chase_direction_to_comic(state, slot);
      slot.unknown_1c = 1;
    }
    if (slot.unknown_1c != 2) {
      const std::int16_t target_y =
          static_cast<std::int16_t>(state.comic_y - 24);
      if (slot.y < target_y) {
        slot.param_b = 3;
        ent_apply_gravity_and_move_y(state, slot);
      } else if (slot.y - target_y >= 4) {
        slot.param_b = -5;
        ent_apply_gravity_and_move_y(state, slot);
      }
      // 1000:5715..5738: preserve original facing across chase check.
      const std::uint16_t orig_dir = slot.dir_toggle;
      ent_move_x_and_bounce(ctx, slot, 8);
      const std::int16_t dist =
          ent_set_horizontal_chase_direction_to_comic(state, slot);
      const std::uint16_t chase_dir = slot.dir_toggle;
      slot.dir_toggle = orig_dir;
      if (chase_dir != orig_dir && dist >= 32) {
        slot.unknown_1c = 2;
      }
    } else {
      if (slot.y < state.comic_y) {
        slot.param_b = 7;
        ent_apply_gravity_and_move_y(state, slot);
      } else if (slot.y - state.comic_y >= 8) {
        slot.param_b = -9;
        ent_apply_gravity_and_move_y(state, slot);
      }
      const std::int16_t dist =
          ent_set_horizontal_chase_direction_to_comic(state, slot);
      if (dist >= 8) {
        ent_move_x_and_bounce(ctx, slot, 8);
      }
    }
    break;
  }
  case 23: { // 1000:576D - Behavior 23: Fast Rammer
    const bool landed = ent_apply_gravity_and_move_y(state, slot);
    if (!landed || slot.param_b != 0) {
      const std::uint16_t saved_dir = slot.dir_toggle;
      ent_move_x_and_bounce(ctx, slot, 8);
      slot.dir_toggle = saved_dir;
    } else {
      const std::int16_t dist =
          ent_set_horizontal_chase_direction_to_comic(state, slot);
      if (dist != 0) {
        const std::uint16_t comic_dir = state.player.facing_right ? 1U : 2U;
        if (slot.dir_toggle == comic_dir) {
          slot.param_b = -8;
        }
        const std::uint16_t saved_dir = slot.dir_toggle;
        const bool blocked = ent_move_x_and_bounce(ctx, slot, 8);
        slot.dir_toggle = saved_dir;
        if (blocked) {
          slot.param_b = -9;
        }
      }
      slot.param_a = 0; // 1000:57BC
    }
    break;
  }
  case 24: { // 1000:57C3 - Behavior 24: Ceiling Drop Ghost
    slot.param_a = 0;
    if (slot.unknown_1c == 0) {
      const std::int16_t dx = std::abs(state.comic_x - slot.x);
      const std::int16_t dy = static_cast<std::int16_t>(state.comic_y - slot.y);
      if (dy < 0 || dx > dy) {
        return;
      }
      slot.unknown_1c = 1;
    }
    // 1000:57F8..5808: thresholds disabled + inc vy +
    // ent_apply_gravity_and_move_y yields +2/tick gravity clamped to 12.
    EntityPhysicsContext ghost_ctx = ctx;
    ghost_ctx.threshold_up = -1;
    ghost_ctx.threshold_down = -1;
    ++slot.param_b;
    ent_apply_gravity_and_move_y(ghost_ctx, slot);
    break;
  }
  case 25: { // 1000:5814 - Behavior 25: Inverted Ceiling Crawler
    slot.param_b = 4;
    slot.unknown_1c = 1;
    if (slot.dir_toggle != 2) {
      slot.unknown_1c = 2;
      slot.param_b = -4;
    }
    if (ent_move_y_and_bounce(ctx, slot)) {
      slot.dir_toggle = slot.unknown_1c;
    }
    break;
  }
  case 26: { // 1000:583F - Behavior 26: Straight Horiz Cruiser
    slot.param_b = 0;
    slot.param_a = 4;
    ent_move_x_and_bounce(ctx, slot, 4);
    break;
  }
  case 27: { // 1000:5852 - Behavior 27: Stage 13 Scripted Walker
    if (static_cast<std::int16_t>(slot.unknown_1c) < 1) {
      if (!ent_apply_gravity_and_move_y(ctx, slot)) {
        slot.dir_toggle = 1;
        slot.param_a = 4;
        ent_move_x_and_bounce(ctx, slot, 6);
      } else {
        slot.param_a = 0;
      }
    } else if (slot.unknown_1c != 32) {
      ++slot.unknown_1c;
      slot.dir_toggle = 2;
      slot.param_a = 4;
      if (slot.unknown_1c <= 16) {
        ent_move_x_and_bounce(ctx, slot, 4);
      }
    } else {
      slot.param_a = 0;
      slot.param_b = -17;
      ent_apply_gravity_and_move_y(ctx, slot);
    }
    break;
  }
  case 28: { // 1000:58AD - Behavior 28: Stage 13 Scripted Swooper
    if (static_cast<std::int16_t>(slot.unknown_1c) < 1) {
      slot.param_b = 0;
      slot.param_a = 0;
    } else if (slot.unknown_1c != 32) {
      ++slot.unknown_1c;
      slot.param_b = -2;
      ent_move_y_and_bounce(ctx, slot);
      slot.dir_toggle = 1;
      slot.param_a = 4;
      ent_move_x_and_bounce(ctx, slot, 4);
    } else {
      slot.dir_toggle = 1;
      slot.param_a = 4;
      if (ent_move_x_and_bounce(ctx, slot, 12)) {
        ent_deactivate_and_reset_descriptor(state, slot);
      }
    }
    break;
  }
  case 29: { // 1000:5901 - Behavior 29: Leftward Dart
    slot.dir_toggle = 2;
    slot.param_b = 0;
    slot.param_a = 4;
    if (ent_move_x_and_bounce(ctx, slot, 4)) {
      ent_deactivate_and_reset_descriptor(state, slot);
    }
    break;
  }
  case 30: { // 1000:5920 - Behavior 30: Torpedo Sprinter
    slot.param_a = 0;
    slot.param_b = 0;
    const std::int16_t dx =
        ent_set_horizontal_chase_direction_to_comic(state, slot);
    if (slot.unknown_1c == 1 || dx <= 16) {
      slot.unknown_1c = 1;
      if (dx <= 48) {
        slot.dir_toggle = 1;
        slot.param_b = 0;
        slot.param_a = 8;
        if (ent_move_x_and_bounce(ctx, slot, 8)) {
          ent_deactivate_and_reset_descriptor(state, slot);
        }
        return;
      }
    }
    slot.unknown_1c = 0;
    break;
  }
  case 31: { // 1000:596C - Behavior 31: Heavy Stalactite
    if (slot.unknown_1c == 0) {
      const std::int16_t dx = std::abs(state.comic_x - slot.x);
      const std::int16_t dy =
          static_cast<std::int16_t>(state.comic_y - slot.y - slot.hitbox_h);
      if (dy < 0 || dx > dy) {
        slot.param_a = 4;
        return;
      }
      slot.unknown_1c = 1;
    }
    slot.param_a = 0;
    if (slot.unknown_1c == 2) {
      ent_deactivate_and_reset_descriptor(state, slot);
      return;
    }
    ++slot.param_b;
    if (ent_apply_gravity_and_move_y(state, slot)) {
      slot.unknown_1c = 2;
    }
    break;
  }
  case 32:   // 1000:59C1 - Behavior 32: Left Swoop Diver
  case 33: { // 1000:59C9 - Behavior 33: Right Swoop Diver
    if (asm_handler_index == 32) {
      slot.dir_toggle = 2;
    } else {
      if (slot.unknown_1c == 0) {
        const std::int16_t dx =
            static_cast<std::int16_t>(state.comic_x - slot.x);
        if (dx < 72) {
          slot.param_b = 1;
          return;
        }
      }
      slot.dir_toggle = 1;
    }
    if (slot.unknown_1c == 2) {
      ent_deactivate_and_reset_descriptor(state, slot);
      return;
    }
    slot.unknown_1c = 1;
    const std::uint16_t saved_dir = slot.dir_toggle;
    if (ent_move_x_and_bounce(ctx, slot, 12)) {
      ent_deactivate_and_reset_descriptor(state, slot);
      return;
    }
    ent_set_horizontal_chase_direction_to_comic(state, slot);
    if (saved_dir == slot.dir_toggle) {
      slot.param_b = 4;
      const std::int16_t dy = static_cast<std::int16_t>(state.comic_y - slot.y);
      if (dy >= 0) {
        slot.param_b = (dy < 12) ? dy : 12;
      }
    } else {
      slot.param_b = 12;
    }
    if (ent_apply_gravity_and_move_y(ctx, slot)) {
      slot.unknown_1c = 2;
      slot.param_b = 0;
      slot.param_a = 0;
    }
    break;
  }
  default:
    break;
  }
}

void ent_update_object_behaviors(GameState &state) {
  state.comic_x = state.player.x;
  state.comic_y = state.player.y;
  state.comic_hp = state.player.hp;
  state.comic_shield = state.player.shield_power;
  state.comic_invulnerability_ticks = state.player.invuln_ticks;

  const auto ctx = make_physics_context(state);
  state.threshold_up = ctx.threshold_up;
  state.threshold_down = ctx.threshold_down;

  const std::int16_t cam_x = static_cast<std::int16_t>(state.camera_x);
  const std::int16_t cam_y = static_cast<std::int16_t>(state.camera_y);

  if (!state.room_monsters.empty()) {
    if (state.runtime_slots.size() < 6U) {
      state.runtime_slots.resize(6U, RuntimeEntitySlot32{});
    }

    auto tick_and_cull_slot = [&](RuntimeEntitySlot32 &slot) {
      if (!state.ui.modal_active && slot.behavior_state >= 1U &&
          slot.behavior_state <= 33U) {
        ent_execute_authentic_asm_behavior(state, slot, slot.behavior_state);
      }
      if (slot.behavior_state == 0U) {
        slot.mapped_object_ptr = 0U;
        dec_active_monster_count(state);
        return;
      }
      if (!is_monster_in_viewport(slot.x, slot.y, slot.hitbox_w, slot.hitbox_h,
                                  cam_x, cam_y)) {
        const std::uint16_t beh = slot.behavior_state;
        slot.behavior_state = 0U;
        if (auto *desc = find_slot_descriptor(state, slot); desc != nullptr) {
          if ((desc->state_word & 0xFF00U) != 0U) {
            desc->state_word =
                static_cast<std::uint16_t>(desc->state_word & 0xFF00U);
          } else if (beh == 19U || beh == 20U || beh == 21U || beh == 24U) {
            desc->cur_x = desc->orig_x;
            desc->cur_y = desc->orig_y;
            desc->state_word = static_cast<std::uint16_t>(
                (desc->state_word & 0xFF00U) | 0x0002U);
          } else if (beh == 27U || beh == 28U) {
            desc->cur_x = desc->orig_x;
            desc->cur_y = desc->orig_y;
            desc->state_word = static_cast<std::uint16_t>(
                (desc->state_word & 0xFF00U) | 0x0001U);
          } else {
            desc->cur_x = slot.x;
            desc->cur_y = slot.y;
            desc->state_word =
                static_cast<std::uint16_t>(desc->state_word & 0xFF00U);
          }
        }
        slot.mapped_object_ptr = 0U;
        dec_active_monster_count(state);
        return;
      }
      advance_entity_animation_tick(slot);
    };

    // 1000:4B25..4C05: walk the 6 runtime slots and room descriptors with a
    // shared cursor so empty slots pull newly scrolled-in monsters and
    // remaining descriptors still have their offscreen state reset.
    std::size_t desc_idx = 0U;
    auto try_fill_slot = [&](RuntimeEntitySlot32 *slot) -> bool {
      while (desc_idx < state.room_monsters.size()) {
        const std::size_t cur_idx = desc_idx++;
        auto &desc = state.room_monsters[cur_idx];
        const bool is_spawner = (desc.state_word & 0x0700U) != 0U;
        if (is_spawner) {
          const std::uint8_t hi =
              static_cast<std::uint8_t>((desc.state_word >> 8U) & 0xFFU);
          if (hi != 1U) {
            desc.state_word = static_cast<std::uint16_t>(
                (static_cast<std::uint16_t>(hi - 1U) << 8U) |
                (desc.state_word & 0xFFU));
          }
        } else if (desc.state_word == 1U) {
          continue;
        }

        const auto *arch = find_monster_archetype(desc.archetype_ptr);
        if (arch == nullptr) {
          continue;
        }
        if (!is_monster_in_viewport(desc.cur_x, desc.cur_y, arch->hitbox_w,
                                    arch->hitbox_h, cam_x, cam_y)) {
          desc.state_word =
              static_cast<std::uint16_t>(desc.state_word & 0xFF00U);
          continue;
        }

        if (!is_spawner) {
          if ((desc.state_word & 0xFFU) != 0U) {
            continue;
          }
        } else {
          const std::uint8_t hi =
              static_cast<std::uint8_t>((desc.state_word >> 8U) & 0xFFU);
          if (hi != 1U || state.current_room_boss_alive != 1U ||
              state.active_monster_count >= 5U) {
            continue;
          }
          desc.state_word = 0x0600U;
        }

        if (slot == nullptr) {
          desc.state_word =
              static_cast<std::uint16_t>((desc.state_word & 0xFF00U) | 0x0002U);
          continue;
        }
        ent_copy_archetype_to_runtime_slot(state, cur_idx, *slot);
        return true;
      }
      return false;
    };

    for (std::size_t i = 0U; i < 6U; ++i) {
      auto &slot = state.runtime_slots[i];
      if (slot.behavior_state == 0U && slot.mapped_object_ptr == 0U) {
        if (try_fill_slot(&slot)) {
          tick_and_cull_slot(slot);
        }
      } else {
        tick_and_cull_slot(slot);
      }
    }
    // Finish scanning remaining descriptors with no free slot (1000:4B50).
    try_fill_slot(nullptr);

    state.player.x = state.comic_x;
    state.player.y = state.comic_y;
    state.player.hp = state.comic_hp;
    state.player.shield_power = state.comic_shield;
    state.player.invuln_ticks = state.comic_invulnerability_ticks;
    return;
  }

  // Fallback path for synthetic unit tests (no room_monsters list).
  for (auto &slot : state.runtime_slots) {
    if (!is_runtime_slot_active(slot)) {
      continue;
    }

    auto behavior = slot.behavior_state;
    if (behavior == 0 && slot.type_flags != 0) {
      if (slot.type_flags <= 3) {
        behavior = kBehaviorJump;
      } else if (slot.type_flags <= 7) {
        behavior = kBehaviorBounce;
      }
    }

    if (slot.unknown_0c != 0U && behavior >= 1U && behavior <= 33U) {
      ent_execute_authentic_asm_behavior(state, slot, behavior);
    } else if (behavior == kBehaviorBoss) {
      handle_boss_behavior(state, slot);
    } else if (behavior == kBehaviorShoot) {
      apply_shoot_behavior(slot, state, ctx);
      ++slot.unknown_1c;
      if (slot.unknown_1c >= 24) {
        slot.unknown_1c = 0;
        const std::int16_t vx = (state.comic_x < slot.x) ? -4 : 4;
        spawn_enemy_projectile(state, slot.x,
                               static_cast<std::int16_t>(slot.y + 4), vx, 0);
      }
    } else if (behavior >= 1 && behavior <= 6) {
      const auto fn = kBehaviorTable[behavior];
      if (fn != nullptr) {
        fn(slot, state, ctx);
      }
    } else if (behavior >= 9 && behavior <= 33) {
      ent_execute_authentic_asm_behavior(state, slot, behavior);
    }

    advance_entity_animation_tick(slot);
  }

  update_enemy_projectiles(state);

  state.player.x = state.comic_x;
  state.player.y = state.comic_y;
  state.player.hp = state.comic_hp;
  state.player.shield_power = state.comic_shield;
  state.player.invuln_ticks = state.comic_invulnerability_ticks;
}

bool collides_with_projectile(const RuntimeEntitySlot32 &slot,
                              const ProjectileState &projectile) {
  if (!projectile.active || !is_runtime_slot_active(slot)) {
    return false;
  }
  const std::int16_t proj_left = projectile.x - 4;
  const std::int16_t proj_right = projectile.x + 12;
  const std::int16_t proj_top = projectile.y;
  const std::int16_t proj_bottom = projectile.y + 8;

  const std::int16_t ent_w = slot.hitbox_w > 0 ? slot.hitbox_w : 16;
  const std::int16_t ent_h = slot.hitbox_h > 0 ? slot.hitbox_h : 16;
  const std::int16_t ent_left = slot.x;
  const std::int16_t ent_top = slot.y;
  const std::int16_t ent_right = ent_left + ent_w;
  const std::int16_t ent_bottom = ent_top + ent_h;

  return (proj_right > ent_left) && (proj_left < ent_right) &&
         (proj_bottom > ent_top) && (proj_top < ent_bottom);
}

ProjectileCombatResult apply_projectile_entity_collisions(RuntimeState &state) {
  ProjectileCombatResult result;

  for (auto &projectile : state.projectiles) {
    if (!projectile.active) {
      continue;
    }

    for (auto &slot : state.runtime_slots) {
      if (!is_runtime_slot_active(slot)) {
        continue;
      }

      const bool authentic = is_authentic_monster_slot(state, slot);
      const auto behavior = slot.behavior_state & 0x000F;
      if (!authentic &&
          (behavior == kBehaviorGem || behavior == kBehaviorPowerup)) {
        continue;
      }

      if (!collides_with_projectile(slot, projectile)) {
        continue;
      }

      const std::uint8_t type_hi =
          static_cast<std::uint8_t>((slot.type_flags >> 8U) & 0xFFU);

      // 1000:500E..5023: fireballs pass straight through invulnerable (0x8000)
      // and solid/spring bouncers (0x7B, 0x7C) without being consumed.
      if ((slot.type_flags & kEntityInvulnerable) != 0U || type_hi == 0x7BU ||
          type_hi == 0x7CU) {
        continue;
      }

      // Hit detected: projectile is consumed.
      projectile.active = false;
      ++result.projectiles_hit;

      // Authentic DOS boss hit (1000:5013 -> 1000:4CC1).
      if (type_hi == 0x01U) {
        spawn_boss_impact_spark(state, projectile.x, projectile.y);
        if (state.boss_hp <= 1U) {
          ++result.entities_damaged;
          ++result.entities_defeated;
          if (state.current_level < state.stage_boss_alive.size()) {
            state.stage_boss_alive[state.current_level] = 0U;
          }
          state.current_room_boss_alive = 0U;
          state.boss_hp = 0U;
          const std::int16_t bx = slot.x;
          const std::int16_t by = slot.y;
          const std::uint16_t bw = slot.hitbox_w;
          const std::uint16_t bh = slot.hitbox_h;
          if (auto *desc = find_slot_descriptor(state, slot); desc != nullptr) {
            desc->state_word = static_cast<std::uint16_t>(
                (desc->state_word & 0xFF00U) | 0x0002U);
            desc->cur_x = desc->orig_x;
            desc->cur_y = desc->orig_y;
          }
          for (auto &other : state.runtime_slots) {
            other.behavior_state = 0U;
            other.mapped_object_ptr = 0U;
          }
          state.active_monster_count = 0U;
          if (state.player.lives < 99U) {
            ++state.player.lives;
          }
          queue_audio_event(state, AudioEvent::ExtraLife);
          ent_normalize_runtime_y_magnitudes(state);
          state.player.score =
              static_cast<std::uint16_t>(state.player.score + 500U);
          spawn_monster_explosion_puffs(state, 2U, bx, by, bw, bh);
          queue_audio_event(state, AudioEvent::EnemyDefeat);
        } else {
          --state.boss_hp;
          ++result.entities_damaged;
          queue_audio_event(state, AudioEvent::EnemyHit);
        }
        break;
      }

      // Legacy synthetic boss test path (behavior == kBehaviorBoss, not
      // authentic room monster).
      if (!is_authentic_monster_slot(state, slot) &&
          (behavior == kBehaviorBoss || slot.behavior_state == 8U ||
           slot.behavior_state == 27U || slot.behavior_state == 28U)) {
        const std::uint8_t boss_invuln =
            static_cast<std::uint8_t>((slot.unknown_1c >> 8) & 0xFF);
        if (boss_invuln > 0) {
          break;
        }
        if (slot.unknown_0e == 0) {
          slot.unknown_0e = kDefaultBossHP;
        }
        --slot.unknown_0e;
        slot.unknown_1c =
            (slot.unknown_1c & 0x00FF) |
            (static_cast<std::uint16_t>(kBossInvulnerabilityTicks) << 8);
        if (slot.unknown_0e > 0) {
          ++result.entities_damaged;
          state.player.score =
              static_cast<std::uint16_t>(state.player.score + 200U);
          queue_audio_event(state, AudioEvent::BossDamage);
        } else {
          ++result.entities_damaged;
          ++result.entities_defeated;
          state.player.score =
              static_cast<std::uint16_t>(state.player.score + 1000U);
          queue_audio_event(state, AudioEvent::VictoryFanfare);
          state.boss_victory = true;
          state.progression.flags =
              static_cast<std::uint8_t>(state.progression.flags | 0x80U);
          state.level_complete = true;
          state.ui.level_complete_modal = true;
          deactivate_runtime_slot(slot);
        }
        break;
      }

      // 1000:4C25..4CBE: Normal monsters always die in 1 fireball hit (do NOT
      // treat falling velocity param_b > 1 as extra HP).
      ++result.entities_damaged;
      ++result.entities_defeated;
      spawn_monster_explosion_puffs(state, 2U, slot.x, slot.y,
                                    slot.hitbox_w > 0 ? slot.hitbox_w : 16U,
                                    slot.hitbox_h > 0 ? slot.hitbox_h : 16U);
      queue_audio_event(state, AudioEvent::EnemyDefeat);

      std::uint8_t score_dmg =
          static_cast<std::uint8_t>(slot.type_flags & 0xFFU);
      if (score_dmg <= 9U) {
        if (score_dmg == 0U) {
          score_dmg = 1U;
        }
        state.player.score =
            static_cast<std::uint16_t>(state.player.score + score_dmg);
      }

      if (auto *desc = find_slot_descriptor(state, slot); desc != nullptr) {
        desc->state_word =
            static_cast<std::uint16_t>((desc->state_word & 0xFF00U) | 0x0002U);
        desc->cur_x = desc->orig_x;
        desc->cur_y = desc->orig_y;
      }

      if (!is_authentic_monster_slot(state, slot) &&
          (slot.type_flags & kEntityDropPowerup) != 0) {
        slot.behavior_state = kBehaviorPowerup;
        slot.hitbox_w = 8;
        slot.hitbox_h = 8;
        slot.mapped_object_ptr = 0xFFFF;
        slot.type_flags = 0;
        slot.param_a = 0;
        slot.param_b = 0;
        ++result.items_dropped;
      } else if (!is_authentic_monster_slot(state, slot) &&
                 (slot.type_flags & kEntityDropGem) != 0) {
        slot.behavior_state = kBehaviorGem;
        slot.hitbox_w = 8;
        slot.hitbox_h = 8;
        slot.mapped_object_ptr = 0xFFFF;
        slot.type_flags = 0;
        slot.param_a = 0;
        slot.param_b = 0;
        ++result.items_dropped;
      } else {
        deactivate_runtime_slot(slot);
        dec_active_monster_count(state);
      }
      break;
    }
  }

  return result;
}

bool spawn_item_drop(RuntimeState &state, std::int16_t x, std::int16_t y,
                     std::uint16_t item_behavior) {
  const auto it =
      std::find_if(state.runtime_slots.begin(), state.runtime_slots.end(),
                   [](const RuntimeEntitySlot32 &slot) {
                     return !is_runtime_slot_active(slot);
                   });
  if (it != state.runtime_slots.end()) {
    it->hitbox_w = 8;
    it->hitbox_h = 8;
    it->type_flags = 0;
    it->behavior_state = item_behavior;
    it->anim_span = 0;
    it->anim_period = 0;
    it->unknown_0c = 0;
    it->unknown_0e = 0;
    it->x = x;
    it->y = y;
    it->param_a = 0;
    it->param_b = 0;
    it->dir_toggle = 0;
    it->anim_tick = 0;
    it->unknown_1c = 0;
    it->mapped_object_ptr = 0xFFFF;
    return true;
  }
  if (state.runtime_slots.size() < 6) {
    RuntimeEntitySlot32 slot{};
    slot.hitbox_w = 8;
    slot.hitbox_h = 8;
    slot.type_flags = 0;
    slot.behavior_state = item_behavior;
    slot.anim_span = 0;
    slot.anim_period = 0;
    slot.unknown_0c = 0;
    slot.unknown_0e = 0;
    slot.x = x;
    slot.y = y;
    slot.param_a = 0;
    slot.param_b = 0;
    slot.dir_toggle = 0;
    slot.anim_tick = 0;
    slot.unknown_1c = 0;
    slot.mapped_object_ptr = 0xFFFF;
    state.runtime_slots.push_back(slot);
    return true;
  }
  return false;
}

void apply_entity_combat(RuntimeState &state) {
  apply_projectile_entity_collisions(state);
  if (state.room_monsters.empty()) {
    update_enemy_projectiles(state);
  }

  const bool mode_invulnerability_active =
      state.player.active_mode_effect == 0x02U &&
      state.player.mode_effect_ticks > 0U;

  if (state.player.invuln_ticks > 0) {
    --state.player.invuln_ticks;
  }
  if (mode_invulnerability_active) {
    state.player.invuln_ticks =
        std::max(state.player.invuln_ticks, kInvulnerabilityTicks);
  }
  if (state.player.damage_recoil_ticks > 0) {
    --state.player.damage_recoil_ticks;
  }

  bool damage_applied = false;
  for (auto &slot : state.runtime_slots) {
    if (!is_runtime_slot_active(slot)) {
      continue;
    }

    if (!collides_with_player(slot, state)) {
      continue;
    }

    const bool authentic = is_authentic_monster_slot(state, slot);
    const auto behavior = slot.behavior_state & 0x000F;
    if (!authentic && behavior == kBehaviorGem) {
      ++state.player.gems;
      state.player.score =
          static_cast<std::uint16_t>(state.player.score + 100U);
      queue_audio_event(state, AudioEvent::Pickup);
      deactivate_runtime_slot(slot);
      continue;
    }
    if (!authentic && behavior == kBehaviorPowerup) {
      state.player.firepower = static_cast<std::uint8_t>(
          std::min<std::uint8_t>(state.player.firepower + 1, 8));
      state.player.score = static_cast<std::uint16_t>(state.player.score + 50U);
      queue_audio_event(state, AudioEvent::Pickup);
      deactivate_runtime_slot(slot);
      continue;
    }

    const std::uint8_t dmg = static_cast<std::uint8_t>(slot.type_flags & 0xFFU);
    const std::uint8_t type_hi =
        static_cast<std::uint8_t>((slot.type_flags >> 8U) & 0xFFU);

    if (authentic) {
      // 1000:4D41..4D64: non-damaging entities (NPCs and bouncers/springs).
      if (dmg == 0U) {
        if (type_hi == 0x80U) {
          // Friendly NPC (1000:6806): harmless, trigger contact dialogue.
          if (!state.player.is_airborne && !state.ui.modal_active &&
              !state.player.is_hover_active) {
            state.last_interacted_descriptor = slot.unknown_0e;
            if (ent_trigger_npc_slot_dialog(state, slot)) {
              break;
            }
          }
        } else if (!state.player.is_swimming &&
                   !state.player.pickaxe_action_active &&
                   !state.player.wand_action_active) {
          apply_monster_bouncer_contact(state, slot);
        }
        continue;
      }

      // 1000:4D65..4E28: hostile monster or boss contact.
      if (state.player.death_freeze_ticks > 0U ||
          (state.cheats.debug_enabled && state.cheats.god_mode) ||
          mode_invulnerability_active) {
        continue;
      }

      // Normal monsters (type_hi != 1) explode on contact (1000:4D73..4DCF).
      if (type_hi != 1U) {
        spawn_monster_explosion_puffs(state, 3U, slot.x, slot.y,
                                      slot.hitbox_w > 0 ? slot.hitbox_w : 16U,
                                      slot.hitbox_h > 0 ? slot.hitbox_h : 16U);
        slot.behavior_state = 0U;
        slot.mapped_object_ptr = 0U;
        dec_active_monster_count(state);
      }

      // Always play DS:0x9A3D (PlayerHurt, prio 8) on damaging contact.
      queue_audio_event(state, AudioEvent::Hit);

      // Drain shield_fill_countdown [0x8ED] first, then shield_meter_subbars
      // [0x8EB] (1000:4DDC..4E15).
      std::uint8_t rem = dmg;
      if (state.player.shield_fill_countdown >= rem) {
        state.player.shield_fill_countdown =
            static_cast<std::uint8_t>(state.player.shield_fill_countdown - rem);
        rem = 0U;
      } else {
        rem =
            static_cast<std::uint8_t>(rem - state.player.shield_fill_countdown);
        state.player.shield_fill_countdown = 0U;
      }

      while (rem > 0U) {
        if (state.player.shield_meter_subbars == 0U) {
          state.player.death_freeze_ticks = 10U;
          queue_audio_event(state, AudioEvent::PlayerDematerialize);
          break;
        }
        --state.player.shield_meter_subbars;
        --rem;
      }

      // Keep player.hp synced (>0 while dematerializing so UI doesn't jump to
      // GameOver before the 10-tick animation completes).
      state.player.hp = (state.player.death_freeze_ticks > 0U &&
                         state.player.shield_meter_subbars == 0U)
                            ? 1U
                            : state.player.shield_meter_subbars;
      state.comic_hp = state.player.hp;
      continue;
    }

    // Synthetic unit test path (non-archetype slot).
    if (apply_monster_bouncer_contact(state, slot)) {
      continue;
    }

    if (state.cheats.debug_enabled && state.cheats.god_mode) {
      continue;
    }

    if (damage_applied || state.player.invuln_ticks != 0) {
      continue;
    }

    if (mode_invulnerability_active) {
      continue;
    }

    if (state.player.shield_fill_countdown > 0U) {
      --state.player.shield_fill_countdown;
    } else if (state.player.shield_meter_subbars > 0U) {
      --state.player.shield_meter_subbars;
    }
    if (state.player.hp > 0) {
      --state.player.hp;
    }
    if (state.player.hp == 0) {
      queue_audio_event(state, AudioEvent::Death);
    } else {
      queue_audio_event(state, AudioEvent::Hit);
    }
    state.player.invuln_ticks = kInvulnerabilityTicks;
    state.player.damage_recoil_ticks = 4;
    state.player.animation_state =
        static_cast<std::uint8_t>(PlayerAnimationState::Hurt);
    state.player.animation_frame = 0;
    state.player.animation_ticks = 0;
    damage_applied = true;
  }
}

} // namespace comic2
