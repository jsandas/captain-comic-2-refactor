#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "comic2/audio.hpp"
#include "comic2/bootstrap.hpp"
#include "comic2/entity_runtime.hpp"
#include "comic2/game_state.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/room_loader.hpp"

namespace {

void expect(bool condition, const char *message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void test_entity_behavior_dispatch_handles_chase_bounce_and_jump() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 80;
  state.player.y = 64;
  state.player.facing_right = true;

  state.runtime_slots.resize(3);
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = 0x0001;
  state.runtime_slots[0].x = 40;
  state.runtime_slots[0].y = 64;
  state.runtime_slots[0].param_a = 0;
  state.runtime_slots[0].param_b = 0;

  state.runtime_slots[1].mapped_object_ptr = 2;
  state.runtime_slots[1].behavior_state = 0x0002;
  state.runtime_slots[1].x = 60;
  state.runtime_slots[1].y = 70;
  state.runtime_slots[1].param_a = 0;
  state.runtime_slots[1].param_b = 0;

  state.runtime_slots[2].mapped_object_ptr = 3;
  state.runtime_slots[2].behavior_state = 0x0003;
  state.runtime_slots[2].x = 90;
  state.runtime_slots[2].y = 60;
  state.runtime_slots[2].param_a = 0;
  state.runtime_slots[2].param_b = 0;

  comic2::update_entity_behaviors(state);

  expect(state.runtime_slots[0].x > 40,
         "chase behavior should move toward player");
  expect(state.runtime_slots[1].x == 60,
         "bounce behavior should keep horizontal position stable");
  expect(state.runtime_slots[1].y != 70,
         "bounce behavior should change vertical position");
  expect(state.runtime_slots[2].y < 60, "jump behavior should raise entity");
}

void test_entity_damage_and_invulnerability_flow() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 50;
  state.player.y = 50;
  state.player.hp = 8;
  state.player.invuln_ticks = 0;

  state.runtime_slots.resize(1);
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = 0x0000;
  state.runtime_slots[0].x = 48;
  state.runtime_slots[0].y = 48;
  state.runtime_slots[0].hitbox_w = 12;
  state.runtime_slots[0].hitbox_h = 12;

  comic2::apply_entity_combat(state);

  expect(state.player.hp == 7, "damage should reduce player hp");
  expect(state.player.invuln_ticks == 12,
         "damage should start invulnerability timer");
  expect(state.player.damage_recoil_ticks == 4,
         "damage should start hurt recoil timer");
  expect(state.player.x == 50 && state.player.y == 50,
         "enemy contact damage must preserve 8-px grid alignment (1000:3004)");
}

void test_damage_sets_hurt_animation_state() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 50;
  state.player.y = 50;
  state.player.hp = 8;
  state.player.invuln_ticks = 0;
  state.player.animation_state =
      static_cast<std::uint8_t>(comic2::PlayerAnimationState::Idle);

  state.runtime_slots.resize(1);
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = 0x0000;
  state.runtime_slots[0].x = 48;
  state.runtime_slots[0].y = 48;
  state.runtime_slots[0].hitbox_w = 12;
  state.runtime_slots[0].hitbox_h = 12;

  comic2::apply_entity_combat(state);

  expect(state.player.animation_state ==
             static_cast<std::uint8_t>(comic2::PlayerAnimationState::Hurt),
         "damage should switch the player into the hurt animation state");
  expect(state.player.animation_frame == 0,
         "hurt animation should reset the frame index for a fresh flash");
}

void test_pickups_update_state_and_remove_collectibles() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 50;
  state.player.y = 50;
  state.player.gems = 2;
  state.player.firepower = 7;
  state.player.score = 10;

  state.runtime_slots.resize(2);
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = 0x0004;
  state.runtime_slots[0].x = 48;
  state.runtime_slots[0].y = 48;
  state.runtime_slots[0].hitbox_w = 8;
  state.runtime_slots[0].hitbox_h = 8;

  state.runtime_slots[1].mapped_object_ptr = 2;
  state.runtime_slots[1].behavior_state = 0x0005;
  state.runtime_slots[1].x = 60;
  state.runtime_slots[1].y = 50;
  state.runtime_slots[1].hitbox_w = 8;
  state.runtime_slots[1].hitbox_h = 8;

  comic2::apply_entity_combat(state);

  expect(state.player.gems == 3, "gem pickup should increase gem count");
  expect(state.player.firepower == 8,
         "powerup pickup should increase firepower up to the cap");
  expect(state.player.score == 160,
         "pickups should increase the player's score for each collectible");
  expect(state.runtime_slots[0].mapped_object_ptr == 0,
         "collected gem should deactivate runtime slot");
  expect(state.runtime_slots[1].mapped_object_ptr == 0,
         "collected powerup should deactivate runtime slot");
}

