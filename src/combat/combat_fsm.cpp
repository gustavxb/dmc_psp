#include "combat/combat_fsm.hpp"

#include <cmath>
#include "audio/audio.hpp"
#include "combat/combat.hpp"

namespace dmc {

namespace {

constexpr float kFrameSec60 = 1.0f / 60.0f;
constexpr float kStingerSpeed = 13.2f;
constexpr float kHelmBreakerFallSpeed = -15.5f;

const CombatMoveSpec kSpecs[] = {
    // None
    {CombatMove::None,        0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 0.00f,  0.0f,  0.0f,  0.0f,  0.0f, 0, false},
    // SwordCombo1 (3-frame light hitstop)
    {CombatMove::SwordCombo1, 0.28f, 0.06f, 0.19f, 0.18f, 1.20f, 1.20f, 20.0f,  2.8f,  0.0f,  7.0f, HitstopController::kLightFrames, false},
    // SwordCombo2 (3-frame light hitstop)
    {CombatMove::SwordCombo2, 0.30f, 0.06f, 0.20f, 0.20f, 1.25f, 1.25f, 22.0f,  3.2f,  0.0f,  7.5f, HitstopController::kLightFrames, false},
    // SwordCombo3 (4-frame heavy finisher hitstop)
    {CombatMove::SwordCombo3, 0.42f, 0.08f, 0.24f, 0.36f, 1.45f, 1.40f, 36.0f,  7.2f,  1.8f, 10.0f, HitstopController::kHeavyFrames, false},
    // HighTime (joga inimigo pro alto; segurar Triangulo acompanha no ar)
    {CombatMove::HighTime,    0.36f, 0.05f, 0.20f, 0.32f, 1.20f, 1.28f, 24.0f,  1.2f,  8.8f, 10.0f, HitstopController::kHeavyFrames, true},
    // Stinger (estocada veloz em Lock-On + frente + Triangulo)
    {CombatMove::Stinger,     0.36f, 0.03f, 0.22f, 0.32f, 1.40f, 1.35f, 34.0f, 10.0f,  2.2f, 11.0f, HitstopController::kHeavyFrames, false},
    // GroundShoot
    {CombatMove::GroundShoot, 0.24f, 0.00f, 0.00f, 0.11f, 0.00f, 0.00f,  9.5f,  0.0f,  0.0f,  2.5f, 0, false},
    // AirShoot (flutuacao caracteristica a cada tiro)
    {CombatMove::AirShoot,    0.24f, 0.00f, 0.00f, 0.11f, 0.00f, 0.00f, 10.0f,  0.0f,  0.0f,  2.8f, 0, false},
    // HelmBreaker (corte descendo do ar + impacto no chao)
    {CombatMove::HelmBreaker, 0.16f, 0.07f, 2.00f, 0.16f, 1.15f, 1.38f, 32.0f,  4.8f, -6.5f,  9.0f, HitstopController::kHeavyFrames, false},
};

} // namespace

void CombatInputBuffer::clear() {
    attack_timer_ = 0.0f;
    shoot_timer_ = 0.0f;
    dodge_timer_ = 0.0f;
}

void CombatInputBuffer::tick(float dt) {
    if (attack_timer_ > 0.0f) attack_timer_ -= dt;
    if (shoot_timer_ > 0.0f) shoot_timer_ -= dt;
    if (dodge_timer_ > 0.0f) dodge_timer_ -= dt;
}

void CombatInputBuffer::record(const InputState& input) {
    if (input.is_pressed(PSP_CTRL_TRIANGLE)) attack_timer_ = 0.18f;
    if (input.is_pressed(PSP_CTRL_SQUARE))   shoot_timer_ = 0.14f;
    if (input.is_pressed(PSP_CTRL_CIRCLE))   dodge_timer_ = 0.14f;
}

bool CombatInputBuffer::consume_attack() {
    if (attack_timer_ <= 0.0f) return false;
    attack_timer_ = 0.0f;
    return true;
}

bool CombatInputBuffer::consume_shoot() {
    if (shoot_timer_ <= 0.0f) return false;
    shoot_timer_ = 0.0f;
    return true;
}

bool CombatInputBuffer::consume_dodge() {
    if (dodge_timer_ <= 0.0f) return false;
    dodge_timer_ = 0.0f;
    return true;
}

void HitstopController::reset() {
    frames_left_ = 0;
    time_left_ = 0.0f;
    phase_ = 0.0f;
}

void HitstopController::trigger_frames(int frames) {
    if (frames <= 0) return;
    if (frames > frames_left_) {
        frames_left_ = frames;
    }
    const float min_time = static_cast<float>(frames) * kFrameSec60;
    if (min_time > time_left_) {
        time_left_ = min_time;
    }
}

void HitstopController::tick(float dt) {
    if (!active()) {
        reset();
        return;
    }
    --frames_left_;
    time_left_ -= dt;
    phase_ += 1.0f;
    if (frames_left_ <= 0 || time_left_ <= 0.0f) {
        reset();
    }
}

Vec3 HitstopController::shake_offset() const {
    if (!active()) return {0.0f, 0.0f, 0.0f};
    const float sx = std::sin(phase_ * 2.7f) * 0.022f;
    const float sy = std::cos(phase_ * 3.9f) * 0.018f;
    return {sx, sy, 0.0f};
}

const CombatMoveSpec& CombatStateMachine::spec(CombatMove m) {
    const size_t idx = static_cast<size_t>(m);
    if (idx >= sizeof(kSpecs) / sizeof(kSpecs[0])) {
        return kSpecs[0];
    }
    return kSpecs[idx];
}

void CombatStateMachine::reset() {
    move_ = CombatMove::None;
    timer_ = 0.0f;
    gun_cooldown_ = 0.0f;
    muzzle_flash_timer_ = 0.0f;
    air_shot_count_ = 0;
    helm_landed_ = false;
    air_follow_triggered_ = false;
    buffer_.clear();
}

void CombatStateMachine::record_input(const InputState& input) {
    buffer_.record(input);
}

bool CombatStateMachine::is_sword_swing() const {
    return move_ == CombatMove::SwordCombo1 ||
           move_ == CombatMove::SwordCombo2 ||
           move_ == CombatMove::SwordCombo3 ||
           move_ == CombatMove::HighTime ||
           move_ == CombatMove::Stinger ||
           move_ == CombatMove::HelmBreaker;
}

bool CombatStateMachine::is_gun_firing() const {
    return move_ == CombatMove::GroundShoot || move_ == CombatMove::AirShoot;
}

const char* CombatStateMachine::move_name() const {
    switch (move_) {
        case CombatMove::SwordCombo1: return "COMBO 1";
        case CombatMove::SwordCombo2: return "COMBO 2";
        case CombatMove::SwordCombo3: return "COMBO 3";
        case CombatMove::HighTime:    return "HIGH TIME";
        case CombatMove::Stinger:     return "STINGER";
        case CombatMove::GroundShoot: return "EBONY&IVORY";
        case CombatMove::AirShoot:    return "AIR SHOOT";
        case CombatMove::HelmBreaker: return "HELM BREAKER";
        default:                      return "IDLE";
    }
}

void CombatStateMachine::start_move(CombatMove m, CombatContext& ctx, float forward_step) {
    ++attack_id_;
    move_ = m;
    timer_ = 0.0f;
    helm_landed_ = false;
    air_follow_triggered_ = false;

    if (m != CombatMove::GroundShoot && m != CombatMove::AirShoot) {
        if (ctx.has_target) {
            ctx.yaw = std::atan2(ctx.to_target_xz.x, ctx.to_target_xz.y);
        } else if (ctx.has_move) {
            ctx.yaw = std::atan2(ctx.move_dir.x, ctx.move_dir.y);
        }
        ctx.vel.x = std::sin(ctx.yaw) * forward_step * ctx.speed_mult;
        ctx.vel.z = std::cos(ctx.yaw) * forward_step * ctx.speed_mult;
        if (ctx.audio) {
            ctx.audio->play(AudioClip::SwordSlash);
        }
    }
}

void CombatStateMachine::fire_guns(CombatContext& ctx, float damage) {
    gun_left_turn_ = !gun_left_turn_;
    muzzle_flash_timer_ = 0.08f;
    if (ctx.audio) {
        ctx.audio->play(AudioClip::Gunshot);
    }
    if (ctx.enemies && ctx.style) {
        const float side = gun_left_turn_ ? -0.18f : 0.18f;
        const float cy = std::cos(ctx.yaw);
        const float sy = std::sin(ctx.yaw);
        const Vec3 muzzle{
            ctx.pos.x + sy * 0.48f + cy * side,
            ctx.pos.y + 1.28f,
            ctx.pos.z + cy * 0.48f - sy * side
        };
        if (ctx.enemies->fire_ebony_ivory(muzzle, ctx.yaw, ctx.locked_target, damage * ctx.dmg_mult, *ctx.style)) {
            ctx.dt_gauge = clampf(ctx.dt_gauge + 2.5f, 0.0f, 100.0f);
        }
    }
}

int CombatStateMachine::on_landed(const Vec3& pos,
                                  float yaw,
                                  float dmg_mult,
                                  float& dt_gauge,
                                  EnemySystem* enemies,
                                  StyleTracker* style,
                                  AudioEngine* audio) {
    air_shot_count_ = 0;

    if (move_ == CombatMove::HelmBreaker && !helm_landed_) {
        helm_landed_ = true;
        timer_ = 0.0f; // Inicia janela curta de recuperacao do impacto no chao
        if (enemies && style) {
            ++attack_id_;
            const Vec3 shock_center{
                pos.x + std::sin(yaw) * 0.85f,
                pos.y + 0.55f,
                pos.z + std::cos(yaw) * 0.85f
            };
            const Vec3 shock_kb{std::sin(yaw) * 5.2f, 1.4f, std::cos(yaw) * 5.2f};
            if (enemies->apply_melee_hit(attack_id_, shock_center, 1.65f, 22.0f * dmg_mult,
                                         shock_kb, false, 6, *style, *audio) > 0) {
                dt_gauge = clampf(dt_gauge + 6.0f, 0.0f, 100.0f);
                return HitstopController::kHeavyFrames;
            }
        }
        return 0;
    }

    if (move_ == CombatMove::AirShoot) {
        move_ = CombatMove::None;
        timer_ = 0.0f;
    }
    return 0;
}

CombatStepResult CombatStateMachine::step(float dt, CombatContext& ctx) {
    CombatStepResult res{};
    timer_ += dt;
    if (gun_cooldown_ > 0.0f) gun_cooldown_ -= dt;
    if (muzzle_flash_timer_ > 0.0f) muzzle_flash_timer_ -= dt;
    buffer_.tick(dt);

    if (ctx.grounded && move_ != CombatMove::HelmBreaker) {
        air_shot_count_ = 0;
    }

    // 1) Se nenhum golpe esta em execucao, checa buffer de entrada para iniciar um golpe
    if (move_ == CombatMove::None) {
        if (ctx.grounded) {
            if (buffer_.consume_attack()) {
                if (ctx.has_target && ctx.toward_dot > 0.50f) {
                    start_move(CombatMove::Stinger, ctx, kStingerSpeed);
                } else if (ctx.has_target && ctx.toward_dot < -0.50f) {
                    start_move(CombatMove::HighTime, ctx, 1.5f);
                } else {
                    start_move(CombatMove::SwordCombo1, ctx, 1.8f);
                }
                res.active_combat = true;
                return res;
            }
            if (gun_cooldown_ <= 0.0f && buffer_.consume_shoot()) {
                if (ctx.has_target) {
                    ctx.yaw = std::atan2(ctx.to_target_xz.x, ctx.to_target_xz.y);
                }
                ctx.vel.x = 0.0f;
                ctx.vel.z = 0.0f;
                move_ = CombatMove::GroundShoot;
                timer_ = 0.0f;
                gun_cooldown_ = spec(CombatMove::GroundShoot).cancel_time;
                fire_guns(ctx, spec(CombatMove::GroundShoot).damage);
                res.active_combat = true;
                return res;
            }
        } else {
            if (ctx.height_above_floor > 0.38f && buffer_.consume_attack()) {
                start_move(CombatMove::HelmBreaker, ctx, 2.2f);
                ctx.vel.y = (ctx.vel.y > 0.4f) ? ctx.vel.y : 0.4f;
                res.active_combat = true;
                return res;
            }
            if (ctx.height_above_floor > 0.22f && gun_cooldown_ <= 0.0f && buffer_.consume_shoot()) {
                if (ctx.has_target) {
                    ctx.yaw = std::atan2(ctx.to_target_xz.x, ctx.to_target_xz.y);
                }
                move_ = CombatMove::AirShoot;
                timer_ = 0.0f;
                gun_cooldown_ = spec(CombatMove::AirShoot).cancel_time;
                const float hover = clampf(1.05f - 0.12f * static_cast<float>(air_shot_count_), 0.25f, 1.05f);
                if (ctx.vel.y < hover) ctx.vel.y = hover;
                ++air_shot_count_;
                fire_guns(ctx, spec(CombatMove::AirShoot).damage);
                res.active_combat = true;
                res.air_hover_gravity = true;
                return res;
            }
        }
        return res;
    }

    res.active_combat = true;
    const CombatMoveSpec& sp = spec(move_);

    // Helper para deteccao de hitbox nos frames ativos do golpe atual
    auto check_melee_hitbox = [&](uint8_t style_move_id) {
        if (!ctx.enemies || !ctx.style || !ctx.audio) return;
        if (timer_ < sp.active_start || timer_ > sp.active_end) return;

        const Vec3 hc{
            ctx.pos.x + std::sin(ctx.yaw) * sp.hit_reach,
            ctx.pos.y + (move_ == CombatMove::HelmBreaker ? 0.65f : 1.0f),
            ctx.pos.z + std::cos(ctx.yaw) * sp.hit_reach
        };
        const Vec3 kb{
            std::sin(ctx.yaw) * sp.knockback_fwd,
            sp.knockback_up,
            std::cos(ctx.yaw) * sp.knockback_fwd
        };
        if (ctx.enemies->apply_melee_hit(attack_id_, hc, sp.hit_radius, sp.damage * ctx.dmg_mult,
                                         kb, sp.launch_air, style_move_id, *ctx.style, *ctx.audio) > 0) {
            if (sp.hitstop_frames > res.hitstop_frames) {
                res.hitstop_frames = sp.hitstop_frames;
            }
            ctx.dt_gauge = clampf(ctx.dt_gauge + sp.dt_gain, 0.0f, 100.0f);
        }
    };

    switch (move_) {
        case CombatMove::SwordCombo1:
        case CombatMove::SwordCombo2:
        case CombatMove::SwordCombo3: {
            const float drag = (move_ == CombatMove::SwordCombo3) ? 5.5f : 6.8f;
            ctx.vel.x *= clampf(1.0f - drag * dt, 0.0f, 1.0f);
            ctx.vel.z *= clampf(1.0f - drag * dt, 0.0f, 1.0f);

            const uint8_t style_id = static_cast<uint8_t>(
                (move_ == CombatMove::SwordCombo1) ? 1 :
                (move_ == CombatMove::SwordCombo2 ? 2 : 3)
            );
            check_melee_hitbox(style_id);

            // Dodge-cancel imediato nos dois primeiros cortes
            if (move_ != CombatMove::SwordCombo3 && buffer_.consume_dodge()) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
                res.request_dodge_cancel = true;
                return res;
            }

            // Transicao encadeada via buffer de input na janela de cancelamento
            if (timer_ >= sp.cancel_time && move_ != CombatMove::SwordCombo3 && buffer_.consume_attack()) {
                if (move_ == CombatMove::SwordCombo1) {
                    start_move(CombatMove::SwordCombo2, ctx, 2.2f);
                } else {
                    start_move(CombatMove::SwordCombo3, ctx, 3.2f);
                }
                return res;
            }

            if (timer_ >= sp.duration) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
            }
            break;
        }

