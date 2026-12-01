#pragma once

#include <cstdint>
#include "core/input.hpp"
#include "core/types.hpp"
#include "assets/model.hpp"
#include "combat/combat_fsm.hpp"

namespace dmc {

class AudioEngine;
class EnemySystem;
class GuRenderer;
class Room;
class StyleTracker;

enum class DanteState : uint8_t {
    Idle = 0,
    Walk,
    Run,
    Jump,
    Dodge,
    SwordCombo1,
    SwordCombo2,
    SwordCombo3,
    Stinger,
    HighTime,
    HelmBreaker,
    Shoot,
    AirShoot
};

struct Mat34 {
    float m[3][4];
};

struct SkinWeight {
    uint8_t b0, b1, b2;
    uint8_t w0, w1, w2;
};

struct AnimClip {
    uint16_t frame_count = 0;
    uint16_t fps = 30;
    Vec3* poses = nullptr; // frame_count * 28
};

class Dante {
public:
    Dante() = default;
    ~Dante() { release(); }

    Dante(const Dante&) = delete;
    Dante& operator=(const Dante&) = delete;

    static constexpr int kBoneCount = 28;
    static constexpr int kAnimClipCount = 8;
    static constexpr float kBodyRadius = 0.42f;
    static constexpr float kBodyHeight = 1.78f;
    static constexpr float kDtMinActivate = 20.0f;
    static constexpr float kDtDamageMult = 1.50f;
    static constexpr float kDtSpeedMult = 1.28f;
    static constexpr float kDtDefenseMult = 0.60f;
    static constexpr float kDtRegenPerSec = 5.5f;
    static constexpr float kDtDrainPerSec = 9.5f;

    bool load_assets(GuRenderer& renderer);
    void release();

    void spawn(const Vec3& pos, float yaw);
    void set_pose(const Vec3& pos, float yaw);
    void set_cutscene_pose(const Vec3& pos, float yaw, DanteState anim_state, float dt);

    // Grava inputs mesmo durante frames congelados de hitstop
    void buffer_input(const InputState& input);

    // Retorna quantidade de frames de hitstop (0, 3 ou 4) quando um golpe conecta
    // external_locked_target >= -1 usa diretamente o alvo resolvido por LockOnSystem.
    int update(float dt,
               const InputState& input,
               const Vec2& world_move_xz,
               const Room* room,
               EnemySystem* enemies,
               StyleTracker* style,
               AudioEngine& audio,
               bool allow_lockon,
               int external_locked_target = -2);

    void apply_damage(float dmg, StyleTracker* style);

    void render(GuRenderer& renderer) const;
    void render_at(GuRenderer& renderer, const Vec3& pos, float yaw) const;

    bool model_loaded() const { return body_model_.is_loaded(); }
    bool sword_loaded() const { return sword_model_.is_loaded(); }
    bool gun_loaded() const { return gun_model_.is_loaded(); }
    bool skin_loaded() const { return skin_weights_ != nullptr; }
    bool anims_loaded() const { return anim_clips_loaded_; }
    const Model& body_model() const { return body_model_; }

    const Vec3& position() const { return pos_; }
    Vec3& mutable_position() { return pos_; }
    float yaw() const { return yaw_; }
    DanteState state() const { return state_; }
    const char* state_name() const;

    bool is_invulnerable() const {
        return (state_ == DanteState::Dodge && state_timer_ < 0.24f) || hurt_invuln_ > 0.0f;
    }
    bool devil_trigger() const { return devil_trigger_; }
    int locked_target() const { return locked_target_; }
    float hp() const { return hp_; }
    float max_hp() const { return max_hp_; }
    bool is_dead() const { return hp_ <= 0.0f; }
    float dt_gauge() const { return dt_gauge_; }
    float max_dt() const { return 100.0f; }

private:
    void init_vfx();
    bool load_skin_weights(const char* rel_path);
    bool load_anim_clips(const char* rel_path);
    void sample_ps2_clip(int clip_idx, float time_sec, bool loop, Vec3 out_rot[kBoneCount]) const;
    void update_skeleton_and_skin(float dt);
    bool start_dodge_roll(const Vec2& move_dir,
                          bool has_move,
                          const Vec2& to_target_xz,
                          bool has_target,
                          float speed_mult);

    Model body_model_{};
    Model sword_model_{};
    Model gun_model_{};

    TexturedVertex* bind_verts_ = nullptr;
    SkinWeight* skin_weights_ = nullptr;
    uint32_t bind_vert_count_ = 0;

    AnimClip clips_[kAnimClipCount]{};
    bool anim_clips_loaded_ = false;

    Vec3 bone_rot_[kBoneCount]{};
    Mat34 bone_skin_[kBoneCount]{};
    Mat34 bone_world_[kBoneCount]{};
    float anim_time_ = 0.0f;

    Vec3 pos_{0.0f, 0.0f, 0.0f};
    Vec3 vel_{0.0f, 0.0f, 0.0f};
    float yaw_ = 0.0f;
    float floor_y_ = 0.0f;

    DanteState state_ = DanteState::Idle;
    float state_timer_ = 0.0f;
    bool grounded_ = true;
    bool wall_jumped_ = false;
    CombatStateMachine combat_{};
    float dodge_cooldown_ = 0.0f;
    float coyote_timer_ = 0.0f;
    float jump_buffer_ = 0.0f;
    float landing_timer_ = 0.0f;
    int8_t dodge_side_sign_ = 0; // 0 = rolamento frontal, -1/+1 = rolamento lateral em Lock-On

    int locked_target_ = -1;
    float hp_ = 100.0f;
    float max_hp_ = 100.0f;
    float hurt_invuln_ = 0.0f;
    float hit_flash_ = 0.0f;
    bool devil_trigger_ = false;
    float dt_gauge_ = 100.0f;
    float dt_burst_timer_ = 0.0f;
    uint32_t dt_burst_attack_id_ = 900000u;
};

} // namespace dmc
