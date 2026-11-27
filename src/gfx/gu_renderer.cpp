#include "gfx/gu_renderer.hpp"

#include <pspdisplay.h>
#include <pspge.h>
#include "gfx/model.hpp"
#include "gfx/texture.hpp"

namespace dmc {

namespace {

alignas(16) unsigned int g_display_list[262144];

struct Vertex2D {
    uint32_t color;
    int16_t x, y, z;
};

struct TexVertex2D {
    int16_t u, v;
    uint32_t color;
    int16_t x, y, z;
};

size_t align_up_16(size_t n) {
    return (n + 15u) & ~static_cast<size_t>(15u);
}

} // namespace

void GuRenderer::init() {
    if (initialized_) return;

    // 2x framebuffers 512x272 em RGB565 (272 KB cada) + depth 16-bit (272 KB) = 816 KB
    const size_t single_buf = static_cast<size_t>(kBufWidth) * static_cast<size_t>(kScrHeight) * 2u;
    fbp0_ = reinterpret_cast<void*>(0);
    fbp1_ = reinterpret_cast<void*>(single_buf);
    zbp_  = reinterpret_cast<void*>(single_buf * 2u);

    vram_.system_buffers_bytes = single_buf * 3u; // 835.584 bytes (~816 KB)
    vram_.texture_bytes = 0;
    vram_base_ = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr());
    vram_tex_offset_ = align_up_16(vram_.system_buffers_bytes);

    sceGuInit();
    sceGuStart(GU_DIRECT, g_display_list);

    sceGuDrawBuffer(GU_PSM_5650, fbp0_, kBufWidth);
    sceGuDispBuffer(kScrWidth, kScrHeight, fbp1_, kBufWidth);
    sceGuDepthBuffer(zbp_, kBufWidth);

    sceGuOffset(2048 - (kScrWidth / 2), 2048 - (kScrHeight / 2));
    sceGuViewport(2048, 2048, kScrWidth, kScrHeight);
    sceGuDepthRange(65535, 0);

    sceGuScissor(0, 0, kScrWidth, kScrHeight);
    sceGuEnable(GU_SCISSOR_TEST);

    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);

    sceGuFrontFace(GU_CW);
    sceGuShadeModel(GU_SMOOTH);
    sceGuEnable(GU_CULL_FACE);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuDisable(GU_TEXTURE_2D);

    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuAlphaFunc(GU_GREATER, 16, 0xFF);

    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);

    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    initialized_ = true;
}

void GuRenderer::shutdown() {
    if (!initialized_) return;
    sceGuTerm();
    initialized_ = false;
}

void GuRenderer::begin_frame(uint32_t clear_color) {
    sceGuStart(GU_DIRECT, g_display_list);
    sceGuClearColor(clear_color);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_FALSE);
    sceGuEnable(GU_CULL_FACE);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_TEXTURE_2D);
}

void GuRenderer::set_lighting(const RoomLighting& l) {
    sceGuEnable(GU_FOG);
    sceGuFog(l.fog_near, l.fog_far, l.fog_color);

    sceGuEnable(GU_LIGHTING);
    sceGuEnable(GU_LIGHT0);
    sceGuEnable(GU_LIGHT1);
    sceGuDisable(GU_LIGHT2);
    sceGuDisable(GU_LIGHT3);

    sceGuLightMode(GU_SINGLE_COLOR);
    sceGuAmbient(l.ambient_color);
    sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);

    ScePspFVector3 p0{l.light0_pos.x, l.light0_pos.y, l.light0_pos.z};
    sceGuLight(0, GU_POINTLIGHT, GU_DIFFUSE_AND_SPECULAR, &p0);
    sceGuLightColor(0, GU_DIFFUSE, l.light0_diffuse);
    sceGuLightColor(0, GU_SPECULAR, l.light0_specular);
    sceGuLightAtt(0, 0.40f, 0.05f, 0.010f);

    ScePspFVector3 d1{l.light1_dir.x, l.light1_dir.y, l.light1_dir.z};
    sceGuLight(1, GU_DIRECTIONAL, GU_DIFFUSE, &d1);
    sceGuLightColor(1, GU_DIFFUSE, l.light1_diffuse);
    sceGuSpecular(8.0f);
}

void GuRenderer::set_projection(float fov_deg, float near_plane, float far_plane) {
    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(fov_deg, kAspect, near_plane, far_plane);
}

void GuRenderer::set_view(const Vec3& eye, const Vec3& target, const Vec3& up) {
    ScePspFVector3 v_eye{eye.x, eye.y, eye.z};
    ScePspFVector3 v_target{target.x, target.y, target.z};
    ScePspFVector3 v_up{up.x, up.y, up.z};

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumLookAt(&v_eye, &v_target, &v_up);
}

