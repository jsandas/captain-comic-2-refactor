#include "comic2/projectiles.hpp"

#include <algorithm>
#include <array>

#include "comic2/audio.hpp"
#include "comic2/collectibles.hpp"
#include "comic2/level_data.hpp"
#include "comic2/player_controller.hpp"
#include "comic2/room_loader.hpp"
#include "comic2/tile_collision.hpp"

namespace comic2 {
namespace {

// Authentic 8-entry signed Y-delta table at DS:0x9a8c (1000:5d8f..5da4).
constexpr std::array<std::int16_t, 8> kCorkscrewWaveDeltas = {-8, -4, 4,  8,
                                                              8,  4,  -4, -8};

void update_projectiles_impl(
    std::vector<ProjectileState> &projectiles, const ProjectileBounds &bounds,
    const RoomTileGrid &room_grid, std::int16_t viewport_min_x,
    std::int16_t viewport_min_y, std::int16_t viewport_width_pixels,
    std::int16_t viewport_height_pixels, std::int16_t solid_wall_threshold,
    bool corkscrew_enabled, RuntimeState *state) {
  const std::int16_t viewport_max_x = viewport_min_x + viewport_width_pixels;
  const std::int16_t viewport_max_y = viewport_min_y + viewport_height_pixels;

  for (auto &projectile : projectiles) {
    if (!projectile.active) {
      continue;
    }

    projectile.x = static_cast<std::int16_t>(projectile.x + projectile.x_vel);
    if (corkscrew_enabled) {
      // Authentic Corkscrew vertical wave (1000:5d79..5da4):
      // First tick with wave_phase < 0 adds 12 (yielding phase 0 or 4);
      // subsequent ticks add DS:0x9a8c[phase] to Y and advance phase mod 8.
      if (projectile.wave_phase < 0) {
        projectile.wave_phase =
            static_cast<std::int16_t>(projectile.wave_phase + 12);
      } else {
        const std::size_t idx =
            static_cast<std::size_t>(projectile.wave_phase) & 7U;
        projectile.y =
            static_cast<std::int16_t>(projectile.y + kCorkscrewWaveDeltas[idx]);
        projectile.wave_phase =
            static_cast<std::int16_t>((projectile.wave_phase + 1) % 8);
      }
    } else {
      projectile.y = static_cast<std::int16_t>(projectile.y + projectile.y_vel);
    }

    projectile.anim_frame =
        static_cast<std::int16_t>((projectile.anim_frame + 1) % 8);

    // DOS 1000:5DA7..5E50: probe (x+3, y+3) before viewport check, and only
    // fire projectile_trigger (1000:2D06) and impact spark (SEG_STACK:0xA4D4)
    // when the projectile is inside the visible viewport.
    const bool outside_viewport = (projectile.x < viewport_min_x) ||
                                  (projectile.x > viewport_max_x - 8) ||
                                  (projectile.y < viewport_min_y) ||
                                  (projectile.y > viewport_max_y - 8);
    if (outside_viewport) {
      projectile.active = false;
      continue;
    }

    const std::int16_t probe_x = static_cast<std::int16_t>(projectile.x + 3);
    const std::int16_t probe_y = static_cast<std::int16_t>(projectile.y + 3);
    const auto tile_id = get_tile_at_pixels(room_grid, probe_x, probe_y);
    if (tile_id.has_value() &&
        static_cast<std::int16_t>(*tile_id) <= solid_wall_threshold) {
      if (state != nullptr) {
        if (state->level_data != nullptr) {
          const auto rep = evaluate_tile_trigger(
              state->level_data->projectile_trigger, *tile_id);
          if (rep.has_value()) {
            const std::int16_t tx = static_cast<std::int16_t>(probe_x & ~0x0F);
            const std::int16_t ty = static_cast<std::int16_t>(probe_y & ~0x0F);
            if (allocate_transient_tile_effect(*state, /*type=*/1U, *rep, tx,
                                               ty)) {
              queue_audio_event(*state, AudioEvent::TransientBreak);
            }
          }
        }
        state->projectile_impact_sparks.push_back(ProjectileImpactSpark{
            .x = projectile.x,
            .y = projectile.y,
        });
      }
      projectile.active = false;
      continue;
    }

    if (projectile.x < bounds.min_x || projectile.x > bounds.max_x ||
        projectile.y < bounds.min_y || projectile.y > bounds.max_y) {
      projectile.active = false;
    }
  }
}

} // namespace

bool try_player_fire_projectile(RuntimeState &state) {
  if (state.player.weapon_cooldown > 0 || state.player.firepower == 0 ||
      state.player.fireball_meter_counter == 0) {
    return false;
  }

  const std::size_t active_count = static_cast<std::size_t>(
      std::count_if(state.projectiles.begin(), state.projectiles.end(),
                    [](const ProjectileState &p) { return p.active; }));

  if (active_count >=
      std::min<std::uint8_t>(state.player.firepower, kMaxFirepowerLevel)) {
    return false;
  }

  const ProjectileSpawnParams params{
      .x = state.player.x,
      .y = state.player.y,
      .x_vel = 0,
      .y_vel = 0,
      .firepower = state.player.firepower,
      .facing_right = state.player.facing_right,
      .is_airborne = state.player.is_airborne,
      .is_swimming = state.player.is_swimming,
  };

  spawn_player_projectile(state.projectiles, params, &state);
  state.player.weapon_cooldown = kDefaultWeaponCooldownTicks;
  // Authentic DOS behavior (1000:5ceb): firing a blaster fireball does not
  // alter comic_state (ds:0x08ae) or preempt movement/swimming.
  return true;
}

void spawn_projectile(std::vector<ProjectileState> &projectiles, std::int16_t x,
                      std::int16_t y, std::int16_t x_vel, std::int16_t y_vel) {
  projectiles.push_back(ProjectileState{
      .x = x, .y = y, .x_vel = x_vel, .y_vel = y_vel, .active = true});
}

void spawn_player_projectile(std::vector<ProjectileState> &projectiles,
                             const ProjectileSpawnParams &params,
                             RuntimeState *state) {
  const std::int16_t x_vel = params.facing_right ? 0x0010 : -0x0010;

  // Authentic spawn coordinates (1000:5cfa..5d2b):
  // x = player.x + 4 (+ 16 when swimming right for the 32x16 swim body)
  // y = player.y + (is_swimming ? 4 : 8)
  std::int16_t x = static_cast<std::int16_t>(params.x + 4);
  if (params.facing_right && params.is_swimming) {
    x = static_cast<std::int16_t>(x + 16);
  }
  const std::int16_t y =
      static_cast<std::int16_t>(params.y + (params.is_swimming ? 4 : 8));
  const std::int16_t y_vel = 0;

  ProjectileState projectile;
  projectile.x = x;
  projectile.y = y;
  projectile.x_vel = x_vel;
  projectile.y_vel = y_vel;
  projectile.anim_frame = 0;
  // Authentic Corkscrew/Pinwheel wave initialization (1000:5d2e..5d4a):
  // DS:0x9a9c toggles 0 <-> 4 on every shot; Pinwheel (cs:0x127c == -1) starts
  // wave_phase at [0x9a9c] - 12 (-12 or -8), otherwise always -12 (0xfff4).
  std::int16_t init_phase = -12;
  if (state != nullptr) {
    const std::int16_t phase =
        static_cast<std::int16_t>(state->player.fireball_wave_toggle);
    state->player.fireball_wave_toggle =
        static_cast<std::uint8_t>(state->player.fireball_wave_toggle ^ 4U);
    init_phase = state->player.pinwheel_equipped
                     ? static_cast<std::int16_t>(phase - 12)
                     : static_cast<std::int16_t>(-12);
  }
  projectile.wave_phase = init_phase;
  projectile.active = true;

  projectiles.push_back(projectile);
  if (state != nullptr) {
    queue_audio_event(*state, AudioEvent::Shoot);
  }
}

bool check_projectile_tile_collision(const ProjectileState &projectile,
                                     const RoomTileGrid &room_grid,
                                     std::int16_t solid_wall_threshold) {
  const std::int16_t probe_x = projectile.x + 3;
  const std::int16_t probe_y = projectile.y + 3;

  const auto tile_id = get_tile_at_pixels(room_grid, probe_x, probe_y);
  if (!tile_id.has_value()) {
    return false;
  }

  return static_cast<std::int16_t>(*tile_id) <= solid_wall_threshold;
}

void update_projectiles(
    std::vector<ProjectileState> &projectiles, const ProjectileBounds &bounds,
    const RoomTileGrid &room_grid, std::int16_t viewport_min_x,
    std::int16_t viewport_min_y, std::int16_t viewport_width_pixels,
    std::int16_t viewport_height_pixels, std::int16_t solid_wall_threshold,
    bool corkscrew_enabled) {
  update_projectiles_impl(projectiles, bounds, room_grid, viewport_min_x,
                          viewport_min_y, viewport_width_pixels,
                          viewport_height_pixels, solid_wall_threshold,
                          corkscrew_enabled, nullptr);
}

void advance_runtime_projectiles(RuntimeState &state,
                                 const ProjectileBounds &bounds,
                                 std::int16_t viewport_min_x,
                                 std::int16_t viewport_min_y,
                                 std::int16_t viewport_width_pixels,
                                 std::int16_t viewport_height_pixels) {
  state.projectile_impact_sparks.clear();
  if (state.player.weapon_cooldown > 0) {
    --state.player.weapon_cooldown;
  }
  if (state.input.fire_pressed && state.player.active_action_mode == 0U &&
      !state.transition_state.active && !state.transition_state.player_frozen &&
      state.player.death_freeze_ticks == 0U && !state.player.is_hover_active) {
    try_player_fire_projectile(state);
  }
  const std::int16_t wall_threshold = effective_wall_threshold(state);
  update_projectiles_impl(state.projectiles, bounds, state.room_grid,
                          viewport_min_x, viewport_min_y, viewport_width_pixels,
                          viewport_height_pixels, wall_threshold,
                          state.player.corkscrew_equipped, &state);
}

} // namespace comic2
