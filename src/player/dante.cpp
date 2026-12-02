#include "player/dante.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pspkernel.h>
#include "audio/audio.hpp"
#include "combat/combat.hpp"
#include "assets/room.hpp"
#include "render/gu_renderer.hpp"

namespace dmc {

namespace {

constexpr float kWalkSpeed = 3.2f;
constexpr float kRunSpeed = 6.3f;
constexpr float kDodgeSpeed = 9.4f;
constexpr float kJumpVel = 7.8f;
constexpr float kGravity = 20.5f;
constexpr float kAirShootGravity = 2.2f;
constexpr float kTurnSpeed = 16.0f;
constexpr float kGroundAccel = 26.0f;
constexpr float kGroundDecel = 22.0f;
constexpr float kRadius = 0.42f;
constexpr float kDeg2Rad = kPi / 180.0f;

DanteState map_combat_move(CombatMove m) {
    switch (m) {
        case CombatMove::SwordCombo1: return DanteState::SwordCombo1;
        case CombatMove::SwordCombo2: return DanteState::SwordCombo2;
        case CombatMove::SwordCombo3: return DanteState::SwordCombo3;
        case CombatMove::HighTime:    return DanteState::HighTime;
        case CombatMove::Stinger:     return DanteState::Stinger;
        case CombatMove::GroundShoot: return DanteState::Shoot;
        case CombatMove::AirShoot:    return DanteState::AirShoot;
        case CombatMove::HelmBreaker: return DanteState::HelmBreaker;
        default:                      return DanteState::Idle;
    }
}

struct BoneDef {
    int parent;
    Vec3 pivot;
};

const BoneDef kDanteBones[Dante::kBoneCount] = {
    {-1, { 0.0000f, 1.1000f, -0.0060f}}, // 0: Root (PL00.PLD 0x378e0)
    { 0, { 0.0000f, 1.1000f, -0.0060f}}, // 1: Waist (parent=0 per PL00.PLD)
    { 1, { 0.0000f, 1.3400f, -0.0500f}}, // 2: Chest
    { 2, { 0.0000f, 1.5500f, -0.0600f}}, // 3: Neck
    { 3, { 0.0000f, 1.6200f, -0.0400f}}, // 4: Head
    { 2, {-0.0300f, 1.5000f, -0.0500f}}, // 5: R Clavicle
    { 5, {-0.1850f, 1.5350f, -0.0500f}}, // 6: R Upper Arm
    { 6, {-0.4600f, 1.5350f, -0.0500f}}, // 7: R Forearm
    { 7, {-0.7350f, 1.5350f, -0.0250f}}, // 8: R Hand
    { 8, {-0.7750f, 1.5150f,  0.0170f}}, // 9: R Thumb
    { 8, {-0.8200f, 1.5500f, -0.0110f}}, // 10: R Fingers A
    { 8, {-0.8210f, 1.5501f, -0.0410f}}, // 11: R Fingers B
    { 2, { 0.0300f, 1.5000f, -0.0500f}}, // 12: L Clavicle
    {12, { 0.1850f, 1.5350f, -0.0500f}}, // 13: L Upper Arm
    {13, { 0.4600f, 1.5350f, -0.0500f}}, // 14: L Forearm
    {14, { 0.7350f, 1.5350f, -0.0250f}}, // 15: L Hand
    {15, { 0.7750f, 1.5150f,  0.0170f}}, // 16: L Thumb
    {15, { 0.8200f, 1.5500f, -0.0110f}}, // 17: L Fingers A
    {15, { 0.8210f, 1.5501f, -0.0410f}}, // 18: L Fingers B
    { 0, { 0.0000f, 1.1000f, -0.0060f}}, // 19: Pelvis
    {19, {-0.1100f, 1.0300f,  0.0200f}}, // 20: R Thigh
    {20, {-0.1100f, 0.5597f,  0.0202f}}, // 21: R Shin
    {21, {-0.1110f, 0.1338f,  0.0200f}}, // 22: R Foot
    {22, {-0.1157f, 0.0137f,  0.1099f}}, // 23: R Toe
    {19, { 0.1100f, 1.0300f,  0.0200f}}, // 24: L Thigh
    {24, { 0.1100f, 0.5597f,  0.0202f}}, // 25: L Shin
    {25, { 0.1100f, 0.1338f,  0.0200f}}, // 26: L Foot
    {26, { 0.1147f, 0.0137f,  0.1099f}}, // 27: L Toe
};

const int kBoneOrder[Dante::kBoneCount] = {
    0, 19, 1, 2, 3, 4,
    5, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16, 17, 18,
    20, 21, 22, 23,
    24, 25, 26, 27
};

Mat34 mat_identity() {
    return {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
}

Mat34 mat_mul(const Mat34& a, const Mat34& b) {
    Mat34 r{};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            r.m[row][col] = a.m[row][0] * b.m[0][col] +
                            a.m[row][1] * b.m[1][col] +
                            a.m[row][2] * b.m[2][col];
        }
        r.m[row][3] = a.m[row][0] * b.m[0][3] +
                      a.m[row][1] * b.m[1][3] +
                      a.m[row][2] * b.m[2][3] + a.m[row][3];
    }
    return r;
}

Mat34 mat_trs(const Vec3& t, const Vec3& rot_rad) {
    const float sx = std::sin(rot_rad.x), cx = std::cos(rot_rad.x);
    const float sy = std::sin(rot_rad.y), cy = std::cos(rot_rad.y);
    const float sz = std::sin(rot_rad.z), cz = std::cos(rot_rad.z);

    Mat34 r{};
    r.m[0][0] = cz * cy;
    r.m[0][1] = cz * sy * sx - sz * cx;
    r.m[0][2] = cz * sy * cx + sz * sx;
    r.m[0][3] = t.x;

    r.m[1][0] = sz * cy;
    r.m[1][1] = sz * sy * sx + cz * cx;
    r.m[1][2] = sz * sy * cx - cz * sx;
    r.m[1][3] = t.y;

    r.m[2][0] = -sy;
    r.m[2][1] = cy * sx;
    r.m[2][2] = cy * cx;
    r.m[2][3] = t.z;
    return r;
}

Mat34 mat_basis_z_up(const Vec3& dir_z, const Vec3& hint_y, const Vec3& t) {
    const Vec3 bz = normalize_or_zero(dir_z);
    Vec3 bx = normalize_or_zero(cross(hint_y, bz));
    if (bx.length_sq() < 1e-4f) {
        bx = {1.0f, 0.0f, 0.0f};
    }
    const Vec3 by = cross(bz, bx);
    Mat34 r{};
    r.m[0][0] = bx.x; r.m[0][1] = by.x; r.m[0][2] = bz.x; r.m[0][3] = t.x;
    r.m[1][0] = bx.y; r.m[1][1] = by.y; r.m[1][2] = bz.y; r.m[1][3] = t.y;
    r.m[2][0] = bx.z; r.m[2][1] = by.z; r.m[2][2] = bz.z; r.m[2][3] = t.z;
    return r;
}

ScePspFMatrix4 to_gu_matrix(const Mat34& m) {
    ScePspFMatrix4 out{};
    out.x = {m.m[0][0], m.m[1][0], m.m[2][0], 0.0f};
    out.y = {m.m[0][1], m.m[1][1], m.m[2][1], 0.0f};
    out.z = {m.m[0][2], m.m[1][2], m.m[2][2], 0.0f};
    out.w = {m.m[0][3], m.m[1][3], m.m[2][3], 1.0f};
    return out;
}

constexpr int kShadowSegments = 24;
alignas(16) LineVertex g_dante_shadow[kShadowSegments * 9];
alignas(16) LineVertex g_slash_arc[8 * 6];
constexpr int kDtAuraSegments = 12;
alignas(16) LineVertex g_dt_aura_tris[kDtAuraSegments * 6];
bool g_vfx_flushed = false;

SceUID open_asset_ro(const char* rel_path) {
    SceUID fd = sceIoOpen(rel_path, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    char full[256];
    std::snprintf(full, sizeof(full), "host0:/%s", rel_path);
    return sceIoOpen(full, PSP_O_RDONLY, 0);
}

} // namespace

const char* Dante::state_name() const {
    switch (state_) {
        case DanteState::Idle:        return "IDLE";
        case DanteState::Walk:        return "WALK";
        case DanteState::Run:         return "RUN";
        case DanteState::Jump:        return "JUMP";
        case DanteState::Dodge:       return "DODGE";
        case DanteState::SwordCombo1: return "COMBO 1";
        case DanteState::SwordCombo2: return "COMBO 2";
        case DanteState::SwordCombo3: return "COMBO 3";
        case DanteState::Stinger:     return "STINGER";
        case DanteState::HighTime:    return "HIGH TIME";
        case DanteState::HelmBreaker: return "HELM BREAKER";
        case DanteState::Shoot:       return "EBONY+IVORY";
        case DanteState::AirShoot:    return "AIR SHOOT";
    }
    return "IDLE";
}

void Dante::init_vfx() {
    if (g_vfx_flushed) return;

    // Sombra circular suave em 2 aneis concentricos (alpha 165 -> 115 -> 0, sem quinas)
    const uint32_t sh_center = rgba8(4, 4, 8, 165);
    const uint32_t sh_mid    = rgba8(4, 4, 8, 115);
    const uint32_t sh_edge   = rgba8(4, 4, 8, 0);
    constexpr float kShInnerR = 0.21f;
    constexpr float kShOuterR = 0.46f;
    constexpr float kShY = 0.018f;
    int sh_i = 0;
    for (int i = 0; i < kShadowSegments; ++i) {
        const float a0 = (kTwoPi * i) / static_cast<float>(kShadowSegments);
        const float a1 = (kTwoPi * (i + 1)) / static_cast<float>(kShadowSegments);
        const float c0 = std::cos(a0), s0 = std::sin(a0);
        const float c1 = std::cos(a1), s1 = std::sin(a1);

        g_dante_shadow[sh_i++] = {sh_center, 0.0f, kShY, 0.0f};
        g_dante_shadow[sh_i++] = {sh_mid, c1 * kShInnerR, kShY, s1 * kShInnerR};
        g_dante_shadow[sh_i++] = {sh_mid, c0 * kShInnerR, kShY, s0 * kShInnerR};

        g_dante_shadow[sh_i++] = {sh_mid, c0 * kShInnerR, kShY, s0 * kShInnerR};
        g_dante_shadow[sh_i++] = {sh_mid, c1 * kShInnerR, kShY, s1 * kShInnerR};
        g_dante_shadow[sh_i++] = {sh_edge, c1 * kShOuterR, kShY, s1 * kShOuterR};

        g_dante_shadow[sh_i++] = {sh_mid, c0 * kShInnerR, kShY, s0 * kShInnerR};
        g_dante_shadow[sh_i++] = {sh_edge, c1 * kShOuterR, kShY, s1 * kShOuterR};
        g_dante_shadow[sh_i++] = {sh_edge, c0 * kShOuterR, kShY, s0 * kShOuterR};
    }

    int si = 0;
    const uint32_t sl_col = rgba8(215, 232, 255, 170);
    for (int i = 0; i < 8; ++i) {
        const float t0 = -1.1f + (2.2f * i) / 8.0f;
        const float t1 = -1.1f + (2.2f * (i + 1)) / 8.0f;
        const Vec3 p0{std::sin(t0) * 0.72f, 0.0f, std::cos(t0) * 0.72f};
        const Vec3 p1{std::sin(t0) * 1.62f, 0.0f, std::cos(t0) * 1.62f};
        const Vec3 p2{std::sin(t1) * 1.62f, 0.0f, std::cos(t1) * 1.62f};
        const Vec3 p3{std::sin(t1) * 0.72f, 0.0f, std::cos(t1) * 0.72f};
        g_slash_arc[si++] = {sl_col, p0.x, p0.y, p0.z};
        g_slash_arc[si++] = {sl_col, p1.x, p1.y, p1.z};
        g_slash_arc[si++] = {sl_col, p2.x, p2.y, p2.z};
        g_slash_arc[si++] = {sl_col, p0.x, p0.y, p0.z};
        g_slash_arc[si++] = {sl_col, p2.x, p2.y, p2.z};
        g_slash_arc[si++] = {sl_col, p3.x, p3.y, p3.z};
    }

    int ai = 0;
    const uint32_t dt_bot = rgba8(190, 68, 255, 210);
    const uint32_t dt_top = rgba8(115, 24, 210, 0);
    for (int i = 0; i < kDtAuraSegments; ++i) {
        const float a0 = (kTwoPi * i) / static_cast<float>(kDtAuraSegments);
        const float a1 = (kTwoPi * (i + 1)) / static_cast<float>(kDtAuraSegments);
        const Vec3 b0{std::cos(a0) * 0.56f, 0.05f, std::sin(a0) * 0.56f};
        const Vec3 b1{std::cos(a1) * 0.56f, 0.05f, std::sin(a1) * 0.56f};
        const Vec3 t0{std::cos(a0) * 0.86f, 1.85f, std::sin(a0) * 0.86f};
        const Vec3 t1{std::cos(a1) * 0.86f, 1.85f, std::sin(a1) * 0.86f};
        g_dt_aura_tris[ai++] = {dt_bot, b0.x, b0.y, b0.z};
        g_dt_aura_tris[ai++] = {dt_top, t1.x, t1.y, t1.z};
        g_dt_aura_tris[ai++] = {dt_bot, b1.x, b1.y, b1.z};
        g_dt_aura_tris[ai++] = {dt_bot, b0.x, b0.y, b0.z};
        g_dt_aura_tris[ai++] = {dt_top, t0.x, t0.y, t0.z};
        g_dt_aura_tris[ai++] = {dt_top, t1.x, t1.y, t1.z};
    }

    sceKernelDcacheWritebackRange(g_dante_shadow, sizeof(g_dante_shadow));
    sceKernelDcacheWritebackRange(g_slash_arc, sizeof(g_slash_arc));
    sceKernelDcacheWritebackRange(g_dt_aura_tris, sizeof(g_dt_aura_tris));
    g_vfx_flushed = true;
}

bool Dante::load_skin_weights(const char* rel_path) {
    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    struct { char magic[4]; uint32_t ver; uint32_t count; } hdr{};
    if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr)) ||
        std::memcmp(hdr.magic, "DMCS", 4) != 0 || hdr.ver != 1 ||
        hdr.count != body_model_.total_vertices()) {
        sceIoClose(fd);
        return false;
    }

    const size_t bytes = sizeof(SkinWeight) * hdr.count;
    skin_weights_ = static_cast<SkinWeight*>(std::malloc(bytes));
    if (!skin_weights_ || sceIoRead(fd, skin_weights_, bytes) != static_cast<int>(bytes)) {
        if (skin_weights_) { std::free(skin_weights_); skin_weights_ = nullptr; }
        sceIoClose(fd);
        return false;
    }
    sceIoClose(fd);
    return true;
}

