#include "combat/combat.hpp"

#include <cmath>
#include <pspkernel.h>
#include "audio/audio.hpp"
#include "assets/room.hpp"
#include "render/gu_renderer.hpp"

namespace dmc {

namespace {

constexpr float kEnemyRadius = 0.44f;
constexpr float kEnemyHeight = 1.68f;
constexpr float kEnemyGravity = 19.0f;
constexpr float kEnemyMoveSpeed = 2.05f;
constexpr float kWindupDuration = 0.48f;
constexpr float kAttackDuration = 0.28f;
constexpr float kHitstunDuration = 0.36f;
constexpr int kRingSegments = 16;

alignas(16) LineVertex g_shadow_tris[6];
alignas(16) LineVertex g_lockon_tris[kRingSegments * 6];
alignas(16) LineVertex g_lockon_reticle[12]; // Reticula 3D no tronco do inimigo travado
alignas(16) LineVertex g_bullet_tris[12];
alignas(16) LineVertex g_orb_tris[24];
alignas(16) LineVertex g_key_tris[18];
bool g_vfx_ready = false;

void push_quad_cw(LineVertex* dst, int& idx,
                  const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d,
                  uint32_t col) {
    dst[idx++] = {col, a.x, a.y, a.z};
    dst[idx++] = {col, b.x, b.y, b.z};
    dst[idx++] = {col, c.x, c.y, c.z};
    dst[idx++] = {col, a.x, a.y, a.z};
    dst[idx++] = {col, c.x, c.y, c.z};
    dst[idx++] = {col, d.x, d.y, d.z};
}

} // namespace

bool intersects_sphere_cylinder(const HitboxSphere& s, const HurtboxCylinder& c) {
    const float clamped_y = clampf(s.center.y, c.base.y, c.base.y + c.height);
    const float dx = s.center.x - c.base.x;
    const float dy = s.center.y - clamped_y;
    const float dz = s.center.z - c.base.z;
    const float r = s.radius + c.radius;
    return (dx * dx + dy * dy + dz * dz) <= (r * r);
}

HitboxSphere Marionette::attack_hitbox() const {
    return {
        {pos.x + std::sin(yaw) * 0.92f, pos.y + 0.95f, pos.z + std::cos(yaw) * 0.92f},
        0.72f
    };
}

// =============================================================================
// StyleTracker (D -> C -> B -> A -> S)
// =============================================================================

void StyleTracker::reset() {
    points_ = 0.0f;
    last_move_kind_ = 255;
    repeat_count_ = 0;
}

void StyleTracker::update(float dt) {
    if (points_ <= 0.0f) return;
    const float decay = 11.0f + (points_ / 500.0f) * 18.0f;
    points_ = clampf(points_ - decay * dt, 0.0f, 500.0f);
}

void StyleTracker::on_hit(uint8_t move_kind, float base_points) {
    float mult = 1.0f;
    if (move_kind == last_move_kind_) {
        ++repeat_count_;
        mult = (repeat_count_ == 1) ? 0.65f : 0.30f;
    } else {
        last_move_kind_ = move_kind;
        repeat_count_ = 0;
        mult = 1.25f;
    }
    points_ = clampf(points_ + base_points * mult, 0.0f, 500.0f);
}

void StyleTracker::on_player_damaged() {
    points_ = clampf(points_ - 140.0f, 0.0f, 500.0f);
    repeat_count_ = 0;
}

StyleRank StyleTracker::rank() const {
    if (points_ < 20.0f)  return StyleRank::None;
    if (points_ < 110.0f) return StyleRank::D;
    if (points_ < 210.0f) return StyleRank::C;
    if (points_ < 320.0f) return StyleRank::B;
    if (points_ < 420.0f) return StyleRank::A;
    return StyleRank::S;
}

float StyleTracker::meter_percent() const {
    if (points_ < 20.0f) return 0.0f;
    if (points_ >= 420.0f) return clampf((points_ - 420.0f) / 80.0f * 100.0f, 15.0f, 100.0f);
    return std::fmod(points_, 100.0f);
}

// =============================================================================
// LockOnSystem (R1 / PSP_CTRL_RTRIGGER)
// =============================================================================

void LockOnSystem::reset() {
    target_index_ = -1;
    target_distance_ = 0.0f;
}

void LockOnSystem::update(bool r1_held,
                          const Vec3& player_pos,
                          float player_yaw,
                          const EnemySystem& enemies) {
    if (!r1_held) {
        target_index_ = -1;
        target_distance_ = 0.0f;
        return;
    }

    if (const Marionette* cur = enemies.get(target_index_)) {
        const float dx = cur->pos.x - player_pos.x;
        const float dz = cur->pos.z - player_pos.z;
        const float dsq = dx * dx + dz * dz;
        if (dsq <= 16.0f * 16.0f) {
            target_distance_ = std::sqrt(dsq);
            return;
        }
    }

    target_index_ = enemies.select_lock_target(player_pos, player_yaw, 15.0f);
    if (const Marionette* next = enemies.get(target_index_)) {
        const float dx = next->pos.x - player_pos.x;
        const float dz = next->pos.z - player_pos.z;
        target_distance_ = std::sqrt(dx * dx + dz * dz);
    } else {
        target_distance_ = 0.0f;
    }
}

// =============================================================================
// EnemySystem (Entidade Base Marionette + IA + Hitboxes + Colisoes)
// =============================================================================

void EnemySystem::init_vfx_geometry() {
    if (g_vfx_ready) return;

    int si = 0;
    push_quad_cw(g_shadow_tris, si,
                 {-0.40f, 0.02f, -0.40f}, {0.40f, 0.02f, -0.40f},
                 { 0.40f, 0.02f,  0.40f}, {-0.40f, 0.02f, 0.40f},
                 rgba8(10, 8, 12));

    int ri = 0;
    const float r_in = 0.56f;
    const float r_out = 0.72f;
    const uint32_t lock_col = rgba8(255, 36, 42, 230);
    for (int i = 0; i < kRingSegments; ++i) {
        const float a0 = (kTwoPi * i) / kRingSegments;
        const float a1 = (kTwoPi * (i + 1)) / kRingSegments;
        push_quad_cw(g_lockon_tris, ri,
                     {std::cos(a0) * r_in,  0.04f, std::sin(a0) * r_in},
                     {std::cos(a0) * r_out, 0.04f, std::sin(a0) * r_out},
                     {std::cos(a1) * r_out, 0.04f, std::sin(a1) * r_out},
                     {std::cos(a1) * r_in,  0.04f, std::sin(a1) * r_in},
                     lock_col);
    }

    int ret = 0;
    const uint32_t ret_col = rgba8(255, 68, 72, 235);
    push_quad_cw(g_lockon_reticle, ret,
                 {-0.28f, -0.04f, 0.0f}, {0.28f, -0.04f, 0.0f},
                 { 0.28f,  0.04f, 0.0f}, {-0.28f, 0.04f, 0.0f},
                 ret_col);
    push_quad_cw(g_lockon_reticle, ret,
                 {-0.04f, -0.28f, 0.0f}, {0.04f, -0.28f, 0.0f},
                 { 0.04f,  0.28f, 0.0f}, {-0.04f, 0.28f, 0.0f},
                 ret_col);

    int bi = 0;
    push_quad_cw(g_bullet_tris, bi,
                 {-0.04f, 0.0f, -0.24f}, {0.04f, 0.0f, -0.24f},
                 { 0.04f, 0.0f,  0.24f}, {-0.04f, 0.0f, 0.24f},
                 rgba8(255, 224, 120, 235));
    push_quad_cw(g_bullet_tris, bi,
                 {0.0f, -0.04f, -0.24f}, {0.0f, 0.04f, -0.24f},
                 {0.0f,  0.04f,  0.24f}, {0.0f, -0.04f,  0.24f},
                 rgba8(255, 224, 120, 235));

    // Octaedro cristalino para Red Orbs reais coletaveis no cenario e drops
    int oi = 0;
    const Vec3 o_top{0.0f, 0.26f, 0.0f};
    const Vec3 o_bot{0.0f, -0.22f, 0.0f};
    const Vec3 o_ring[4] = {
        { 0.0f,  0.02f,  0.17f},
        { 0.17f, 0.02f,  0.0f},
        { 0.0f,  0.02f, -0.17f},
        {-0.17f, 0.02f,  0.0f},
    };
    const uint32_t col_hi = rgba8(255, 42, 48, 255);
    const uint32_t col_mid = rgba8(225, 18, 28, 255);
    const uint32_t col_lo = rgba8(135, 8, 18, 255);
    for (int k = 0; k < 4; ++k) {
        const Vec3& p0 = o_ring[k];
        const Vec3& p1 = o_ring[(k + 1) & 3];
        g_orb_tris[oi++] = {col_hi, o_top.x, o_top.y, o_top.z};
        g_orb_tris[oi++] = {col_mid, p1.x, p1.y, p1.z};
        g_orb_tris[oi++] = {col_mid, p0.x, p0.y, p0.z};
        g_orb_tris[oi++] = {col_lo, o_bot.x, o_bot.y, o_bot.z};
        g_orb_tris[oi++] = {col_mid, p0.x, p0.y, p0.z};
        g_orb_tris[oi++] = {col_mid, p1.x, p1.y, p1.z};
    }

    // Chave Enferrujada (Rusty Key) estilizada em bronze/ouro para R11C
    int ki = 0;
    const uint32_t k_gold = rgba8(232, 184, 72, 255);
    const uint32_t k_dark = rgba8(165, 110, 32, 255);
    push_quad_cw(g_key_tris, ki, {-0.14f, 0.14f, 0.0f}, {0.14f, 0.14f, 0.0f},
                 {0.14f, 0.40f, 0.0f}, {-0.14f, 0.40f, 0.0f}, k_gold);
    push_quad_cw(g_key_tris, ki, {-0.04f, -0.26f, 0.0f}, {0.04f, -0.26f, 0.0f},
                 {0.04f, 0.16f, 0.0f}, {-0.04f, 0.16f, 0.0f}, k_dark);
    push_quad_cw(g_key_tris, ki, {0.03f, -0.24f, 0.0f}, {0.16f, -0.24f, 0.0f},
                 {0.16f, -0.10f, 0.0f}, {0.03f, -0.10f, 0.0f}, k_gold);

    sceKernelDcacheWritebackRange(g_shadow_tris, sizeof(g_shadow_tris));
    sceKernelDcacheWritebackRange(g_lockon_tris, sizeof(g_lockon_tris));
    sceKernelDcacheWritebackRange(g_lockon_reticle, sizeof(g_lockon_reticle));
    sceKernelDcacheWritebackRange(g_bullet_tris, sizeof(g_bullet_tris));
    sceKernelDcacheWritebackRange(g_orb_tris, sizeof(g_orb_tris));
    sceKernelDcacheWritebackRange(g_key_tris, sizeof(g_key_tris));
    g_vfx_ready = true;
}

bool EnemySystem::load_assets(GuRenderer& renderer) {
    init_vfx_geometry();
    release();
    return model_.load_from_file("assets/enemies/marionette.dmcm", renderer);
}

void EnemySystem::release() {
    model_.release();
    clear();
}

void EnemySystem::reset_orbs() {
    red_orbs_ = 0;
    for (int i = 0; i < kMaxTrackedRooms; ++i) {
        collected_room_orbs_[i] = 0u;
    }
}

void EnemySystem::clear() {
    for (int i = 0; i < kMaxEnemies; ++i) enemies_[i] = {};
    for (int i = 0; i < kMaxBullets; ++i) bullets_[i] = {};
    for (int i = 0; i < kMaxOrbs; ++i) orbs_[i] = {};
    key_pickup_ = {};
}

void EnemySystem::trigger_room_ambush(const Room& room) {
    for (int i = 0; i < kMaxEnemies; ++i) enemies_[i] = {};
    const int count = (room.enemy_count() < kMaxEnemies) ? room.enemy_count() : kMaxEnemies;
    for (int i = 0; i < count; ++i) {
        Marionette& m = enemies_[i];
        const Vec3 ep = room.enemy(i).pos;
        m.active = true;
        m.pos = ep;
        room.clamp_position(m.pos, kEnemyRadius);
        m.ground_y = room.sample_floor_y(m.pos.x, m.pos.z, ep.y + 0.5f);
        m.pos.y = m.ground_y;
        m.vel = {0.0f, 0.0f, 0.0f};
        m.yaw = 0.0f;
        m.hp = 100.0f;
        m.max_hp = 100.0f;
        m.state = EnemyState::Chase;
        m.state_timer = 0.0f;
        m.attack_cooldown = 0.8f + i * 0.4f;
        m.hit_flash_timer = 0.0f;
        m.juggle_hover_timer = 0.0f;
        m.air_spin = 0.0f;
    }
}

void EnemySystem::spawn_for_room(const Room& room, bool spawn_enemies_now, bool spawn_key_item) {
    clear();
    current_room_idx_ = (room.room_index() >= 0 && room.room_index() < kMaxTrackedRooms) ? room.room_index() : 0;
    floor_y_ = room.spawn_pos().y;

    const uint32_t collected_mask = collected_room_orbs_[current_room_idx_];
    const int oc = (room.orb_count() < kMaxOrbs) ? room.orb_count() : kMaxOrbs;
    int oi = 0;
    for (int i = 0; i < oc; ++i) {
        if ((collected_mask & (1u << i)) != 0u) continue;
        const RoomOrbDef& def = room.orb(i);
        OrbPickup& ob = orbs_[oi++];
        ob.active = true;
        ob.dynamic_drop = false;
        ob.pos = {def.pos.x, def.pos.y + 0.45f, def.pos.z};
        ob.vel = {0.0f, 0.0f, 0.0f};
        ob.ground_y = def.pos.y + 0.45f;
        ob.value = def.value;
        ob.room_orb_slot = static_cast<int8_t>(i);
        ob.spin = i * 0.9f;
    }

    if (spawn_key_item && room.has_key_item()) {
        key_pickup_.active = true;
        key_pickup_.pos = {room.key_item_pos().x, room.key_item_pos().y + 0.85f, room.key_item_pos().z};
        key_pickup_.spin = 0.0f;
    }

    if (spawn_enemies_now && room.enemy_count() > 0) {
        trigger_room_ambush(room);
    }
}

void EnemySystem::spawn_orb_drop(const Vec3& pos, int total_value) {
    const Vec3 vels[3] = {
        {-1.4f, 4.2f,  0.9f},
        { 1.5f, 4.8f, -0.6f},
        { 0.0f, 5.2f,  1.2f}
    };
    const int per = (total_value >= 3) ? (total_value / 3) : 1;
    int rem = total_value - per * 3;
    for (int n = 0; n < 3; ++n) {
        int val = per + (n == 0 && rem > 0 ? rem : 0);
        if (val <= 0) val = 1;
        bool placed = false;
        for (int s = 0; s < kMaxOrbs; ++s) {
            if (!orbs_[s].active) {
                orbs_[s].active = true;
                orbs_[s].dynamic_drop = true;
                orbs_[s].pos = {pos.x, pos.y + 0.9f, pos.z};
                orbs_[s].vel = vels[n];
                orbs_[s].ground_y = pos.y + 0.35f;
                orbs_[s].value = val;
                orbs_[s].room_orb_slot = -1;
                orbs_[s].spin = n * 1.1f;
                placed = true;
                break;
            }
        }
        if (!placed) red_orbs_ += val;
    }
}

bool EnemySystem::is_near_key(const Vec3& player_pos) const {
    if (!key_pickup_.active) return false;
    const float dx = player_pos.x - key_pickup_.pos.x;
    const float dz = player_pos.z - key_pickup_.pos.z;
    const float dy = player_pos.y - (key_pickup_.pos.y - 0.85f);
    return (dx * dx + dz * dz) <= (1.65f * 1.65f) && std::fabs(dy) < 2.0f;
}

bool EnemySystem::try_collect_key(const Vec3& player_pos, bool interact_pressed) {
    if (!key_pickup_.active) return false;
    const float dx = player_pos.x - key_pickup_.pos.x;
    const float dz = player_pos.z - key_pickup_.pos.z;
    const float dy = player_pos.y - (key_pickup_.pos.y - 0.85f);
    const float d2 = dx * dx + dz * dz;
    if ((d2 <= 0.72f * 0.72f || (interact_pressed && d2 <= 1.65f * 1.65f)) && std::fabs(dy) < 2.0f) {
        key_pickup_.active = false;
        return true;
    }
    return false;
}

int EnemySystem::alive_count() const {
    int c = 0;
    for (int i = 0; i < kMaxEnemies; ++i) {
        if (enemies_[i].active && enemies_[i].state != EnemyState::Dead) ++c;
    }
    return c;
}

int EnemySystem::find_nearest_alive(const Vec3& from_pos, float max_range) const {
    int best = -1;
    float best_dsq = max_range * max_range;
    for (int i = 0; i < kMaxEnemies; ++i) {
        const Marionette& m = enemies_[i];
        if (!m.active || m.state == EnemyState::Dead) continue;
        const float dx = m.pos.x - from_pos.x;
        const float dz = m.pos.z - from_pos.z;
        const float dsq = dx * dx + dz * dz;
        if (dsq < best_dsq) {
            best_dsq = dsq;
            best = i;
        }
    }
    return best;
}

int EnemySystem::select_lock_target(const Vec3& player_pos, float player_yaw, float max_range) const {
    const float fx = std::sin(player_yaw);
    const float fz = std::cos(player_yaw);
    int best = -1;
    float best_score = 1e9f;

    for (int i = 0; i < kMaxEnemies; ++i) {
        const Marionette& m = enemies_[i];
        if (!m.active || m.state == EnemyState::Dead) continue;
        const float dx = m.pos.x - player_pos.x;
        const float dz = m.pos.z - player_pos.z;
        const float dsq = dx * dx + dz * dz;
        if (dsq > max_range * max_range) continue;

        const float dist = std::sqrt(dsq);
        const float inv = (dist > 1e-4f) ? (1.0f / dist) : 0.0f;
        const float forward_dot = (dx * inv) * fx + (dz * inv) * fz;
        const float score = dist - 2.2f * forward_dot;
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

const Marionette* EnemySystem::get(int index) const {
    if (index < 0 || index >= kMaxEnemies) return nullptr;
    if (!enemies_[index].active || enemies_[index].state == EnemyState::Dead) return nullptr;
    return &enemies_[index];
}

int EnemySystem::apply_melee_hit(uint32_t attack_id,
                                 const Vec3& hit_center,
                                 float hit_radius,
                                 float damage,
                                 const Vec3& knockback_vel,
                                 bool launch_air,
                                 uint8_t move_kind,
                                 StyleTracker& style,
                                 AudioEngine& audio) {
    int hits = 0;
    const HitboxSphere hb{hit_center, hit_radius};

    for (int i = 0; i < kMaxEnemies; ++i) {
        Marionette& m = enemies_[i];
        if (!m.active || m.state == EnemyState::Dead) continue;
        if (m.last_hit_attack_id == attack_id) continue;

        if (intersects_sphere_cylinder(hb, m.hurtbox())) {
            m.last_hit_attack_id = attack_id;
            m.hp -= damage;
            m.hit_flash_timer = 0.12f;
            m.vel = knockback_vel;
            m.state_timer = 0.0f;

            if (m.hp <= 0.0f) {
                m.hp = 0.0f;
                m.state = EnemyState::Dead;
                m.vel.y = 3.2f;
                m.juggle_hover_timer = 0.0f;
                ++total_kills_;
                spawn_orb_drop(m.pos, 15 + static_cast<int>(style.rank()) * 5);
                style.on_hit(move_kind, 48.0f);
            } else if (launch_air || m.pos.y > (floor_y_ + 0.15f)) {
                m.state = EnemyState::Launched;
                if (launch_air) {
                    m.vel.y = knockback_vel.y;
                    m.juggle_hover_timer = 0.12f;
                } else if (knockback_vel.y < -0.5f) {
                    // Helm Breaker / corte descendente joga o inimigo direto para o chao
                    m.vel.y = knockback_vel.y;
                    m.juggle_hover_timer = 0.0f;
                } else {
                    if (m.vel.y < 3.8f) m.vel.y = 3.8f;
                    m.juggle_hover_timer = 0.22f;
                }
                style.on_hit(move_kind, 38.0f);
            } else {
                m.state = EnemyState::Hitstun;
                m.juggle_hover_timer = 0.0f;
                style.on_hit(move_kind, 28.0f);
            }
            red_orbs_ += 3;
            ++hits;
        }
    }
    if (hits > 0) {
        audio.play(AudioClip::HitImpact);
    }
    return hits;
}

bool EnemySystem::fire_ebony_ivory(const Vec3& origin,
                                   float fallback_yaw,
                                   int locked_target,
                                   float damage,
                                   StyleTracker& style) {
    Vec3 dir{std::sin(fallback_yaw), 0.0f, std::cos(fallback_yaw)};
    int target_idx = -1;

    if (locked_target >= 0 && locked_target < kMaxEnemies &&
        enemies_[locked_target].active && enemies_[locked_target].state != EnemyState::Dead) {
        target_idx = locked_target;
    } else {
        target_idx = find_nearest_alive(origin, 10.0f);
    }

    if (target_idx >= 0) {
        Marionette& m = enemies_[target_idx];
        Vec3 to_target{m.pos.x - origin.x, (m.pos.y + 0.95f) - origin.y, m.pos.z - origin.z};
        dir = normalize_or_zero(to_target);

        m.hp -= damage;
        m.hit_flash_timer = 0.08f;

        if (m.hp <= 0.0f) {
            m.hp = 0.0f;
            m.state = EnemyState::Dead;
            m.state_timer = 0.0f;
            m.juggle_hover_timer = 0.0f;
            ++total_kills_;
            spawn_orb_drop(m.pos, 15);
            style.on_hit(10, 32.0f);
        } else if (m.state == EnemyState::Launched || m.pos.y > (m.ground_y + 0.18f)) {
            // Tiros de Ebony & Ivory sustentam a Marionette no ar estilo DMC1
            if (m.vel.y < 2.9f) m.vel.y = 2.9f;
            m.juggle_hover_timer = 0.28f;
            m.state = EnemyState::Launched;
            style.on_hit(11, 22.0f);
        } else {
            m.vel.x += dir.x * 1.4f;
            m.vel.z += dir.z * 1.4f;
            style.on_hit(10, 12.0f);
        }
        red_orbs_ += 1;
    }

    for (int i = 0; i < kMaxBullets; ++i) {
        if (!bullets_[i].active) {
            bullets_[i].active = true;
            bullets_[i].pos = origin;
            bullets_[i].vel = dir * 28.0f;
            bullets_[i].yaw = std::atan2(dir.x, dir.z);
            bullets_[i].life = 0.16f;
            break;
        }
    }
    return target_idx >= 0;
}

float EnemySystem::update(float dt,
                          const Vec3& player_pos,
                          bool player_invulnerable,
                          const Room& room,
                          AudioEngine* audio) {
    float damage_to_player = 0.0f;
    floor_y_ = room.bounds().min.y;
    const HurtboxCylinder player_hurt{player_pos, 0.42f, 1.78f};

    for (int i = 0; i < kMaxBullets; ++i) {
        if (!bullets_[i].active) continue;
        bullets_[i].pos = bullets_[i].pos + bullets_[i].vel * dt;
        bullets_[i].life -= dt;
        if (bullets_[i].life <= 0.0f) bullets_[i].active = false;
    }

    // Atualiza Red Orbs fisicas (flutuacao, gravidade de drop e magnetismo perto do Dante)
    bool picked_orb = false;
    for (int i = 0; i < kMaxOrbs; ++i) {
        OrbPickup& ob = orbs_[i];
        if (!ob.active) continue;
        ob.spin += dt * 3.2f;
        if (ob.dynamic_drop) {
            ob.vel.y -= 16.0f * dt;
            ob.pos = ob.pos + ob.vel * dt;
            const float fy = room.sample_floor_y(ob.pos.x, ob.pos.z, ob.pos.y) + 0.30f;
            if (ob.pos.y <= fy) {
                ob.pos.y = fy;
                ob.vel.y = 0.0f;
                ob.vel.x *= 0.45f;
                ob.vel.z *= 0.45f;
            }
        }
        const float dx = player_pos.x - ob.pos.x;
        const float dy = (player_pos.y + 0.85f) - ob.pos.y;
        const float dz = player_pos.z - ob.pos.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < (2.8f * 2.8f)) {
            const float d = std::sqrt(d2 > 1e-5f ? d2 : 1e-5f);
            const float pull = (d < 1.2f) ? 14.0f : 7.5f;
            ob.pos.x += (dx / d) * pull * dt;
            ob.pos.y += (dy / d) * pull * dt;
            ob.pos.z += (dz / d) * pull * dt;
        }
        if (d2 < (0.85f * 0.85f)) {
            red_orbs_ += ob.value;
            if (ob.room_orb_slot >= 0 && ob.room_orb_slot < 31 &&
                current_room_idx_ >= 0 && current_room_idx_ < kMaxTrackedRooms) {
                collected_room_orbs_[current_room_idx_] |= (1u << ob.room_orb_slot);
            }
            ob.active = false;
            picked_orb = true;
        }
    }
    if (picked_orb && audio) {
        audio->play(AudioClip::MenuMove);
    }
    if (key_pickup_.active) {
        key_pickup_.spin += dt * 2.2f;
    }

    for (int i = 0; i < kMaxEnemies; ++i) {
        Marionette& m = enemies_[i];
        if (!m.active) continue;

        m.state_timer += dt;
        if (m.attack_cooldown > 0.0f) m.attack_cooldown -= dt;
        if (m.hit_flash_timer > 0.0f) m.hit_flash_timer -= dt;
        if (m.juggle_hover_timer > 0.0f) m.juggle_hover_timer -= dt;

        const float dx = player_pos.x - m.pos.x;
        const float dz = player_pos.z - m.pos.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        const float target_yaw = std::atan2(dx, dz);

        switch (m.state) {
            case EnemyState::Chase:
                m.yaw = move_angle_towards(m.yaw, target_yaw, 6.5f * dt);
                if (dist > 1.45f) {
                    const float inv = (dist > 1e-4f) ? (1.0f / dist) : 0.0f;
                    m.vel.x = dx * inv * kEnemyMoveSpeed;
                    m.vel.z = dz * inv * kEnemyMoveSpeed;
                } else {
                    m.vel.x = 0.0f;
                    m.vel.z = 0.0f;
                    if (m.attack_cooldown <= 0.0f) {
                        m.state = EnemyState::Windup;
                        m.state_timer = 0.0f;
                        m.dealt_damage = false;
                    }
                }
                break;

            case EnemyState::Windup:
                m.vel.x *= clampf(1.0f - 8.0f * dt, 0.0f, 1.0f);
                m.vel.z *= clampf(1.0f - 8.0f * dt, 0.0f, 1.0f);
                m.yaw = move_angle_towards(m.yaw, target_yaw, 6.0f * dt);
                if (m.state_timer >= kWindupDuration) {
                    m.state = EnemyState::Attack;
                    m.state_timer = 0.0f;
                    m.vel.x = std::sin(m.yaw) * 4.2f;
                    m.vel.z = std::cos(m.yaw) * 4.2f;
                }
                break;

            case EnemyState::Attack:
                m.vel.x *= clampf(1.0f - 5.0f * dt, 0.0f, 1.0f);
                m.vel.z *= clampf(1.0f - 5.0f * dt, 0.0f, 1.0f);
                if (!m.dealt_damage && !player_invulnerable &&
                    m.state_timer >= 0.05f && m.state_timer <= 0.18f &&
                    intersects_sphere_cylinder(m.attack_hitbox(), player_hurt)) {
                    m.dealt_damage = true;
                    damage_to_player += 12.0f;
                }
                if (m.state_timer >= kAttackDuration) {
                    m.state = EnemyState::Chase;
                    m.state_timer = 0.0f;
                    m.attack_cooldown = 1.35f;
                }
                break;

            case EnemyState::Hitstun:
                m.vel.x *= clampf(1.0f - 7.5f * dt, 0.0f, 1.0f);
                m.vel.z *= clampf(1.0f - 7.5f * dt, 0.0f, 1.0f);
                if (m.state_timer >= kHitstunDuration) {
                    m.state = EnemyState::Chase;
                    m.state_timer = 0.0f;
                    m.attack_cooldown = 0.55f;
                }
                break;

            case EnemyState::Launched: {
                m.vel.x *= clampf(1.0f - 1.8f * dt, 0.0f, 1.0f);
                m.vel.z *= clampf(1.0f - 1.8f * dt, 0.0f, 1.0f);
                const float g_scale = (m.juggle_hover_timer > 0.0f) ? 0.35f : 1.0f;
                m.vel.y -= kEnemyGravity * g_scale * dt;
                m.air_spin += 5.5f * dt;
                break;
            }

            case EnemyState::Dead:
                m.vel.x *= clampf(1.0f - 4.0f * dt, 0.0f, 1.0f);
                m.vel.z *= clampf(1.0f - 4.0f * dt, 0.0f, 1.0f);
                if (m.pos.y > m.ground_y || m.vel.y > 0.0f) {
                    m.vel.y -= kEnemyGravity * dt;
                }
                if (m.state_timer >= 1.4f) m.active = false;
                break;
        }

        m.pos = m.pos + m.vel * dt;
        room.clamp_position(m.pos, kEnemyRadius);
        m.ground_y = room.sample_floor_y(m.pos.x, m.pos.z, m.pos.y);
        if (m.pos.y <= m.ground_y) {
            m.pos.y = m.ground_y;
            m.vel.y = 0.0f;
            if (m.state == EnemyState::Launched) {
                m.state = EnemyState::Hitstun;
                m.state_timer = 0.0f;
                m.juggle_hover_timer = 0.0f;
                m.air_spin = 0.0f;
            }
        }

        for (int j = i + 1; j < kMaxEnemies; ++j) {
            Marionette& o = enemies_[j];
            if (!o.active || o.state == EnemyState::Dead) continue;
            const float sdx = m.pos.x - o.pos.x;
            const float sdz = m.pos.z - o.pos.z;
            const float dsq = sdx * sdx + sdz * sdz;
            const float min_d = kEnemyRadius * 2.0f;
            if (dsq > 1e-4f && dsq < min_d * min_d) {
                const float d = std::sqrt(dsq);
                const float push = (min_d - d) * 0.5f;
                m.pos.x += (sdx / d) * push;
                m.pos.z += (sdz / d) * push;
                o.pos.x -= (sdx / d) * push;
                o.pos.z -= (sdz / d) * push;
            }
        }
    }

    return damage_to_player;
}

void EnemySystem::resolve_player_collisions(Vec3& player_pos,
                                            float player_radius,
                                            float player_height,
                                            const Room& room) {
    for (int i = 0; i < kMaxEnemies; ++i) {
        Marionette& m = enemies_[i];
        if (!m.active || m.state == EnemyState::Dead) continue;

        // Sobreposicao vertical (permite pular por cima sem empurrar lateralmente)
        if (player_pos.y >= (m.pos.y + kEnemyHeight - 0.25f) ||
            m.pos.y >= (player_pos.y + player_height - 0.15f)) {
            continue;
        }

        const float dx = player_pos.x - m.pos.x;
        const float dz = player_pos.z - m.pos.z;
        const float dsq = dx * dx + dz * dz;
        const float min_d = player_radius + kEnemyRadius;
        if (dsq >= min_d * min_d) continue;

        float nx = 0.0f;
        float nz = 1.0f;
        float dist = 0.0f;
        if (dsq > 1e-5f) {
            dist = std::sqrt(dsq);
            nx = dx / dist;
            nz = dz / dist;
        }
        const float overlap = min_d - dist;
        player_pos.x += nx * overlap * 0.62f;
        player_pos.z += nz * overlap * 0.62f;
        m.pos.x -= nx * overlap * 0.38f;
        m.pos.z -= nz * overlap * 0.38f;

        room.clamp_position(m.pos, kEnemyRadius);
    }
    room.clamp_position(player_pos, player_radius);
}

void EnemySystem::render(GuRenderer& renderer, int locked_target) const {
    for (int i = 0; i < kMaxEnemies; ++i) {
        const Marionette& m = enemies_[i];
        if (!m.active) continue;

        const float sh = clampf(1.0f - (m.pos.y - m.ground_y) * 0.14f, 0.35f, 1.0f);
        renderer.draw_color_tris(g_shadow_tris, 6, {m.pos.x, m.ground_y, m.pos.z},
                                 {0.0f, m.yaw, 0.0f}, {sh, 1.0f, sh});

        if (i == locked_target && m.state != EnemyState::Dead) {
            renderer.draw_color_tris(g_lockon_tris, kRingSegments * 6,
                                     {m.pos.x, m.ground_y, m.pos.z},
                                     {0.0f, m.state_timer * 2.4f, 0.0f});
            renderer.draw_color_tris(g_lockon_reticle, 12,
                                     {m.pos.x, m.pos.y + 0.98f, m.pos.z},
                                     {0.0f, m.state_timer * 3.0f, m.state_timer * 2.2f},
                                     {1.0f, 1.0f, 1.0f}, true);
        }

        if (!model_.is_loaded()) {
            continue;
        }

        uint32_t tint = 0xFFFFFFFF;
        if (m.hit_flash_timer > 0.0f) tint = rgba8(255, 255, 255);
        else if (m.state == EnemyState::Windup) tint = rgba8(230, 65, 50);

        Vec3 rot{0.0f, m.yaw, 0.0f};
        Vec3 scale{0.62f, 0.62f, 0.62f}; // Marionette real (~1.9m escalado)
        if (m.state == EnemyState::Launched) {
            rot.x = -0.35f;
            rot.z = std::sin(m.air_spin) * 0.25f;
        } else if (m.state == EnemyState::Hitstun) {
            rot.x = -0.28f;
        } else if (m.state == EnemyState::Dead) {
            rot.x = -1.42f;
            scale.y *= clampf(1.0f - m.state_timer * 0.5f, 0.2f, 1.0f);
        }

        renderer.draw_model(model_, m.pos, rot, scale, tint);
    }

    for (int i = 0; i < kMaxOrbs; ++i) {
        const OrbPickup& ob = orbs_[i];
        if (!ob.active) continue;
        const float bob = std::sin(ob.spin * 1.4f) * 0.08f;
        const float sc = (ob.value >= 5) ? 1.25f : 0.92f;
        renderer.draw_color_tris(g_orb_tris, 24,
                                 {ob.pos.x, ob.pos.y + bob, ob.pos.z},
                                 {0.0f, ob.spin, 0.0f},
                                 {sc, sc, sc}, true);
    }

    if (key_pickup_.active) {
        const float bob = std::sin(key_pickup_.spin * 1.5f) * 0.08f;
        renderer.draw_color_tris(g_key_tris, 18,
                                 {key_pickup_.pos.x, key_pickup_.pos.y + bob, key_pickup_.pos.z},
                                 {0.0f, key_pickup_.spin, 0.0f},
                                 {1.2f, 1.2f, 1.2f}, true);
    }

    for (int i = 0; i < kMaxBullets; ++i) {
        if (!bullets_[i].active) continue;
        renderer.draw_color_tris(g_bullet_tris, 12, bullets_[i].pos,
                                 {0.0f, bullets_[i].yaw, 0.0f},
                                 {1.0f, 1.0f, 1.0f}, true);
    }
}

} // namespace dmc
