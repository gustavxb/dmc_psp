#pragma once

#include <cstddef>
#include <cstdint>
#include "core/types.hpp"
#include "assets/texture.hpp"

namespace dmc {

class GuRenderer;

// Formato Float36 legado/skinning (36 bytes): UV float -> Color 8888 -> Normal float -> XYZ float
struct TexturedVertex {
    float u, v;
    uint32_t color;
    float nx, ny, nz;
    float x, y, z;
};

// Formato Compact16 nativo PSP (16 bytes alinhados):
// GU_TEXTURE_16BIT | GU_COLOR_4444 | GU_NORMAL_8BIT | GU_VERTEX_16BIT | GU_TRANSFORM_3D
struct alignas(16) CompactVertex16 {
    uint16_t u, v;
    uint16_t color;
    int8_t nx, ny, nz;
    uint8_t pad0;
    int16_t x, y, z;
};
static_assert(sizeof(CompactVertex16) == 16, "CompactVertex16 must be exactly 16 bytes");
static_assert(alignof(CompactVertex16) == 16, "CompactVertex16 must be 16-byte aligned");
static_assert(offsetof(CompactVertex16, x) == 10, "CompactVertex16 position offset mismatch");

enum class ModelVertexFormat : uint16_t {
    Float36 = 0,
    Compact16 = 1
};

constexpr uint32_t kSubmeshHasTexture  = 1u << 0;
constexpr uint32_t kSubmeshAlphaCutout = 1u << 1;
constexpr uint32_t kSubmeshDoubleSided = 1u << 2;
constexpr uint32_t kSubmeshUnlit       = 1u << 3;

struct ModelHeaderV2 {
    char magic[4];           // "DMCM"
    uint16_t version;        // 2
    uint16_t submesh_count;
    uint32_t total_vertices;
    Vec3 bounds_min;
    Vec3 bounds_max;
};

struct SubmeshDiskDesc {
    char texture_name[32];
    uint32_t vertex_offset;
    uint32_t vertex_count;
    uint32_t flags;
};

struct ModelHeaderV3 {
    char magic[4];               // "DMCM"
    uint16_t version;            // 3
    uint16_t submesh_count;
    uint32_t total_vertices;
    uint16_t vertex_format;      // 0: Float36 (36B), 1: Compact16 (16B)
    uint16_t vertex_stride;      // 36 ou 16
    uint32_t vertex_data_offset; // Offset inicial dos vertices alinhado em 16 bytes
    uint32_t flags;
    Vec3 bounds_min;
    Vec3 bounds_max;
    Vec3 quant_center;
    float quant_scale;
    Vec2 uv_offset;
    Vec2 uv_scale;
};
static_assert(sizeof(ModelHeaderV3) == 80, "ModelHeaderV3 must be 80 bytes (16-byte aligned)");

struct SubmeshDiskDescV3 {
    char texture_name[32];
    uint32_t vertex_offset;
    uint32_t vertex_count;
    uint32_t flags;
    uint32_t reserved;
};
static_assert(sizeof(SubmeshDiskDescV3) == 48, "SubmeshDiskDescV3 must be 48 bytes (16-byte aligned)");

struct BoundingSphere {
    Vec3 center{};
    float radius = 0.0f;
};

struct ModelSubmesh {
    uint32_t vertex_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t flags = 0;
    int texture_index = -1;
    BoundingSphere sphere{};
};

class Model {
public:
    static constexpr int kMaxSubmeshes = 96;
    static constexpr int kMaxTextures = 64;

    Model() = default;
    ~Model() { release(); }

    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    // Carrega tanto .dmcm v2 (assets PS2 extraidos) quanto .dmcm v3 (16B Compact16/Float36)
    bool load_from_file(const char* rel_path, GuRenderer& renderer);
    void release();

    bool is_loaded() const {
        return (vertices_ != nullptr || compact_vertices_ != nullptr) && total_vertices_ > 0;
    }

    ModelVertexFormat vertex_format() const { return vertex_format_; }
    bool is_compact16() const { return vertex_format_ == ModelVertexFormat::Compact16 && compact_vertices_ != nullptr; }

    const TexturedVertex* vertices() const { return vertices_; }
    TexturedVertex* mutable_vertices() { return vertices_; }
    const CompactVertex16* compact_vertices() const { return compact_vertices_; }

    const Vec3& quant_center() const { return quant_center_; }
    float quant_scale() const { return quant_scale_; }
    const Vec2& uv_offset() const { return uv_offset_; }
    const Vec2& uv_scale() const { return uv_scale_; }

    void flush_vertex_cache() const;
    uint32_t total_vertices() const { return total_vertices_; }
    size_t vertex_memory_bytes() const {
        return is_compact16()
            ? (sizeof(CompactVertex16) * static_cast<size_t>(total_vertices_))
            : (sizeof(TexturedVertex) * static_cast<size_t>(total_vertices_));
    }

    int submesh_count() const { return submesh_count_; }
    const ModelSubmesh& submesh(int i) const { return submeshes_[i]; }
    const BoundingSphere& submesh_bounds(int i) const { return submeshes_[i].sphere; }
    const Texture* texture_for_submesh(int submesh_idx) const;
    int loaded_texture_count() const { return texture_count_; }
    const AABB& bounds() const { return bounds_; }

private:
    TexturedVertex* vertices_ = nullptr;
    CompactVertex16* compact_vertices_ = nullptr;
    ModelVertexFormat vertex_format_ = ModelVertexFormat::Float36;
    uint32_t total_vertices_ = 0;
    AABB bounds_{};

    Vec3 quant_center_{};
    float quant_scale_ = 1.0f;
    Vec2 uv_offset_{0.0f, 0.0f};
    Vec2 uv_scale_{1.0f, 1.0f};

    ModelSubmesh submeshes_[kMaxSubmeshes]{};
    int submesh_count_ = 0;

    Texture textures_[kMaxTextures]{};
    char texture_names_[kMaxTextures][32]{};
    int texture_count_ = 0;
};

} // namespace dmc