bool Dante::load_anim_clips(const char* rel_path) {
    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    struct { char magic[4]; uint16_t ver; uint16_t clip_count; } hdr{};
    if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr)) ||
        std::memcmp(hdr.magic, "DMCA", 4) != 0 || hdr.ver != 1 ||
        hdr.clip_count == 0 || hdr.clip_count > kAnimClipCount) {
        sceIoClose(fd);
        return false;
    }

    for (int i = 0; i < hdr.clip_count; ++i) {
        uint16_t nf = 0, fps = 30;
        if (sceIoRead(fd, &nf, 2) != 2 || sceIoRead(fd, &fps, 2) != 2 || nf == 0) {
            for (int k = 0; k < i; ++k) {
                std::free(clips_[k].poses);
                clips_[k] = {};
            }
            sceIoClose(fd);
            return false;
        }
        const size_t bytes = static_cast<size_t>(nf) * kBoneCount * sizeof(Vec3);
        auto* pbuf = static_cast<Vec3*>(std::malloc(bytes));
        if (!pbuf || sceIoRead(fd, pbuf, bytes) != static_cast<int>(bytes)) {
            if (pbuf) std::free(pbuf);
            for (int k = 0; k < i; ++k) {
                std::free(clips_[k].poses);
                clips_[k] = {};
            }
            sceIoClose(fd);
            return false;
        }
        clips_[i] = {nf, fps, pbuf};
    }

    sceIoClose(fd);
    anim_clips_loaded_ = true;
    return true;
}