void test_invulnerability_mode_prevents_damage() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 50;
  state.player.y = 50;
  state.player.hp = 8;
  state.player.invuln_ticks = 0;
  state.player.active_mode_effect = 0x02U;
  state.player.mode_effect_ticks = 5U;

  state.runtime_slots.resize(1);
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = 0x0000;
  state.runtime_slots[0].x = 48;
  state.runtime_slots[0].y = 48;
  state.runtime_slots[0].hitbox_w = 12;
  state.runtime_slots[0].hitbox_h = 12;

  comic2::apply_entity_combat(state);

  expect(state.player.hp == 8,
         "invulnerability mode should prevent damage from enemy contact");
  expect(state.player.invuln_ticks == 12,
         "invulnerability mode should grant a fresh invulnerability timer");
  expect(state.player.damage_recoil_ticks == 0,
         "invulnerability mode should avoid recoil from damage");
}

void test_projectile_entity_collision_and_damage_reaction() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.score = 0;

  // Authentic DOS behavior (1000:4C25..4CBE): normal enemies always die in 1
  // fireball hit even when param_b (vertical velocity vy) > 1.
  state.runtime_slots.resize(1);
  state.runtime_slots[0] = comic2::RuntimeEntitySlot32{};
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = comic2::kBehaviorChase;
  state.runtime_slots[0].type_flags = 0x0002U; // damage/score = 2
  state.runtime_slots[0].x = 100;
  state.runtime_slots[0].y = 100;
  state.runtime_slots[0].hitbox_w = 16;
  state.runtime_slots[0].hitbox_h = 16;
  state.runtime_slots[0].param_b = 2; // falling vy, NOT HP

  comic2::ProjectileState proj{};
  proj.x = 95;
  proj.y = 104;
  proj.x_vel = 16;
  proj.y_vel = 0;
  proj.active = true;
  state.projectiles.push_back(proj);

  const auto res1 = comic2::apply_projectile_entity_collisions(state);
  expect(res1.projectiles_hit == 1, "projectile should register 1 hit");
  expect(res1.entities_damaged == 1, "entity should take damage");
  expect(res1.entities_defeated == 1,
         "normal enemy must die in 1 hit even with param_b > 1 (1000:4C25)");
  expect(!state.projectiles[0].active,
         "collided projectile should be deactivated");
  expect(!comic2::is_runtime_slot_active(state.runtime_slots[0]),
         "defeated entity without drop should be deactivated");
  expect(state.player.score == 2,
         "defeating enemy awards type_flags & 0xFF (1000:4CA5..4CB5)");
  expect(state.transient_tile_effects[0].type == 2U,
         "fireball kill should spawn type-2 explosion puff");

  // Invulnerable entity test (1000:500E..5011): projectile passes through
  // without being consumed.
  state.runtime_slots[0] = comic2::RuntimeEntitySlot32{};
  state.runtime_slots[0].mapped_object_ptr = 2;
  state.runtime_slots[0].behavior_state = comic2::kBehaviorChase;
  state.runtime_slots[0].type_flags = comic2::kEntityInvulnerable;
  state.runtime_slots[0].x = 100;
  state.runtime_slots[0].y = 100;
  state.runtime_slots[0].hitbox_w = 16;
  state.runtime_slots[0].hitbox_h = 16;
  state.runtime_slots[0].param_b = 5;

  state.projectiles[0].active = true;
  state.projectiles[0].x = 100;
  state.projectiles[0].y = 104;

  const auto res3 = comic2::apply_projectile_entity_collisions(state);
  expect(res3.projectiles_hit == 0,
         "projectile must pass through invulnerable (0x8000) entity");
  expect(res3.entities_damaged == 0,
         "invulnerable entity should not take damage");
  expect(res3.entities_defeated == 0,
         "invulnerable entity should not be defeated");
  expect(state.projectiles[0].active,
         "projectile must remain active after passing through 0x8000 entity");
  expect(state.runtime_slots[0].param_b == 5,
         "invulnerable vy/param_b should remain unchanged");

  // Projectile passing through collectible pickup test
  state.runtime_slots[0] = comic2::RuntimeEntitySlot32{};
  state.runtime_slots[0].mapped_object_ptr = 3;
  state.runtime_slots[0].behavior_state = comic2::kBehaviorGem;
  state.runtime_slots[0].x = 100;
  state.runtime_slots[0].y = 100;
  state.runtime_slots[0].hitbox_w = 8;
  state.runtime_slots[0].hitbox_h = 8;

  state.projectiles[0].active = true;
  state.projectiles[0].x = 100;
  state.projectiles[0].y = 104;

  const auto res4 = comic2::apply_projectile_entity_collisions(state);
  expect(res4.projectiles_hit == 0,
         "projectile should ignore collectible pickups");
  expect(state.projectiles[0].active,
         "projectile should pass through collectible pickup");
  expect(
      comic2::is_runtime_slot_active(state.runtime_slots[0]),
      "collectible pickup should not be damaged or deactivated by projectile");
}

