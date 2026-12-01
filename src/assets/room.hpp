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
    Vec3 target_spawn{};
    float target_yaw = 0.0f;
    bool has_target_spawn = false;
    int seal_orbs = 0;        // >0: selo magico exige essa quantidade de Red Orbs
    bool requires_key = false;   // true: exige Rusty Key
    bool requires_clear = false; // true: exige derrotar todas as Marionettes da sala
    bool mission_end = false; // porta final da missao (encerra a missao ao abrir)
};

struct RoomOrbDef {
    Vec3 pos{};
    int value = 1;
};

struct RoomEnemyDef {
    Vec3 pos{};
};

class Room {
public:
    Room() = default;
    ~Room() { release(); }

    Room(const Room&) = delete;
    Room& operator=(const Room&) = delete;

    static constexpr int kRoomCount = 6;
    static constexpr int kMaxDoors = 6;
    static constexpr int kMaxRoomOrbs = 16;
    static constexpr int kMaxRoomEnemies = 5;

    void load(const char* cfg_rel_path, GuRenderer& renderer);
    void load_by_index(int room_idx, GuRenderer& renderer);
    void release();

    void render(GuRenderer& renderer, float elapsed_time = 0.0f, bool devil_trigger = false) const;
    void clamp_position(Vec3& pos, float radius) const;
    bool has_wall_near(const Vec3& pos, float probe_radius) const;
    float sample_floor_y(float x, float z, float ref_y) const;
    // Retorna o indice da porta ao alcance (ou -1)
    int check_door_trigger(const Vec3& player_pos) const;

    int wall_count() const { return wall_count_; }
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
    int door_count() const { return door_count_; }
    const DoorTrigger& door(int i) const { return doors_[i]; }

    int orb_count() const { return orb_count_; }
    const RoomOrbDef& orb(int i) const { return orbs_[i]; }
    int enemy_count() const { return enemy_count_; }
    const RoomEnemyDef& enemy(int i) const { return enemies_[i]; }
    bool has_key_item() const { return has_key_item_; }
    const Vec3& key_item_pos() const { return key_item_pos_; }

    const CameraZone* cameras() const { return cameras_; }
    int camera_count() const { return camera_count_; }

    static const char* cfg_path_for_index(int idx);

private:
    struct FloorTri {
        float ax, az, ay;
        float bx, bz, by;
        float cx, cz, cy;
        float min_x, max_x, min_z, max_z;
    };

    // Segmento de parede 2D (projecao XZ de triangulos verticais reais da malha da sala)
    struct WallSeg {
        float ax, az, bx, bz;
        float ymin, ymax;
    };

    void build_floor_mesh();
    void build_wall_mesh();
    void free_walls();
    void resolve_walls(Vec3& pos, float radius) const;

    static constexpr float kWallCell = 4.0f;
    WallSeg* walls_ = nullptr;
    int wall_count_ = 0;
    int* grid_start_ = nullptr;
    int* grid_items_ = nullptr;
    int grid_w_ = 0;
    int grid_h_ = 0;
    float grid_min_x_ = 0.0f;
    float grid_min_z_ = 0.0f;

    int room_index_ = 0;
    char name_[64] = "";
    char model_path_[192] = "";
    bool cfg_loaded_ = false;

    Vec3 spawn_pos_{0.0f, 0.0f, 0.0f};
    float spawn_yaw_ = 0.0f;
    AABB bounds_{{-10.0f, -5.0f, -10.0f}, {10.0f, 20.0f, 10.0f}};
    RoomLighting lighting_{};
    DoorTrigger doors_[kMaxDoors]{};
    int door_count_ = 0;
    RoomOrbDef orbs_[kMaxRoomOrbs]{};
    int orb_count_ = 0;
    RoomEnemyDef enemies_[kMaxRoomEnemies]{};
    int enemy_count_ = 0;
    bool has_key_item_ = false;
    Vec3 key_item_pos_{};

    CameraZone cameras_[CameraDirector::kMaxZones]{};
    int camera_count_ = 0;

    Model model_{};
    FloorTri* floor_tris_ = nullptr;
    int floor_tri_count_ = 0;
};

} // namespace dmc