bool Dante::load_assets(GuRenderer& renderer) {
    init_vfx();
    release();

    const bool ok = body_model_.load_from_file("assets/dante/dante.dmcm", renderer);
    sword_model_.load_from_file("assets/dante/sword.dmcm", renderer);
    gun_model_.load_from_file("assets/dante/gun.dmcm", renderer);

    if (ok && body_model_.vertices() != nullptr) {
        bind_vert_count_ = body_model_.total_vertices();
        const size_t bytes = sizeof(TexturedVertex) * bind_vert_count_;
        bind_verts_ = static_cast<TexturedVertex*>(std::malloc(bytes));
        if (bind_verts_) {
            std::memcpy(bind_verts_, body_model_.vertices(), bytes);
            load_skin_weights("assets/dante/dante_skin.bin");
        }
        load_anim_clips("assets/dante/dante_anims.bin");

        for (int i = 0; i < kBoneCount; ++i) {
            bone_rot_[i] = {0.0f, 0.0f, 0.0f};
            bone_skin_[i] = mat_identity();
            bone_world_[i] = mat_identity();
        }
        update_skeleton_and_skin(1.0f);
    }
    return ok;
}

void Dante::release() {
    if (bind_verts_) { std::free(bind_verts_); bind_verts_ = nullptr; }
    if (skin_weights_) { std::free(skin_weights_); skin_weights_ = nullptr; }
    for (int i = 0; i < kAnimClipCount; ++i) {
        if (clips_[i].poses) { std::free(clips_[i].poses); clips_[i].poses = nullptr; }
        clips_[i].frame_count = 0;
    }
    anim_clips_loaded_ = false;
    bind_vert_count_ = 0;
    body_model_.release();
    sword_model_.release();
    gun_model_.release();
}

void Dante::spawn(const Vec3& pos, float yaw) {
    pos_ = pos;
    floor_y_ = pos.y;
    vel_ = {0.0f, 0.0f, 0.0f};
    yaw_ = yaw;
    state_ = DanteState::Idle;
    state_timer_ = 0.0f;
    grounded_ = true;
    wall_jumped_ = false;
    combat_.reset();
    locked_target_ = -1;
    hp_ = 100.0f;
    max_hp_ = 100.0f;
    hurt_invuln_ = 0.0f;
    hit_flash_ = 0.0f;
    devil_trigger_ = false;
    dt_gauge_ = 100.0f;
    dt_burst_timer_ = 0.0f;
    dodge_cooldown_ = 0.0f;
    coyote_timer_ = 0.0f;
    jump_buffer_ = 0.0f;
    landing_timer_ = 0.0f;
    dodge_side_sign_ = 0;
    update_skeleton_and_skin(0.5f);
}

void Dante::set_pose(const Vec3& pos, float yaw) {
    pos_ = pos;
    floor_y_ = pos.y;
    vel_ = {0.0f, 0.0f, 0.0f};
    yaw_ = yaw;
    grounded_ = true;
    wall_jumped_ = false;
    combat_.reset();
    locked_target_ = -1;
    state_ = DanteState::Idle;
    state_timer_ = 0.0f;
    dodge_cooldown_ = 0.0f;
    coyote_timer_ = 0.0f;
    jump_buffer_ = 0.0f;
    landing_timer_ = 0.0f;
    dodge_side_sign_ = 0;
}

void Dante::set_cutscene_pose(const Vec3& pos, float yaw, DanteState anim_state, float dt) {
    pos_ = pos;
    floor_y_ = pos.y;
    vel_ = {0.0f, 0.0f, 0.0f};
    yaw_ = yaw;
    grounded_ = true;
    if (state_ != anim_state) {
        state_ = anim_state;
        state_timer_ = 0.0f;
    } else {
        state_timer_ += dt;
    }
    update_skeleton_and_skin(dt);
}

void Dante::buffer_input(const InputState& input) {
    combat_.record_input(input);
    if (input.is_pressed(PSP_CTRL_CROSS)) {
        jump_buffer_ = 0.10f;
    }
}

void Dante::apply_damage(float dmg, StyleTracker* style) {
    if (dmg <= 0.0f || is_invulnerable() || hp_ <= 0.0f) return;
    const float mult = devil_trigger_ ? kDtDefenseMult : 1.0f;
    hp_ = clampf(hp_ - dmg * mult, 0.0f, max_hp_);
    hurt_invuln_ = 0.65f;
    hit_flash_ = 0.16f;
    if (style) style->on_player_damaged();
}

void Dante::sample_ps2_clip(int clip_idx, float time_sec, bool loop, Vec3 out_rot[kBoneCount]) const {
    if (!anim_clips_loaded_ || clip_idx < 0 || clip_idx >= kAnimClipCount) return;
    const AnimClip& c = clips_[clip_idx];
    if (!c.poses || c.frame_count == 0) return;

    float f = time_sec * static_cast<float>(c.fps);
    if (loop) {
        f = std::fmod(f, static_cast<float>(c.frame_count));
        if (f < 0.0f) f += static_cast<float>(c.frame_count);
    } else {
        f = clampf(f, 0.0f, static_cast<float>(c.frame_count - 1));
    }

    const int f0 = static_cast<int>(f) % c.frame_count;
    const int f1 = loop ? ((f0 + 1) % c.frame_count) : ((f0 + 1 < c.frame_count) ? (f0 + 1) : f0);
    const float alpha = f - static_cast<float>(static_cast<int>(f));

    const Vec3* p0 = c.poses + f0 * kBoneCount;
    const Vec3* p1 = c.poses + f1 * kBoneCount;
    auto lerp_ang = [](float a, float b, float t) {
        float d = std::fmod(b - a + kPi, kTwoPi);
        if (d < 0.0f) d += kTwoPi;
        d -= kPi;
        return a + d * t;
    };
    for (int b = 1; b <= 18; ++b) {
        out_rot[b].x = lerp_ang(p0[b].x, p1[b].x, alpha);
        out_rot[b].y = lerp_ang(p0[b].y, p1[b].y, alpha);
        out_rot[b].z = lerp_ang(p0[b].z, p1[b].z, alpha);
    }
}