void test_projectile_entity_defeat_drops_item() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.player.x = 200;
  state.player.y = 200;
  state.player.gems = 0;
  state.player.firepower = 1;

  // Slime enemy configured to drop a gem on defeat
  state.runtime_slots.resize(1);
  state.runtime_slots[0] = comic2::RuntimeEntitySlot32{};
  state.runtime_slots[0].mapped_object_ptr = 1;
  state.runtime_slots[0].behavior_state = comic2::kBehaviorJump;
  state.runtime_slots[0].type_flags = comic2::kEntityDropGem;
  state.runtime_slots[0].x = 80;
  state.runtime_slots[0].y = 80;
  state.runtime_slots[0].hitbox_w = 16;
  state.runtime_slots[0].hitbox_h = 16;
  state.runtime_slots[0].param_b = 0; // single hit defeat

  comic2::ProjectileState proj{};
  proj.x = 80;
  proj.y = 84;
  proj.x_vel = 16;
  proj.y_vel = 0;
  proj.active = true;
  state.projectiles.push_back(proj);

  // Shoot the enemy
  const auto res = comic2::apply_projectile_entity_collisions(state);
  expect(res.entities_defeated == 1, "enemy should be defeated");
  expect(res.items_dropped == 1, "gem drop should be spawned");
  expect(comic2::is_runtime_slot_active(state.runtime_slots[0]),
         "slot should remain active transformed into item pickup");
  expect(state.runtime_slots[0].behavior_state == comic2::kBehaviorGem,
         "slot behavior should be kBehaviorGem");
  expect(state.runtime_slots[0].hitbox_w == 8 &&
             state.runtime_slots[0].hitbox_h == 8,
         "dropped item should have 8x8 hitbox");
  expect(state.runtime_slots[0].x == 80 && state.runtime_slots[0].y == 80,
         "dropped item should appear at defeat position");

  // Move player over the dropped gem and apply combat
  state.player.x = 80;
  state.player.y = 80;
  comic2::apply_entity_combat(state);

  expect(state.player.gems == 1, "player should collect the dropped gem");
  expect(!comic2::is_runtime_slot_active(state.runtime_slots[0]),
         "collected gem slot should be deactivated");

  // Powerup drop test
  state.runtime_slots[0] = comic2::RuntimeEntitySlot32{};
  state.runtime_slots[0].mapped_object_ptr = 2;
  state.runtime_slots[0].behavior_state = comic2::kBehaviorBounce;
  state.runtime_slots[0].type_flags = comic2::kEntityDropPowerup;
  state.runtime_slots[0].x = 120;
  state.runtime_slots[0].y = 60;
  state.runtime_slots[0].hitbox_w = 16;
  state.runtime_slots[0].hitbox_h = 16;

  state.projectiles[0].x = 120;
  state.projectiles[0].y = 64;
  state.projectiles[0].active = true;

  comic2::apply_projectile_entity_collisions(state);
  expect(state.runtime_slots[0].behavior_state == comic2::kBehaviorPowerup,
         "slot behavior should be kBehaviorPowerup");

  state.player.x = 120;
  state.player.y = 60;
  comic2::apply_entity_combat(state);
  expect(state.player.firepower == 2,
         "player should collect the dropped firepower upgrade");
}

