#pragma once

#include <cstdint>
#include "core/input.hpp"
#include "core/types.hpp"
#include "gfx/model.hpp"

namespace dmc {

class AudioEngine;
class GuRenderer;
class Room;

enum class DanteState : uint8_t {
    Idle = 0,
    Walk,
    Run,
    Jump,
    Dodge,
    SwordCombo1,
    SwordCombo2,
    SwordCombo3,
    Shoot,
    AirShoot
};

// Matriz afim 3x4 leve para skinning em tempo real dos 28 ossos do Dante no PSP (333 MHz)
struct Mat34 {
    float m[3][4];
};

class Dante {
public:
    static constexpr int kBoneCount = 28;

    bool load_assets(GuRenderer& renderer);
    void release();

    void spawn(const Vec3& pos, float yaw);
    void update(float dt,
                const InputState& input,
                const Vec2& world_move_xz,
                const Room* room,
                AudioEngine& audio);

    void render(GuRenderer& renderer) const;
    void render_at(GuRenderer& renderer, const Vec3& pos, float yaw) const;

    bool model_loaded() const { return body_model_.is_loaded(); }
    bool sword_loaded() const { return sword_model_.is_loaded(); }
    bool bones_loaded() const { return bone_ids_ != nullptr; }
    const Model& body_model() const { return body_model_; }

    const Vec3& position() const { return pos_; }
    float yaw() const { return yaw_; }
    DanteState state() const { return state_; }
    const char* state_name() const;
    bool devil_trigger() const { return devil_trigger_; }

private:
    void init_locator_lines();
    bool load_bone_ids(const char* rel_path);
    void update_skeleton_and_skin(float dt);

    Model body_model_{};
    Model sword_model_{};

    // Copia imutavel da bind-pose (T-pose) e bone_id por vertice para skinning rapido
    TexturedVertex* bind_verts_ = nullptr;
    uint8_t* bone_ids_ = nullptr;
    uint32_t bind_vert_count_ = 0;

    // Angulos locais suavizados (XYZ em radianos) de cada osso + matrizes globais calculadas
    Vec3 bone_rot_[kBoneCount]{};
    Mat34 bone_skin_[kBoneCount]{};
    Mat34 bone_world_[kBoneCount]{};
    float anim_time_ = 0.0f;

    Vec3 pos_{0.0f, 0.0f, 0.0f};
    Vec3 vel_{0.0f, 0.0f, 0.0f};
    float yaw_ = 0.0f;

    DanteState state_ = DanteState::Idle;
    float state_timer_ = 0.0f;
    bool grounded_ = true;
    bool combo_buffered_ = false;
    bool devil_trigger_ = false;
};

} // namespace dmc
