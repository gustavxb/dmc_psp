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
    static constexpr size_t kVramTotalBytes = 2 * 1024 * 1024; // 2 MB eDRAM do PSP
    size_t system_buffers_bytes = 0; // FBP0 (5650) + FBP1 (5650) + ZBP (16-bit) = 816 KB
    size_t texture_bytes = 0;

    size_t used_bytes() const { return system_buffers_bytes + texture_bytes; }
    size_t free_bytes() const {
        return used_bytes() < kVramTotalBytes ? (kVramTotalBytes - used_bytes()) : 0;
    }
};

struct RoomLighting {
    uint32_t fog_color = rgba8(14, 12, 18);
    float fog_near = 8.0f;
    float fog_far = 34.0f;

    uint32_t ambient_color = rgba8(78, 72, 86);

    Vec3 light0_pos{0.0f, 5.0f, 0.0f};
    uint32_t light0_diffuse = rgba8(255, 215, 170);
    uint32_t light0_specular = rgba8(255, 232, 200);

    Vec3 light1_dir{-0.45f, 0.80f, 0.35f};
    uint32_t light1_diffuse = rgba8(120, 135, 185);
};

class GuRenderer {
public:
    static constexpr int kBufWidth = 512;
    static constexpr int kScrWidth = 480;
    static constexpr int kScrHeight = 272;
    static constexpr float kAspect = static_cast<float>(kScrWidth) / static_cast<float>(kScrHeight);

    void init();
    void shutdown();

    void begin_frame(uint32_t clear_color);
    void set_lighting(const RoomLighting& lighting);
    void set_projection(float fov_deg, float near_plane, float far_plane);
    void set_view(const Vec3& eye, const Vec3& target, const Vec3& up);

    // Renderiza um modelo real (.dmcm v2) com todas as suas submeshes e texturas (.dmct)
    void draw_model(const Model& model,
                    const Vec3& pos,
                    const Vec3& rot_rad,
                    const Vec3& scale = {1.0f, 1.0f, 1.0f});

    // Linhas 3D leves (grade de referencia e marcador de posicao enquanto .dmcm nao for carregado)
    void draw_lines_3d(const LineVertex* verts, int vertex_count,
                       const Vec3& pos = {0.0f, 0.0f, 0.0f},
                       const Vec3& rot_rad = {0.0f, 0.0f, 0.0f});

    // Primitivas 2D para HUD, Menu Titulo e diagnostico de assets
    void begin_2d();
    void draw_rect_2d(float x, float y, float w, float h, uint32_t color);
    void draw_textured_rect_2d(const Texture& tex,
                               float x, float y, float w, float h,
                               float u0, float v0, float u1, float v1,
                               uint32_t color = 0xFFFFFFFF);
    void end_2d();

    void end_frame();

    // Pool linear de texturas na VRAM (os ~1.20 MB restantes apos framebuffers + Z-buffer)
    void* alloc_vram_bytes(size_t bytes);
    void reset_vram_texture_pool();
    const VramStats& vram_stats() const { return vram_; }

private:
    void* fbp0_ = nullptr;
    void* fbp1_ = nullptr;
    void* zbp_ = nullptr;
    uintptr_t vram_base_ = 0;
    size_t vram_tex_offset_ = 0;
    VramStats vram_{};
    bool initialized_ = false;
};

} // namespace dmc
