#include "assets/model.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <pspkernel.h>
#include "render/gu_renderer.hpp"

namespace dmc {

namespace {

SceUID open_asset_ro(const char* rel_path) {
    char full[256];
    std::snprintf(full, sizeof(full), "host0:/%s", rel_path);
    SceUID fd = sceIoOpen(full, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    return sceIoOpen(rel_path, PSP_O_RDONLY, 0);
}

void extract_dir(const char* path, char* out_dir, size_t out_size) {
    const char* slash = std::strrchr(path, '/');
    if (!slash) {
        out_dir[0] = '\0';
        return;
    }
    size_t len = static_cast<size_t>(slash - path);
    if (len >= out_size) len = out_size - 1;
    std::memcpy(out_dir, path, len);
    out_dir[len] = '\0';
}

size_t align_up_16(size_t n) {
    return (n + 15u) & ~static_cast<size_t>(15u);
}

Vec3 dequantize_compact_pos(const CompactVertex16& v, const Vec3& center, float scale) {
    constexpr float kInv32768 = 1.0f / 32768.0f;
    return {
        center.x + static_cast<float>(v.x) * kInv32768 * scale,
        center.y + static_cast<float>(v.y) * kInv32768 * scale,
        center.z + static_cast<float>(v.z) * kInv32768 * scale
    };
}

BoundingSphere compute_submesh_sphere_f36(const TexturedVertex* verts, uint32_t offset, uint32_t count) {
    if (!verts || count == 0) return {};
    Vec3 mn{1e9f, 1e9f, 1e9f};
    Vec3 mx{-1e9f, -1e9f, -1e9f};
    for (uint32_t i = 0; i < count; ++i) {
        const TexturedVertex& v = verts[offset + i];
        if (v.x < mn.x) mn.x = v.x;
        if (v.y < mn.y) mn.y = v.y;
        if (v.z < mn.z) mn.z = v.z;
        if (v.x > mx.x) mx.x = v.x;
        if (v.y > mx.y) mx.y = v.y;
        if (v.z > mx.z) mx.z = v.z;
    }
    const Vec3 center{(mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f};
    float max_dsq = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const TexturedVertex& v = verts[offset + i];
        const float dx = v.x - center.x;
        const float dy = v.y - center.y;
        const float dz = v.z - center.z;
        const float dsq = dx * dx + dy * dy + dz * dz;
        if (dsq > max_dsq) max_dsq = dsq;
    }
    return {center, std::sqrt(max_dsq)};
}

BoundingSphere compute_submesh_sphere_c16(const CompactVertex16* verts,
                                          uint32_t offset,
                                          uint32_t count,
                                          const Vec3& qcenter,
                                          float qscale) {
    if (!verts || count == 0) return {};
    Vec3 mn{1e9f, 1e9f, 1e9f};
    Vec3 mx{-1e9f, -1e9f, -1e9f};
    for (uint32_t i = 0; i < count; ++i) {
        const Vec3 p = dequantize_compact_pos(verts[offset + i], qcenter, qscale);
        if (p.x < mn.x) mn.x = p.x;
        if (p.y < mn.y) mn.y = p.y;
        if (p.z < mn.z) mn.z = p.z;
        if (p.x > mx.x) mx.x = p.x;
        if (p.y > mx.y) mx.y = p.y;
        if (p.z > mx.z) mx.z = p.z;
    }
    const Vec3 center{(mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f, (mn.z + mx.z) * 0.5f};
    float max_dsq = 0.0f;
    for (uint32_t i = 0; i < count; ++i) {
        const Vec3 p = dequantize_compact_pos(verts[offset + i], qcenter, qscale);
        const float dx = p.x - center.x;
        const float dy = p.y - center.y;
        const float dz = p.z - center.z;
        const float dsq = dx * dx + dy * dy + dz * dz;
        if (dsq > max_dsq) max_dsq = dsq;
    }
    return {center, std::sqrt(max_dsq)};
}

} // namespace

void Model::release() {
    if (vertices_) {
        std::free(vertices_);
        vertices_ = nullptr;
    }
    if (compact_vertices_) {
        std::free(compact_vertices_);
        compact_vertices_ = nullptr;
    }
    for (int i = 0; i < texture_count_; ++i) {
        textures_[i].release();
        texture_names_[i][0] = '\0';
    }
    vertex_format_ = ModelVertexFormat::Float36;
    total_vertices_ = 0;
    submesh_count_ = 0;
    texture_count_ = 0;
    bounds_ = {};
    quant_center_ = {};
    quant_scale_ = 1.0f;
    uv_offset_ = {0.0f, 0.0f};
    uv_scale_ = {1.0f, 1.0f};
}

bool Model::load_from_file(const char* rel_path, GuRenderer& renderer) {
    release();

    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    struct MagicPrefix {
        char magic[4];
        uint16_t version;
    } prefix{};

    if (sceIoRead(fd, &prefix, sizeof(prefix)) != static_cast<int>(sizeof(prefix)) ||
        std::memcmp(prefix.magic, "DMCM", 4) != 0) {
        sceIoClose(fd);
        return false;
    }
    sceIoLseek(fd, 0, PSP_SEEK_SET);

    char raw_tex_names[kMaxSubmeshes][32]{};

    if (prefix.version == 2) {
        ModelHeaderV2 hdr{};
        if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr)) ||
            hdr.submesh_count == 0 || hdr.submesh_count > kMaxSubmeshes ||
            hdr.total_vertices == 0) {
            sceIoClose(fd);
            return false;
        }

