#include "game/dante.hpp"

#include <cmath>
#include <pspkernel.h>
#include "core/audio.hpp"
#include "game/room.hpp"
#include "gfx/gu_renderer.hpp"

namespace dmc {

namespace {

constexpr float kWalkSpeed = 3.2f;
constexpr float kRunSpeed = 5.6f;
constexpr float kDodgeSpeed = 8.8f;
constexpr float kJumpVel = 7.5f;
constexpr float kGravity = 20.0f;
constexpr float kAirShootGravity = 3.0f;
constexpr float kTurnSpeed = 14.0f;
constexpr float kRadius = 0.42f;

// Marcador wireframe minimo (eixo + seta frontal +Z) usado APENAS se assets/dante/dante.dmcm ainda nao existir
alignas(16) LineVertex g_dante_locator[14] = {
    // Eixo vertical (altura ~1.75m do Dante)
    {rgba8(220, 44, 52),  0.0f, 0.0f, 0.0f}, {rgba8(220, 44, 52),  0.0f, 1.75f, 0.0f},
    // Base circular/losango no chao
    {rgba8(220, 44, 52), -0.35f, 0.05f,  0.0f}, {rgba8(220, 44, 52),  0.0f, 0.05f,  0.45f},
    {rgba8(220, 44, 52),  0.0f,  0.05f,  0.45f}, {rgba8(220, 44, 52),  0.35f, 0.05f,  0.0f},
    {rgba8(220, 44, 52),  0.35f, 0.05f,  0.0f}, {rgba8(220, 44, 52),  0.0f, 0.05f, -0.35f},
    {rgba8(220, 44, 52),  0.0f,  0.05f, -0.35f}, {rgba8(220, 44, 52), -0.35f, 0.05f,  0.0f},
    // Seta de direcao (+Z = frente)
    {rgba8(255, 220, 120), 0.0f, 1.0f, 0.0f}, {rgba8(255, 220, 120), 0.0f, 1.0f, 0.85f},
    // Linha dos ombros
    {rgba8(200, 200, 220), -0.32f, 1.38f, 0.0f}, {rgba8(200, 200, 220), 0.32f, 1.38f, 0.0f},
};
bool g_locator_flushed = false;

} // namespace

void Dante::init_locator_lines() {
    if (!g_locator_flushed) {
        sceKernelDcacheWritebackRange(g_dante_locator, sizeof(g_dante_locator));
        g_locator_flushed = true;
    }
}

bool Dante::load_assets(GuRenderer& renderer) {
    init_locator_lines();
    release();
    const bool ok = body_model_.load_from_file("assets/dante/dante.dmcm", renderer);
    sword_model_.load_from_file("assets/dante/sword.dmcm", renderer);
    return ok;
}

void Dante::release() {
    body_model_.release();
    sword_model_.release();
}

void Dante::spawn(const Vec3& pos, float yaw) {
    pos_ = pos;
    vel_ = {0.0f, 0.0f, 0.0f};
    yaw_ = yaw;
    state_ = DanteState::Idle;
    state_timer_ = 0.0f;
    grounded_ = true;
    combo_buffered_ = false;
    devil_trigger_ = false;
}

void Dante::update(float dt,
                   const InputState& input,
                   const Vec2& world_move_xz,
                   const Room& room,
                   AudioEngine& audio) {
    state_timer_ += dt;

    if (input.is_pressed(PSP_CTRL_LTRIGGER)) {
        devil_trigger_ = !devil_trigger_;
    }

    const float mult = devil_trigger_ ? 1.2f : 1.0f;
    const float move_len = world_move_xz.length();
    const bool has_move = move_len > 0.05f;
    const Vec2 move_dir = has_move ? Vec2{world_move_xz.x / move_len, world_move_xz.y / move_len}
                                   : Vec2{0.0f, 0.0f};

    const bool want_attack = input.is_pressed(PSP_CTRL_TRIANGLE);
    const bool want_dodge  = input.is_pressed(PSP_CTRL_CIRCLE);
    const bool want_jump   = input.is_pressed(PSP_CTRL_CROSS);
    const bool want_shoot  = input.is_pressed(PSP_CTRL_SQUARE);

    if (want_shoot) {
        audio.play(AudioClip::Gunshot);
    }

    switch (state_) {
        case DanteState::Idle:
        case DanteState::Walk:
        case DanteState::Run: {
            if (want_jump && grounded_) {
                vel_.y = kJumpVel;
                grounded_ = false;
                state_ = DanteState::Jump;
                state_timer_ = 0.0f;
                break;
            }
            if (want_dodge && grounded_) {
                if (has_move) yaw_ = std::atan2(move_dir.x, move_dir.y);
                vel_.x = std::sin(yaw_) * kDodgeSpeed * mult;
                vel_.z = std::cos(yaw_) * kDodgeSpeed * mult;
                state_ = DanteState::Dodge;
                state_timer_ = 0.0f;
                break;
            }
            if (want_attack && grounded_) {
                if (has_move) yaw_ = std::atan2(move_dir.x, move_dir.y);
                vel_.x = std::sin(yaw_) * 1.6f;
                vel_.z = std::cos(yaw_) * 1.6f;
                audio.play(AudioClip::SwordSlash);
                state_ = DanteState::SwordCombo1;
                state_timer_ = 0.0f;
                combo_buffered_ = false;
                break;
            }
            if (has_move) {
                const bool running = (move_len >= 0.62f);
                const float speed = (running ? kRunSpeed : kWalkSpeed) * mult * clampf(move_len, 0.25f, 1.0f);
                vel_.x = move_dir.x * speed;
                vel_.z = move_dir.y * speed;
                yaw_ = move_angle_towards(yaw_, std::atan2(move_dir.x, move_dir.y), kTurnSpeed * dt);
                state_ = running ? DanteState::Run : DanteState::Walk;
            } else {
                vel_.x = 0.0f;
                vel_.z = 0.0f;
                state_ = DanteState::Idle;
            }
            break;
        }

        case DanteState::Dodge: {
            vel_.x *= clampf(1.0f - 2.5f * dt, 0.0f, 1.0f);
            vel_.z *= clampf(1.0f - 2.5f * dt, 0.0f, 1.0f);
            if (state_timer_ >= 0.28f) {
                state_ = DanteState::Idle;
                state_timer_ = 0.0f;
            }
            break;
        }

        case DanteState::SwordCombo1:
        case DanteState::SwordCombo2:
        case DanteState::SwordCombo3: {
            vel_.x *= clampf(1.0f - 6.5f * dt, 0.0f, 1.0f);
            vel_.z *= clampf(1.0f - 6.5f * dt, 0.0f, 1.0f);
            if (want_attack && state_timer_ >= 0.08f && state_ != DanteState::SwordCombo3) {
                combo_buffered_ = true;
            }
            const float dur = (state_ == DanteState::SwordCombo3) ? 0.38f : 0.26f;
            if (state_timer_ >= dur) {
                if (combo_buffered_ && state_ == DanteState::SwordCombo1) {
                    audio.play(AudioClip::SwordSlash);
                    state_ = DanteState::SwordCombo2;
                    state_timer_ = 0.0f;
                    combo_buffered_ = false;
                } else if (combo_buffered_ && state_ == DanteState::SwordCombo2) {
                    audio.play(AudioClip::SwordSlash);
                    state_ = DanteState::SwordCombo3;
                    state_timer_ = 0.0f;
                    combo_buffered_ = false;
                } else {
                    state_ = DanteState::Idle;
                    state_timer_ = 0.0f;
                }
            }
            break;
        }

        case DanteState::Jump: {
            if (has_move) {
                vel_.x = lerpf(vel_.x, move_dir.x * kRunSpeed * 0.72f, clampf(6.0f * dt, 0.0f, 1.0f));
                vel_.z = lerpf(vel_.z, move_dir.y * kRunSpeed * 0.72f, clampf(6.0f * dt, 0.0f, 1.0f));
                yaw_ = move_angle_towards(yaw_, std::atan2(move_dir.x, move_dir.y), kTurnSpeed * 0.6f * dt);
            }
            if (want_shoot && pos_.y > 0.30f) {
                vel_.y = 0.65f;
                state_ = DanteState::AirShoot;
                state_timer_ = 0.0f;
            }
            break;
        }

        case DanteState::AirShoot: {
            vel_.x *= clampf(1.0f - 4.0f * dt, 0.0f, 1.0f);
            vel_.z *= clampf(1.0f - 4.0f * dt, 0.0f, 1.0f);
            if (want_shoot && pos_.y > 0.30f) {
                vel_.y = 0.55f;
                state_timer_ = 0.0f;
            }
            if (state_timer_ >= 0.20f) {
                state_ = DanteState::Jump;
                state_timer_ = 0.0f;
            }
            break;
        }
    }

    if (!grounded_) {
        const float g = (state_ == DanteState::AirShoot) ? kAirShootGravity : kGravity;
        vel_.y -= g * dt;
    }

    pos_ = pos_ + vel_ * dt;
    if (pos_.y <= 0.0f) {
        pos_.y = 0.0f;
        vel_.y = 0.0f;
        if (!grounded_) {
            grounded_ = true;
            if (state_ == DanteState::Jump || state_ == DanteState::AirShoot) {
                state_ = DanteState::Idle;
                state_timer_ = 0.0f;
            }
        }
    }

    room.clamp_position(pos_, kRadius);
}

void Dante::render_at(GuRenderer& renderer, const Vec3& pos, float yaw) const {
    if (body_model_.is_loaded()) {
        renderer.draw_model(body_model_, pos, {0.0f, yaw, 0.0f});
        if (sword_model_.is_loaded()) {
            renderer.draw_model(sword_model_, pos, {0.0f, yaw, 0.0f});
        }
    } else {
        renderer.draw_lines_3d(g_dante_locator, 14, pos, {0.0f, yaw, 0.0f});
    }
}

void Dante::render(GuRenderer& renderer) const {
    render_at(renderer, pos_, yaw_);
}

} // namespace dmc