void Dante::update_skeleton_and_skin(float dt) {
    if (!bind_verts_ || !skin_weights_ || !body_model_.is_loaded()) return;

    anim_time_ += dt;
    Vec3 target[kBoneCount]{};
    float root_bob_y = 0.0f;

    // 1) Seleciona o clipe real do PS2 (dante_anims.bin) para os ossos superiores 1..19
    if (anim_clips_loaded_) {
        switch (state_) {
            case DanteState::Idle:        sample_ps2_clip(0, anim_time_, true, target); break;
            case DanteState::Walk:        sample_ps2_clip(1, anim_time_, true, target); break;
            case DanteState::Run:         sample_ps2_clip(2, anim_time_, true, target); break;
            case DanteState::SwordCombo1: sample_ps2_clip(3, state_timer_ * 1.4f, false, target); break;
            case DanteState::SwordCombo2: sample_ps2_clip(4, state_timer_ * 1.4f, false, target); break;
            case DanteState::SwordCombo3: sample_ps2_clip(5, state_timer_ * 1.3f, false, target); break;
            case DanteState::Jump:        sample_ps2_clip(6, state_timer_, false, target); break;
            case DanteState::Dodge:       sample_ps2_clip(7, state_timer_ * 1.3f, false, target); break;
            default:                      sample_ps2_clip(0, anim_time_, true, target); break;
        }
    }

    // Postura segura apenas se os clipes PS2 nao carregarem (Idle usa angulos reais de PL00.PLD[06])
    if (!anim_clips_loaded_) {
        const float breath = std::sin(anim_time_ * 2.4f);
        target[5]  = {0.02f,  0.04f,  22.0f * kDeg2Rad};
        target[6]  = {0.06f,  0.08f,  46.0f * kDeg2Rad + breath * 0.03f};
        target[12] = {0.02f, -0.04f, -22.0f * kDeg2Rad};
        target[13] = {0.06f, -0.08f, -46.0f * kDeg2Rad - breath * 0.03f};
    }

    // 2) Normalizacao postural de tronco/cabeca (evita dobra de ~59 graus no RUN e cabeca para tras no IDLE)
    //    + pernas (ossos 19..27) apoiadas no chao
    switch (state_) {
        case DanteState::Idle: {
            const float breath = std::sin(anim_time_ * 2.2f);
            root_bob_y = breath * 0.008f;
            // Mantem bracos/ombros/maos reais do PL00.PLD[06] (cid=1), com tronco ereto, cabeca nivelada
            // e balanco de bracos suavizado (respiracao calma sem marchar parado)
            target[1] = {target[1].x * 0.35f, 0.0f, 0.0f};
            target[2] = {target[2].x * 0.25f + breath * 0.018f, 0.0f, 0.0f};
            target[3] = {0.0f, 0.0f, 0.0f};
            target[4] = {-0.05f - breath * 0.012f, 0.0f, 0.0f};
            target[6].x *= 0.30f;
            target[13].x *= 0.30f;
            target[19] = {0.0f, 0.0f, 0.0f};
            target[20] = {-0.05f,  0.04f,  0.03f};
            target[21] = { 0.07f,  0.00f,  0.00f};
            target[24] = { 0.05f, -0.04f, -0.03f};
            target[25] = { 0.07f,  0.00f,  0.00f};
            break;
        }

        case DanteState::Walk:
        case DanteState::Run: {
            const bool run = (state_ == DanteState::Run);
            const float freq = run ? 11.5f : 7.2f;
            const float amp  = run ? 0.62f : 0.36f;
            const float s = std::sin(anim_time_ * freq);
            const float c = std::cos(anim_time_ * freq);
            root_bob_y = std::fabs(c) * (run ? 0.045f : 0.024f);
            if (run) {
                // cid=3 tem waist.x(~30 deg) + chest.x(~27 deg) = ~57 deg acumulados sobre root=0:
                // reduz proporcionalmente para inclinacao atletica controlada (~21 deg < 25 deg)
                // e compensa pescoco/cabeca na mesma proporcao para manter o olhar horizontal.
                target[1].x *= 0.38f;
                target[2].x *= 0.38f;
                target[3].x *= 0.38f;
                target[4].x *= 0.38f;
                target[19] = {0.08f, s * 0.06f, 0.0f};
            } else {
                // cid=1 (Walk real): tronco ereto (~12 deg) e cabeca nivelada acompanhando a caminhada
                target[1].x *= 0.55f;
                target[2].x *= 0.45f;
                target[3].x *= 0.45f;
                target[4].x *= 0.45f;
                target[19] = {0.02f, s * 0.04f, 0.0f};
            }
            target[20] = {-s * amp, 0.0f, 0.0f};
            target[21] = {clampf( c * amp * 1.1f + 0.22f, 0.05f, 1.05f), 0.0f, 0.0f};
            target[24] = { s * amp, 0.0f, 0.0f};
            target[25] = {clampf(-c * amp * 1.1f + 0.22f, 0.05f, 1.05f), 0.0f, 0.0f};
            break;
        }

        case DanteState::SwordCombo1:
        case DanteState::SwordCombo2:
        case DanteState::SwordCombo3:
            target[20] = {-0.26f,  0.08f,  0.05f};
            target[21] = { 0.35f,  0.00f,  0.00f};
            target[24] = { 0.28f, -0.08f, -0.05f};
            target[25] = { 0.22f,  0.00f,  0.00f};
            break;

        case DanteState::Stinger:
            // Estocada para frente com braco direito estendido segurando a Force Edge!
            target[1]  = {0.22f, -0.35f, 0.0f};
            target[2]  = {0.18f, -0.25f, 0.0f};
            target[5]  = {0.0f, 0.15f, 5.0f * kDeg2Rad};
            target[6]  = {0.0f, 1.48f, 6.0f * kDeg2Rad};
            target[7]  = {0.0f, 0.08f, 0.0f};
            target[12] = {0.0f, -0.20f, -20.0f * kDeg2Rad};
            target[13] = {0.15f, -0.60f, -45.0f * kDeg2Rad};
            target[20] = {-0.55f, 0.0f, 0.0f};
            target[21] = { 0.72f, 0.0f, 0.0f};
            target[24] = { 0.45f, 0.0f, 0.0f};
            target[25] = { 0.25f, 0.0f, 0.0f};
            break;

        case DanteState::HighTime: {
            const float t = clampf(state_timer_ / 0.36f, 0.0f, 1.0f);
            target[2]  = {lerpf(0.20f, -0.25f, t), 0.18f, 0.0f};
            target[5]  = {0.0f, 0.15f, 8.0f * kDeg2Rad};
            target[6]  = {lerpf(1.2f, -1.5f, t), 0.75f, 15.0f * kDeg2Rad};
            target[7]  = {0.0f, 0.20f, 0.0f};
            target[20] = {-0.30f, 0.0f, 0.0f};
            target[21] = { 0.45f, 0.0f, 0.0f};
            break;
        }

        case DanteState::HelmBreaker:
            target[2]  = {0.32f, 0.0f, 0.0f};
            target[5]  = {0.0f, 0.25f, 10.0f * kDeg2Rad};
            target[6]  = {0.45f, 1.05f, 12.0f * kDeg2Rad};
            target[12] = {0.0f, -0.25f, -10.0f * kDeg2Rad};
            target[13] = {0.45f, -1.05f, -12.0f * kDeg2Rad};
            target[20] = {-0.50f, 0.0f, 0.0f};
            target[21] = { 0.90f, 0.0f, 0.0f};
            target[24] = {-0.30f, 0.0f, 0.0f};
            target[25] = { 0.65f, 0.0f, 0.0f};
            break;

        case DanteState::Shoot:
        case DanteState::AirShoot:
            // Bracos estendidos para frente com Ebony & Ivory nas duas maos!
            target[2]  = {-0.04f, 0.0f, 0.0f};
            target[5]  = {0.0f,  0.12f,  4.0f * kDeg2Rad};
            target[6]  = {0.0f,  1.45f,  4.0f * kDeg2Rad};
            target[7]  = {0.0f,  0.08f,  0.0f};
            target[12] = {0.0f, -0.12f, -4.0f * kDeg2Rad};
            target[13] = {0.0f, -1.45f, -4.0f * kDeg2Rad};
            target[14] = {0.0f, -0.08f,  0.0f};
            if (state_ == DanteState::AirShoot) {
                target[20] = {-0.45f, 0.0f, 0.0f};
                target[21] = { 0.85f, 0.0f, 0.0f};
                target[24] = {-0.25f, 0.0f, 0.0f};
                target[25] = { 0.55f, 0.0f, 0.0f};
            }
            break;

        case DanteState::Jump:
            target[20] = {-0.65f, 0.0f, 0.0f};
            target[21] = { 1.10f, 0.0f, 0.0f};
            target[24] = {-0.35f, 0.0f, 0.0f};
            target[25] = { 0.70f, 0.0f, 0.0f};
            break;

        case DanteState::Dodge: {
            const float t = clampf(state_timer_ / 0.34f, 0.0f, 1.0f);
            root_bob_y = -0.34f * std::sin(t * kPi);
            target[1]  = {0.35f, 0.0f, 0.0f};
            target[2]  = {0.28f, 0.0f, 0.0f};
            target[20] = {-0.95f, 0.0f, 0.0f};
            target[21] = { 1.45f, 0.0f, 0.0f};
            target[24] = {-0.95f, 0.0f, 0.0f};
            target[25] = { 1.45f, 0.0f, 0.0f};
            break;
        }
    }

    if (grounded_ && landing_timer_ > 0.0f && state_ != DanteState::Dodge) {
        const float lt = clampf(landing_timer_ / 0.14f, 0.0f, 1.0f);
        const float dip = std::sin(lt * kPi);
        root_bob_y -= 0.14f * dip;
        target[20].x -= 0.40f * dip;
        target[21].x += 0.65f * dip;
        target[24].x -= 0.40f * dip;
        target[25].x += 0.65f * dip;
    }

    // 3) Cross-fade suave entre poses pelo menor caminho angular (evita saltos de +-180 graus)
    const float blend = clampf(dt * 14.0f, 0.0f, 1.0f);
    auto wrap_ang = [](float a) {
        float r = std::fmod(a + kPi, kTwoPi);
        if (r < 0.0f) r += kTwoPi;
        return r - kPi;
    };
    for (int i = 0; i < kBoneCount; ++i) {
        bone_rot_[i].x = wrap_ang(bone_rot_[i].x + wrap_ang(target[i].x - bone_rot_[i].x) * blend);
        bone_rot_[i].y = wrap_ang(bone_rot_[i].y + wrap_ang(target[i].y - bone_rot_[i].y) * blend);
        bone_rot_[i].z = wrap_ang(bone_rot_[i].z + wrap_ang(target[i].z - bone_rot_[i].z) * blend);
    }

    // Rotacao direta do rolamento na raiz sem causar "desenrolamento" reverso ao sair do estado
    Vec3 roll_root_rot{0.0f, 0.0f, 0.0f};
    if (state_ == DanteState::Dodge) {
        const float t = clampf(state_timer_ / 0.34f, 0.0f, 1.0f);
        if (dodge_side_sign_ != 0) {
            roll_root_rot.z = static_cast<float>(dodge_side_sign_) * t * kTwoPi;
        } else {
            roll_root_rot.x = t * kTwoPi;
        }
    }

    // 4) Cinematica direta (FK) dos 28 ossos
    for (int idx = 0; idx < kBoneCount; ++idx) {
        const int b = kBoneOrder[idx];
        const int p = kDanteBones[b].parent;
        Vec3 rel = kDanteBones[b].pivot;
        if (p >= 0) rel = rel - kDanteBones[p].pivot;
        else rel.y += root_bob_y;

        Vec3 r = bone_rot_[b];
        if (p < 0) {
            r.x += roll_root_rot.x;
            r.y += roll_root_rot.y;
            r.z += roll_root_rot.z;
        }
        const Mat34 local = mat_trs(rel, r);
        bone_world_[b] = (p >= 0) ? mat_mul(bone_world_[p], local) : local;

        const Vec3 bp = kDanteBones[b].pivot;
        Mat34 inv_bind = mat_identity();
        inv_bind.m[0][3] = -bp.x;
        inv_bind.m[1][3] = -bp.y;
        inv_bind.m[2][3] = -bp.z;
        bone_skin_[b] = mat_mul(bone_world_[b], inv_bind);
    }

    // 5) 3-Bone Smooth Linear Blend Skinning (zero fendas nos ombros/mangas!)
    TexturedVertex* dst = body_model_.mutable_vertices();
    const TexturedVertex* src = bind_verts_;
    const SkinWeight* sws = skin_weights_;
    const uint32_t n = bind_vert_count_;

    for (uint32_t i = 0; i < n; ++i) {
        const SkinWeight& sw = sws[i];
        const TexturedVertex& s = src[i];
        TexturedVertex& d = dst[i];

        const uint8_t b0 = (sw.b0 < kBoneCount) ? sw.b0 : 1;
        if (sw.w1 == 0 && sw.w2 == 0) {
            const Mat34& m = bone_skin_[b0];
            d.x  = m.m[0][0] * s.x  + m.m[0][1] * s.y  + m.m[0][2] * s.z  + m.m[0][3];
            d.y  = m.m[1][0] * s.x  + m.m[1][1] * s.y  + m.m[1][2] * s.z  + m.m[1][3];
            d.z  = m.m[2][0] * s.x  + m.m[2][1] * s.y  + m.m[2][2] * s.z  + m.m[2][3];
            d.nx = m.m[0][0] * s.nx + m.m[0][1] * s.ny + m.m[0][2] * s.nz;
            d.ny = m.m[1][0] * s.nx + m.m[1][1] * s.ny + m.m[1][2] * s.nz;
            d.nz = m.m[2][0] * s.nx + m.m[2][1] * s.ny + m.m[2][2] * s.nz;
        } else {
            const int sum = static_cast<int>(sw.w0) + static_cast<int>(sw.w1) + static_cast<int>(sw.w2);
            const float inv = (sum > 0) ? (1.0f / static_cast<float>(sum)) : 1.0f;
            const float f0 = sw.w0 * inv;
            const float f1 = sw.w1 * inv;
            const float f2 = sw.w2 * inv;

            const Mat34& m0 = bone_skin_[b0];
            const Mat34& m1 = bone_skin_[(sw.b1 < kBoneCount) ? sw.b1 : b0];
            const Mat34& m2 = bone_skin_[(sw.b2 < kBoneCount) ? sw.b2 : b0];

            float px = 0.0f, py = 0.0f, pz = 0.0f;
            float nx = 0.0f, ny = 0.0f, nz = 0.0f;
            if (f0 > 0.0f) {
                px += f0 * (m0.m[0][0] * s.x + m0.m[0][1] * s.y + m0.m[0][2] * s.z + m0.m[0][3]);
                py += f0 * (m0.m[1][0] * s.x + m0.m[1][1] * s.y + m0.m[1][2] * s.z + m0.m[1][3]);
                pz += f0 * (m0.m[2][0] * s.x + m0.m[2][1] * s.y + m0.m[2][2] * s.z + m0.m[2][3]);
                nx += f0 * (m0.m[0][0] * s.nx + m0.m[0][1] * s.ny + m0.m[0][2] * s.nz);
                ny += f0 * (m0.m[1][0] * s.nx + m0.m[1][1] * s.ny + m0.m[1][2] * s.nz);
                nz += f0 * (m0.m[2][0] * s.nx + m0.m[2][1] * s.ny + m0.m[2][2] * s.nz);
            }
            if (f1 > 0.0f) {
                px += f1 * (m1.m[0][0] * s.x + m1.m[0][1] * s.y + m1.m[0][2] * s.z + m1.m[0][3]);
                py += f1 * (m1.m[1][0] * s.x + m1.m[1][1] * s.y + m1.m[1][2] * s.z + m1.m[1][3]);
                pz += f1 * (m1.m[2][0] * s.x + m1.m[2][1] * s.y + m1.m[2][2] * s.z + m1.m[2][3]);
                nx += f1 * (m1.m[0][0] * s.nx + m1.m[0][1] * s.ny + m1.m[0][2] * s.nz);
                ny += f1 * (m1.m[1][0] * s.nx + m1.m[1][1] * s.ny + m1.m[1][2] * s.nz);
                nz += f1 * (m1.m[2][0] * s.nx + m1.m[2][1] * s.ny + m1.m[2][2] * s.nz);
            }
            if (f2 > 0.0f) {
                px += f2 * (m2.m[0][0] * s.x + m2.m[0][1] * s.y + m2.m[0][2] * s.z + m2.m[0][3]);
                py += f2 * (m2.m[1][0] * s.x + m2.m[1][1] * s.y + m2.m[1][2] * s.z + m2.m[1][3]);
                pz += f2 * (m2.m[2][0] * s.x + m2.m[2][1] * s.y + m2.m[2][2] * s.z + m2.m[2][3]);
                nx += f2 * (m2.m[0][0] * s.nx + m2.m[0][1] * s.ny + m2.m[0][2] * s.nz);
                ny += f2 * (m2.m[1][0] * s.nx + m2.m[1][1] * s.ny + m2.m[1][2] * s.nz);
                nz += f2 * (m2.m[2][0] * s.nx + m2.m[2][1] * s.ny + m2.m[2][2] * s.nz);
            }
            d.x = px; d.y = py; d.z = pz;
            d.nx = nx; d.ny = ny; d.nz = nz;
        }
    }

    body_model_.flush_vertex_cache();
}

