#pragma once

#include <cstdint>
#include "core/input.hpp"
#include "core/types.hpp"
#include "gfx/model.hpp"

namespace dmc {

class AudioEngine;
class GuRenderer;
class Room;

// Maquina de estados do Dante preparada para receber animacoes reais (keyframes/esqueleto do PL00)
enum class DanteState : uint8_t {
    Idle = 0,
    Walk,
    Run,
    Jump,
    Dodge,
    SwordCombo1,
    SwordCombo2,
    SwordCombo3,
    AirShoot
};

class Dante {
public:
    bool load_assets(GuRenderer& renderer);
    void release();

    void spawn(const Vec3& pos, float yaw);
    void update(float dt,
                const InputState& input,
                const Vec2& world_move_xz,
                const Room& room,
                AudioEngine& audio);

    void render(GuRenderer& renderer) const;
    void render_at(GuRenderer& renderer, const Vec3& pos, float yaw) const;

    bool model_loaded() const { return body_model_.is_loaded(); }
    bool sword_loaded() const { return sword_model_.is_loaded(); }
    const Model& body_model() const { return body_model_; }

    const Vec3& position() const { return pos_; }
    float yaw() const { return yaw_; }
    DanteState state() const { return state_; }
    bool devil_trigger() const { return devil_trigger_; }

private:
    void init_locator_lines();

    Model body_model_{};
    Model sword_model_{};

    Vec3 pos_{0.0f, 0.0f, 3.0f};
    Vec3 vel_{0.0f, 0.0f, 0.0f};
    float yaw_ = kPi;

    DanteState state_ = DanteState::Idle;
    float state_timer_ = 0.0f;
    bool grounded_ = true;
    bool combo_buffered_ = false;
    bool devil_trigger_ = false;
};

} // namespace dmc
