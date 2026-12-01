#include "render/gu_renderer.hpp"

#include <cmath>
#include <cstdlib>
#include <malloc.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspkernel.h>
#include "assets/model.hpp"
#include "assets/texture.hpp"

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

uint32_t scale_rgb_color(uint32_t col, float s) {
    const float r = clampf(static_cast<float>(col & 0xFFu) * s, 0.0f, 255.0f);
    const float g = clampf(static_cast<float>((col >> 8) & 0xFFu) * s, 0.0f, 255.0f);
    const float b = clampf(static_cast<float>((col >> 16) & 0xFFu) * s, 0.0f, 255.0f);
    const uint8_t a = static_cast<uint8_t>((col >> 24) & 0xFFu);
    return rgba8(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), a);
}

} // namespace

void GuRenderer::init() {
    if (initialized_) return;

    // Orcamento fixo dos 2 MB de eDRAM:
    // fbp0 (512x272x2 = 272 KB) + fbp1 (272 KB) + zbp 16-bit (272 KB) = 816 KB
    const size_t single_buf = static_cast<size_t>(kBufWidth) * static_cast<size_t>(kScrHeight) * 2u;
    fbp0_ = reinterpret_cast<void*>(0);
    fbp1_ = reinterpret_cast<void*>(single_buf);
    zbp_  = reinterpret_cast<void*>(single_buf * 2u);

    vram_.system_buffers_bytes = align_up_16(single_buf * 3u);
    vram_.texture_bytes = 0;
    vram_.vram_texture_count = 0;
    vram_base_ = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr());
    vram_tex_offset_ = vram_.system_buffers_bytes;
    vram_pool_start_ = vram_tex_offset_;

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
    sceGuAlphaFunc(GU_GREATER, 32, 0xFF);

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
    sceGuFrontFace(GU_CW);
    sceGuEnable(GU_CULL_FACE);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuDisable(GU_BLEND);
    sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_TEXTURE_2D);
}

void GuRenderer::set_lighting(const RoomLighting& l,
                              float elapsed_time,
                              bool devil_trigger) {
    const uint32_t fog_col = devil_trigger ? rgba8(24, 10, 32) : l.fog_color;
    sceGuEnable(GU_FOG);
    sceGuFog(l.fog_near, l.fog_far, fog_col);

    sceGuEnable(GU_LIGHTING);
    sceGuEnable(GU_LIGHT0);
    sceGuEnable(GU_LIGHT1);
    sceGuEnable(GU_LIGHT2);
    sceGuDisable(GU_LIGHT3);

    sceGuLightMode(GU_SEPARATE_SPECULAR_COLOR);
    room_ambient_ = l.ambient_color;
    sceGuAmbient(room_ambient_);
    sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);

    const float wave = 0.60f * std::sin(elapsed_time * 7.3f) +
                       0.40f * std::sin(elapsed_time * 13.1f);
    const float flicker = 1.0f + l.torch_flicker * wave;

    ScePspFVector3 p0{l.light0_pos.x, l.light0_pos.y + wave * 0.08f, l.light0_pos.z};
    sceGuLight(0, GU_POINTLIGHT, GU_DIFFUSE_AND_SPECULAR, &p0);
    sceGuLightColor(0, GU_DIFFUSE, scale_rgb_color(l.light0_diffuse, flicker));
    sceGuLightColor(0, GU_SPECULAR, l.light0_specular);
    sceGuLightAtt(0, 0.35f, 0.055f, 0.012f);

    ScePspFVector3 d1{l.light1_dir.x, l.light1_dir.y, l.light1_dir.z};
    sceGuLight(1, GU_DIRECTIONAL, GU_DIFFUSE, &d1);
    sceGuLightColor(1, GU_DIFFUSE, l.light1_diffuse);

    ScePspFVector3 d2{l.light2_dir.x, l.light2_dir.y, l.light2_dir.z};
    sceGuLight(2, GU_DIRECTIONAL, GU_DIFFUSE, &d2);
    sceGuLightColor(2, GU_DIFFUSE, devil_trigger ? rgba8(140, 56, 195) : l.light2_diffuse);

    sceGuSpecular(10.0f);
}

void GuRenderer::set_projection(float fov_deg, float near_plane, float far_plane) {
    const float half_rad = (fov_deg * 0.65f) * (kPi / 180.0f);
    cam_cos_half_fov_ = std::cos(half_rad);

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(fov_deg, kAspect, near_plane, far_plane);
}

