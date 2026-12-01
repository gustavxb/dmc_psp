#pragma once

#include <cstddef>
#include <cstdint>
#include <pspgu.h>

namespace dmc {

class GuRenderer;

// Cabecalho binario .dmct gerado por tools/psp_tex_convert.py ou tools/extract_dmc1_ps2.py
// Suporta GU_PSM_T4 (CLUT4 16 cores, 0.5 byte/px), GU_PSM_T8 (CLUT8 256 cores, 1 byte/px),
// e formatos diretos GU_PSM_5650 / GU_PSM_4444 / GU_PSM_5551 / GU_PSM_8888 com swizzle 16x8 nativo do GE.
struct BinaryTextureHeader {
    char magic[4];         // "DMCT"
    uint16_t version;      // 1
    uint16_t psm;          // GU_PSM_T4 (4), GU_PSM_T8 (5), GU_PSM_5650 (0), GU_PSM_4444 (2)
    uint16_t width;        // Potencia de 2 (16..512)
    uint16_t height;       // Potencia de 2 (16..512)
    uint16_t flags;        // bit 0: swizzled 16x8, bit 1: has_clut (RGBA8888/ABGR8888)
    uint16_t clut_entries; // 16 para GU_PSM_T4, 256 para GU_PSM_T8, 0 para formatos diretos
    uint32_t data_bytes;
};

class Texture {
public:
    Texture() = default;
    ~Texture() { release(); }

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    // Carrega .dmct de host0:/<rel_path> ou <rel_path>.
    // Se allow_vram=true, aloca em VRAM (2 MB eDRAM) se houver espaco, ou RAM (64 MB) como fallback.
    // Se allow_vram=false (ex.: telas de splash), aloca direto em RAM para poupar a eDRAM.
    bool load_from_file(const char* rel_path, GuRenderer& renderer, bool allow_vram = true);
    void release();

    bool is_valid() const { return pixels_ != nullptr && width_ > 0 && height_ > 0; }
    bool in_vram() const { return in_vram_; }
    int width() const { return width_; }
    int height() const { return height_; }
    int psm() const { return psm_; }
    bool swizzled() const { return swizzled_; }
    const void* pixels() const { return pixels_; }
    const void* clut() const { return clut_; }
    int clut_entries() const { return clut_entries_; }
    size_t memory_bytes() const { return data_bytes_; }

private:
    int width_ = 0;
    int height_ = 0;
    int psm_ = GU_PSM_5650;
    bool swizzled_ = false;
    bool in_vram_ = false;
    void* pixels_ = nullptr;
    void* clut_ = nullptr; // Sempre em RAM alinhada em 16 bytes
    int clut_entries_ = 0;
    size_t data_bytes_ = 0;
};

void swizzle_texture_16x8(uint8_t* dst, const uint8_t* src,
                          unsigned int width_bytes, unsigned int height);

void bind_texture(const Texture& tex);

} // namespace dmc