bool Dante::start_dodge_roll(const Vec2& move_dir,
                             bool has_move,
                             const Vec2& to_target_xz,
                             bool has_target,
                             float speed_mult) {
    if (!grounded_ || dodge_cooldown_ > 0.0f) {
        return false;
    }

    Vec2 roll_dir{std::sin(yaw_), std::cos(yaw_)};
    dodge_side_sign_ = 0;

    if (has_move) {
        roll_dir = move_dir;
        if (has_target) {
            const float side_dot = move_dir.x * (-to_target_xz.y) + move_dir.y * to_target_xz.x;
            if (std::fabs(side_dot) > 0.55f) {
                yaw_ = std::atan2(to_target_xz.x, to_target_xz.y);
                dodge_side_sign_ = (side_dot >= 0.0f) ? 1 : -1;
            } else {
                yaw_ = std::atan2(roll_dir.x, roll_dir.y);
            }
        } else {
            yaw_ = std::atan2(roll_dir.x, roll_dir.y);
        }
    }

    vel_.x = roll_dir.x * kDodgeSpeed * speed_mult;
    vel_.z = roll_dir.y * kDodgeSpeed * speed_mult;
    state_ = DanteState::Dodge;
    state_timer_ = 0.0f;
    dodge_cooldown_ = 0.12f;
    return true;
}