void GuRenderer::set_view(const Vec3& eye, const Vec3& target, const Vec3& up) {
    cam_eye_ = eye;
    cam_fwd_ = normalize_or_zero(target - eye);
    if (cam_fwd_.length_sq() < 1e-4f) {
        cam_fwd_ = {0.0f, 0.0f, -1.0f};
    }

    ScePspFVector3 v_eye{eye.x, eye.y, eye.z};
    ScePspFVector3 v_target{target.x, target.y, target.z};
    ScePspFVector3 v_up{up.x, up.y, up.z};

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumLookAt(&v_eye, &v_target, &v_up);
}

void GuRenderer::draw_model_submeshes(const Model& model,
                                      uint32_t ambient_override,
                                      bool world_static) {
    sceGuDisable(GU_BLEND);
    sceGuDepthMask(GU_FALSE);
    sceGuFrontFace(GU_CW);
    sceGuEnable(GU_CLIP_PLANES);

    if (ambient_override != 0xFFFFFFFF) {
        sceGuAmbient(ambient_override);
    }

    const bool compact16 = model.is_compact16();
    if (compact16) {
        ScePspFVector3 qc{model.quant_center().x, model.quant_center().y, model.quant_center().z};
        const float qs = model.quant_scale();
        ScePspFVector3 qsv{qs, qs, qs};
        sceGumTranslate(&qc);
        sceGumScale(&qsv);
    }

    const TexturedVertex* base_f36 = model.vertices();
    const CompactVertex16* base_c16 = model.compact_vertices();
    for (int i = 0; i < model.submesh_count(); ++i) {
        const ModelSubmesh& sm = model.submesh(i);
        if (sm.vertex_count == 0) continue;

        if (world_static && sm.sphere.radius > 0.0f) {
            const Vec3 to_c = sm.sphere.center - cam_eye_;
            const float forward_dist = to_c.x * cam_fwd_.x + to_c.y * cam_fwd_.y + to_c.z * cam_fwd_.z;
            if (forward_dist < -sm.sphere.radius) {
                continue;
            }
        }

        const Texture* tex = model.texture_for_submesh(i);
        if (tex && tex->is_valid()) {
            bind_texture(*tex);
            if (compact16) {
                sceGuTexScale(model.uv_scale().x, model.uv_scale().y);
                sceGuTexOffset(model.uv_offset().x, model.uv_offset().y);
            }
        } else {
            sceGuDisable(GU_TEXTURE_2D);
        }

        if ((sm.flags & kSubmeshUnlit) && ambient_override == 0xFFFFFFFF) {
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

        if (compact16) {
            sceGumDrawArray(
                GU_TRIANGLES,
                GU_TEXTURE_16BIT | GU_COLOR_4444 | GU_NORMAL_8BIT | GU_VERTEX_16BIT | GU_TRANSFORM_3D,
                static_cast<int>(sm.vertex_count),
                nullptr,
                base_c16 + sm.vertex_offset
            );
        } else {
            sceGumDrawArray(
                GU_TRIANGLES,
                GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                static_cast<int>(sm.vertex_count),
                nullptr,
                base_f36 + sm.vertex_offset
            );
        }
    }

    if (compact16) {
        sceGuTexScale(1.0f, 1.0f);
        sceGuTexOffset(0.0f, 0.0f);
    }
    if (ambient_override != 0xFFFFFFFF) {
        sceGuAmbient(room_ambient_);
    }
    sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_CULL_FACE);
    sceGuDisable(GU_TEXTURE_2D);
}

void GuRenderer::draw_model(const Model& model,
                            const Vec3& pos,
                            const Vec3& rot_rad,
                            const Vec3& scale,
                            uint32_t ambient_override) {
    if (!model.is_loaded()) return;

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    ScePspFVector3 t{pos.x, pos.y, pos.z};
    ScePspFVector3 r{rot_rad.x, rot_rad.y, rot_rad.z};
    ScePspFVector3 s{scale.x, scale.y, scale.z};
    sceGumTranslate(&t);
    sceGumRotateXYZ(&r);
    sceGumScale(&s);

    const bool world_static =
        (pos.x == 0.0f && pos.y == 0.0f && pos.z == 0.0f &&
         rot_rad.x == 0.0f && rot_rad.y == 0.0f && rot_rad.z == 0.0f &&
         scale.x == 1.0f && scale.y == 1.0f && scale.z == 1.0f);
    draw_model_submeshes(model, ambient_override, world_static);
}