        SubmeshDiskDesc disk_submeshes[kMaxSubmeshes]{};
        const size_t sm_bytes = sizeof(SubmeshDiskDesc) * hdr.submesh_count;
        if (sceIoRead(fd, disk_submeshes, sm_bytes) != static_cast<int>(sm_bytes)) {
            sceIoClose(fd);
            return false;
        }

        const size_t v_bytes = sizeof(TexturedVertex) * hdr.total_vertices;
        const size_t alloc_bytes = align_up_16(v_bytes);
        auto* vbuf = static_cast<TexturedVertex*>(memalign(16, alloc_bytes));
        if (!vbuf) {
            sceIoClose(fd);
            return false;
        }
        if (sceIoRead(fd, vbuf, v_bytes) != static_cast<int>(v_bytes)) {
            std::free(vbuf);
            sceIoClose(fd);
            return false;
        }
        sceIoClose(fd);
        sceKernelDcacheWritebackRange(vbuf, static_cast<unsigned int>(alloc_bytes));

        vertices_ = vbuf;
        vertex_format_ = ModelVertexFormat::Float36;
        total_vertices_ = hdr.total_vertices;
        bounds_ = {hdr.bounds_min, hdr.bounds_max};
        submesh_count_ = hdr.submesh_count;

        for (int i = 0; i < submesh_count_; ++i) {
            uint32_t off = disk_submeshes[i].vertex_offset;
            uint32_t cnt = disk_submeshes[i].vertex_count;
            if (off > total_vertices_ || cnt > total_vertices_ - off) {
                off = 0;
                cnt = 0;
            }
            submeshes_[i].vertex_offset = off;
            submeshes_[i].vertex_count = cnt;
            submeshes_[i].flags = disk_submeshes[i].flags;
            submeshes_[i].texture_index = -1;
            submeshes_[i].sphere = compute_submesh_sphere_f36(
                vbuf, submeshes_[i].vertex_offset, submeshes_[i].vertex_count);
            std::memcpy(raw_tex_names[i], disk_submeshes[i].texture_name, 32);
            raw_tex_names[i][31] = '\0';
        }
    } else if (prefix.version == 3) {
        ModelHeaderV3 hdr{};
        if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr)) ||
            hdr.submesh_count == 0 || hdr.submesh_count > kMaxSubmeshes ||
            hdr.total_vertices == 0 || (hdr.vertex_data_offset % 16u) != 0) {
            sceIoClose(fd);
            return false;
        }

        const bool compact = (hdr.vertex_format == static_cast<uint16_t>(ModelVertexFormat::Compact16));
        const uint16_t expected_stride = compact ? sizeof(CompactVertex16) : sizeof(TexturedVertex);
        if ((hdr.vertex_format != 0 && hdr.vertex_format != 1) || hdr.vertex_stride != expected_stride) {
            sceIoClose(fd);
            return false;
        }

        SubmeshDiskDescV3 disk_submeshes[kMaxSubmeshes]{};
        const size_t sm_bytes = sizeof(SubmeshDiskDescV3) * hdr.submesh_count;
        if (sceIoRead(fd, disk_submeshes, sm_bytes) != static_cast<int>(sm_bytes)) {
            sceIoClose(fd);
            return false;
        }

        sceIoLseek(fd, hdr.vertex_data_offset, PSP_SEEK_SET);

        const size_t v_bytes = static_cast<size_t>(hdr.vertex_stride) * hdr.total_vertices;
        const size_t alloc_bytes = align_up_16(v_bytes);
        void* raw_buf = memalign(16, alloc_bytes);
        if (!raw_buf) {
            sceIoClose(fd);
            return false;
        }
        if (sceIoRead(fd, raw_buf, v_bytes) != static_cast<int>(v_bytes)) {
            std::free(raw_buf);
            sceIoClose(fd);
            return false;
        }
        sceIoClose(fd);
        sceKernelDcacheWritebackRange(raw_buf, static_cast<unsigned int>(alloc_bytes));

        total_vertices_ = hdr.total_vertices;
        bounds_ = {hdr.bounds_min, hdr.bounds_max};
        quant_center_ = hdr.quant_center;
        quant_scale_ = hdr.quant_scale;
        uv_offset_ = hdr.uv_offset;
        uv_scale_ = hdr.uv_scale;
        submesh_count_ = hdr.submesh_count;

        if (compact) {
            compact_vertices_ = static_cast<CompactVertex16*>(raw_buf);
            vertex_format_ = ModelVertexFormat::Compact16;
        } else {
            vertices_ = static_cast<TexturedVertex*>(raw_buf);
            vertex_format_ = ModelVertexFormat::Float36;
        }

        for (int i = 0; i < submesh_count_; ++i) {
            uint32_t off = disk_submeshes[i].vertex_offset;
            uint32_t cnt = disk_submeshes[i].vertex_count;
            if (off > total_vertices_ || cnt > total_vertices_ - off) {
                off = 0;
                cnt = 0;
            }
            submeshes_[i].vertex_offset = off;
            submeshes_[i].vertex_count = cnt;
            submeshes_[i].flags = disk_submeshes[i].flags;
            submeshes_[i].texture_index = -1;
            submeshes_[i].sphere = compact
                ? compute_submesh_sphere_c16(compact_vertices_, submeshes_[i].vertex_offset,
                                             submeshes_[i].vertex_count, quant_center_, quant_scale_)
                : compute_submesh_sphere_f36(vertices_, submeshes_[i].vertex_offset,
                                             submeshes_[i].vertex_count);
            std::memcpy(raw_tex_names[i], disk_submeshes[i].texture_name, 32);
            raw_tex_names[i][31] = '\0';
        }
    } else {
        sceIoClose(fd);
        return false;
    }

    char base_dir[192];
    extract_dir(rel_path, base_dir, sizeof(base_dir));

    for (int i = 0; i < submesh_count_; ++i) {
        const char* tname = raw_tex_names[i];
        if ((submeshes_[i].flags & kSubmeshHasTexture) && tname[0] != '\0') {
            int found = -1;
            for (int t = 0; t < texture_count_; ++t) {
                if (std::strcmp(texture_names_[t], tname) == 0) {
                    found = t;
                    break;
                }
            }
            if (found < 0 && texture_count_ < kMaxTextures) {
                char tex_path[256];
                if (base_dir[0] != '\0') {
                    std::snprintf(tex_path, sizeof(tex_path), "%.191s/%.31s", base_dir, tname);
                } else {
                    std::snprintf(tex_path, sizeof(tex_path), "%.31s", tname);
                }
                if (textures_[texture_count_].load_from_file(tex_path, renderer)) {
                    std::memcpy(texture_names_[texture_count_], tname, 32);
                    found = texture_count_;
                    ++texture_count_;
                }
            }
            submeshes_[i].texture_index = found;
        }
    }

    return true;
}

const Texture* Model::texture_for_submesh(int submesh_idx) const {
    if (submesh_idx < 0 || submesh_idx >= submesh_count_) return nullptr;
    const int tidx = submeshes_[submesh_idx].texture_index;
    if (tidx < 0 || tidx >= texture_count_) return nullptr;
    return &textures_[tidx];
}

void Model::flush_vertex_cache() const {
    if (total_vertices_ == 0) return;
    if (is_compact16() && compact_vertices_) {
        sceKernelDcacheWritebackRange(
            compact_vertices_,
            static_cast<unsigned int>(align_up_16(sizeof(CompactVertex16) * total_vertices_))
        );
    } else if (vertices_) {
        sceKernelDcacheWritebackRange(
            vertices_,
            static_cast<unsigned int>(align_up_16(sizeof(TexturedVertex) * total_vertices_))
        );
    }
}

} // namespace dmc
