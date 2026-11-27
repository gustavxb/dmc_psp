#pragma once

#include "core/types.hpp"

namespace dmc {

struct CameraZone {
    const char* name;
    AABB volume;
    Vec3 position;
    Vec3 target;
    Vec3 up;
    float fov_deg;
};

class CameraDirector {
public:
    static constexpr int kMaxZones = 8;

    void set_zones(const CameraZone* zones, int count);
    void update(const Vec3& player_pos, const Vec2& raw_input);
    Vec2 map_input_to_world_xz(const Vec2& raw_input) const;

    const CameraZone& active_zone() const { return zones_[active_index_]; }
    int active_index() const { return active_index_; }
    int zone_count() const { return zone_count_; }

    bool auto_zones() const { return auto_zones_; }
    void toggle_auto_zones() { auto_zones_ = !auto_zones_; }
    void cycle_manual_camera(int delta);

private:
    void compute_basis(const CameraZone& zone, Vec2& out_right, Vec2& out_forward) const;

    CameraZone zones_[kMaxZones]{};
    int zone_count_ = 0;
    int active_index_ = 0;
    bool auto_zones_ = true;

    bool basis_locked_ = false;
    Vec2 locked_right_{1.0f, 0.0f};
    Vec2 locked_forward_{0.0f, -1.0f};
    Vec2 locked_input_dir_{0.0f, 0.0f};
};

} // namespace dmc
