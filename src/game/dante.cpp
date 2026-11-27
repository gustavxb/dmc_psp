#include "game/dante.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pspkernel.h>
#include "core/audio.hpp"
#include "game/room.hpp"
#include "gfx/gu_renderer.hpp"

namespace dmc {

namespace {

constexpr float kWalkSpeed = 3.2f;
constexpr float kRunSpeed = 5.6f;
constexpr float kDodgeSpeed = 8.4f;
constexpr float kJumpVel = 7.4f;
constexpr float kGravity = 20.0f;
constexpr float kAirShootGravity = 3.0f;
constexpr float kTurnSpeed = 14.0f;
constexpr float kRadius = 0.42f;
constexpr float kDeg2Rad = kPi / 180.0f;

// Hierarquia e pivos reais dos 28 ossos do Dante medidos diretamente de Pld/pl00.pld[00]
struct BoneDef {
    int parent;
    Vec3 pivot;
};

const BoneDef kDanteBones[Dante::kBoneCount] = {
    {-1, { 0.00f, 0.00f,  0.00f}}, // 0: Root
    {19, { 0.00f, 1.12f,  0.00f}}, // 1: Waist / Lower Spine
    { 1, { 0.00f, 1.36f, -0.02f}}, // 2: Chest / Upper Spine
    { 2, { 0.00f, 1.59f, -0.03f}}, // 3: Neck
    { 3, { 0.00f, 1.65f, -0.01f}}, // 4: Head + Silver Hair
    { 2, {-0.17f, 1.51f, -0.03f}}, // 5: R Clavicle
    { 5, {-0.20f, 1.53f, -0.04f}}, // 6: R Upper Arm (-X)
    { 6, {-0.46f, 1.53f, -0.04f}}, // 7: R Forearm
    { 7, {-0.66f, 1.53f, -0.03f}}, // 8: R Wrist / Hand
    { 8, {-0.80f, 1.51f,  0.02f}}, // 9: R Thumb
    { 8, {-0.83f, 1.55f, -0.01f}}, // 10: R Fingers A
    { 8, {-0.83f, 1.55f, -0.05f}}, // 11: R Fingers B
    { 2, { 0.17f, 1.51f, -0.03f}}, // 12: L Clavicle
    {12, { 0.20f, 1.53f, -0.04f}}, // 13: L Upper Arm (+X)
    {13, { 0.46f, 1.53f, -0.04f}}, // 14: L Forearm
    {14, { 0.66f, 1.53f, -0.03f}}, // 15: L Wrist / Hand
    {15, { 0.80f, 1.51f,  0.02f}}, // 16: L Thumb
    {15, { 0.83f, 1.55f, -0.01f}}, // 17: L Fingers A
    {15, { 0.83f, 1.55f, -0.05f}}, // 18: L Fingers B
    { 0, { 0.00f, 0.99f,  0.00f}}, // 19: Pelvis / Hips
    {19, {-0.09f, 0.98f,  0.00f}}, // 20: R Thigh (-X)
    {20, {-0.10f, 0.54f,  0.00f}}, // 21: R Shin / Boot
    {21, {-0.11f, 0.11f,  0.03f}}, // 22: R Foot
    {22, {-0.11f, 0.03f,  0.14f}}, // 23: R Toe
    {19, { 0.09f, 0.98f,  0.00f}}, // 24: L Thigh (+X)
    {24, { 0.10f, 0.54f,  0.00f}}, // 25: L Shin / Boot
    {25, { 0.11f, 0.11f,  0.03f}}, // 26: L Foot
    {26, { 0.11f, 0.03f,  0.14f}}, // 27: L Toe
};

// Ordem topologica (pai sempre calculado antes do filho)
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

// Matriz de rotacao Rz * Ry * Rx com translacao local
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

Vec3 mat_transform_point(const Mat34& m, const Vec3& p) {
    return {
        m.m[0][0] * p.x + m.m[0][1] * p.y + m.m[0][2] * p.z + m.m[0][3],
        m.m[1][0] * p.x + m.m[1][1] * p.y + m.m[1][2] * p.z + m.m[1][3],
        m.m[2][0] * p.x + m.m[2][1] * p.y + m.m[2][2] * p.z + m.m[2][3]
    };
}

alignas(16) LineVertex g_dante_locator[14] = {
    {rgba8(220, 44, 52),  0.0f, 0.0f, 0.0f}, {rgba8(220, 44, 52),  0.0f, 1.75f, 0.0f},
    {rgba8(220, 44, 52), -0.35f, 0.05f,  0.0f}, {rgba8(220, 44, 52),  0.0f, 0.05f,  0.45f},
    {rgba8(220, 44, 52),  0.0f,  0.05f,  0.45f}, {rgba8(220, 44, 52),  0.35f, 0.05f,  0.0f},
    {rgba8(220, 44, 52),  0.35f, 0.05f,  0.0f}, {rgba8(220, 44, 52),  0.0f, 0.05f, -0.35f},
    {rgba8(220, 44, 52),  0.0f,  0.05f, -0.35f}, {rgba8(220, 44, 52), -0.35f, 0.05f,  0.0f},
    {rgba8(255, 220, 120), 0.0f, 1.0f, 0.0f}, {rgba8(255, 220, 120), 0.0f, 1.0f, 0.85f},
    {rgba8(200, 200, 220), -0.32f, 1.38f, 0.0f}, {rgba8(200, 200, 220), 0.32f, 1.38f, 0.0f},
};
bool g_locator_flushed = false;

SceUID open_asset_ro(const char* rel_path) {
    char full[256];
    std::snprintf(full, sizeof(full), "host0:/%s", rel_path);
    SceUID fd = sceIoOpen(full, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    return sceIoOpen(rel_path, PSP_O_RDONLY, 0);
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
        case DanteState::Shoot:       return "EBONY+IVORY";
        case DanteState::AirShoot:    return "AIR SHOOT";
    }
    return "IDLE";
}

void Dante::init_locator_lines() {
    if (!g_locator_flushed) {
        sceKernelDcacheWritebackRange(g_dante_locator, sizeof(g_dante_locator));
        g_locator_flushed = true;
    }
}

bool Dante::load_bone_ids(const char* rel_path) {
    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    char magic[4]{};
    uint32_t count = 0;
    if (sceIoRead(fd, magic, 4) != 4 || sceIoRead(fd, &count, 4) != 4 ||
        std::memcmp(magic, "DMCB", 4) != 0 || count != body_model_.total_vertices()) {
        sceIoClose(fd);
        return false;
    }

    bone_ids_ = static_cast<uint8_t*>(std::malloc(count));
    if (!bone_ids_ || sceIoRead(fd, bone_ids_, count) != static_cast<int>(count)) {
        if (bone_ids_) { std::free(bone_ids_); bone_ids_ = nullptr; }
        sceIoClose(fd);
        return false;
    }
    sceIoClose(fd);
    return true;
}

bool Dante::load_assets(GuRenderer& renderer) {
    init_locator_lines();
    release();

    const bool ok = body_model_.load_from_file("assets/dante/dante.dmcm", renderer);
    sword_model_.load_from_file("assets/dante/sword.dmcm", renderer);

    if (ok) {
        bind_vert_count_ = body_model_.total_vertices();
        const size_t bytes = sizeof(TexturedVertex) * bind_vert_count_;
        bind_verts_ = static_cast<TexturedVertex*>(std::malloc(bytes));
        if (bind_verts_) {
            std::memcpy(bind_verts_, body_model_.vertices(), bytes);
            load_bone_ids("assets/dante/dante_bones.bin");
        }
        // Ja aplica a pose Idle no primeiro frame (sai imediatamente da T-pose!)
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
    if (bone_ids_) { std::free(bone_ids_); bone_ids_ = nullptr; }
    bind_vert_count_ = 0;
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

void Dante::update_skeleton_and_skin(float dt) {
    if (!bind_verts_ || !bone_ids_ || !body_model_.is_loaded()) return;

    anim_time_ += dt;
    Vec3 target[kBoneCount]{};

    // Pose base estilo DMC1: bracos abaixados naturalmente da T-pose (sem parecer T-pose!)
    // Em bind-pose: braco direito aponta -X -> rot Z positiva (+68 deg) abaixa ele;
    // braco esquerdo aponta +X -> rot Z negativa (-68 deg) abaixa ele.
    const float breath = std::sin(anim_time_ * 2.4f);
    target[2]  = {0.03f + breath * 0.02f, -0.08f, 0.0f};
    target[4]  = {0.02f, 0.08f + std::sin(anim_time_ * 1.1f) * 0.05f, 0.0f};
    // Distribui a rotacao do ombro entre clavicula (5/12) e braco (6/13) para evitar fenda na manga!
    target[5]  = { 0.02f,  0.04f,  22.0f * kDeg2Rad};
    target[6]  = { 0.06f,  0.08f,  46.0f * kDeg2Rad + breath * 0.03f};
    target[7]  = { 0.00f,  0.28f,  10.0f * kDeg2Rad};
    target[12] = { 0.02f, -0.04f, -22.0f * kDeg2Rad};
    target[13] = { 0.06f, -0.08f, -46.0f * kDeg2Rad - breath * 0.03f};
    target[14] = { 0.00f, -0.28f, -10.0f * kDeg2Rad};
    target[20] = {-0.05f,  0.04f,  0.03f};
    target[21] = { 0.07f,  0.00f,  0.00f};
    target[24] = { 0.05f, -0.04f, -0.03f};
    target[25] = { 0.07f,  0.00f,  0.00f};

    float root_bob_y = breath * 0.012f;

    switch (state_) {
        case DanteState::Idle:
            break;

        case DanteState::Walk:
        case DanteState::Run: {
            const bool run = (state_ == DanteState::Run);
            const float freq = run ? 11.5f : 7.2f;
            const float amp  = run ? 0.68f : 0.38f;
            const float s = std::sin(anim_time_ * freq);
            const float c = std::cos(anim_time_ * freq);

            root_bob_y = std::fabs(c) * (run ? 0.06f : 0.03f);
            target[1]  = {run ? 0.16f : 0.06f, s * 0.12f, 0.0f};
            target[2]  = {run ? 0.14f : 0.04f, -s * 0.16f, 0.0f};
            target[20] = {-s * amp, 0.0f, 0.0f};
            target[21] = {clampf( c * amp * 1.1f + 0.25f, 0.05f, 1.15f), 0.0f, 0.0f};
            target[24] = { s * amp, 0.0f, 0.0f};
            target[25] = {clampf(-c * amp * 1.1f + 0.25f, 0.05f, 1.15f), 0.0f, 0.0f};

            // Bracos balancam em contra-fase com as pernas
            target[6]  = { s * amp * 0.75f,  0.15f,  64.0f * kDeg2Rad};
            target[7]  = { 0.0f,  run ? 0.85f : 0.45f, 10.0f * kDeg2Rad};
            target[13] = {-s * amp * 0.75f, -0.15f, -64.0f * kDeg2Rad};
            target[14] = { 0.0f,  run ? -0.85f : -0.45f, -10.0f * kDeg2Rad};
            break;
        }

        case DanteState::SwordCombo1: {
            const float t = clampf(state_timer_ / 0.28f, 0.0f, 1.0f);
            target[2]  = {0.10f, lerpf(-0.65f, 0.75f, t), 0.0f};
            target[6]  = {0.0f, lerpf(-0.95f, 1.25f, t), 12.0f * kDeg2Rad};
            target[7]  = {0.0f, 0.35f, 0.0f};
            target[13] = {0.20f, -0.35f, -52.0f * kDeg2Rad};
            break;
        }

        case DanteState::SwordCombo2: {
            const float t = clampf(state_timer_ / 0.28f, 0.0f, 1.0f);
            target[2]  = {0.12f, lerpf(0.75f, -0.75f, t), 0.0f};
            target[6]  = {0.0f, lerpf(1.25f, -1.05f, t), 16.0f * kDeg2Rad};
            target[7]  = {0.0f, 0.25f, 0.0f};
            target[13] = {0.15f, -0.25f, -55.0f * kDeg2Rad};
            break;
        }

        case DanteState::SwordCombo3: {
            const float t = clampf(state_timer_ / 0.38f, 0.0f, 1.0f);
            target[2]  = {lerpf(-0.22f, 0.38f, t), 0.0f, 0.0f};
            target[6]  = {lerpf(-1.6f, 0.85f, t), 0.45f, 22.0f * kDeg2Rad};
            target[7]  = {0.0f, 0.20f, 0.0f};
            target[13] = {lerpf(-1.3f, 0.55f, t), -0.45f, -22.0f * kDeg2Rad};
            break;
        }

        case DanteState::Shoot:
        case DanteState::AirShoot: {
            // Pose classica de Ebony & Ivory estendidas para frente!
            target[2]  = {-0.05f, 0.0f, 0.0f};
            target[6]  = {0.0f,  1.42f, 8.0f * kDeg2Rad};
            target[7]  = {0.0f,  0.10f, 0.0f};
            target[13] = {0.0f, -1.42f, -8.0f * kDeg2Rad};
            target[14] = {0.0f, -0.10f, 0.0f};
            if (state_ == DanteState::AirShoot) {
                target[20] = {-0.45f, 0.0f, 0.0f};
                target[21] = { 0.85f, 0.0f, 0.0f};
                target[24] = {-0.25f, 0.0f, 0.0f};
                target[25] = { 0.55f, 0.0f, 0.0f};
            }
            break;
        }

        case DanteState::Jump: {
            target[2]  = {0.12f, 0.0f, 0.0f};
            target[6]  = {-0.25f,  0.30f,  42.0f * kDeg2Rad};
            target[13] = {-0.25f, -0.30f, -42.0f * kDeg2Rad};
            target[20] = {-0.65f, 0.0f, 0.0f};
            target[21] = { 1.10f, 0.0f, 0.0f};
            target[24] = {-0.35f, 0.0f, 0.0f};
            target[25] = { 0.70f, 0.0f, 0.0f};
            break;
        }

        case DanteState::Dodge: {
            const float t = clampf(state_timer_ / 0.30f, 0.0f, 1.0f);
            root_bob_y = -0.38f * std::sin(t * kPi);
            target[19] = {t * kTwoPi, 0.0f, 0.0f};
            target[20] = {-0.9f, 0.0f, 0.0f};
            target[21] = { 1.4f, 0.0f, 0.0f};
            target[24] = {-0.9f, 0.0f, 0.0f};
            target[25] = { 1.4f, 0.0f, 0.0f};
            break;
        }
    }

    // Interpolacao suave dos angulos de cada osso
    const float blend = clampf(dt * 16.0f, 0.0f, 1.0f);
    for (int i = 0; i < kBoneCount; ++i) {
        bone_rot_[i].x = lerpf(bone_rot_[i].x, target[i].x, blend);
        bone_rot_[i].y = lerpf(bone_rot_[i].y, target[i].y, blend);
        bone_rot_[i].z = lerpf(bone_rot_[i].z, target[i].z, blend);
    }

    // Cinematica direta hierarquica (FK) nos 28 ossos reais do Dante
    for (int idx = 0; idx < kBoneCount; ++idx) {
        const int b = kBoneOrder[idx];
        const int p = kDanteBones[b].parent;
        Vec3 rel = kDanteBones[b].pivot;
        if (p >= 0) {
            rel = rel - kDanteBones[p].pivot;
        } else {
            rel.y += root_bob_y;
        }

        const Mat34 local = mat_trs(rel, bone_rot_[b]);
        bone_world_[b] = (p >= 0) ? mat_mul(bone_world_[p], local) : local;

        // Skinning matrix = bone_world[b] * T(-bind_pivot[b])
        const Vec3 bp = kDanteBones[b].pivot;
        Mat34 inv_bind = mat_identity();
        inv_bind.m[0][3] = -bp.x;
        inv_bind.m[1][3] = -bp.y;
        inv_bind.m[2][3] = -bp.z;
        bone_skin_[b] = mat_mul(bone_world_[b], inv_bind);
    }

    // Aplica skinning nos vertices do Dante (otimizado para MIPS 333 MHz)
    TexturedVertex* dst = body_model_.mutable_vertices();
    const TexturedVertex* src = bind_verts_;
    const uint8_t* bids = bone_ids_;
    const uint32_t n = bind_vert_count_;

    for (uint32_t i = 0; i < n; ++i) {
        uint8_t b = bids[i];
        if (b >= kBoneCount) b = 1;
        const Mat34& m = bone_skin_[b];
        const TexturedVertex& s = src[i];
        TexturedVertex& d = dst[i];

        d.x = m.m[0][0] * s.x + m.m[0][1] * s.y + m.m[0][2] * s.z + m.m[0][3];
        d.y = m.m[1][0] * s.x + m.m[1][1] * s.y + m.m[1][2] * s.z + m.m[1][3];
        d.z = m.m[2][0] * s.x + m.m[2][1] * s.y + m.m[2][2] * s.z + m.m[2][3];

        d.nx = m.m[0][0] * s.nx + m.m[0][1] * s.ny + m.m[0][2] * s.nz;
        d.ny = m.m[1][0] * s.nx + m.m[1][1] * s.ny + m.m[1][2] * s.nz;
        d.nz = m.m[2][0] * s.nx + m.m[2][1] * s.ny + m.m[2][2] * s.nz;
    }

    body_model_.flush_vertex_cache();
}

void Dante::update(float dt,
                   const InputState& input,
                   const Vec2& world_move_xz,
                   const Room* room,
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
                vel_.x = std::sin(yaw_) * 1.4f;
                vel_.z = std::cos(yaw_) * 1.4f;
                audio.play(AudioClip::SwordSlash);
                state_ = DanteState::SwordCombo1;
                state_timer_ = 0.0f;
                combo_buffered_ = false;
                break;
            }
            if (want_shoot && grounded_) {
                audio.play(AudioClip::Gunshot);
                vel_.x = 0.0f;
                vel_.z = 0.0f;
                state_ = DanteState::Shoot;
                state_timer_ = 0.0f;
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

        case DanteState::Shoot: {
            if (want_shoot) {
                audio.play(AudioClip::Gunshot);
                state_timer_ = 0.0f;
            }
            if (state_timer_ >= 0.26f) {
                state_ = DanteState::Idle;
                state_timer_ = 0.0f;
            }
            break;
        }

        case DanteState::Dodge: {
            vel_.x *= clampf(1.0f - 2.5f * dt, 0.0f, 1.0f);
            vel_.z *= clampf(1.0f - 2.5f * dt, 0.0f, 1.0f);
            if (state_timer_ >= 0.30f) {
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
            const float dur = (state_ == DanteState::SwordCombo3) ? 0.38f : 0.28f;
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
            if (want_shoot && pos_.y > 0.25f) {
                audio.play(AudioClip::Gunshot);
                vel_.y = 0.65f;
                state_ = DanteState::AirShoot;
                state_timer_ = 0.0f;
            }
            break;
        }

        case DanteState::AirShoot: {
            vel_.x *= clampf(1.0f - 4.0f * dt, 0.0f, 1.0f);
            vel_.z *= clampf(1.0f - 4.0f * dt, 0.0f, 1.0f);
            if (want_shoot && pos_.y > 0.25f) {
                audio.play(AudioClip::Gunshot);
                vel_.y = 0.55f;
                state_timer_ = 0.0f;
            }
            if (state_timer_ >= 0.22f) {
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

    if (room) {
        room->clamp_position(pos_, kRadius);
    } else {
        pos_.x = clampf(pos_.x, -4.5f, 4.5f);
        pos_.z = clampf(pos_.z, -4.5f, 4.5f);
    }

    update_skeleton_and_skin(dt);
}

void Dante::render_at(GuRenderer& renderer, const Vec3& pos, float yaw) const {
    if (body_model_.is_loaded()) {
        renderer.draw_model(body_model_, pos, {0.0f, yaw, 0.0f});

        if (sword_model_.is_loaded()) {
            const float cy = std::cos(yaw);
            const float sy = std::sin(yaw);
            const bool swinging = (state_ == DanteState::SwordCombo1 ||
                                   state_ == DanteState::SwordCombo2 ||
                                   state_ == DanteState::SwordCombo3);

            if (swinging) {
                // Force Edge acoplada ao osso da mao direita (bone[8]) durante o combo!
                const Vec3 hp_local = mat_transform_point(bone_world_[8], {0.0f, 0.0f, 0.0f});
                const Vec3 hp_world{
                    pos.x + hp_local.x * cy + hp_local.z * sy,
                    pos.y + hp_local.y,
                    pos.z - hp_local.x * sy + hp_local.z * cy
                };
                float sw_yaw = yaw + bone_rot_[6].y + bone_rot_[2].y;
                float sw_pitch = bone_rot_[6].x * 0.6f;
                renderer.draw_model(sword_model_, hp_world, {sw_pitch, sw_yaw, 0.0f});
            } else {
                // Force Edge embainhada em diagonal nas costas (acoplada ao osso do torax bone[2])
                const Vec3 bp_local = mat_transform_point(bone_world_[2], {0.10f, 0.08f, -0.17f});
                const Vec3 bp_world{
                    pos.x + bp_local.x * cy + bp_local.z * sy,
                    pos.y + bp_local.y,
                    pos.z - bp_local.x * sy + bp_local.z * cy
                };
                renderer.draw_model(sword_model_, bp_world, {1.15f, yaw + 0.35f, 0.42f});
            }
        }
    } else {
        renderer.draw_lines_3d(g_dante_locator, 14, pos, {0.0f, yaw, 0.0f});
    }
}

void Dante::render(GuRenderer& renderer) const {
    render_at(renderer, pos_, yaw_);
}

} // namespace dmc
