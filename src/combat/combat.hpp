#pragma once

#include <cstdint>
#include "core/types.hpp"
#include "render/hud.hpp"
#include "assets/model.hpp"

namespace dmc {

class AudioEngine;
class GuRenderer;
class Room;

// Primitivas 3D de colisao para golpes, tiros e corpo fisico
struct HitboxSphere {
    Vec3 center{};
    float radius = 0.0f;
};

struct HurtboxCylinder {
    Vec3 base{};
    float radius = 0.0f;
    float height = 0.0f;
};

bool intersects_sphere_cylinder(const HitboxSphere& s, const HurtboxCylinder& c);

enum class EnemyState : uint8_t {
    Chase = 0,
    Windup,
    Attack,
    Hitstun,
    Launched,
    Dead
};

struct Marionette {
    bool active = false;
    Vec3 pos{};
    Vec3 vel{};
    float ground_y = 0.0f;
    float yaw = 0.0f;
    float hp = 100.0f;
    float max_hp = 100.0f;

    EnemyState state = EnemyState::Chase;
    float state_timer = 0.0f;
    float attack_cooldown = 0.0f;
    float hit_flash_timer = 0.0f;
    float juggle_hover_timer = 0.0f; // Reduz gravidade brevemente quando atingida no ar (combos/tiros)
    float air_spin = 0.0f;
    bool dealt_damage = false;
    uint32_t last_hit_attack_id = 0;

    HurtboxCylinder hurtbox() const { return {pos, 0.44f, 1.68f}; }
    HitboxSphere attack_hitbox() const;
};

struct BulletTracer {
    bool active = false;
    Vec3 pos{};
    Vec3 vel{};
    float ground_y = 0.0f;
    float yaw = 0.0f;
    float life = 0.0f;
};

struct OrbPickup {
    bool active = false;
    bool dynamic_drop = false;
    Vec3 pos{};
    Vec3 vel{};
    float ground_y = 0.0f;
    int value = 1;
    int8_t room_orb_slot = -1;
    float spin = 0.0f;
};

struct KeyPickup {
    bool active = false;
    Vec3 pos{};
    float spin = 0.0f;
};

class StyleTracker {
public:
    void reset();
    void update(float dt);
    void on_hit(uint8_t move_kind, float base_points);
    void on_player_damaged();

    StyleRank rank() const;
    float meter_percent() const;

private:
    float points_ = 0.0f;
    uint8_t last_move_kind_ = 255;
    int repeat_count_ = 0;
};

class EnemySystem {
public:
    EnemySystem() = default;
    ~EnemySystem() { release(); }

    EnemySystem(const EnemySystem&) = delete;
    EnemySystem& operator=(const EnemySystem&) = delete;

    static constexpr int kMaxEnemies = 5;
    static constexpr int kMaxBullets = 12;
    static constexpr int kMaxOrbs = 24;
    static constexpr int kMaxTrackedRooms = 8;

    bool load_assets(GuRenderer& renderer);
    void release();

    void spawn_for_room(const Room& room, bool spawn_enemies_now = true, bool spawn_key_item = false);
    void trigger_room_ambush(const Room& room);
    void clear();

    float update(float dt,
                 const Vec3& player_pos,
                 bool player_invulnerable,
                 const Room& room,
                 AudioEngine* audio = nullptr);

    bool is_near_key(const Vec3& player_pos) const;
    bool try_collect_key(const Vec3& player_pos, bool interact_pressed);
    bool key_active() const { return key_pickup_.active; }
    const Vec3& key_pos() const { return key_pickup_.pos; }

    void resolve_player_collisions(Vec3& player_pos,
                                   float player_radius,
                                   float player_height,
                                   const Room& room);

    int find_nearest_alive(const Vec3& from_pos, float max_range = 14.0f) const;
    int select_lock_target(const Vec3& player_pos, float player_yaw, float max_range = 15.0f) const;
    const Marionette* get(int index) const;
    int alive_count() const;
    int total_kills() const { return total_kills_; }
    void reset_kills() { total_kills_ = 0; }
    int red_orbs() const { return red_orbs_; }
    void spend_orbs(int amount) { if (red_orbs_ >= amount) red_orbs_ -= amount; }
    void reset_orbs();

    int apply_melee_hit(uint32_t attack_id,
                        const Vec3& hit_center,
                        float hit_radius,
                        float damage,
                        const Vec3& knockback_vel,
                        bool launch_air,
                        uint8_t move_kind,
                        StyleTracker& style,
                        AudioEngine& audio);

    bool fire_ebony_ivory(const Vec3& origin,
                          float fallback_yaw,
                          int locked_target,
                          float damage,
                          StyleTracker& style);

    void render(GuRenderer& renderer, int locked_target) const;

    bool model_loaded() const { return model_.is_loaded(); }
    uint32_t model_tris() const { return model_.total_vertices() / 3u; }

private:
    void init_vfx_geometry();
    void spawn_orb_drop(const Vec3& pos, int total_value);

    Model model_{};
    Marionette enemies_[kMaxEnemies]{};
    BulletTracer bullets_[kMaxBullets]{};
    OrbPickup orbs_[kMaxOrbs]{};
    KeyPickup key_pickup_{};
    uint32_t collected_room_orbs_[kMaxTrackedRooms]{};
    int current_room_idx_ = 0;
    float floor_y_ = 0.0f;
    int total_kills_ = 0;
    int red_orbs_ = 0;
};

// Sistema dedicado de Lock-On segurando R1 (PSP_CTRL_RTRIGGER)
class LockOnSystem {
public:
    void reset();
    void update(bool r1_held,
                const Vec3& player_pos,
                float player_yaw,
                const EnemySystem& enemies);

    bool is_locked() const { return target_index_ >= 0; }
    int target_index() const { return target_index_; }
    float target_distance() const { return target_distance_; }

private:
    int target_index_ = -1;
    float target_distance_ = 0.0f;
};

} // namespace dmc