void test_spawn_item_drop_in_empty_slot() {
  comic2::RuntimeState state = comic2::make_default_runtime_state();
  state.runtime_slots.clear();

  expect(comic2::spawn_item_drop(state, 50, 60, comic2::kBehaviorGem),
         "spawning in empty slot vector should succeed");
  expect(state.runtime_slots.size() == 1, "one slot should be allocated");
  expect(state.runtime_slots[0].x == 50 && state.runtime_slots[0].y == 60,
         "spawned drop position mismatch");
  expect(state.runtime_slots[0].behavior_state == comic2::kBehaviorGem,
         "spawned drop behavior mismatch");

  // Fill up to 6 slots
  for (int i = 1; i < 6; ++i) {
    expect(comic2::spawn_item_drop(state, static_cast<std::int16_t>(i * 10), 60,
                                   comic2::kBehaviorPowerup),
           "spawning up to 6 slots should succeed");
  }
  expect(state.runtime_slots.size() == 6, "total slots should reach 6");
  expect(!comic2::spawn_item_drop(state, 100, 60, comic2::kBehaviorGem),
         "spawning beyond 6 active slots should return false");

  // Deactivate one slot and verify spawn reuses it
  comic2::deactivate_runtime_slot(state.runtime_slots[2]);
  expect(comic2::spawn_item_drop(state, 99, 88, comic2::kBehaviorGem),
         "spawning should reuse deactivated slot");
  expect(state.runtime_slots[2].x == 99 && state.runtime_slots[2].y == 88,
         "reused slot should have new coordinates");
}

void test_authentic_level0_spawn_scroll_cull_and_respawn() {
  const std::filesystem::path root = "reference/original";
  if (!std::filesystem::exists(root / "FR000.1")) {
    return;
  }

  comic2::RuntimeState state = comic2::make_default_runtime_state();
  expect(comic2::load_room_tilemap_from_asset_root(state, root, 0U, 0U),
         "Level 0 Room 0 must load");
  state.player.x = 568;
  state.player.y = 80;
  state.comic_x = 568;
  state.comic_y = 80;
  comic2::camera_update_x_follow_comic_clamped(
      state, 208, static_cast<std::int32_t>(state.room_grid.tile_w) * 16);
  comic2::camera_update_y_follow_comic_clamped(
      state, 160, static_cast<std::int32_t>(state.room_grid.tile_h) * 16);
  comic2::ent_build_room_monster_slots_for_viewport(state);

  // Monster index 0 at (560, 152) MUST spawn (previously dropped because
  // mapped_object_ptr == 0 was treated as inactive!).
  expect(state.room_monsters.size() == 11U, "L0 R0 must have 11 monsters");
  bool found_idx0 = false;
  std::size_t idx0_slot = 0U;
  for (std::size_t i = 0; i < state.runtime_slots.size(); ++i) {
    const auto &s = state.runtime_slots[i];
    if (comic2::is_runtime_slot_active(s) && s.x == 560 && s.y == 152) {
      found_idx0 = true;
      idx0_slot = i;
      expect(s.unknown_0c == 0x8091U && s.hitbox_w == 16U &&
                 s.hitbox_h == 24U && s.type_flags == 0x0002U &&
                 s.behavior_state == 1U,
             "L0 R0 monster[0] archetype fields must match 0x8091");
    }
  }
  expect(found_idx0, "L0 R0 monster[0] at (560,152) must spawn near Comic");

  // Scroll camera far left so monster[0] leaves the 208x160 viewport.
  state.camera_x = 0;
  state.camera_y = 0;
  comic2::ent_update_object_behaviors(state);
  expect(!comic2::is_runtime_slot_active(state.runtime_slots[idx0_slot]),
         "Offscreen monster slot must cull");
  expect((state.room_monsters[0].state_word & 0xFFU) == 0U,
         "Culled normal monster descriptor must reset state_lo to 0");
  const std::int16_t saved_x = state.room_monsters[0].cur_x;
  const std::int16_t saved_y = state.room_monsters[0].cur_y;

  // Scroll back so monster[0] respawns at saved (cur_x, cur_y).
  comic2::camera_update_x_follow_comic_clamped(
      state, 208, static_cast<std::int32_t>(state.room_grid.tile_w) * 16);
  comic2::camera_update_y_follow_comic_clamped(
      state, 160, static_cast<std::int32_t>(state.room_grid.tile_h) * 16);
  comic2::ent_update_object_behaviors(state);
  bool respawned = false;
  for (const auto &s : state.runtime_slots) {
    if (comic2::is_runtime_slot_active(s) && s.mapped_object_ptr == 1U) {
      respawned = true;
      expect(s.x >= saved_x - 4 && s.x <= saved_x + 4 && s.y == saved_y,
             "Respawned monster must resume from saved descriptor position");
    }
  }
  expect(respawned, "Scrolling back must respawn monster[0]");

  // Kill monster[0]: must NOT respawn while spawn point stays onscreen.
  const auto target_it =
      std::find_if(state.runtime_slots.cbegin(), state.runtime_slots.cend(),
                   [](const comic2::RuntimeEntitySlot32 &s) {
                     return s.mapped_object_ptr == 1U;
                   });
  if (target_it != state.runtime_slots.cend()) {
    comic2::ProjectileState shot{};
    shot.x = target_it->x;
    shot.y = target_it->y + 4;
    shot.active = true;
    state.projectiles = {shot};
  }
  const auto kill_res = comic2::apply_projectile_entity_collisions(state);
  expect(kill_res.entities_defeated == 1U, "Fireball must kill monster[0]");
  expect((state.room_monsters[0].state_word & 0xFFU) == 2U &&
             state.room_monsters[0].cur_x == 560 &&
             state.room_monsters[0].cur_y == 152,
         "Killed monster must mark state_lo=2 and reset cur to orig");
  comic2::ent_update_object_behaviors(state);
  for (const auto &s : state.runtime_slots) {
    expect(s.mapped_object_ptr != 1U,
           "Killed monster must not respawn while onscreen");
  }

  // Scroll away and back: killed monster must respawn at (orig_x, orig_y).
  state.camera_x = 0;
  state.camera_y = 0;
  comic2::ent_update_object_behaviors(state);
  expect((state.room_monsters[0].state_word & 0xFFU) == 0U,
         "Scrolling killed monster offscreen clears state_lo to 0");
  comic2::camera_update_x_follow_comic_clamped(
      state, 208, static_cast<std::int32_t>(state.room_grid.tile_w) * 16);
  comic2::camera_update_y_follow_comic_clamped(
      state, 160, static_cast<std::int32_t>(state.room_grid.tile_h) * 16);
  comic2::ent_update_object_behaviors(state);
  bool respawned_after_kill = false;
  for (const auto &s : state.runtime_slots) {
    if (comic2::is_runtime_slot_active(s) && s.mapped_object_ptr == 1U) {
      respawned_after_kill = true;
    }
  }
  expect(respawned_after_kill,
         "Killed monster must respawn after scrolling offscreen and back");
}

