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
    size_t system_buffers_bytes = 0; // fbp0 + fbp1 (5650) + zbp (16-bit)
    size_t texture_bytes = 0;
    int vram_texture_count = 0;

    size_t used_bytes() const { return system_buffers_bytes + texture_bytes; }
    size_t free_bytes() const {
        return used_bytes() < kVramTotalBytes ? (kVramTotalBytes - used_bytes()) : 0;
    }
};

struct VramPoolMark {
    size_t offset = 0;
    int vram_texture_count = 0;
};

struct RoomLighting {
    // Atmosfera sombria gotica cinzento-esverdeada do Castelo de Mallet Island (DMC1)
    uint32_t fog_color = rgba8(20, 24, 22);
    float fog_near = 5.5f;
    float fog_far = 28.0f;

    uint32_t ambient_color = rgba8(72, 74, 80);

    // Luz 0: brilho quente destacando Dante e corredores
    Vec3 light0_pos{-2.4f, 3.2f, 7.2f};
    uint32_t light0_diffuse = rgba8(245, 205, 178);
    uint32_t light0_specular = rgba8(255, 224, 184);

    // Luz 1: luar noturno esverdeado-frio vindo do alto
    Vec3 light1_dir{-0.40f, 0.85f, 0.35f};
    uint32_t light1_diffuse = rgba8(102, 128, 134);

    // Luz 2: recorte carmesim gotico nas sombras
    Vec3 light2_dir{0.55f, 0.35f, -0.75f};
    uint32_t light2_diffuse = rgba8(122, 34, 44);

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

    // Renderiza modelo real (.dmcm v2/v3) com texturas swizzled e culling
    void draw_model(const Model& model,
                    const Vec3& pos,
                    const Vec3& rot_rad,
                    const Vec3& scale = {1.0f, 1.0f, 1.0f},
                    uint32_t ambient_override = 0xFFFFFFFF);

    // Renderiza modelo usando matriz 4x4 rigida pronta (acoplamento exato em ossos)
    void draw_model_matrix(const Model& model,
                           const ScePspFMatrix4& world_mtx,
                           uint32_t ambient_override = 0xFFFFFFFF);

    void draw_lines_3d(const LineVertex* verts, int vertex_count,
                       const Vec3& pos = {0.0f, 0.0f, 0.0f},
                       const Vec3& rot_rad = {0.0f, 0.0f, 0.0f});

    // Triangulos coloridos unlit (sombras, anel de Lock-On, rastro de espada, tracante de bala)
    void draw_color_tris(const LineVertex* verts, int vertex_count,
                         const Vec3& pos = {0.0f, 0.0f, 0.0f},
                         const Vec3& rot_rad = {0.0f, 0.0f, 0.0f},
                         const Vec3& scale = {1.0f, 1.0f, 1.0f},
                         bool additive_blend = false,
                         bool alpha_blend = false);

    // Primitivas 2D para HUD, Menu Titulo e transicoes
    void begin_2d();
    void draw_rect_2d(float x, float y, float w, float h, uint32_t color);
    void draw_raw_5650_fullscreen(const void* pixels_512x272);
    void draw_textured_rect_2d(const Texture& tex,
                               float x, float y, float w, float h,
                               float u0, float v0, float u1, float v1,
                               uint32_t color = 0xFFFFFFFF);
    void end_2d();

    void end_frame();

    // Gerenciamento seguro dos 2 MB de eDRAM/VRAM (5650 + depth buffer + texturas)
    void* alloc_vram_bytes(size_t bytes);
    void reset_vram_texture_pool();
    VramPoolMark mark_vram_texture_pool() const {
        return {vram_tex_offset_, vram_.vram_texture_count};
    }
    void restore_vram_texture_pool(const VramPoolMark& mark);
    const VramStats& vram_stats() const { return vram_; }

private:
    void draw_model_submeshes(const Model& model,
                              uint32_t ambient_override,
                              bool world_static);

    void* fbp0_ = nullptr;
    void* fbp1_ = nullptr;
    void* zbp_ = nullptr;
    uintptr_t vram_base_ = 0;
    size_t vram_pool_start_ = 0;
    size_t vram_tex_offset_ = 0;
    VramStats vram_{};

    uint32_t room_ambient_ = rgba8(64, 56, 74);

    Vec3 cam_eye_{};
    Vec3 cam_fwd_{0.0f, 0.0f, -1.0f};
    float cam_cos_half_fov_ = 0.5f;

    bool initialized_ = false;
};

} // namespace dmc
