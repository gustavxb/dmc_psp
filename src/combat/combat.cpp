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

    sceKernelDcacheWritebackRange(g_shadow_tris, sizeof(g_shadow_tris));
    sceKernelDcacheWritebackRange(g_lockon_tris, sizeof(g_lockon_tris));
    sceKernelDcacheWritebackRange(g_lockon_reticle, sizeof(g_lockon_reticle));
    sceKernelDcacheWritebackRange(g_bullet_tris, sizeof(g_bullet_tris));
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

void EnemySystem::clear() {
    for (int i = 0; i < kMaxEnemies; ++i) enemies_[i] = {};
    for (int i = 0; i < kMaxBullets; ++i) bullets_[i] = {};
}

void EnemySystem::spawn_for_room(const Room& room) {
    clear();
    const Vec3 sp = room.spawn_pos();
    floor_y_ = room.bounds().min.y;
    const Vec3 offsets[3] = {
        {-1.8f, 0.0f, -2.2f},
        { 1.8f, 0.0f, -2.8f},
        { 0.0f, 0.0f, -3.5f}
    };
    const int count = (room.room_index() == 0) ? 2 : 3;
    for (int i = 0; i < count; ++i) {
        Marionette& m = enemies_[i];
        m.active = true;
        m.pos = {sp.x + offsets[i].x, floor_y_, sp.z + offsets[i].z};
        room.clamp_position(m.pos, kEnemyRadius);
        m.vel = {0.0f, 0.0f, 0.0f};
        m.yaw = 0.0f;
        m.hp = 100.0f;
        m.max_hp = 100.0f;
        m.state = EnemyState::Chase;
        m.state_timer = 0.0f;
        m.attack_cooldown = 0.9f + i * 0.45f;
        m.hit_flash_timer = 0.0f;
        m.juggle_hover_timer = 0.0f;
        m.air_spin = 0.0f;
    }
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
                red_orbs_ += 25 + static_cast<int>(style.rank()) * 10;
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
            red_orbs_ += 25;
            style.on_hit(10, 32.0f);
        } else if (m.state == EnemyState::Launched || m.pos.y > (floor_y_ + 0.18f)) {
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
                          const Room& room) {
    float damage_to_player = 0.0f;
    floor_y_ = room.bounds().min.y;
    const HurtboxCylinder player_hurt{player_pos, 0.42f, 1.78f};

    for (int i = 0; i < kMaxBullets; ++i) {
        if (!bullets_[i].active) continue;
        bullets_[i].pos = bullets_[i].pos + bullets_[i].vel * dt;
        bullets_[i].life -= dt;
        if (bullets_[i].life <= 0.0f) bullets_[i].active = false;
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
                if (m.pos.y > floor_y_ || m.vel.y > 0.0f) {
                    m.vel.y -= kEnemyGravity * dt;
                }
                if (m.state_timer >= 1.4f) m.active = false;
                break;
        }

        m.pos = m.pos + m.vel * dt;
        if (m.pos.y <= floor_y_) {
            m.pos.y = floor_y_;
            m.vel.y = 0.0f;
            if (m.state == EnemyState::Launched) {
                m.state = EnemyState::Hitstun;
                m.state_timer = 0.0f;
                m.juggle_hover_timer = 0.0f;
                m.air_spin = 0.0f;
            }
        }

        room.clamp_position(m.pos, kEnemyRadius);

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

        const float sh = clampf(1.0f - (m.pos.y - floor_y_) * 0.14f, 0.35f, 1.0f);
        renderer.draw_color_tris(g_shadow_tris, 6, {m.pos.x, floor_y_, m.pos.z},
                                 {0.0f, m.yaw, 0.0f}, {sh, 1.0f, sh});

        if (i == locked_target && m.state != EnemyState::Dead) {
            renderer.draw_color_tris(g_lockon_tris, kRingSegments * 6,
                                     {m.pos.x, floor_y_, m.pos.z},
                                     {0.0f, m.state_timer * 2.4f, 0.0f});
            renderer.draw_color_tris(g_lockon_reticle, 12,
                                     {m.pos.x, m.pos.y + 0.98f, m.pos.z},
                                     {0.0f, m.state_timer * 3.0f, m.state_timer * 2.2f},
                                     {1.0f, 1.0f, 1.0f}, true);
        }

        if (!model_.is_loaded()) {
            uint32_t fb_col = rgba8(88, 72, 92);
            if (m.hit_flash_timer > 0.0f) fb_col = rgba8(245, 245, 245);
            else if (m.state == EnemyState::Windup) fb_col = rgba8(220, 48, 44);
            renderer.draw_fallback_entity(m.pos, m.yaw, 1.68f, 0.32f, fb_col, rgba8(185, 165, 130));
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

    for (int i = 0; i < kMaxBullets; ++i) {
        if (!bullets_[i].active) continue;
        renderer.draw_color_tris(g_bullet_tris, 12, bullets_[i].pos,
                                 {0.0f, bullets_[i].yaw, 0.0f},
                                 {1.0f, 1.0f, 1.0f}, true);
    }
}

} // namespace dmc