void test_authentic_player_enemy_audio_npc_and_boss_flow() {
  // 1. Non-fatal authentic contact: monster explodes (type-3 puff), plays
  //    Hit (0x9A3D), drains shield_fill_countdown then shield_meter_subbars.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 100;
    state.player.y = 100;
    state.player.shield_fill_countdown = 1;
    state.player.shield_meter_subbars = 5;
    state.player.death_freeze_ticks = 0;
    state.active_monster_count = 1;
    state.runtime_slots.assign(1, comic2::RuntimeEntitySlot32{});
    auto &m = state.runtime_slots[0];
    m.hitbox_w = 16;
    m.hitbox_h = 24;
    m.type_flags = 0x0003U; // damage = 3
    m.behavior_state = 1U;
    m.unknown_0c = 0x8091U;
    m.x = 100;
    m.y = 104;
    m.mapped_object_ptr = 1U;

    comic2::apply_entity_combat(state);
    expect(!comic2::is_runtime_slot_active(m) &&
               state.active_monster_count == 0U,
           "Normal monster must explode and deactivate on player contact");
    expect(state.transient_tile_effects[0].type == 3U,
           "Player contact explosion must spawn type-3 puff");
    expect(state.player.shield_fill_countdown == 0U &&
               state.player.shield_meter_subbars == 3U,
           "Damage 3 drains fill_countdown(1) then subbars(5->3)");
    expect(state.player.death_freeze_ticks == 0U,
           "Non-fatal contact must not start death freeze");
    expect(!state.audio.event_log.empty() &&
               state.audio.event_log.back().event == comic2::AudioEvent::Hit &&
               state.audio.event_log.back().stream_offset == 0x9A3Du,
           "Non-fatal contact must play DS:0x9A3D (Hit)");
  }

  // 2. Fatal 0-shield contact: starts death_freeze_ticks=10 and queues
  //    PlayerDematerialize (0x9A4D); after 10 ticks queues Death (0x969A),
  //    decrements lives, and respawns at room entrance checkpoint.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 120;
    state.player.y = 100;
    state.room_entrance_x = 40;
    state.room_entrance_y = 64;
    state.player.lives = 3;
    state.player.shield_fill_countdown = 0;
    state.player.shield_meter_subbars = 1;
    state.player.death_freeze_ticks = 0;
    state.runtime_slots.assign(1, comic2::RuntimeEntitySlot32{});
    auto &m = state.runtime_slots[0];
    m.hitbox_w = 16;
    m.hitbox_h = 16;
    m.type_flags = 0x0002U;
    m.behavior_state = 1U;
    m.unknown_0c = 0x8091U;
    m.x = 120;
    m.y = 104;
    m.mapped_object_ptr = 1U;

    comic2::apply_entity_combat(state);
    expect(state.player.death_freeze_ticks == 10U,
           "Fatal contact must set death_freeze_ticks = 10");
    expect(!state.audio.event_log.empty() &&
               state.audio.event_log.back().event ==
                   comic2::AudioEvent::PlayerDematerialize &&
               state.audio.event_log.back().stream_offset == 0x9A4Du,
           "Fatal contact must play DS:0x9A4D (PlayerDematerialize)");

    for (int i = 0; i < 10; ++i) {
      comic2::apply_grounded_physics_tick(state, comic2::PlayerMotionConfig{},
                                          comic2::TileCollisionConfig{});
    }
    expect(state.player.lives == 2U && state.player.x == 40 &&
               state.player.y == 64 &&
               state.player.shield_fill_countdown == 12U,
           "After 10 death freeze ticks, Comic respawns at checkpoint with 12 "
           "fill countdown and decremented lives");
    expect(state.audio.event_log.back().event == comic2::AudioEvent::Death &&
               state.audio.event_log.back().stream_offset == 0x969Au,
           "Dematerialize completion must play DS:0x969A (Death)");
  }

  // 3. Friendly NPC (0x8000): harmless contact + fireball passthrough;
  //    bouncers 0x7B/0x7C also allow fireball passthrough.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.player.x = 100;
    state.player.y = 100;
    state.player.shield_meter_subbars = 12;
    state.player.shield_fill_countdown = 0;
    state.runtime_slots.assign(3, comic2::RuntimeEntitySlot32{});
    state.runtime_slots[0].hitbox_w = 16;
    state.runtime_slots[0].hitbox_h = 32;
    state.runtime_slots[0].type_flags = 0x8000U;
    state.runtime_slots[0].behavior_state = 7U;
    state.runtime_slots[0].unknown_0c = 0x8101U;
    state.runtime_slots[0].unknown_0e = 0x8976U;
    state.runtime_slots[0].x = 100;
    state.runtime_slots[0].y = 100;
    state.runtime_slots[0].mapped_object_ptr = 1U;

    state.runtime_slots[1].hitbox_w = 16;
    state.runtime_slots[1].hitbox_h = 16;
    state.runtime_slots[1].type_flags = 0x7B00U;
    state.runtime_slots[1].behavior_state = 1U;
    state.runtime_slots[1].unknown_0c = 0x8091U;
    state.runtime_slots[1].x = 140;
    state.runtime_slots[1].y = 100;
    state.runtime_slots[1].mapped_object_ptr = 2U;

    state.runtime_slots[2].hitbox_w = 16;
    state.runtime_slots[2].hitbox_h = 16;
    state.runtime_slots[2].type_flags = 0x7C00U;
    state.runtime_slots[2].behavior_state = 1U;
    state.runtime_slots[2].unknown_0c = 0x8091U;
    state.runtime_slots[2].x = 180;
    state.runtime_slots[2].y = 100;
    state.runtime_slots[2].mapped_object_ptr = 3U;

    comic2::apply_entity_combat(state);
    expect(state.player.shield_meter_subbars == 12U &&
               state.last_interacted_descriptor == 0x8976U,
           "NPC 0x8000 contact must be harmless and record descriptor");

    for (std::int16_t px : {100, 140, 180}) {
      comic2::ProjectileState shot{};
      shot.x = px;
      shot.y = 104;
      shot.active = true;
      state.projectiles = {shot};
      const auto res = comic2::apply_projectile_entity_collisions(state);
      expect(res.projectiles_hit == 0U && state.projectiles[0].active,
             "Fireball must pass through 0x8000, 0x7B, and 0x7C");
    }
  }

  // 4. Authentic boss (type_flags.hi == 1, e.g. 0x010F) hit & defeat rewards.
  {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    state.current_level = 7U;
    state.current_room = 2U;
    state.stage_boss_alive[7] = 1U;
    state.current_room_boss_alive = 1U;
    state.boss_hp = 2U;
    state.player.lives = 3U;
    state.player.score = 0U;
    state.mapped_objects.push_back(
        comic2::MappedObject12{.room_x = 2U,
                               .room_y = 7U,
                               .descriptor_ptr = 0x9000U,
                               .state_flags = 0x8000U,
                               .world_x = 80U,
                               .world_y = static_cast<std::uint16_t>(-64)});

    state.runtime_slots.assign(2, comic2::RuntimeEntitySlot32{});
    auto &boss = state.runtime_slots[0];
    boss.hitbox_w = 24;
    boss.hitbox_h = 32;
    boss.type_flags = 0x010FU;
    boss.behavior_state = 7U;
    boss.unknown_0c = 0x9CA0U;
    boss.x = 120;
    boss.y = 80;
    boss.mapped_object_ptr = 1U;

    auto &minion = state.runtime_slots[1];
    minion.hitbox_w = 16;
    minion.hitbox_h = 16;
    minion.type_flags = 0x0001U;
    minion.behavior_state = 1U;
    minion.unknown_0c = 0x8091U;
    minion.x = 160;
    minion.y = 80;
    minion.mapped_object_ptr = 2U;

    // Non-lethal boss hit: spark frame 2 + EnemyHit (0x9A31).
    state.projectiles = {comic2::ProjectileState{
        .x = 124, .y = 88, .x_vel = 8, .y_vel = 0, .active = true}};
    comic2::apply_projectile_entity_collisions(state);
    expect(state.boss_hp == 1U && state.stage_boss_alive[7] == 1U,
           "First hit must decrement boss_hp from 2 to 1");
    expect(state.transient_tile_effects[0].type == 2U &&
               state.transient_tile_effects[0].frame == 2U,
           "Boss hit must spawn frame-2 impact spark");
    expect(state.audio.event_log.back().event == comic2::AudioEvent::EnemyHit &&
               state.audio.event_log.back().stream_offset == 0x9A31u,
           "Boss non-lethal hit must play DS:0x9A31 (EnemyHit)");

    // Final blow: clears boss+minion, sets stage_boss_alive=0, extra life,
    // unhides negative-Y reward item, awards +500 score, plays EnemyDefeat.
    state.projectiles = {comic2::ProjectileState{
        .x = 124, .y = 88, .x_vel = 8, .y_vel = 0, .active = true}};
    comic2::apply_projectile_entity_collisions(state);
    expect(state.stage_boss_alive[7] == 0U &&
               state.current_room_boss_alive == 0U &&
               !comic2::is_runtime_slot_active(state.runtime_slots[0]) &&
               !comic2::is_runtime_slot_active(state.runtime_slots[1]),
           "Final blow must clear stage_boss_alive and all 6 slots");
    expect(state.player.lives == 4U && state.player.score == 500U,
           "Boss defeat must award extra life and +500 score");
    expect(static_cast<std::int16_t>(state.mapped_objects[0].world_y) == 64,
           "Boss defeat must unhide negative-Y reward item (1000:48D4)");
    expect(state.audio.event_log.back().event ==
                   comic2::AudioEvent::EnemyDefeat &&
               state.audio.event_log.back().stream_offset == 0x9A25u,
           "Boss defeat must play DS:0x9A25 (EnemyDefeat)");
  }
}

