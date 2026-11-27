#include "game/room.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pspkernel.h>

namespace dmc {

namespace {

constexpr int kGridHalf = 8;
constexpr int kGridLines = (kGridHalf * 2 + 1) * 2;
alignas(16) LineVertex g_ref_grid[kGridLines * 2];
bool g_grid_ready = false;

SceUID open_asset_ro(const char* rel_path) {
    char full[256];
    std::snprintf(full, sizeof(full), "host0:/%s", rel_path);
    SceUID fd = sceIoOpen(full, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    return sceIoOpen(rel_path, PSP_O_RDONLY, 0);
}

} // namespace

void Room::init_debug_grid() {
    if (g_grid_ready) return;
    int idx = 0;
    for (int i = -kGridHalf; i <= kGridHalf; ++i) {
        const float f = static_cast<float>(i);
        const uint32_t col = (i == 0) ? rgba8(130, 36, 44) : rgba8(46, 44, 56);
        g_ref_grid[idx++] = {col, f, 0.0f, static_cast<float>(-kGridHalf)};
        g_ref_grid[idx++] = {col, f, 0.0f, static_cast<float>( kGridHalf)};
        g_ref_grid[idx++] = {col, static_cast<float>(-kGridHalf), 0.0f, f};
        g_ref_grid[idx++] = {col, static_cast<float>( kGridHalf), 0.0f, f};
    }
    sceKernelDcacheWritebackRange(g_ref_grid, sizeof(g_ref_grid));
    g_grid_ready = true;
}

void Room::set_default_hall_config() {
    std::strncpy(name_, "r000_hall", sizeof(name_) - 1);
    std::strncpy(model_path_, "assets/rooms/r000_hall/room.dmcm", sizeof(model_path_) - 1);
    spawn_pos_ = {0.0f, 0.0f, 3.0f};
    spawn_yaw_ = kPi;
    bounds_ = {{-8.0f, 0.0f, -8.0f}, {8.0f, 10.0f, 8.0f}};
    lighting_ = {};

    camera_count_ = 3;
    cameras_[0] = {
        "CAM_0", {{-8.0f, -1.0f, -2.0f}, {3.0f, 5.0f, 8.0f}},
        {0.0f, 5.5f, 8.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 54.0f
    };
    cameras_[1] = {
        "CAM_1", {{-8.0f, -1.0f, -8.0f}, {8.0f, 5.0f, -2.0f}},
        {-6.0f, 4.8f, -6.0f}, {0.0f, 1.1f, -2.5f}, {0.0f, 1.0f, 0.0f}, 56.0f
    };
    cameras_[2] = {
        "CAM_2", {{3.0f, -1.0f, -2.0f}, {8.0f, 5.0f, 8.0f}},
        {6.5f, 3.2f, 4.8f}, {1.2f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 58.0f
    };
}

void Room::release() {
    model_.release();
    cfg_loaded_ = false;
}

void Room::load(const char* cfg_rel_path, GuRenderer& renderer) {
    init_debug_grid();
    release();
    set_default_hall_config();

    SceUID fd = open_asset_ro(cfg_rel_path);
    if (fd >= 0) {
        char buf[4096];
        const int n = sceIoRead(fd, buf, sizeof(buf) - 1);
        sceIoClose(fd);

        if (n > 0) {
            buf[n] = '\0';
            cfg_loaded_ = true;
            int parsed_cams = 0;

            char* line = buf;
            while (line && *line) {
                char* nl = std::strchr(line, '\n');
                if (nl) *nl = '\0';

                // Ignora comentarios e linhas vazias
                while (*line == ' ' || *line == '\t' || *line == '\r') ++line;
                if (*line != '\0' && *line != '#') {
                    char key[32]{};
                    if (std::sscanf(line, "%31s", key) == 1) {
                        if (std::strcmp(key, "room_name") == 0) {
                            std::sscanf(line, "%*s %63s", name_);
                        } else if (std::strcmp(key, "model") == 0) {
                            std::sscanf(line, "%*s %191s", model_path_);
                        } else if (std::strcmp(key, "spawn") == 0) {
                            std::sscanf(line, "%*s %f %f %f %f",
                                        &spawn_pos_.x, &spawn_pos_.y, &spawn_pos_.z, &spawn_yaw_);
                        } else if (std::strcmp(key, "bounds") == 0) {
                            std::sscanf(line, "%*s %f %f %f %f %f %f",
                                        &bounds_.min.x, &bounds_.min.y, &bounds_.min.z,
                                        &bounds_.max.x, &bounds_.max.y, &bounds_.max.z);
                        } else if (std::strcmp(key, "fog") == 0) {
                            int r = 14, g = 12, b = 18;
                            std::sscanf(line, "%*s %d %d %d %f %f",
                                        &r, &g, &b, &lighting_.fog_near, &lighting_.fog_far);
                            lighting_.fog_color = rgba8(static_cast<uint8_t>(r),
                                                        static_cast<uint8_t>(g),
                                                        static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "ambient") == 0) {
                            int r = 78, g = 72, b = 86;
                            std::sscanf(line, "%*s %d %d %d", &r, &g, &b);
                            lighting_.ambient_color = rgba8(static_cast<uint8_t>(r),
                                                            static_cast<uint8_t>(g),
                                                            static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "light0") == 0) {
                            int r = 255, g = 215, b = 170;
                            std::sscanf(line, "%*s %f %f %f %d %d %d",
                                        &lighting_.light0_pos.x, &lighting_.light0_pos.y, &lighting_.light0_pos.z,
                                        &r, &g, &b);
                            lighting_.light0_diffuse = rgba8(static_cast<uint8_t>(r),
                                                             static_cast<uint8_t>(g),
                                                             static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "light1") == 0) {
                            int r = 120, g = 135, b = 185;
                            std::sscanf(line, "%*s %f %f %f %d %d %d",
                                        &lighting_.light1_dir.x, &lighting_.light1_dir.y, &lighting_.light1_dir.z,
                                        &r, &g, &b);
                            lighting_.light1_diffuse = rgba8(static_cast<uint8_t>(r),
                                                             static_cast<uint8_t>(g),
                                                             static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "cam") == 0 && parsed_cams < CameraDirector::kMaxZones) {
                            CameraZone z{};
                            z.name = "CFG_CAM";
                            z.up = {0.0f, 1.0f, 0.0f};
                            z.volume.min.y = -2.0f;
                            z.volume.max.y = 8.0f;
                            if (std::sscanf(line, "%*s %f %f %f %f %f %f %f %f %f %f %f",
                                            &z.volume.min.x, &z.volume.min.z,
                                            &z.volume.max.x, &z.volume.max.z,
                                            &z.position.x, &z.position.y, &z.position.z,
                                            &z.target.x, &z.target.y, &z.target.z,
                                            &z.fov_deg) == 11) {
                                cameras_[parsed_cams++] = z;
                            }
                        }
                    }
                }
                line = nl ? (nl + 1) : nullptr;
            }

            if (parsed_cams > 0) {
                camera_count_ = parsed_cams;
            }
        }
    }

    // Carrega malha real da sala (.dmcm v2 + texturas .dmct) se ja foi extraida do DMC1
    model_.load_from_file(model_path_, renderer);
}

void Room::clamp_position(Vec3& pos, float radius) const {
    pos.x = clampf(pos.x, bounds_.min.x + radius, bounds_.max.x - radius);
    pos.z = clampf(pos.z, bounds_.min.z + radius, bounds_.max.z - radius);
}

void Room::render(GuRenderer& renderer) const {
    renderer.set_lighting(lighting_);
    if (model_.is_loaded()) {
        renderer.draw_model(model_, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
    } else {
        // Grade de referencia minima enquanto assets/rooms/.../room.dmcm nao for extraido da ISO
        renderer.draw_lines_3d(g_ref_grid, kGridLines * 2);
    }
}

} // namespace dmc
