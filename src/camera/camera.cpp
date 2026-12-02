#include "camera/camera.hpp"

#include <cmath>

namespace dmc {

namespace {

float zone_xz_area(const AABB& b) {
    const float w = b.max.x - b.min.x;
    const float d = b.max.z - b.min.z;
    return (w > 0.0f && d > 0.0f) ? (w * d) : 1e9f;
}

bool contains_xz_expanded(const AABB& b, const Vec3& p, float margin) {
    return p.x >= (b.min.x - margin) && p.x <= (b.max.x + margin) &&
           p.z >= (b.min.z - margin) && p.z <= (b.max.z + margin);
}

} // namespace

void CameraDirector::set_zones(const CameraZone* zones, int count) {
    if (count > kMaxZones) count = kMaxZones;
    zone_count_ = count;
    for (int i = 0; i < count; ++i) {
        zones_[i] = zones[i];
    }
    active_index_ = 0;
    auto_zones_ = true;
    basis_locked_ = false;
    if (zone_count_ > 0) {
        current_eye_ = zones_[0].position;
        current_target_ = zones_[0].target;
    }
}

void CameraDirector::compute_basis(const CameraZone& zone, Vec2& out_right, Vec2& out_forward) const {
    // Base fixa da camera (target base - position) evita desvio de controle durante tracking sutil
    Vec3 view = normalize_or_zero(zone.target - zone.position);
    Vec3 fwd3 = normalize_or_zero({view.x, 0.0f, view.z});
    if (fwd3.length_sq() < 1e-4f) {
        fwd3 = {0.0f, 0.0f, -1.0f};
    }
    Vec3 right3 = normalize_or_zero(cross(fwd3, zone.up));
    out_forward = {fwd3.x, fwd3.z};
    out_right = {right3.x, right3.z};
}

Vec3 CameraDirector::compute_tracked_target(const CameraZone& zone, const Vec3& player_pos) const {
    const float w = clampf(zone.track_weight, 0.0f, 1.0f);
    if (w <= 1e-4f) {
        return zone.target;
    }

    Vec3 delta = (player_pos + zone.track_offset) - zone.target;
    const float dist = delta.length();
    if (dist > zone.max_track_dist && dist > 1e-4f) {
        const float s = zone.max_track_dist / dist;
        delta = delta * s;
    }
    return zone.target + delta * w;
}

int CameraDirector::pick_best_zone(const Vec3& player_pos) const {
    // Prioriza zonas cuja caixa 3D contem o Dante (suporta multi-andares Y reais do .FSD).
    int best_idx = -1;
    float best_area = 1e12f;
    for (int i = 0; i < zone_count_; ++i) {
        if (zones_[i].volume.contains(player_pos)) {
            const float a = zone_xz_area(zones_[i].volume);
            if (a < best_area) {
                best_area = a;
                best_idx = i;
            }
        }
    }
    if (best_idx < 0) {
        for (int i = 0; i < zone_count_; ++i) {
            if (zones_[i].volume.contains_xz(player_pos)) {
                const float a = zone_xz_area(zones_[i].volume);
                if (a < best_area) {
                    best_area = a;
                    best_idx = i;
                }
            }
        }
    }
    if (best_idx < 0) {
        // Fallback: escolhe a zona de camera mais proxima em 3D (peso maior em Y para multi-andares)
        float best_dist2 = 1e18f;
        for (int i = 0; i < zone_count_; ++i) {
            const AABB& b = zones_[i].volume;
            const float dx = (player_pos.x < b.min.x) ? (b.min.x - player_pos.x)
                           : (player_pos.x > b.max.x) ? (player_pos.x - b.max.x) : 0.0f;
            const float dy = (player_pos.y < b.min.y) ? (b.min.y - player_pos.y)
                           : (player_pos.y > b.max.y) ? (player_pos.y - b.max.y) : 0.0f;
            const float dz = (player_pos.z < b.min.z) ? (b.min.z - player_pos.z)
                           : (player_pos.z > b.max.z) ? (player_pos.z - b.max.z) : 0.0f;
            const float d2 = dx * dx + dz * dz + (dy * dy) * 4.0f;
            if (d2 < best_dist2) {
                best_dist2 = d2;
                best_idx = i;
            }
        }
    }
    if (best_idx < 0) return active_index_;

    // Histerese anti-jitter na borda da zona ativa (0.14m em XZ e 0.25m em Y): so troca para zona
    // de mesma ou maior hierarquia depois que Dante sair da margem de histerese da zona atual.
    if (best_idx != active_index_) {
        const AABB& cur_vol = zones_[active_index_].volume;
        const float cur_area = zone_xz_area(cur_vol);
        const bool stayed_y = player_pos.y >= (cur_vol.min.y - 0.25f) &&
                              player_pos.y <= (cur_vol.max.y + 0.25f);
        const bool stayed_with_margin = stayed_y && contains_xz_expanded(cur_vol, player_pos, 0.14f);
        if (stayed_with_margin && best_area >= cur_area * 0.99f) {
            return active_index_;
        }
    }
    return best_idx;
}

void CameraDirector::snap_to_player(const Vec3& player_pos) {
    if (zone_count_ <= 0) return;
    if (auto_zones_) {
        active_index_ = pick_best_zone(player_pos);
    }
    const CameraZone& z = zones_[active_index_];
    current_eye_ = z.position;
    current_target_ = compute_tracked_target(z, player_pos);
    basis_locked_ = false;
}

void CameraDirector::update(float dt, const Vec3& player_pos, const Vec2& raw_input) {
    if (zone_count_ <= 0) return;
    const float input_len = raw_input.length();

    // Regra fiel ao DMC1 (PS2): ao trocar de camera enquanto o jogador segura uma direcao,
    // a direcao no mundo continua travada na camera anterior ate soltar o analogico ou mudar ~38 graus.
    if (basis_locked_) {
        if (input_len < 0.08f) {
            basis_locked_ = false;
        } else {
            const float inv = 1.0f / input_len;
            const float dot = (raw_input.x * inv) * locked_input_dir_.x +
                              (raw_input.y * inv) * locked_input_dir_.y;
            if (dot < 0.78f) {
                basis_locked_ = false;
            }
        }
    }

    if (auto_zones_) {
        const int next_idx = pick_best_zone(player_pos);
        if (next_idx != active_index_) {
            if (input_len >= 0.08f && !basis_locked_) {
                compute_basis(zones_[active_index_], locked_right_, locked_forward_);
                const float inv = 1.0f / input_len;
                locked_input_dir_ = {raw_input.x * inv, raw_input.y * inv};
                basis_locked_ = true;
            }
            active_index_ = next_idx;
            // Corte seco instantaneo estilo PS2 + ajuste imediato do tracking da nova camera
            current_eye_ = zones_[active_index_].position;
            current_target_ = compute_tracked_target(zones_[active_index_], player_pos);
            return;
        }
    }

    const CameraZone& z = zones_[active_index_];
    current_eye_ = z.position;
    const Vec3 desired_target = compute_tracked_target(z, player_pos);
    const float alpha = clampf(1.0f - std::exp(-z.track_speed * dt), 0.0f, 1.0f);
    current_target_.x = lerpf(current_target_.x, desired_target.x, alpha);
    current_target_.y = lerpf(current_target_.y, desired_target.y, alpha);
    current_target_.z = lerpf(current_target_.z, desired_target.z, alpha);
}

Vec2 CameraDirector::map_input_to_world_xz(const Vec2& raw_input) const {
    if (raw_input.length_sq() < 1e-5f || zone_count_ <= 0) {
        return {0.0f, 0.0f};
    }

    Vec2 right{};
    Vec2 forward{};
    if (basis_locked_) {
        right = locked_right_;
        forward = locked_forward_;
    } else {
        compute_basis(zones_[active_index_], right, forward);
    }

    const float forward_amount = -raw_input.y;
    const float right_amount = raw_input.x;

    return {
        right.x * right_amount + forward.x * forward_amount,
        right.y * right_amount + forward.y * forward_amount
    };
}

void CameraDirector::cycle_manual_camera(int delta) {
    if (zone_count_ <= 0) return;
    auto_zones_ = false;
    active_index_ = (active_index_ + delta) % zone_count_;
    if (active_index_ < 0) active_index_ += zone_count_;
    basis_locked_ = false;
    current_eye_ = zones_[active_index_].position;
    current_target_ = zones_[active_index_].target;
}

} // namespace dmc