void GuRenderer::draw_model(const Model& model,
                            const Vec3& pos,
                            const Vec3& rot_rad,
                            const Vec3& scale) {
    if (!model.is_loaded()) return;

    sceGuEnable(GU_LIGHTING);
    sceGuDisable(GU_BLEND);
    sceGuDepthMask(GU_FALSE);

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    ScePspFVector3 t{pos.x, pos.y, pos.z};
    ScePspFVector3 r{rot_rad.x, rot_rad.y, rot_rad.z};
    ScePspFVector3 s{scale.x, scale.y, scale.z};
    sceGumTranslate(&t);
    sceGumRotateXYZ(&r);
    sceGumScale(&s);

    const TexturedVertex* base_verts = model.vertices();
    for (int i = 0; i < model.submesh_count(); ++i) {
        const ModelSubmesh& sm = model.submesh(i);
        if (sm.vertex_count == 0) continue;

        const Texture* tex = model.texture_for_submesh(i);
        if (tex && tex->is_valid()) {
            bind_texture(*tex);
        } else {
            sceGuDisable(GU_TEXTURE_2D);
        }

        if (sm.flags & kSubmeshUnlit) {
            sceGuDisable(GU_LIGHTING);
        } else {
            sceGuEnable(GU_LIGHTING);
        }

        if (sm.flags & kSubmeshAlphaCutout) {
            sceGuEnable(GU_ALPHA_TEST);
        } else {
            sceGuDisable(GU_ALPHA_TEST);
        }

        if (sm.flags & kSubmeshDoubleSided) {
            sceGuDisable(GU_CULL_FACE);
        } else {
            sceGuEnable(GU_CULL_FACE);
        }

        sceGumDrawArray(
            GU_TRIANGLES,
            GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
            static_cast<int>(sm.vertex_count),
            nullptr,
            base_verts + sm.vertex_offset
        );
    }

    sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_CULL_FACE);
    sceGuDisable(GU_TEXTURE_2D);
}

void GuRenderer::draw_lines_3d(const LineVertex* verts, int vertex_count,
                               const Vec3& pos, const Vec3& rot_rad) {
    if (!verts || vertex_count <= 0) return;

    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_BLEND);

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    ScePspFVector3 t{pos.x, pos.y, pos.z};
    ScePspFVector3 r{rot_rad.x, rot_rad.y, rot_rad.z};
    sceGumTranslate(&t);
    sceGumRotateXYZ(&r);

    sceGumDrawArray(
        GU_LINES,
        GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
        vertex_count,
        nullptr,
        verts
    );
}

void GuRenderer::begin_2d() {
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

void GuRenderer::draw_rect_2d(float x, float y, float w, float h, uint32_t color) {
    if (w <= 0.0f || h <= 0.0f) return;

    auto* verts = static_cast<Vertex2D*>(sceGuGetMemory(2 * sizeof(Vertex2D)));
    verts[0].color = color;
    verts[0].x = static_cast<int16_t>(x);
    verts[0].y = static_cast<int16_t>(y);
    verts[0].z = 0;

    verts[1].color = color;
    verts[1].x = static_cast<int16_t>(x + w);
    verts[1].y = static_cast<int16_t>(y + h);
    verts[1].z = 0;

    sceGuDisable(GU_TEXTURE_2D);
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, nullptr, verts);
}

void GuRenderer::draw_textured_rect_2d(const Texture& tex,
                                       float x, float y, float w, float h,
                                       float u0, float v0, float u1, float v1,
                                       uint32_t color) {
    if (!tex.is_valid() || w <= 0.0f || h <= 0.0f) return;

    bind_texture(tex);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);

    // Divide em fatias verticais de 64px (otimizacao classica de cache de textura no GE do PSP!)
    const float slice_w = 64.0f;
    float cur_x = 0.0f;
    while (cur_x < w) {
        const float next_x = (cur_x + slice_w < w) ? (cur_x + slice_w) : w;
        const float t0 = cur_x / w;
        const float t1 = next_x / w;

        auto* verts = static_cast<TexVertex2D*>(sceGuGetMemory(2 * sizeof(TexVertex2D)));
        verts[0].u = static_cast<int16_t>(lerpf(u0, u1, t0));
        verts[0].v = static_cast<int16_t>(v0);
        verts[0].color = color;
        verts[0].x = static_cast<int16_t>(x + cur_x);
        verts[0].y = static_cast<int16_t>(y);
        verts[0].z = 0;

        verts[1].u = static_cast<int16_t>(lerpf(u0, u1, t1));
        verts[1].v = static_cast<int16_t>(v1);
        verts[1].color = color;
        verts[1].x = static_cast<int16_t>(x + next_x);
        verts[1].y = static_cast<int16_t>(y + h);
        verts[1].z = 0;

        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D,
                       2, nullptr, verts);
        cur_x = next_x;
    }

    sceGuDisable(GU_TEXTURE_2D);
}

void GuRenderer::end_2d() {
    sceGuDisable(GU_BLEND);
    sceGuEnable(GU_CULL_FACE);
    sceGuEnable(GU_DEPTH_TEST);
}

void GuRenderer::end_frame() {
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);

    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

void* GuRenderer::alloc_vram_bytes(size_t bytes) {
    const size_t aligned = align_up_16(bytes);
    if (vram_tex_offset_ + aligned > VramStats::kVramTotalBytes) {
        return nullptr;
    }
    void* ptr = reinterpret_cast<void*>(vram_base_ + vram_tex_offset_);
    vram_tex_offset_ += aligned;
    vram_.texture_bytes += aligned;
    return ptr;
}

void GuRenderer::reset_vram_texture_pool() {
    vram_tex_offset_ = align_up_16(vram_.system_buffers_bytes);
    vram_.texture_bytes = 0;
}

} // namespace dmc