void GuRenderer::draw_model_matrix(const Model& model,
                                   const ScePspFMatrix4& world_mtx,
                                   uint32_t ambient_override) {
    if (!model.is_loaded()) return;

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadMatrix(&world_mtx);
    draw_model_submeshes(model, ambient_override, false);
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

void GuRenderer::draw_color_tris(const LineVertex* verts, int vertex_count,
                                 const Vec3& pos, const Vec3& rot_rad,
                                 const Vec3& scale, bool additive_blend, bool alpha_blend) {
    if (!verts || vertex_count <= 0) return;

    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_TEXTURE_2D);
    if (additive_blend) {
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_FIX, 0, 0x00FFFFFF);
        sceGuDepthMask(GU_TRUE);
        sceGuDisable(GU_CULL_FACE);
    } else if (alpha_blend) {
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuDepthMask(GU_TRUE);
        sceGuDisable(GU_CULL_FACE);
    } else {
        sceGuDisable(GU_BLEND);
        sceGuDepthMask(GU_FALSE);
        sceGuEnable(GU_CULL_FACE);
    }

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    ScePspFVector3 t{pos.x, pos.y, pos.z};
    ScePspFVector3 r{rot_rad.x, rot_rad.y, rot_rad.z};
    ScePspFVector3 s{scale.x, scale.y, scale.z};
    sceGumTranslate(&t);
    sceGumRotateXYZ(&r);
    sceGumScale(&s);

    sceGumDrawArray(
        GU_TRIANGLES,
        GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
        vertex_count,
        nullptr,
        verts
    );

    if (additive_blend || alpha_blend) {
        sceGuEnable(GU_CULL_FACE);
        sceGuDepthMask(GU_FALSE);
        sceGuDisable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    }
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

void GuRenderer::draw_raw_5650_fullscreen(const void* pixels_512x272) {
    if (!pixels_512x272) return;

    sceGuDisable(GU_BLEND);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_5650, 0, 0, GU_FALSE);
    sceGuTexImage(0, 512, 512, 512, pixels_512x272);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);

    const float slice_w = 64.0f;
    float cur_x = 0.0f;
    while (cur_x < static_cast<float>(kScrWidth)) {
        const float next_x = (cur_x + slice_w < static_cast<float>(kScrWidth))
            ? (cur_x + slice_w)
            : static_cast<float>(kScrWidth);

        auto* verts = static_cast<TexVertex2D*>(sceGuGetMemory(2 * sizeof(TexVertex2D)));
        verts[0].u = static_cast<int16_t>(cur_x);
        verts[0].v = 0;
        verts[0].color = 0xFFFFFFFF;
        verts[0].x = static_cast<int16_t>(cur_x);
        verts[0].y = 0;
        verts[0].z = 0;

        verts[1].u = static_cast<int16_t>(next_x);
        verts[1].v = static_cast<int16_t>(kScrHeight);
        verts[1].color = 0xFFFFFFFF;
        verts[1].x = static_cast<int16_t>(next_x);
        verts[1].y = static_cast<int16_t>(kScrHeight);
        verts[1].z = 0;

        sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D,
                       2, nullptr, verts);
        cur_x = next_x;
    }

    sceGuDisable(GU_TEXTURE_2D);
    sceGuEnable(GU_BLEND);
}

void GuRenderer::draw_textured_rect_2d(const Texture& tex,
                                       float x, float y, float w, float h,
                                       float u0, float v0, float u1, float v1,
                                       uint32_t color) {
    if (!tex.is_valid() || w <= 0.0f || h <= 0.0f) return;

    bind_texture(tex);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);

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
    if (bytes == 0 || bytes > VramStats::kVramTotalBytes) {
        return nullptr;
    }
    const size_t aligned = align_up_16(bytes);
    if (vram_tex_offset_ + aligned > VramStats::kVramTotalBytes) {
        return nullptr;
    }
    void* ptr = reinterpret_cast<void*>(vram_base_ + vram_tex_offset_);
    vram_tex_offset_ += aligned;
    vram_.texture_bytes += aligned;
    ++vram_.vram_texture_count;
    return ptr;
}

void GuRenderer::reset_vram_texture_pool() {
    vram_tex_offset_ = vram_pool_start_;
    vram_.texture_bytes = 0;
    vram_.vram_texture_count = 0;
}

void GuRenderer::restore_vram_texture_pool(const VramPoolMark& mark) {
    size_t off = mark.offset;
    if (off < vram_pool_start_) {
        off = vram_pool_start_;
    }
    if (off > VramStats::kVramTotalBytes) {
        off = VramStats::kVramTotalBytes;
    }
    vram_tex_offset_ = off;
    vram_.texture_bytes = off - vram_pool_start_;
    vram_.vram_texture_count = (mark.vram_texture_count >= 0) ? mark.vram_texture_count : 0;
}

} // namespace dmc
