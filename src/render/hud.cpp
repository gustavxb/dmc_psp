#include "render/hud.hpp"

#include <cmath>
#include <cstdio>
#include "core/types.hpp"
#include "render/font.hpp"
#include "render/gu_renderer.hpp"

namespace dmc {

namespace {

uint32_t style_color(StyleRank r) {
    switch (r) {
        case StyleRank::D: return rgba8(150, 170, 205);
        case StyleRank::C: return rgba8(84, 195, 248);
        case StyleRank::B: return rgba8(246, 205, 68);
        case StyleRank::A: return rgba8(255, 118, 40);
        case StyleRank::S: return rgba8(255, 36, 56);
        default:           return rgba8(120, 120, 120);
    }
}

} // namespace

bool Hud::load_assets(GuRenderer& renderer) {
    return atlas_.load_from_file("assets/ui/hud_dmc1.dmct", renderer, true);
}

void Hud::release() {
    atlas_.release();
}

void Hud::reset(float max_hp) {
    hp_trail_ = max_hp;
    prev_rank_ = StyleRank::None;
    rank_pop_timer_ = 0.0f;
}

void Hud::update(float dt, float current_hp, StyleRank rank) {
    if (current_hp > hp_trail_) {
        hp_trail_ = current_hp;
    } else if (hp_trail_ > current_hp) {
        hp_trail_ = lerpf(hp_trail_, current_hp, clampf(dt * 3.2f, 0.0f, 1.0f));
    }

    if (static_cast<uint8_t>(rank) > static_cast<uint8_t>(prev_rank_)) {
        rank_pop_timer_ = 0.28f;
    } else if (rank_pop_timer_ > 0.0f) {
        rank_pop_timer_ = clampf(rank_pop_timer_ - dt, 0.0f, 0.28f);
    }
    prev_rank_ = rank;
}

void Hud::render(GuRenderer& r, const HudData& d, float elapsed_time) const {
    r.begin_2d();

    const float pulse = 0.5f + 0.5f * std::sin(elapsed_time * 9.0f);

    // Vinheta roxa sutil nas bordas durante Devil Trigger ativo
    if (d.devil_trigger_active) {
        const uint8_t va = static_cast<uint8_t>(38 + 24 * pulse);
        r.draw_rect_2d(0.0f, 0.0f, static_cast<float>(GuRenderer::kScrWidth), 10.0f, rgba8(110, 28, 168, va));
        r.draw_rect_2d(0.0f, static_cast<float>(GuRenderer::kScrHeight) - 10.0f,
                       static_cast<float>(GuRenderer::kScrWidth), 10.0f, rgba8(110, 28, 168, va));
    }

    // 1. Barra de Vida Gotica DMC1 + brasao cranio + trilha de dano
    const float max_hp = (d.max_hp > 0.0f) ? d.max_hp : 1.0f;
    const float hp_ratio = clampf(d.hp / max_hp, 0.0f, 1.0f);
    const float trail_ratio = clampf((hp_trail_ > d.hp ? hp_trail_ : d.hp) / max_hp, 0.0f, 1.0f);
    const float dt_ratio = clampf(d.dt_gauge / (d.max_dt > 0.0f ? d.max_dt : 1.0f), 0.0f, 1.0f);
    const int segs = 5;
    const float filled = dt_ratio * segs;
    const bool dt_ready = (filled >= 1.0f);

    if (atlas_.is_valid()) {
        const float hp_x = 34.0f;
        const float hp_y = 14.0f;
        const float hp_w = 158.0f;
        const float hp_h = 8.0f;

        r.draw_rect_2d(hp_x, hp_y, hp_w, hp_h, rgba8(12, 16, 14, 215));

        if (trail_ratio > hp_ratio + 0.005f) {
            const float tw = hp_w * trail_ratio;
            r.draw_textured_rect_2d(atlas_, hp_x, hp_y, tw, hp_h,
                                    0.0f, 24.0f, 155.0f * trail_ratio, 38.0f,
                                    rgba8(215, 36, 44, 240));
        }

        const uint32_t hp_col = (hp_ratio > 0.28f)
            ? rgba8(68, 232, 54, 255)
            : rgba8(static_cast<uint8_t>(195 + 58 * pulse), 48, 44, 255);
        if (hp_ratio > 0.005f) {
            r.draw_textured_rect_2d(atlas_, hp_x, hp_y, hp_w * hp_ratio, hp_h,
                                    0.0f, 24.0f, 155.0f * hp_ratio, 38.0f, hp_col);
        }

        // Moldura metalica gotica de cockpit2.t32 (256x24) e brasao esquerdo de cockpit.t32 (74x48 em 160..234, 40..88)
        r.draw_textured_rect_2d(atlas_, 28.0f, 10.0f, 174.0f, 16.0f, 0.0f, 0.0f, 256.0f, 24.0f);
        r.draw_textured_rect_2d(atlas_, 4.0f, 4.0f, 42.0f, 28.0f, 160.0f, 40.0f, 234.0f, 88.0f);

        // 2. Runas caligraficas azuis de Devil Trigger
        const float dt_y = 26.0f;
        const float rune_spacing = 21.0f;
        for (int i = 0; i < segs; ++i) {
            const float rx = 34.0f + i * rune_spacing;
            const float sf = clampf(filled - static_cast<float>(i), 0.0f, 1.0f);
            const float u0 = static_cast<float>(i * 32);
            const float u1 = u0 + 32.0f;
            if (sf > 0.02f) {
                uint32_t rune_col = rgba8(70, 128, 198, static_cast<uint8_t>(110 + 115 * sf));
                if (d.devil_trigger_active) {
                    rune_col = rgba8(static_cast<uint8_t>(185 + 68 * pulse), 108, 255, 255);
                } else if (dt_ready && sf >= 0.99f) {
                    rune_col = rgba8(88, 198, 255, static_cast<uint8_t>(228 + 27 * pulse));
                }
                r.draw_textured_rect_2d(atlas_, rx, dt_y, 20.0f, 20.0f, u0, 40.0f, u1, 72.0f, rune_col);
            } else {
                r.draw_textured_rect_2d(atlas_, rx, dt_y, 20.0f, 20.0f, u0, 40.0f, u1, 72.0f,
                                        rgba8(55, 68, 86, 80));
            }
        }

        if (d.devil_trigger_active) {
            font::draw_text_shadow(r, "DT", 38.0f + segs * rune_spacing, dt_y + 5.0f, 1.15f,
                                   rgba8(220, 145, 255, 250));
        }

        // 3. Red Orb real com contador
        const float orb_y = 48.0f;
        r.draw_textured_rect_2d(atlas_, 34.0f, orb_y - 2.0f, 13.0f, 15.0f, 184.0f, 100.0f, 216.0f, 136.0f);
        char orb_buf[24];
        std::snprintf(orb_buf, sizeof(orb_buf), "%d", d.red_orbs);
        font::draw_text_shadow(r, orb_buf, 50.0f, orb_y + 2.0f, 1.25f, rgba8(248, 214, 214, 245));
    }

    // 4. Barra de HP do inimigo travado (Lock-On R1)
    if (d.locked_on) {
        const float ew = 152.0f;
        const float ex = (GuRenderer::kScrWidth - ew) * 0.5f;
        const float ey = GuRenderer::kScrHeight - 22.0f;
        font::draw_text_centered(r, "MARIONETTE", ex + ew * 0.5f, ey - 10.0f, 1.0f,
                                 rgba8(230, 185, 185, 225));
        r.draw_rect_2d(ex - 2.0f, ey - 2.0f, ew + 4.0f, 9.0f, rgba8(18, 10, 12, 225));
        r.draw_rect_2d(ex, ey, ew, 5.0f, rgba8(46, 16, 18, 220));
        r.draw_rect_2d(ex, ey, ew * clampf(d.locked_enemy_hp_ratio, 0.0f, 1.0f), 5.0f,
                       rgba8(235, 48, 56, 245));
    }

    // 5. Medidor Stylish Rank (Superior Direito - D -> C -> B -> A -> S)
    if (d.style_rank != StyleRank::None && atlas_.is_valid()) {
        const float px = GuRenderer::kScrWidth - 114.0f;
        const float py = 10.0f;
        const float pw = 102.0f;
        const uint32_t col = style_color(d.style_rank);
        const float pop_frac = (rank_pop_timer_ / 0.28f);

        const int r_idx = static_cast<int>(d.style_rank) - 1; // 0=D..4=S
        const int clamped_idx = (r_idx < 0) ? 0 : (r_idx > 4 ? 4 : r_idx);
        const float src_widths[5] = {50.0f, 58.0f, 68.0f, 84.0f, 124.0f};
        const float sw_r = src_widths[clamped_idx];
        const float sc = 1.0f + pop_frac * 0.18f;
        const float dw = pw * sc;
        const float dh = 28.0f * sc;
        const float v0 = static_cast<float>(106 + clamped_idx * 30);
        r.draw_textured_rect_2d(atlas_, px + (pw - dw) * 0.5f, py + 2.0f, dw, dh,
                                0.0f, v0, sw_r, v0 + 30.0f);

        const float bx = px + 8.0f;
        const float by = py + 36.0f;
        const float bw = pw - 16.0f;
        r.draw_rect_2d(bx - 1.0f, by - 1.0f, bw + 2.0f, 6.0f, rgba8(12, 10, 16, 225));
        r.draw_rect_2d(bx, by, bw * clampf(d.style_meter / 100.0f, 0.0f, 1.0f), 4.0f, col);
    }

    // 6. Telemetria discreta (canto inferior esquerdo, alternavel com SELECT)
    if (d.show_debug) {
        char dbg[72];
        const char* lk = d.cam_dir_locked ? "*" : "";
        std::snprintf(dbg, sizeof(dbg), "R%d C%d/%d%s FPS:%d VRAM:%dK %s",
                      d.room_index + 1, d.active_cam + 1, d.total_cams, lk,
                      d.fps, d.vram_used_kb, d.dante_state);
        font::draw_text_shadow(r, dbg, 12.0f, GuRenderer::kScrHeight - 15.0f, 1.15f,
                               rgba8(185, 235, 200, 220));
    }

    // 7. Fade preto de transicao de sala / splash
    if (d.fade_alpha > 0.005f) {
        const uint8_t a = static_cast<uint8_t>(clampf(d.fade_alpha, 0.0f, 1.0f) * 255.0f);
        r.draw_rect_2d(0.0f, 0.0f, static_cast<float>(GuRenderer::kScrWidth),
                       static_cast<float>(GuRenderer::kScrHeight), rgba8(0, 0, 0, a));
    }

    r.end_2d();
}

} // namespace dmc
