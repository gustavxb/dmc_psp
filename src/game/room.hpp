#pragma once

#include "core/types.hpp"
#include "game/camera.hpp"
#include "gfx/gu_renderer.hpp"
#include "gfx/model.hpp"

namespace dmc {

class Room {
public:
    // Carrega configuracao (room.cfg) e modelo real da sala (.dmcm + .dmct)
    void load(const char* cfg_rel_path, GuRenderer& renderer);
    void release();

    void render(GuRenderer& renderer) const;
    void clamp_position(Vec3& pos, float radius) const;

    const char* name() const { return name_; }
    const char* model_path() const { return model_path_; }
    bool cfg_loaded() const { return cfg_loaded_; }
    bool model_loaded() const { return model_.is_loaded(); }
    const Model& model() const { return model_; }

    const Vec3& spawn_pos() const { return spawn_pos_; }
    float spawn_yaw() const { return spawn_yaw_; }
    const AABB& bounds() const { return bounds_; }
    const RoomLighting& lighting() const { return lighting_; }

    const CameraZone* cameras() const { return cameras_; }
    int camera_count() const { return camera_count_; }

private:
    void set_default_hall_config();
    void init_debug_grid();

    char name_[64] = "r000_hall";
    char model_path_[192] = "assets/rooms/r000_hall/room.dmcm";
    bool cfg_loaded_ = false;

    Vec3 spawn_pos_{0.0f, 0.0f, 3.0f};
    float spawn_yaw_ = kPi;
    AABB bounds_{{-8.0f, 0.0f, -8.0f}, {8.0f, 10.0f, 8.0f}};
    RoomLighting lighting_{};

    CameraZone cameras_[CameraDirector::kMaxZones]{};
    int camera_count_ = 0;

    Model model_{};
};

} // namespace dmc
