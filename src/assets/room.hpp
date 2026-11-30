#pragma once

#include "core/types.hpp"
#include "camera/camera.hpp"
#include "render/gu_renderer.hpp"
#include "assets/model.hpp"

namespace dmc {

struct DoorTrigger {
    bool active = false;
    Vec3 pos{};
    float radius = 1.35f;
    int target_room_idx = 0;
};

class Room {
public:
    Room() = default;
    ~Room() { release(); }

    Room(const Room&) = delete;
    Room& operator=(const Room&) = delete;

    static constexpr int kRoomCount = 2;

    void load(const char* cfg_rel_path, GuRenderer& renderer);
    void load_by_index(int room_idx, GuRenderer& renderer);
    void release();

    void render(GuRenderer& renderer, float elapsed_time = 0.0f, bool devil_trigger = false) const;
    void clamp_position(Vec3& pos, float radius) const;
    int check_door_trigger(const Vec3& player_pos) const;

    int room_index() const { return room_index_; }
    const char* name() const { return name_; }
    const char* model_path() const { return model_path_; }
    bool cfg_loaded() const { return cfg_loaded_; }
    bool model_loaded() const { return model_.is_loaded(); }
    const Model& model() const { return model_; }

    const Vec3& spawn_pos() const { return spawn_pos_; }
    float spawn_yaw() const { return spawn_yaw_; }
    const AABB& bounds() const { return bounds_; }
    const RoomLighting& lighting() const { return lighting_; }
    const DoorTrigger& door() const { return door_; }

    const CameraZone* cameras() const { return cameras_; }
    int camera_count() const { return camera_count_; }

    static const char* cfg_path_for_index(int idx);

private:
    void set_default_hall_config();
    void init_debug_grid();

    int room_index_ = 0;
    char name_[64] = "r100_mallet";
    char model_path_[192] = "assets/rooms/r000_hall/room.dmcm";
    bool cfg_loaded_ = false;

    Vec3 spawn_pos_{0.0f, 0.0f, 1.2f};
    float spawn_yaw_ = kPi;
    AABB bounds_{{-5.5f, 0.0f, -4.5f}, {5.5f, 5.0f, 4.5f}};
    RoomLighting lighting_{};
    DoorTrigger door_{};

    CameraZone cameras_[CameraDirector::kMaxZones]{};
    int camera_count_ = 0;

    Model model_{};
};

} // namespace dmc
