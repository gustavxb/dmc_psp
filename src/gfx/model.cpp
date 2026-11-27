#include "gfx/model.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <pspkernel.h>
#include "gfx/gu_renderer.hpp"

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

} // namespace

void Model::release() {
    if (vertices_) {
        std::free(vertices_);
        vertices_ = nullptr;
    }
    for (int i = 0; i < texture_count_; ++i) {
        textures_[i].release();
        texture_names_[i][0] = '\0';
    }
    total_vertices_ = 0;
    submesh_count_ = 0;
    texture_count_ = 0;
    bounds_ = {};
}

bool Model::load_from_file(const char* rel_path, GuRenderer& renderer) {
    release();

    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    ModelHeaderV2 hdr{};
    if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr))) {
        sceIoClose(fd);
        return false;
    }

    if (std::memcmp(hdr.magic, "DMCM", 4) != 0 || hdr.version != 2 ||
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
    auto* vbuf = static_cast<TexturedVertex*>(memalign(16, v_bytes));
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

    sceKernelDcacheWritebackRange(vbuf, static_cast<unsigned int>(v_bytes));

    vertices_ = vbuf;
    total_vertices_ = hdr.total_vertices;
    bounds_ = {hdr.bounds_min, hdr.bounds_max};
    submesh_count_ = hdr.submesh_count;

    char base_dir[192];
    extract_dir(rel_path, base_dir, sizeof(base_dir));

    // Carrega texturas .dmct unicas referenciadas pelas submeshes
    for (int i = 0; i < submesh_count_; ++i) {
        submeshes_[i].vertex_offset = disk_submeshes[i].vertex_offset;
        submeshes_[i].vertex_count = disk_submeshes[i].vertex_count;
        submeshes_[i].flags = disk_submeshes[i].flags;
        submeshes_[i].texture_index = -1;

        char tname[32];
        std::memcpy(tname, disk_submeshes[i].texture_name, 32);
        tname[31] = '\0';
        if ((disk_submeshes[i].flags & kSubmeshHasTexture) && tname[0] != '\0') {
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
    if (!vertices_ || total_vertices_ == 0) return;
    sceKernelDcacheWritebackRange(vertices_, static_cast<unsigned int>(sizeof(TexturedVertex) * total_vertices_));
}

} // namespace dmc