int Dante::update(float dt,
                  const InputState& input,
                  const Vec2& world_move_xz,
                  const Room* room,
                  EnemySystem* enemies,
                  StyleTracker* style,
                  AudioEngine& audio,
                  bool allow_lockon,
                  int external_locked_target) {
    int requested_hitstop = 0;
    floor_y_ = room ? room->sample_floor_y(pos_.x, pos_.z, pos_.y) : 0.0f;

    state_timer_ += dt;
    if (hurt_invuln_ > 0.0f) hurt_invuln_ -= dt;
    if (hit_flash_ > 0.0f) hit_flash_ -= dt;
    if (dodge_cooldown_ > 0.0f) dodge_cooldown_ -= dt;
    if (landing_timer_ > 0.0f) landing_timer_ -= dt;
    if (dt_burst_timer_ > 0.0f) dt_burst_timer_ -= dt;
    if (grounded_) coyote_timer_ = 0.08f;
    else if (coyote_timer_ > 0.0f) coyote_timer_ -= dt;

    if (allow_lockon && input.is_pressed(PSP_CTRL_LTRIGGER)) {
        if (!devil_trigger_ && dt_gauge_ >= kDtMinActivate) {
            devil_trigger_ = true;
            dt_burst_timer_ = 0.45f;
            hurt_invuln_ = 0.25f;
            audio.play(AudioClip::DevilTrigger);
            if (enemies && style) {
                ++dt_burst_attack_id_;
                if (enemies->apply_melee_hit(
                        dt_burst_attack_id_,
                        {pos_.x, pos_.y + 1.0f, pos_.z},
                        2.2f,
                        12.0f,
                        {std::sin(yaw_) * 5.2f, 3.2f, std::cos(yaw_) * 5.2f},
                        false,
                        12,
                        *style,
                        audio) > 0) {
                    requested_hitstop = HitstopController::kLightFrames;
                }
            }
        } else {
            devil_trigger_ = false;
        }
    }
    if (devil_trigger_) {
        dt_gauge_ -= kDtDrainPerSec * dt;
        hp_ = clampf(hp_ + kDtRegenPerSec * dt, 0.0f, max_hp_);
        if (dt_gauge_ <= 0.0f) {
            dt_gauge_ = 0.0f;
            devil_trigger_ = false;
        }
    } else {
        dt_gauge_ = clampf(dt_gauge_ + 4.0f * dt, 0.0f, 100.0f);
    }

    // Lock-On (R1 segurado no gameplay — gerenciado por LockOnSystem quando fornecido)
    const bool lock_held = allow_lockon && input.is_held(PSP_CTRL_RTRIGGER);
    const Marionette* target = nullptr;
    if (lock_held && enemies) {
        if (external_locked_target >= -1) {
            locked_target_ = external_locked_target;
        } else if (!enemies->get(locked_target_)) {
            locked_target_ = enemies->find_nearest_alive(pos_, 14.0f);
        }
        target = enemies->get(locked_target_);
    } else {
        locked_target_ = -1;
    }

    Vec2 to_target_xz{0.0f, 0.0f};
    if (target) {
        const float tx = target->pos.x - pos_.x;
        const float tz = target->pos.z - pos_.z;
        const float tlen = std::sqrt(tx * tx + tz * tz);
        if (tlen > 1e-4f) to_target_xz = {tx / tlen, tz / tlen};
    }

    const float mult = devil_trigger_ ? kDtSpeedMult : 1.0f;
    const float dmg_mult = devil_trigger_ ? kDtDamageMult : 1.0f;
    const float move_len = world_move_xz.length();
    const bool has_move = move_len > 0.05f;
    const Vec2 move_dir = has_move ? Vec2{world_move_xz.x / move_len, world_move_xz.y / move_len}
                                   : Vec2{0.0f, 0.0f};

    float toward_dot = 0.0f;
    if (target && has_move) {
        toward_dot = move_dir.x * to_target_xz.x + move_dir.y * to_target_xz.y;
    }

    combat_.record_input(input);
    const bool want_dodge = input.is_pressed(PSP_CTRL_CIRCLE);
    const bool want_jump  = input.is_pressed(PSP_CTRL_CROSS);
    if (want_jump) {
        jump_buffer_ = 0.10f;
    } else if (jump_buffer_ > 0.0f) {
        jump_buffer_ -= dt;
    }

    const float side_dot = (target && has_move)
        ? (move_dir.x * (-to_target_xz.y) + move_dir.y * to_target_xz.x)
        : 0.0f;
    const bool lockon_side_roll = (target != nullptr && has_move && std::fabs(side_dot) > 0.65f);

    if (state_ == DanteState::Dodge) {
        const float drag = (state_timer_ < 0.20f) ? 1.8f : 7.5f;
        vel_.x *= clampf(1.0f - drag * dt, 0.0f, 1.0f);
        vel_.z *= clampf(1.0f - drag * dt, 0.0f, 1.0f);
        if (state_timer_ >= 0.34f) {
            dodge_side_sign_ = 0;
            state_ = DanteState::Idle;
            state_timer_ = 0.0f;
        }
    } else {
        if (!combat_.is_active()) {
            if (grounded_) {
                if ((want_dodge || (want_jump && lockon_side_roll)) &&
                    start_dodge_roll(move_dir, has_move, to_target_xz, target != nullptr, mult)) {
                    combat_.reset();
                    jump_buffer_ = 0.0f;
                } else if (jump_buffer_ > 0.0f && (grounded_ || coyote_timer_ > 0.0f)) {
                    if (has_move) {
                        const float carry = clampf(move_len, 0.25f, 1.0f) * kRunSpeed * mult * 0.85f;
                        vel_.x = move_dir.x * carry;
                        vel_.z = move_dir.y * carry;
                    }
                    vel_.y = kJumpVel;
                    grounded_ = false;
                    coyote_timer_ = 0.0f;
                    jump_buffer_ = 0.0f;
                    state_ = DanteState::Jump;
                    state_timer_ = 0.0f;
                }
            } else if (coyote_timer_ > 0.0f && jump_buffer_ > 0.0f) {
                vel_.y = kJumpVel;
                grounded_ = false;
                coyote_timer_ = 0.0f;
                jump_buffer_ = 0.0f;
                state_ = DanteState::Jump;
                state_timer_ = 0.0f;
            } else if (!grounded_ && !wall_jumped_ && jump_buffer_ > 0.0f &&
                       state_timer_ > 0.08f && room && room->has_wall_near(pos_, 0.92f)) {
                // Wall Hike / Kick Jump fiel ao DMC1 perto de paredes
                wall_jumped_ = true;
                vel_.y = 8.4f;
                if (has_move) {
                    vel_.x = move_dir.x * kRunSpeed * mult * 0.72f;
                    vel_.z = move_dir.y * kRunSpeed * mult * 0.72f;
                }
                jump_buffer_ = 0.0f;
                state_ = DanteState::Jump;
                state_timer_ = 0.0f;
            }
        }

        if (state_ != DanteState::Dodge) {
            CombatContext c_ctx{
                pos_,
                vel_,
                yaw_,
                dt_gauge_,
                grounded_,
                pos_.y - floor_y_,
                has_move,
                move_dir,
                target != nullptr,
                locked_target_,
                to_target_xz,
                toward_dot,
                mult,
                dmg_mult,
                input.is_held(PSP_CTRL_TRIANGLE),
                enemies,
                style,
                &audio
            };
            const CombatStepResult c_res = combat_.step(dt, c_ctx);
            if (c_res.hitstop_frames > requested_hitstop) {
                requested_hitstop = c_res.hitstop_frames;
            }

            if (c_res.request_dodge_cancel &&
                start_dodge_roll(move_dir, has_move, to_target_xz, target != nullptr, mult)) {
                combat_.reset();
            } else if (c_res.request_air_follow) {
                vel_.y = kJumpVel * 1.06f;
                grounded_ = false;
                state_ = DanteState::Jump;
                state_timer_ = 0.0f;
            } else if (combat_.is_active()) {
                state_ = map_combat_move(combat_.move());
                state_timer_ = combat_.move_timer();
            } else if (grounded_) {
                // Locomocao normal no chao (Idle / Walk / Run relativos a camera)
                if (has_move) {
                    const bool running = (move_len >= 0.56f) && !lock_held;
                    const float speed = (running ? kRunSpeed : (lock_held ? 4.2f : kWalkSpeed)) *
                                        mult * clampf(move_len, 0.25f, 1.0f);
                    const float a = clampf(kGroundAccel * dt, 0.0f, 1.0f);
                    vel_.x = lerpf(vel_.x, move_dir.x * speed, a);
                    vel_.z = lerpf(vel_.z, move_dir.y * speed, a);
                    const float desired_yaw = target
                        ? std::atan2(to_target_xz.x, to_target_xz.y)
                        : std::atan2(move_dir.x, move_dir.y);
                    yaw_ = move_angle_towards(yaw_, desired_yaw, kTurnSpeed * dt);
                    state_ = running ? DanteState::Run : DanteState::Walk;
                } else {
                    const float d = clampf(kGroundDecel * dt, 0.0f, 1.0f);
                    vel_.x = lerpf(vel_.x, 0.0f, d);
                    vel_.z = lerpf(vel_.z, 0.0f, d);
                    if (target) {
                        yaw_ = move_angle_towards(yaw_, std::atan2(to_target_xz.x, to_target_xz.y), kTurnSpeed * dt);
                    }
                    state_ = DanteState::Idle;
                }
            } else {
                // Controle aereo livre enquanto pula
                state_ = DanteState::Jump;
                if (has_move) {
                    vel_.x = lerpf(vel_.x, move_dir.x * kRunSpeed * 0.72f, clampf(6.0f * dt, 0.0f, 1.0f));
                    vel_.z = lerpf(vel_.z, move_dir.y * kRunSpeed * 0.72f, clampf(6.0f * dt, 0.0f, 1.0f));
                    if (!target) {
                        yaw_ = move_angle_towards(yaw_, std::atan2(move_dir.x, move_dir.y), kTurnSpeed * 0.6f * dt);
                    }
                }
                if (target) {
                    yaw_ = move_angle_towards(yaw_, std::atan2(to_target_xz.x, to_target_xz.y), kTurnSpeed * dt);
                }
            }
        }
    }

    if (!grounded_) {
        const float g = combat_.is_air_hovering() ? kAirShootGravity : kGravity;
        vel_.y -= g * dt;
    }

    // Movimento em sub-passos <= 0.2 m para nunca atravessar paredes finas (sem tunneling)
    {
        const Vec3 disp = vel_ * dt;
        const float hlen = std::sqrt(disp.x * disp.x + disp.z * disp.z);
        int steps = static_cast<int>(hlen / 0.2f) + 1;
        if (steps > 8) steps = 8;
        const Vec3 inc = disp * (1.0f / static_cast<float>(steps));
        for (int i = 0; i < steps; ++i) {
            pos_ = pos_ + inc;
            if (room) room->clamp_position(pos_, kRadius);
        }
    }
    if (room) {
        floor_y_ = room->sample_floor_y(pos_.x, pos_.z, pos_.y);
    }
    if (grounded_ && pos_.y > floor_y_) {
        if ((pos_.y - floor_y_) <= 0.45f) {
            pos_.y = floor_y_;
        } else {
            grounded_ = false;
        }
    }
    if (pos_.y <= floor_y_) {
        pos_.y = floor_y_;
        vel_.y = 0.0f;
        if (!grounded_) {
            grounded_ = true;
            wall_jumped_ = false;
            landing_timer_ = 0.14f;
            const int land_hs = combat_.on_landed(pos_, yaw_, dmg_mult, dt_gauge_, enemies, style, &audio);
            if (land_hs > requested_hitstop) {
                requested_hitstop = land_hs;
            }
            if (combat_.is_active()) {
                state_ = map_combat_move(combat_.move());
                state_timer_ = combat_.move_timer();
            } else if (state_ == DanteState::Jump ||
                       state_ == DanteState::AirShoot ||
                       state_ == DanteState::HelmBreaker) {
                state_ = DanteState::Idle;
                state_timer_ = 0.0f;
            }
        }
    }

    if (room) {
        room->clamp_position(pos_, kRadius);
    } else {
        pos_.x = clampf(pos_.x, -4.5f, 4.5f);
        pos_.z = clampf(pos_.z, -4.5f, 4.5f);
    }

    update_skeleton_and_skin(dt);
    return requested_hitstop;
}