void test_fireball_hits_authentic_behaviors_4_5_20_21_and_skips_protected() {
  // Authentic monsters with behavior_id & 0x0F in {4, 5} must be hit and
  // defeated by player fireballs (shrubs, small green fish, etc.).
  const std::vector<std::tuple<std::uint16_t, std::uint16_t, std::uint16_t,
                               const char *>>
      hittable_cases = {
          {0x80C1U, 4U, 0x0001U, "L0 shrub (0x80C1, beh 4)"},
          {0x80D1U, 5U, 0x0001U, "L0 small green fish (0x80D1, beh 5)"},
          {0xA97AU, 20U, 0x0001U, "L9 falling icicle (0xA97A, beh 20)"},
          {0xAF6BU, 21U, 0x0002U, "L10 blowing hazard (0xAF6B, beh 21)"},
      };
  for (const auto &[arch_ptr, beh_id, type_flags, label] : hittable_cases) {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    comic2::RuntimeEntitySlot32 slot{};
    slot.hitbox_w = 16;
    slot.hitbox_h = 16;
    slot.type_flags = type_flags;
    slot.behavior_state = beh_id;
    slot.unknown_0c = arch_ptr;
    slot.x = 100;
    slot.y = 80;
    slot.mapped_object_ptr = 1;
    state.runtime_slots.push_back(slot);

    state.projectiles.push_back(comic2::ProjectileState{
        .x = 100, .y = 82, .x_vel = 16, .y_vel = 0, .active = true});

    const auto res = comic2::apply_projectile_entity_collisions(state);
    expect(res.projectiles_hit == 1U && res.entities_defeated == 1U, label);
    expect(!state.projectiles[0].active,
           "Fireball must be consumed on hitting authentic enemy");
    expect(!comic2::is_runtime_slot_active(state.runtime_slots[0]),
           "Authentic enemy slot must be deactivated after 1 fireball hit");
  }

  // Authentic bouncer (0x7C00) and invulnerable monster (0x8000) must still let
  // fireballs pass straight through (1000:500E..5023).
  const std::vector<std::tuple<std::uint16_t, std::uint16_t, std::uint16_t>>
      passthrough_cases = {
          {0xAF5BU, 21U, 0x7C00U},
          {0x90F3U, 10U, 0x8001U},
      };
  for (const auto &[arch_ptr, beh_id, type_flags] : passthrough_cases) {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    comic2::RuntimeEntitySlot32 slot{};
    slot.hitbox_w = 16;
    slot.hitbox_h = 16;
    slot.type_flags = type_flags;
    slot.behavior_state = beh_id;
    slot.unknown_0c = arch_ptr;
    slot.x = 100;
    slot.y = 80;
    slot.mapped_object_ptr = 1;
    state.runtime_slots.push_back(slot);

    state.projectiles.push_back(comic2::ProjectileState{
        .x = 100, .y = 82, .x_vel = 16, .y_vel = 0, .active = true});

    const auto res = comic2::apply_projectile_entity_collisions(state);
    expect(res.projectiles_hit == 0U && res.entities_defeated == 0U,
           "Fireball must pass through authentic bouncer/invulnerable slot");
    expect(state.projectiles[0].active,
           "Fireball must stay active passing through protected slot");
  }

  // Synthetic (non-authentic, unknown_0c == 0) kBehaviorGem / kBehaviorPowerup
  // item drops must still let fireballs pass through.
  for (std::uint16_t item_beh :
       {comic2::kBehaviorGem, comic2::kBehaviorPowerup}) {
    comic2::RuntimeState state = comic2::make_default_runtime_state();
    comic2::RuntimeEntitySlot32 slot{};
    slot.hitbox_w = 8;
    slot.hitbox_h = 8;
    slot.type_flags = 0;
    slot.behavior_state = item_beh;
    slot.unknown_0c = 0;
    slot.x = 100;
    slot.y = 80;
    slot.mapped_object_ptr = 0xFFFF;
    state.runtime_slots.push_back(slot);

    state.projectiles.push_back(comic2::ProjectileState{
        .x = 100, .y = 80, .x_vel = 16, .y_vel = 0, .active = true});

    const auto res = comic2::apply_projectile_entity_collisions(state);
    expect(res.projectiles_hit == 0U && res.entities_defeated == 0U,
           "Fireball must pass through synthetic gem/powerup drops");
    expect(state.projectiles[0].active,
           "Fireball must remain active after passing through synthetic drop");
  }
}

} // namespace

void run_entity_runtime_tests() {
  test_entity_behavior_dispatch_handles_chase_bounce_and_jump();
  test_entity_damage_and_invulnerability_flow();
  test_damage_sets_hurt_animation_state();
  test_pickups_update_state_and_remove_collectibles();
  test_invulnerability_mode_prevents_damage();
  test_projectile_entity_collision_and_damage_reaction();
  test_projectile_entity_defeat_drops_item();
  test_spawn_item_drop_in_empty_slot();
  test_authentic_level0_spawn_scroll_cull_and_respawn();
  test_authentic_player_enemy_audio_npc_and_boss_flow();
  test_fireball_hits_authentic_behaviors_4_5_20_21_and_skips_protected();
}
