#pragma once

#include <cstdint>
#include "core/input.hpp"
#include "core/types.hpp"

namespace dmc {

class AudioEngine;
class EnemySystem;
class StyleTracker;

enum class CombatMove : uint8_t {
    None = 0,
    SwordCombo1,
    SwordCombo2,
    SwordCombo3,
    HighTime,
    Stinger,
    GroundShoot,
    AirShoot,
    HelmBreaker
};

struct CombatMoveSpec {
    CombatMove move = CombatMove::None;
    float duration = 0.0f;
    float active_start = 0.0f;
    float active_end = 0.0f;
    float cancel_time = 0.0f;
    float hit_reach = 0.0f;
    float hit_radius = 0.0f;
    float damage = 0.0f;
    float knockback_fwd = 0.0f;
    float knockback_up = 0.0f;
    float dt_gain = 0.0f;
    int hitstop_frames = 0;
    bool launch_air = false;
};

// Buffer de inputs do combate (mantem comandos pressionados durante o hitstop e janelas de combo)
class CombatInputBuffer {
public:
    void clear();
    void tick(float dt);
    void record(const InputState& input);

    bool has_attack() const { return attack_timer_ > 0.0f; }
    bool has_shoot() const  { return shoot_timer_ > 0.0f; }
    bool has_dodge() const  { return dodge_timer_ > 0.0f; }

    bool consume_attack();
    bool consume_shoot();
    bool consume_dodge();

private:
    float attack_timer_ = 0.0f;
    float shoot_timer_ = 0.0f;
    float dodge_timer_ = 0.0f;
};

// Controlador de Hitstop (3-4 frames de congelamento no impacto estilo DMC1 + micro tremor)
class HitstopController {
public:
    static constexpr int kLightFrames = 3;
    static constexpr int kHeavyFrames = 4;

    void reset();
    void trigger_frames(int frames);
    void tick(float dt);

    bool active() const { return frames_left_ > 0 && time_left_ > 0.0f; }
    int frames_remaining() const { return frames_left_; }
    Vec3 shake_offset() const;

private:
    int frames_left_ = 0;
    float time_left_ = 0.0f;
    float phase_ = 0.0f;
};

struct CombatContext {
    Vec3& pos;
    Vec3& vel;
    float& yaw;
    float& dt_gauge;
    bool grounded = true;
    float height_above_floor = 0.0f;
    bool has_move = false;
    Vec2 move_dir{0.0f, 0.0f};
    bool has_target = false;
    int locked_target = -1;
    Vec2 to_target_xz{0.0f, 0.0f};
    float toward_dot = 0.0f;
    float speed_mult = 1.0f;
    float dmg_mult = 1.0f;
    bool attack_held = false;
    EnemySystem* enemies = nullptr;
    StyleTracker* style = nullptr;
    AudioEngine* audio = nullptr;
};

struct CombatStepResult {
    bool active_combat = false;
    bool air_hover_gravity = false;
    bool request_dodge_cancel = false;
    bool request_air_follow = false;
    int hitstop_frames = 0;
};

// Maquina de estados fiel ao combate do DMC1 (Force Edge + Ebony & Ivory)
class CombatStateMachine {
public:
    void reset();
    void record_input(const InputState& input);
    CombatStepResult step(float dt, CombatContext& ctx);
    int on_landed(const Vec3& pos,
                  float yaw,
                  float dmg_mult,
                  float& dt_gauge,
                  EnemySystem* enemies,
                  StyleTracker* style,
                  AudioEngine* audio);

    CombatMove move() const { return move_; }
    float move_timer() const { return timer_; }
    bool is_active() const { return move_ != CombatMove::None; }
    bool is_sword_swing() const;
    bool is_gun_firing() const;
    bool is_air_hovering() const { return move_ == CombatMove::AirShoot; }
    float gun_muzzle_flash_timer() const { return muzzle_flash_timer_; }
    bool right_gun_last() const { return !gun_left_turn_; }
    const char* move_name() const;

    static const CombatMoveSpec& spec(CombatMove m);

private:
    void start_move(CombatMove m, CombatContext& ctx, float forward_step);
    void fire_guns(CombatContext& ctx, float damage);

    CombatMove move_ = CombatMove::None;
    float timer_ = 0.0f;
    float gun_cooldown_ = 0.0f;
    float muzzle_flash_timer_ = 0.0f;
    uint32_t attack_id_ = 1;
    int air_shot_count_ = 0;
    bool gun_left_turn_ = false;
    bool helm_landed_ = false;
    bool air_follow_triggered_ = false;
    CombatInputBuffer buffer_{};
};

} // namespace dmc
