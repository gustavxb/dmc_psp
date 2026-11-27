#include "gfx/texture.hpp"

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

} // namespace

void Texture::release() {
    if (pixels_ && !in_vram_) {
        std::free(pixels_);
    }
    if (clut_) {
        std::free(clut_);
    }
    pixels_ = nullptr;
    clut_ = nullptr;
    width_ = 0;
    height_ = 0;
    clut_entries_ = 0;
    in_vram_ = false;
    swizzled_ = false;
}

bool Texture::load_from_file(const char* rel_path, GuRenderer& renderer) {
    release();

    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    BinaryTextureHeader hdr{};
    if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr))) {
        sceIoClose(fd);
        return false;
    }

    if (std::memcmp(hdr.magic, "DMCT", 4) != 0 || hdr.version != 1 ||
        hdr.width == 0 || hdr.height == 0 || hdr.data_bytes == 0) {
        sceIoClose(fd);
        return false;
    }

    // Le paleta CLUT (RGBA8888 / ABGR8888, 4 bytes por cor) se presente
    void* clut_buf = nullptr;
    if ((hdr.flags & 2u) && hdr.clut_entries > 0) {
        const size_t clut_bytes = static_cast<size_t>(hdr.clut_entries) * 4u;
        clut_buf = memalign(16, clut_bytes);
        if (!clut_buf || sceIoRead(fd, clut_buf, clut_bytes) != static_cast<int>(clut_bytes)) {
            if (clut_buf) std::free(clut_buf);
            sceIoClose(fd);
            return false;
        }
        sceKernelDcacheWritebackRange(clut_buf, static_cast<unsigned int>(clut_bytes));
    }

    // Tenta alocar pixels em VRAM (2 MB eDRAM); se cheia, usa RAM principal (64 MB)
    bool placed_in_vram = false;
    void* pix_buf = renderer.alloc_vram_bytes(hdr.data_bytes);
    if (pix_buf) {
        placed_in_vram = true;
    } else {
        pix_buf = memalign(16, hdr.data_bytes);
        if (!pix_buf) {
            if (clut_buf) std::free(clut_buf);
            sceIoClose(fd);
            return false;
        }
    }

    if (sceIoRead(fd, pix_buf, hdr.data_bytes) != static_cast<int>(hdr.data_bytes)) {
        if (!placed_in_vram) std::free(pix_buf);
        if (clut_buf) std::free(clut_buf);
        sceIoClose(fd);
        return false;
    }
    sceIoClose(fd);

    if (!placed_in_vram) {
        sceKernelDcacheWritebackRange(pix_buf, hdr.data_bytes);
    }

    width_ = hdr.width;
    height_ = hdr.height;
    psm_ = hdr.psm;
    swizzled_ = (hdr.flags & 1u) != 0;
    in_vram_ = placed_in_vram;
    pixels_ = pix_buf;
    clut_ = clut_buf;
    clut_entries_ = hdr.clut_entries;
    return true;
}

void swizzle_texture_16x8(uint8_t* dst, const uint8_t* src,
                          unsigned int width_bytes, unsigned int height) {
    const unsigned int row_blocks = width_bytes / 16u;
    for (unsigned int y = 0; y < height; ++y) {
        for (unsigned int x = 0; x < width_bytes; ++x) {
            const unsigned int bx = x / 16u;
            const unsigned int by = y / 8u;
            const unsigned int bidx = bx + by * row_blocks;
            const unsigned int baddr = bidx * 128u;
            dst[baddr + (x - bx * 16u) + (y - by * 8u) * 16u] = src[x + y * width_bytes];
        }
    }
}

void bind_texture(const Texture& tex) {
    if (!tex.is_valid()) {
        sceGuDisable(GU_TEXTURE_2D);
        return;
    }

    sceGuEnable(GU_TEXTURE_2D);

    if (tex.clut() && tex.clut_entries() > 0) {
        sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
        sceGuClutLoad(tex.clut_entries() / 8, tex.clut());
    }

    sceGuTexMode(tex.psm(), 0, 0, tex.swizzled() ? GU_TRUE : GU_FALSE);
    sceGuTexImage(0, tex.width(), tex.height(), tex.width(), tex.pixels());
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
}

} // namespace dmc