        case CombatMove::HighTime: {
            ctx.vel.x *= clampf(1.0f - 7.5f * dt, 0.0f, 1.0f);
            ctx.vel.z *= clampf(1.0f - 7.5f * dt, 0.0f, 1.0f);
            check_melee_hitbox(5);

            // Segurar Triangulo apos lancar o inimigo faz Dante subir junto estilo DMC1!
            if (!air_follow_triggered_ && ctx.grounded && timer_ >= 0.14f && ctx.attack_held) {
                air_follow_triggered_ = true;
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
                res.request_air_follow = true;
                return res;
            }
            if (timer_ >= sp.duration) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
            }
            break;
        }

        case CombatMove::Stinger: {
            ctx.vel.x *= clampf(1.0f - 4.2f * dt, 0.0f, 1.0f);
            ctx.vel.z *= clampf(1.0f - 4.2f * dt, 0.0f, 1.0f);
            check_melee_hitbox(4);

            if (buffer_.consume_dodge() && timer_ >= 0.20f) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
                res.request_dodge_cancel = true;
                return res;
            }
            if (timer_ >= sp.duration) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
            }
            break;
        }

        case CombatMove::GroundShoot: {
            ctx.vel.x *= clampf(1.0f - 8.0f * dt, 0.0f, 1.0f);
            ctx.vel.z *= clampf(1.0f - 8.0f * dt, 0.0f, 1.0f);
            if (ctx.has_target) {
                ctx.yaw = move_angle_towards(ctx.yaw, std::atan2(ctx.to_target_xz.x, ctx.to_target_xz.y), 18.0f * dt);
            }
            if (gun_cooldown_ <= 0.0f && buffer_.consume_shoot()) {
                fire_guns(ctx, sp.damage);
                gun_cooldown_ = sp.cancel_time;
                timer_ = 0.0f;
            } else if (buffer_.consume_dodge()) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
                res.request_dodge_cancel = true;
                return res;
            } else if (timer_ >= sp.duration) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
            }
            break;
        }

        case CombatMove::AirShoot: {
            res.air_hover_gravity = true;
            ctx.vel.x *= clampf(1.0f - 4.5f * dt, 0.0f, 1.0f);
            ctx.vel.z *= clampf(1.0f - 4.5f * dt, 0.0f, 1.0f);
            if (ctx.has_target) {
                ctx.yaw = move_angle_towards(ctx.yaw, std::atan2(ctx.to_target_xz.x, ctx.to_target_xz.y), 18.0f * dt);
            }
            if (ctx.height_above_floor > 0.30f && buffer_.consume_attack()) {
                start_move(CombatMove::HelmBreaker, ctx, 2.0f);
                ctx.vel.y = (ctx.vel.y > 0.3f) ? ctx.vel.y : 0.3f;
                res.air_hover_gravity = false;
                return res;
            }
            if (ctx.height_above_floor > 0.22f && gun_cooldown_ <= 0.0f && buffer_.consume_shoot()) {
                fire_guns(ctx, sp.damage);
                gun_cooldown_ = sp.cancel_time;
                // Flutuacao classica a cada disparo de Ebony & Ivory no ar
                const float hover = clampf(1.05f - 0.12f * static_cast<float>(air_shot_count_), 0.25f, 1.05f);
                ctx.vel.y = hover;
                ++air_shot_count_;
                timer_ = 0.0f;
            } else if (timer_ >= sp.duration) {
                move_ = CombatMove::None;
                timer_ = 0.0f;
                res.active_combat = false;
                res.air_hover_gravity = false;
            }
            break;
        }

        case CombatMove::HelmBreaker: {
            if (!helm_landed_) {
                ctx.vel.x *= clampf(1.0f - 5.0f * dt, 0.0f, 1.0f);
                ctx.vel.z *= clampf(1.0f - 5.0f * dt, 0.0f, 1.0f);
                if (timer_ >= sp.active_start) {
                    ctx.vel.y = kHelmBreakerFallSpeed;
                }
                check_melee_hitbox(6);
            } else {
                ctx.vel.x *= clampf(1.0f - 10.0f * dt, 0.0f, 1.0f);
                ctx.vel.z *= clampf(1.0f - 10.0f * dt, 0.0f, 1.0f);
                if (timer_ >= sp.duration) {
                    move_ = CombatMove::None;
                    helm_landed_ = false;
                    timer_ = 0.0f;
                    res.active_combat = false;
                }
            }
            break;
        }

        default:
            move_ = CombatMove::None;
            res.active_combat = false;
            break;
    }

    return res;
}

} // namespace dmc
