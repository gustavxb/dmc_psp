#pragma once

#include <cstddef>
#include <cstdint>
#include <pspgu.h>
#include <pspgum.h>
#include "core/types.hpp"

namespace dmc {

class Model;
class Texture;

struct LineVertex {
    uint32_t color;
    float x, y, z;
};

struct VramStats {
    static constexpr size_t kVramTotalBytes = 2 * 1024 * 1024;
    size_t system_buffers_bytes = 0; // fbp0 + fbp1 (5650) + zbp (16-bit) + textura fallback interna
    size_t texture_bytes = 0;
    int vram_texture_count = 0;
    int ram_fallback_count = 0;
    size_t ram_fallback_bytes = 0;

    size_t used_bytes() const { return system_buffers_bytes + texture_bytes; }
    size_t free_bytes() const {
        return used_bytes() < kVramTotalBytes ? (kVramTotalBytes - used_bytes()) : 0;
    }
};

struct VramPoolMark {
    size_t offset = 0;
    int vram_texture_count = 0;
    int ram_fallback_count = 0;
    size_t ram_fallback_bytes = 0;
};

struct RoomLighting {
    // Atmosfera sombria gotica padrao do Castelo de Mallet Island (DMC1)
    uint32_t fog_color = rgba8(10, 8, 15);
    float fog_near = 7.5f;
    float fog_far = 34.0f;

    uint32_t ambient_color = rgba8(64, 56, 74);

    // Luz 0: lustre / tocha quente com tremulacao sutil
    Vec3 light0_pos{0.0f, 4.2f, 0.0f};
    uint32_t light0_diffuse = rgba8(255, 196, 138);
    uint32_t light0_specular = rgba8(255, 224, 184);

    // Luz 1: luar azulado frio vindo do alto
    Vec3 light1_dir{-0.45f, 0.80f, 0.35f};
    uint32_t light1_diffuse = rgba8(95, 118, 178);

    // Luz 2: recorte carmesim gotico nas sombras
    Vec3 light2_dir{0.55f, 0.35f, -0.75f};
    uint32_t light2_diffuse = rgba8(98, 36, 48);

    float torch_flicker = 0.08f;
};

class GuRenderer {
public:
    GuRenderer() = default;
    ~GuRenderer() { shutdown(); }

    GuRenderer(const GuRenderer&) = delete;
    GuRenderer& operator=(const GuRenderer&) = delete;

    static constexpr int kBufWidth = 512;
    static constexpr int kScrWidth = 480;
    static constexpr int kScrHeight = 272;
    static constexpr float kAspect = static_cast<float>(kScrWidth) / static_cast<float>(kScrHeight);

    void init();
    void shutdown();

    void begin_frame(uint32_t clear_color);
    void set_lighting(const RoomLighting& lighting,
                      float elapsed_time = 0.0f,
                      bool devil_trigger = false);
    void set_projection(float fov_deg, float near_plane, float far_plane);
    void set_view(const Vec3& eye, const Vec3& target, const Vec3& up);

    // Renderiza modelo real (.dmcm v2/v3) com texturas swizzled (ou fallback em VRAM) e culling
    void draw_model(const Model& model,
                    const Vec3& pos,
                    const Vec3& rot_rad,
                    const Vec3& scale = {1.0f, 1.0f, 1.0f},
                    uint32_t ambient_override = 0xFFFFFFFF);

    // Fallbacks automaticos quando algum asset ainda nao estiver em assets/
    void draw_fallback_room(const AABB& bounds, const Vec3& door_pos, bool has_door);
    void draw_fallback_entity(const Vec3& pos,
                              float yaw,
                              float height,
                              float radius,
                              uint32_t body_color,
                              uint32_t accent_color);

    void draw_lines_3d(const LineVertex* verts, int vertex_count,
                       const Vec3& pos = {0.0f, 0.0f, 0.0f},
                       const Vec3& rot_rad = {0.0f, 0.0f, 0.0f});

    // Triangulos coloridos unlit (sombras, anel de Lock-On, rastro de espada, tracante de bala)
    void draw_color_tris(const LineVertex* verts, int vertex_count,
                         const Vec3& pos = {0.0f, 0.0f, 0.0f},
                         const Vec3& rot_rad = {0.0f, 0.0f, 0.0f},
                         const Vec3& scale = {1.0f, 1.0f, 1.0f},
                         bool additive_blend = false);

    // Primitivas 2D para HUD, Menu Titulo e transicoes
    void begin_2d();
    void draw_rect_2d(float x, float y, float w, float h, uint32_t color);
    void draw_diamond_2d(float cx, float cy, float rx, float ry, uint32_t color);
    void draw_textured_rect_2d(const Texture& tex,
                               float x, float y, float w, float h,
                               float u0, float v0, float u1, float v1,
                               uint32_t color = 0xFFFFFFFF);
    void end_2d();

    void end_frame();

    // Gerenciamento seguro dos 2 MB de eDRAM/VRAM (5650 + depth buffer + texturas)
    void* alloc_vram_bytes(size_t bytes);
    void note_ram_texture_fallback(size_t bytes);
    void reset_vram_texture_pool();
    VramPoolMark mark_vram_texture_pool() const {
        return {vram_tex_offset_, vram_.vram_texture_count, vram_.ram_fallback_count, vram_.ram_fallback_bytes};
    }
    void restore_vram_texture_pool(const VramPoolMark& mark);
    const VramStats& vram_stats() const { return vram_; }

private:
    void init_fallback_vram_texture();
    void bind_fallback_texture();

    void* fbp0_ = nullptr;
    void* fbp1_ = nullptr;
    void* zbp_ = nullptr;
    uintptr_t vram_base_ = 0;
    size_t vram_pool_start_ = 0;
    size_t vram_tex_offset_ = 0;
    VramStats vram_{};

    void* fallback_tex_vram_ = nullptr;
    void* fallback_clut_ = nullptr;

    uint32_t room_ambient_ = rgba8(64, 56, 74);

    Vec3 cam_eye_{};
    Vec3 cam_fwd_{0.0f, 0.0f, -1.0f};
    float cam_cos_half_fov_ = 0.5f;

    bool initialized_ = false;
};

} // namespace dmc
