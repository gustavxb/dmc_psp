#include "assets/room.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pspkernel.h>

namespace dmc {

namespace {

SceUID open_asset_ro(const char* rel_path) {
    SceUID fd = sceIoOpen(rel_path, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    char full[256];
    std::snprintf(full, sizeof(full), "host0:/%s", rel_path);
    return sceIoOpen(full, PSP_O_RDONLY, 0);
}

bool point_in_floor_tri(float px, float pz, float ax, float az, float ay,
                        float bx, float bz, float by,
                        float cx, float cz, float cy, float& out_y) {
    const float v0x = cx - ax;
    const float v0z = cz - az;
    const float v1x = bx - ax;
    const float v1z = bz - az;
    const float v2x = px - ax;
    const float v2z = pz - az;

    const float dot00 = v0x * v0x + v0z * v0z;
    const float dot01 = v0x * v1x + v0z * v1z;
    const float dot02 = v0x * v2x + v0z * v2z;
    const float dot11 = v1x * v1x + v1z * v1z;
    const float dot12 = v1x * v2x + v1z * v2z;
    const float denom = dot00 * dot11 - dot01 * dot01;
    if (std::fabs(denom) < 1e-7f) return false;

    const float inv = 1.0f / denom;
    const float u = (dot11 * dot02 - dot01 * dot12) * inv;
    const float v = (dot00 * dot12 - dot01 * dot02) * inv;
    if (u >= -0.02f && v >= -0.02f && (u + v) <= 1.02f) {
        out_y = ay + u * (cy - ay) + v * (by - ay);
        return true;
    }
    return false;
}

} // namespace

const char* Room::cfg_path_for_index(int idx) {
    switch (idx) {
        case 1: return "assets/rooms/r100_hall/room.cfg";
        case 2: return "assets/rooms/r101_corridor/room.cfg";
        case 3: return "assets/rooms/r103_tower/room.cfg";
        case 4: return "assets/rooms/r11c_bedroom/room.cfg";
        case 5: return "assets/rooms/r11b_biplane/room.cfg";
        default: return "assets/rooms/r121_exterior/room.cfg";
    }
}

void Room::build_floor_mesh() {
    if (floor_tris_) {
        std::free(floor_tris_);
        floor_tris_ = nullptr;
    }
    floor_tri_count_ = 0;

    if (!model_.is_loaded() || model_.is_compact16() || !model_.vertices()) {
        return;
    }
    const TexturedVertex* verts = model_.vertices();
    if (!verts) return;

    auto is_floor_tri = [](const TexturedVertex& a, const TexturedVertex& b, const TexturedVertex& c) {
        const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z;
        const float e2x = c.x - a.x, e2y = c.y - a.y, e2z = c.z - a.z;
        const float nx = e1y * e2z - e1z * e2y;
        const float ny = e1z * e2x - e1x * e2z;
        const float nz = e1x * e2y - e1y * e2x;
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-5f) return false;
        return std::fabs(ny) / len > 0.50f;
    };

    int count = 0;
    for (int s = 0; s < model_.submesh_count(); ++s) {
        const ModelSubmesh& sm = model_.submesh(s);
        if (sm.flags & kSubmeshAlphaCutout) continue;
        for (uint32_t v = 0; v + 2 < sm.vertex_count; v += 3) {
            const TexturedVertex* t = verts + sm.vertex_offset + v;
            if (is_floor_tri(t[0], t[1], t[2])) ++count;
        }
    }
    if (count <= 0) return;

    floor_tris_ = static_cast<FloorTri*>(std::malloc(static_cast<size_t>(count) * sizeof(FloorTri)));
    if (!floor_tris_) return;

