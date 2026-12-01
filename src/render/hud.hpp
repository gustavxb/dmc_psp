#pragma once

#include <cstdint>
#include "assets/texture.hpp"

namespace dmc {

class GuRenderer;

enum class StyleRank : uint8_t {
    None = 0,
    D, // Dull
    C, // Cool
    B, // Bravo
    A, // Absolute
    S  // Stylish!
};

struct HudData {
    float hp = 100.0f;
    float max_hp = 100.0f;
    float dt_gauge = 100.0f;
    float max_dt = 100.0f;
    bool devil_trigger_active = false;
    int red_orbs = 0;

    StyleRank style_rank = StyleRank::None;
    float style_meter = 0.0f;

    bool locked_on = false;
    float locked_enemy_hp_ratio = 0.0f;

    bool show_debug = true;
    int room_index = 0;
    int active_cam = 0;
    int total_cams = 0;
    bool cam_dir_locked = false;
    int fps = 60;
    int vram_used_kb = 0;
    const char* dante_state = "IDLE";
    float fade_alpha = 0.0f;
};

class Hud {
public:
    bool load_assets(GuRenderer& renderer);
    void release();
    void reset(float max_hp);
    void update(float dt, float current_hp, StyleRank rank);
    void render(GuRenderer& renderer, const HudData& data, float elapsed_time) const;

private:
    Texture atlas_{};
    float hp_trail_ = 100.0f;
    StyleRank prev_rank_ = StyleRank::None;
    float rank_pop_timer_ = 0.0f;
};

} // namespace dmc
