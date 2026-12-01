#pragma once

#include "core/types.hpp"

namespace dmc {

struct CameraZone {
    const char* name = "CAM";
    AABB volume{};
    Vec3 position{};
    Vec3 target{};
    Vec3 up{0.0f, 1.0f, 0.0f};
    float fov_deg = 55.0f;

    // Suporte a camera fixa com leve tracking no Dante (estilo DMC1 PS2)
    float track_weight = 0.35f;   // 0.0 = totalmente travada; 0.25..0.55 = leve acompanhamento
    float track_speed = 6.5f;     // Velocidade de amortecimento do olhar (pan/tilt)
    float max_track_dist = 2.6f;  // Limite de deslocamento maximo do alvo
    Vec3 track_offset{0.0f, 1.15f, 0.0f};
};

class CameraDirector {
public:
    static constexpr int kMaxZones = 64;

    void set_zones(const CameraZone* zones, int count);
    void snap_to_player(const Vec3& player_pos);
    void update(float dt, const Vec3& player_pos, const Vec2& raw_input);
    Vec2 map_input_to_world_xz(const Vec2& raw_input) const;

    const CameraZone& active_zone() const { return zones_[active_index_]; }
    int active_index() const { return active_index_; }
    int zone_count() const { return zone_count_; }

    const Vec3& current_eye() const { return current_eye_; }
    const Vec3& current_target() const { return current_target_; }
    const Vec3& current_up() const { return zones_[active_index_].up; }
    float current_fov() const { return zones_[active_index_].fov_deg; }
    bool is_direction_locked() const { return basis_locked_; }

    bool auto_zones() const { return auto_zones_; }
    void toggle_auto_zones() { auto_zones_ = !auto_zones_; }
    void cycle_manual_camera(int delta);

private:
    void compute_basis(const CameraZone& zone, Vec2& out_right, Vec2& out_forward) const;
    Vec3 compute_tracked_target(const CameraZone& zone, const Vec3& player_pos) const;
    int pick_best_zone(const Vec3& player_pos) const;

    CameraZone zones_[kMaxZones]{};
    int zone_count_ = 0;
    int active_index_ = 0;
    bool auto_zones_ = true;

    Vec3 current_eye_{0.0f, 2.3f, 3.8f};
    Vec3 current_target_{0.0f, 1.0f, 0.0f};

    bool basis_locked_ = false;
    Vec2 locked_right_{1.0f, 0.0f};
    Vec2 locked_forward_{0.0f, -1.0f};
    Vec2 locked_input_dir_{0.0f, 0.0f};
};

} // namespace dmc