    int wi = 0;
    for (int s = 0; s < model_.submesh_count() && wi < count; ++s) {
        const ModelSubmesh& sm = model_.submesh(s);
        if (sm.flags & kSubmeshAlphaCutout) continue;
        for (uint32_t v = 0; v + 2 < sm.vertex_count && wi < count; v += 3) {
            const TexturedVertex& v0 = verts[sm.vertex_offset + v + 0u];
            const TexturedVertex& v1 = verts[sm.vertex_offset + v + 1u];
            const TexturedVertex& v2 = verts[sm.vertex_offset + v + 2u];
            if (!is_floor_tri(v0, v1, v2)) continue;

            FloorTri ft{};
            ft.ax = v0.x; ft.az = v0.z; ft.ay = v0.y;
            ft.bx = v1.x; ft.bz = v1.z; ft.by = v1.y;
            ft.cx = v2.x; ft.cz = v2.z; ft.cy = v2.y;
            ft.min_x = (v0.x < v1.x) ? ((v0.x < v2.x) ? v0.x : v2.x) : ((v1.x < v2.x) ? v1.x : v2.x);
            ft.max_x = (v0.x > v1.x) ? ((v0.x > v2.x) ? v0.x : v2.x) : ((v1.x > v2.x) ? v1.x : v2.x);
            ft.min_z = (v0.z < v1.z) ? ((v0.z < v2.z) ? v0.z : v2.z) : ((v1.z < v2.z) ? v1.z : v2.z);
            ft.max_z = (v0.z > v1.z) ? ((v0.z > v2.z) ? v0.z : v2.z) : ((v1.z > v2.z) ? v1.z : v2.z);
            floor_tris_[wi++] = ft;
        }
    }
    floor_tri_count_ = wi;
}

float Room::sample_floor_y(float x, float z, float ref_y) const {
    if (!floor_tris_ || floor_tri_count_ <= 0) {
        return bounds_.min.y;
    }
    bool found = false;
    float best_y = bounds_.min.y;
    float best_diff = 1e9f;
    for (int i = 0; i < floor_tri_count_; ++i) {
        const FloorTri& ft = floor_tris_[i];
        if (x < ft.min_x - 0.05f || x > ft.max_x + 0.05f ||
            z < ft.min_z - 0.05f || z > ft.max_z + 0.05f) {
            continue;
        }
        float hit_y = 0.0f;
        if (!point_in_floor_tri(x, z, ft.ax, ft.az, ft.ay, ft.bx, ft.bz, ft.by, ft.cx, ft.cz, ft.cy, hit_y)) {
            continue;
        }
        if (room_index_ == 0 && hit_y < -8.8f) {
            continue;
        }
        if (hit_y > ref_y + 1.15f || hit_y < ref_y - 3.5f) {
            continue;
        }
        const float diff = std::fabs(hit_y - ref_y);
        if (!found || diff < best_diff) {
            found = true;
            best_diff = diff;
            best_y = hit_y;
        }
    }
    return found ? best_y : ref_y;
}

void Room::free_walls() {
    if (walls_) { std::free(walls_); walls_ = nullptr; }
    if (grid_start_) { std::free(grid_start_); grid_start_ = nullptr; }
    if (grid_items_) { std::free(grid_items_); grid_items_ = nullptr; }
    wall_count_ = 0;
    grid_w_ = grid_h_ = 0;
}

// Constroi colisao exata a partir da geometria REAL da sala (paredes, colunas, escadas):
// todo triangulo quase vertical (|ny| < 0.45) vira um segmento 2D em XZ com faixa de altura.
// Quads de folhagem (alpha cutout) sao ignorados. Grade uniforme de 4 m acelera a consulta.
void Room::build_wall_mesh() {
    free_walls();
    if (!model_.is_loaded() || model_.is_compact16() || !model_.vertices()) return;

    const TexturedVertex* base = model_.vertices();
    constexpr int kMaxWalls = 60000;

    auto is_wall_tri = [](const TexturedVertex& a, const TexturedVertex& b, const TexturedVertex& c) {
        const float e1x = b.x - a.x, e1y = b.y - a.y, e1z = b.z - a.z;
        const float e2x = c.x - a.x, e2y = c.y - a.y, e2z = c.z - a.z;
        const float nx = e1y * e2z - e1z * e2y;
        const float ny = e1z * e2x - e1x * e2z;
        const float nz = e1x * e2y - e1y * e2x;
        const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (len < 1e-5f) return false;
        return std::fabs(ny) / len < 0.45f;
    };

    int count = 0;
    for (int s = 0; s < model_.submesh_count(); ++s) {
        const ModelSubmesh& sm = model_.submesh(s);
        if (sm.flags & kSubmeshAlphaCutout) continue;
        for (uint32_t v = 0; v + 2 < sm.vertex_count && count < kMaxWalls; v += 3) {
            const TexturedVertex* t = base + sm.vertex_offset + v;
            if (is_wall_tri(t[0], t[1], t[2])) ++count;
        }
    }
    if (count == 0) return;

    walls_ = static_cast<WallSeg*>(std::malloc(sizeof(WallSeg) * static_cast<size_t>(count)));
    if (!walls_) return;

    float min_x = 1e9f, min_z = 1e9f, max_x = -1e9f, max_z = -1e9f;
    int n = 0;
    for (int s = 0; s < model_.submesh_count() && n < count; ++s) {
        const ModelSubmesh& sm = model_.submesh(s);
        if (sm.flags & kSubmeshAlphaCutout) continue;
        for (uint32_t v = 0; v + 2 < sm.vertex_count && n < count; v += 3) {
            const TexturedVertex* t = base + sm.vertex_offset + v;
            if (!is_wall_tri(t[0], t[1], t[2])) continue;
            // Par de vertices mais distante em XZ = aresta horizontal da parede
            int bi = 0, bj = 1;
            float bd = -1.0f;
            for (int i = 0; i < 3; ++i) {
                for (int j = i + 1; j < 3; ++j) {
                    const float dx = t[i].x - t[j].x, dz = t[i].z - t[j].z;
                    const float d = dx * dx + dz * dz;
                    if (d > bd) { bd = d; bi = i; bj = j; }
                }
            }
            if (bd < 0.0004f) continue;
            WallSeg w{};
            w.ax = t[bi].x; w.az = t[bi].z; w.bx = t[bj].x; w.bz = t[bj].z;
            w.ymin = std::fmin(t[0].y, std::fmin(t[1].y, t[2].y));
            w.ymax = std::fmax(t[0].y, std::fmax(t[1].y, t[2].y));
            walls_[n++] = w;
            min_x = std::fmin(min_x, std::fmin(w.ax, w.bx));
            max_x = std::fmax(max_x, std::fmax(w.ax, w.bx));
            min_z = std::fmin(min_z, std::fmin(w.az, w.bz));
            max_z = std::fmax(max_z, std::fmax(w.az, w.bz));
        }
    }
    wall_count_ = n;
    if (n == 0) { free_walls(); return; }

    grid_min_x_ = min_x - 1.0f;
    grid_min_z_ = min_z - 1.0f;
    grid_w_ = static_cast<int>((max_x - grid_min_x_) / kWallCell) + 2;
    grid_h_ = static_cast<int>((max_z - grid_min_z_) / kWallCell) + 2;
    const int cells = grid_w_ * grid_h_;
    grid_start_ = static_cast<int*>(std::calloc(static_cast<size_t>(cells) + 1, sizeof(int)));
    if (!grid_start_) { free_walls(); return; }

    constexpr float kPad = 0.8f;
    auto cell_range = [&](const WallSeg& w, int& x0, int& x1, int& z0, int& z1) {
        x0 = static_cast<int>((std::fmin(w.ax, w.bx) - kPad - grid_min_x_) / kWallCell);
        x1 = static_cast<int>((std::fmax(w.ax, w.bx) + kPad - grid_min_x_) / kWallCell);
        z0 = static_cast<int>((std::fmin(w.az, w.bz) - kPad - grid_min_z_) / kWallCell);
        z1 = static_cast<int>((std::fmax(w.az, w.bz) + kPad - grid_min_z_) / kWallCell);
        if (x0 < 0) x0 = 0;
        if (z0 < 0) z0 = 0;
        if (x1 >= grid_w_) x1 = grid_w_ - 1;
        if (z1 >= grid_h_) z1 = grid_h_ - 1;
    };

    for (int i = 0; i < n; ++i) {
        int x0, x1, z0, z1;
        cell_range(walls_[i], x0, x1, z0, z1);
        for (int cz = z0; cz <= z1; ++cz)
            for (int cx = x0; cx <= x1; ++cx)
                ++grid_start_[cz * grid_w_ + cx + 1];
    }
    for (int c = 0; c < cells; ++c) grid_start_[c + 1] += grid_start_[c];

    grid_items_ = static_cast<int*>(std::malloc(sizeof(int) * static_cast<size_t>(grid_start_[cells] > 0 ? grid_start_[cells] : 1)));
    int* fill = static_cast<int*>(std::calloc(static_cast<size_t>(cells), sizeof(int)));
    if (!grid_items_ || !fill) {
        if (fill) std::free(fill);
        free_walls();
        return;
    }
    for (int i = 0; i < n; ++i) {
        int x0, x1, z0, z1;
        cell_range(walls_[i], x0, x1, z0, z1);
        for (int cz = z0; cz <= z1; ++cz)
            for (int cx = x0; cx <= x1; ++cx) {
                const int c = cz * grid_w_ + cx;
                grid_items_[grid_start_[c] + fill[c]++] = i;
            }
    }
    std::free(fill);
}

// Circulo (raio) contra segmentos de parede com deslizamento; varias iteracoes por chamada
// resolvem cantos e colunas. Degraus baixos (< 0.45 m) nao bloqueiam: o chao os sobe.
void Room::resolve_walls(Vec3& pos, float radius) const {
    if (!walls_ || !grid_start_) return;
    const float r2 = radius * radius;
    const float body_lo = pos.y + 0.52f;
    const float body_hi = pos.y + 1.6f;

    for (int iter = 0; iter < 4; ++iter) {
        const int cx = static_cast<int>((pos.x - grid_min_x_) / kWallCell);
        const int cz = static_cast<int>((pos.z - grid_min_z_) / kWallCell);
        if (cx < 0 || cz < 0 || cx >= grid_w_ || cz >= grid_h_) return;
        const int c = cz * grid_w_ + cx;
        bool moved = false;
        for (int k = grid_start_[c]; k < grid_start_[c + 1]; ++k) {
            const WallSeg& w = walls_[grid_items_[k]];
            if (w.ymax < body_lo || w.ymin > body_hi) continue;
            const float sx = w.bx - w.ax, sz = w.bz - w.az;
            const float len2 = sx * sx + sz * sz;
            float t = ((pos.x - w.ax) * sx + (pos.z - w.az) * sz) / len2;
            t = clampf(t, 0.0f, 1.0f);
            const float px = w.ax + sx * t, pz = w.az + sz * t;
            float dx = pos.x - px, dz = pos.z - pz;
            const float d2 = dx * dx + dz * dz;
            if (d2 >= r2) continue;
            float d = std::sqrt(d2);
            if (d < 1e-5f) {
                const float il = 1.0f / std::sqrt(len2);
                dx = -sz * il; dz = sx * il; d = 0.0f;
            } else {
                dx /= d; dz /= d;
            }
            const float push = radius - d + 0.001f;
            pos.x += dx * push;
            pos.z += dz * push;
            moved = true;
        }
        if (!moved) break;
    }
}

void Room::release() {
    free_walls();
    if (floor_tris_) {
        std::free(floor_tris_);
        floor_tris_ = nullptr;
    }
    floor_tri_count_ = 0;
    model_.release();
    cfg_loaded_ = false;
    camera_count_ = 0;
    door_count_ = 0;
    orb_count_ = 0;
    enemy_count_ = 0;
    has_key_item_ = false;
}

void Room::load_by_index(int room_idx, GuRenderer& renderer) {
    room_index_ = (room_idx >= 0 && room_idx < kRoomCount) ? room_idx : 0;
    load(cfg_path_for_index(room_index_), renderer);
}

void Room::load(const char* cfg_rel_path, GuRenderer& renderer) {
    release();
    name_[0] = '\0';
    model_path_[0] = '\0';
    lighting_ = {};
    for (auto& dd : doors_) dd = {};
    door_count_ = 0;
    for (auto& ob : orbs_) ob = {};
    orb_count_ = 0;
    for (auto& en : enemies_) en = {};
    enemy_count_ = 0;
    has_key_item_ = false;
    key_item_pos_ = {};

    SceUID fd = open_asset_ro(cfg_rel_path);
    if (fd >= 0) {
        static char buf[16384];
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
                        } else if (std::strcmp(key, "door") == 0 && door_count_ < kMaxDoors) {
                            // Formato estendido: door x y z raio tgt sx sy sz syaw seal_orbs req_key req_clear mission_end
                            DoorTrigger d{};
                            int tgt = 0, seal = 0, rkey = 0, rclr = 0, mend = 0;
                            float sx = 0.0f, sy = 0.0f, sz = 0.0f, syaw = 0.0f;
                            const int dn13 = std::sscanf(
                                line, "%*s %f %f %f %f %d %f %f %f %f %d %d %d %d",
                                &d.pos.x, &d.pos.y, &d.pos.z, &d.radius, &tgt,
                                &sx, &sy, &sz, &syaw, &seal, &rkey, &rclr, &mend);
                            if (dn13 >= 9) {
                                d.active = true;
                                d.target_room_idx = tgt;
                                d.target_spawn = {sx, sy, sz};
                                d.target_yaw = syaw;
                                d.has_target_spawn = true;
                                d.seal_orbs = (dn13 >= 10) ? seal : 0;
                                d.requires_key = (dn13 >= 11) && (rkey != 0);
                                d.requires_clear = (dn13 >= 12) && (rclr != 0);
                                d.mission_end = (dn13 >= 13) && (mend != 0);
                                doors_[door_count_++] = d;
                            } else {
                                const int dn = std::sscanf(
                                    line, "%*s %f %f %f %f %d %d %d",
                                    &d.pos.x, &d.pos.y, &d.pos.z, &d.radius, &tgt, &seal, &mend);
                                if (dn >= 5) {
                                    d.active = true;
                                    d.target_room_idx = tgt;
                                    d.seal_orbs = (dn >= 6) ? seal : 0;
                                    d.mission_end = (dn >= 7) && (mend != 0);
                                    doors_[door_count_++] = d;
                                }
                            }
                        } else if (std::strcmp(key, "orb") == 0 && orb_count_ < kMaxRoomOrbs) {
                            RoomOrbDef ob{};
                            if (std::sscanf(line, "%*s %f %f %f %d",
                                            &ob.pos.x, &ob.pos.y, &ob.pos.z, &ob.value) >= 3) {
                                if (ob.value <= 0) ob.value = 1;
                                orbs_[orb_count_++] = ob;
                            }
                        } else if (std::strcmp(key, "key_item") == 0) {
                            if (std::sscanf(line, "%*s %f %f %f",
                                            &key_item_pos_.x, &key_item_pos_.y, &key_item_pos_.z) == 3) {
                                has_key_item_ = true;
                            }
                        } else if (std::strcmp(key, "enemy") == 0 && enemy_count_ < kMaxRoomEnemies) {
                            RoomEnemyDef en{};
                            if (std::sscanf(line, "%*s %f %f %f",
                                            &en.pos.x, &en.pos.y, &en.pos.z) == 3) {
                                enemies_[enemy_count_++] = en;
                            }
                        } else if (std::strcmp(key, "fog") == 0) {
                            int r = 20, g = 24, b = 22;
                            std::sscanf(line, "%*s %d %d %d %f %f",
                                        &r, &g, &b, &lighting_.fog_near, &lighting_.fog_far);
                            lighting_.fog_color = rgba8(static_cast<uint8_t>(r),
                                                        static_cast<uint8_t>(g),
                                                        static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "ambient") == 0) {
                            int r = 72, g = 74, b = 80;
                            std::sscanf(line, "%*s %d %d %d", &r, &g, &b);
                            lighting_.ambient_color = rgba8(static_cast<uint8_t>(r),
                                                            static_cast<uint8_t>(g),
                                                            static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "light0") == 0) {
                            int r = 245, g = 205, b = 178;
                            std::sscanf(line, "%*s %f %f %f %d %d %d",
                                        &lighting_.light0_pos.x, &lighting_.light0_pos.y, &lighting_.light0_pos.z,
                                        &r, &g, &b);
                            lighting_.light0_diffuse = rgba8(static_cast<uint8_t>(r),
                                                             static_cast<uint8_t>(g),
                                                             static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "light1") == 0) {
                            int r = 102, g = 128, b = 134;
                            std::sscanf(line, "%*s %f %f %f %d %d %d",
                                        &lighting_.light1_dir.x, &lighting_.light1_dir.y, &lighting_.light1_dir.z,
                                        &r, &g, &b);
                            lighting_.light1_diffuse = rgba8(static_cast<uint8_t>(r),
                                                             static_cast<uint8_t>(g),
                                                             static_cast<uint8_t>(b));
                        } else if (std::strcmp(key, "cam") == 0 && parsed_cams < CameraDirector::kMaxZones) {
                            CameraZone z{};
                            z.name = "FSD_CAM";
                            z.up = {0.0f, 1.0f, 0.0f};
                            z.volume.min.y = -4.0f;
                            z.volume.max.y = 32.0f;
                            float tw = 0.28f;
                            const int ntok = std::sscanf(
                                line, "%*s %f %f %f %f %f %f %f %f %f %f %f %f %f %f",
                                &z.volume.min.x, &z.volume.min.z,
                                &z.volume.max.x, &z.volume.max.z,
                                &z.position.x, &z.position.y, &z.position.z,
                                &z.target.x, &z.target.y, &z.target.z,
                                &z.fov_deg, &tw, &z.volume.min.y, &z.volume.max.y);
                            if (ntok >= 11) {
                                z.track_weight = clampf(tw, 0.0f, 1.0f);
                                cameras_[parsed_cams++] = z;
                            }
                        }
                    }
                }
                line = nl ? (nl + 1) : nullptr;
            }
            camera_count_ = parsed_cams;
        }
    }

    if (model_path_[0] != '\0') {
        model_.load_from_file(model_path_, renderer);
        build_floor_mesh();
        build_wall_mesh();
    }
}