void Dante::render_at(GuRenderer& renderer, const Vec3& pos, float yaw) const {
    const float sh = clampf(1.0f - (pos.y - floor_y_) * 0.14f, 0.4f, 1.0f);
    renderer.draw_color_tris(g_dante_shadow, kShadowSegments * 9, {pos.x, floor_y_, pos.z},
                             {0.0f, 0.0f, 0.0f}, {sh, 1.0f, sh}, false, true);

    if (!body_model_.is_loaded()) {
        return;
    }

    uint32_t ambient_tint = 0xFFFFFFFF;
    if (hit_flash_ > 0.0f) ambient_tint = rgba8(255, 70, 70);
    else if (devil_trigger_) ambient_tint = rgba8(180, 96, 245);

    renderer.draw_model(body_model_, pos, {0.0f, yaw, 0.0f}, {1.0f, 1.0f, 1.0f}, ambient_tint);

    if (devil_trigger_) {
        const float burst_s = (dt_burst_timer_ > 0.0f)
            ? (1.0f + (dt_burst_timer_ / 0.45f) * 1.1f)
            : (0.94f + 0.08f * std::sin(anim_time_ * 11.0f));
        renderer.draw_color_tris(g_dt_aura_tris, kDtAuraSegments * 6,
                                 pos, {0.0f, yaw + anim_time_ * 2.4f, 0.0f},
                                 {burst_s, 1.0f, burst_s}, true);
    }

    const Mat34 m_dante_world = mat_trs(pos, {0.0f, yaw, 0.0f});

    const bool swinging =
        state_ == DanteState::SwordCombo1 ||
        state_ == DanteState::SwordCombo2 ||
        state_ == DanteState::SwordCombo3 ||
        state_ == DanteState::Stinger ||
        state_ == DanteState::HighTime ||
        state_ == DanteState::HelmBreaker;

    if (sword_model_.is_loaded()) {
        if (swinging) {
            // Force Edge acoplada a mao direita (bone 8) usando composicao rigida 4x4
            Vec3 grip_dir{0.0f, 0.0f, 1.0f};
            if (state_ == DanteState::HighTime) {
                const float ht = clampf(state_timer_ / 0.36f, 0.0f, 1.0f);
                grip_dir = {0.0f, lerpf(-0.75f, 0.85f, ht), 0.70f};
            }
            const Mat34 m_grip = mat_basis_z_up(grip_dir, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
            const Mat34 m_world_sw = mat_mul(m_dante_world, mat_mul(bone_world_[8], m_grip));
            renderer.draw_model_matrix(sword_model_, to_gu_matrix(m_world_sw), ambient_tint);

            if (state_timer_ >= 0.04f && state_timer_ <= 0.24f) {
                const float sw_pitch = (state_ == DanteState::HighTime)
                    ? lerpf(0.85f, -1.15f, clampf(state_timer_ / 0.36f, 0.0f, 1.0f))
                    : bone_rot_[6].x * 0.45f;
                renderer.draw_color_tris(g_slash_arc, 8 * 6,
                                         {pos.x, pos.y + 1.05f, pos.z},
                                         {sw_pitch * 0.45f, yaw, 0.0f},
                                         {1.0f, 1.0f, 1.0f}, true);
            }
        } else {
            // Force Edge embainhada na diagonal das costas sobre o torax (bone 2):
            // cabo (+empunhadura) atras do ombro direito, lamina apontando para baixo-esquerda atras do sobretudo.
            const Mat34 m_sheath = mat_basis_z_up({0.30f, -0.952f, -0.055f},
                                                  {0.0f, 0.0f, -1.0f},
                                                  {-0.06f, 0.14f, -0.135f});
            const Mat34 m_world_sw = mat_mul(m_dante_world, mat_mul(bone_world_[2], m_sheath));
            renderer.draw_model_matrix(sword_model_, to_gu_matrix(m_world_sw), ambient_tint);
        }
    }

    // Ebony & Ivory (assets/dante/gun.dmcm) nas DUAS maos durante Shoot e AirShoot!
    if (gun_model_.is_loaded() && (state_ == DanteState::Shoot || state_ == DanteState::AirShoot)) {
        const Mat34 m_gun_local = mat_identity();
        const Mat34 m_gun_r = mat_mul(m_dante_world, mat_mul(bone_world_[8], m_gun_local));
        const Mat34 m_gun_l = mat_mul(m_dante_world, mat_mul(bone_world_[15], m_gun_local));
        renderer.draw_model_matrix(gun_model_, to_gu_matrix(m_gun_r), ambient_tint);
        renderer.draw_model_matrix(gun_model_, to_gu_matrix(m_gun_l), ambient_tint);
    }
}

void Dante::render(GuRenderer& renderer) const {
    render_at(renderer, pos_, yaw_);
}

} // namespace dmc
