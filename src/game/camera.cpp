#include "game/camera.hpp"

#include <cmath>

namespace dmc {

void CameraDirector::set_zones(const CameraZone* zones, int count) {
    if (count > kMaxZones) count = kMaxZones;
    zone_count_ = count;
    for (int i = 0; i < count; ++i) {
        zones_[i] = zones[i];
    }
    active_index_ = 0;
    auto_zones_ = true;
    basis_locked_ = false;
}

void CameraDirector::compute_basis(const CameraZone& zone, Vec2& out_right, Vec2& out_forward) const {
    Vec3 view = normalize_or_zero(zone.target - zone.position);
    Vec3 fwd3 = normalize_or_zero({view.x, 0.0f, view.z});
    if (fwd3.length_sq() < 1e-4f) {
        fwd3 = {0.0f, 0.0f, -1.0f};
    }
    Vec3 right3 = normalize_or_zero(cross(fwd3, zone.up));
    out_forward = {fwd3.x, fwd3.z};
    out_right = {right3.x, right3.z};
}

void CameraDirector::update(const Vec3& player_pos, const Vec2& raw_input) {
    if (zone_count_ <= 0) return;
    const float input_len = raw_input.length();

    if (basis_locked_) {
        if (input_len < 0.05f) {
            basis_locked_ = false;
        } else {
            const float inv = 1.0f / input_len;
            const float dot = (raw_input.x * inv) * locked_input_dir_.x +
                              (raw_input.y * inv) * locked_input_dir_.y;
            if (dot < 0.80f) {
                basis_locked_ = false;
            }
        }
    }

    if (!auto_zones_) return;

    if (zones_[active_index_].volume.contains_xz(player_pos)) {
        return;
    }

    for (int i = 0; i < zone_count_; ++i) {
        if (i == active_index_) continue;
        if (zones_[i].volume.contains_xz(player_pos)) {
            if (input_len >= 0.05f) {
                compute_basis(zones_[active_index_], locked_right_, locked_forward_);
                const float inv = 1.0f / input_len;
                locked_input_dir_ = {raw_input.x * inv, raw_input.y * inv};
                basis_locked_ = true;
            }
            active_index_ = i;
            break;
        }
    }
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
}

} // namespace dmc