void Room::clamp_position(Vec3& pos, float radius) const {
    pos.x = clampf(pos.x, bounds_.min.x + radius, bounds_.max.x - radius);
    pos.z = clampf(pos.z, bounds_.min.z + radius, bounds_.max.z - radius);
    resolve_walls(pos, radius);
    pos.x = clampf(pos.x, bounds_.min.x + radius, bounds_.max.x - radius);
    pos.z = clampf(pos.z, bounds_.min.z + radius, bounds_.max.z - radius);
}

bool Room::has_wall_near(const Vec3& pos, float probe_radius) const {
    if (!walls_ || !grid_start_) return false;
    const int cx = static_cast<int>((pos.x - grid_min_x_) / kWallCell);
    const int cz = static_cast<int>((pos.z - grid_min_z_) / kWallCell);
    if (cx < 0 || cz < 0 || cx >= grid_w_ || cz >= grid_h_) return false;
    const float r2 = probe_radius * probe_radius;
    const float body_lo = pos.y + 0.35f;
    const float body_hi = pos.y + 1.65f;
    const int c = cz * grid_w_ + cx;
    for (int k = grid_start_[c]; k < grid_start_[c + 1]; ++k) {
        const WallSeg& w = walls_[grid_items_[k]];
        if (w.ymax < body_lo || w.ymin > body_hi) continue;
        const float sx = w.bx - w.ax, sz = w.bz - w.az;
        const float len2 = sx * sx + sz * sz;
        if (len2 < 1e-6f) continue;
        float t = ((pos.x - w.ax) * sx + (pos.z - w.az) * sz) / len2;
        t = clampf(t, 0.0f, 1.0f);
        const float dx = pos.x - (w.ax + sx * t);
        const float dz = pos.z - (w.az + sz * t);
        if (dx * dx + dz * dz <= r2) return true;
    }
    return false;
}

int Room::check_door_trigger(const Vec3& player_pos) const {
    for (int i = 0; i < door_count_; ++i) {
        const DoorTrigger& d = doors_[i];
        if (!d.active) continue;
        const float dx = player_pos.x - d.pos.x;
        const float dy = player_pos.y - d.pos.y;
        const float dz = player_pos.z - d.pos.z;
        if (dx * dx + dz * dz <= d.radius * d.radius && std::fabs(dy) < 2.8f) {
            return i;
        }
    }
    return -1;
}

void Room::render(GuRenderer& renderer, float elapsed_time, bool devil_trigger) const {
    renderer.set_lighting(lighting_, elapsed_time, devil_trigger);
    if (model_.is_loaded()) {
        renderer.draw_model(model_, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
    }
}

} // namespace dmc
