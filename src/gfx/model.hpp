#pragma once

#include <cstdint>
#include "core/types.hpp"
#include "gfx/texture.hpp"

namespace dmc {

class GuRenderer;

// Layout exato de vertice do GE do PSP: UV -> Color -> Normal -> Position
struct TexturedVertex {
    float u, v;
    uint32_t color;
    float nx, ny, nz;
    float x, y, z;
};

constexpr uint32_t kSubmeshHasTexture  = 1u << 0;
constexpr uint32_t kSubmeshAlphaCutout = 1u << 1;
constexpr uint32_t kSubmeshDoubleSided = 1u << 2;
constexpr uint32_t kSubmeshUnlit       = 1u << 3; // Usa vertex lighting pre-assado do PS2 (mais rapido e fiel nas salas)

// Cabecalho binario DMCM v2 (multi-material/multi-textura para modelos e salas reais do DMC1)
struct ModelHeaderV2 {
    char magic[4];           // "DMCM"
    uint16_t version;        // 2
    uint16_t submesh_count;  // Ate kMaxSubmeshes (ex: 16 materiais diferentes na sala do DMC1)
    uint32_t total_vertices;
    Vec3 bounds_min;
    Vec3 bounds_max;
};

struct SubmeshDiskDesc {
    char texture_name[32];   // Ex: "dante_coat.dmct" (relativo a pasta do .dmcm)
    uint32_t vertex_offset;
    uint32_t vertex_count;
    uint32_t flags;
};

struct ModelSubmesh {
    uint32_t vertex_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t flags = 0;
    int texture_index = -1;
};

class Model {
public:
    static constexpr int kMaxSubmeshes = 32;
    static constexpr int kMaxTextures = 32;

    Model() = default;
    ~Model() { release(); }

    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    // Carrega um modelo real .dmcm v2 e todas as texturas .dmct referenciadas na mesma pasta
    bool load_from_file(const char* rel_path, GuRenderer& renderer);
    void release();

    bool is_loaded() const { return vertices_ != nullptr && total_vertices_ > 0; }
    const TexturedVertex* vertices() const { return vertices_; }
    TexturedVertex* mutable_vertices() { return vertices_; }
    void flush_vertex_cache() const;
    uint32_t total_vertices() const { return total_vertices_; }
    int submesh_count() const { return submesh_count_; }
    const ModelSubmesh& submesh(int i) const { return submeshes_[i]; }
    const Texture* texture_for_submesh(int submesh_idx) const;
    int loaded_texture_count() const { return texture_count_; }
    const AABB& bounds() const { return bounds_; }

private:
    TexturedVertex* vertices_ = nullptr;
    uint32_t total_vertices_ = 0;
    AABB bounds_{};

    ModelSubmesh submeshes_[kMaxSubmeshes]{};
    int submesh_count_ = 0;

    Texture textures_[kMaxTextures]{};
    char texture_names_[kMaxTextures][32]{};
    int texture_count_ = 0;
};

} // namespace dmc
