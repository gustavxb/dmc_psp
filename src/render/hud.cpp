#include "render/hud.hpp"

#include <cmath>
#include <cstdio>
#include "core/types.hpp"
#include "render/font.hpp"
#include "render/gu_renderer.hpp"

namespace dmc {

namespace {

const char* style_title(StyleRank r) {
    switch (r) {
        case StyleRank::D: return "DULL";
        case StyleRank::C: return "COOL";
        case StyleRank::B: return "BRAVO";
        case StyleRank::A: return "ABSOLUTE";
        case StyleRank::S: return "STYLISH!";
        default:           return "";
    }
}

char style_char(StyleRank r) {
    switch (r) {
        case StyleRank::D: return 'D';
        case StyleRank::C: return 'C';
        case StyleRank::B: return 'B';
        case StyleRank::A: return 'A';
        case StyleRank::S: return 'S';
        default:           return ' ';
    }
}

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

    // 1. Barra de Vida Gotica (Superior Esquerdo - Verde Esmeralda DMC1 + trilha vermelha de dano)
    const float max_hp = (d.max_hp > 0.0f) ? d.max_hp : 1.0f;
    const float hp_ratio = clampf(d.hp / max_hp, 0.0f, 1.0f);
    const float trail_ratio = clampf((hp_trail_ > d.hp ? hp_trail_ : d.hp) / max_hp, 0.0f, 1.0f);

    const float crest_x = 18.0f;
    const float crest_y = 18.0f;
    const float hp_x = 26.0f;
    const float hp_y = 13.0f;
    const float hp_w = 152.0f;
    const float hp_h = 10.0f;

    // Moldura metalica gotica
    r.draw_rect_2d(hp_x - 3.0f, hp_y - 3.0f, hp_w + 6.0f, hp_h + 6.0f, rgba8(16, 12, 20, 230));
    r.draw_rect_2d(hp_x - 1.0f, hp_y - 1.0f, hp_w + 2.0f, hp_h + 2.0f, rgba8(118, 108, 128, 180));
    r.draw_rect_2d(hp_x, hp_y, hp_w, hp_h, rgba8(34, 14, 18, 230));

    // Trilha de dano recente em vermelho
    if (trail_ratio > hp_ratio + 0.005f) {
        r.draw_rect_2d(hp_x, hp_y, hp_w * trail_ratio, hp_h, rgba8(195, 34, 42, 225));
    }

    const uint32_t hp_col = (hp_ratio > 0.28f)
        ? rgba8(56, 228, 120, 248)
        : rgba8(static_cast<uint8_t>(185 + 65 * pulse), 40, 42, 248);
    r.draw_rect_2d(hp_x, hp_y, hp_w * hp_ratio, hp_h, hp_col);
    r.draw_rect_2d(hp_x, hp_y, hp_w * hp_ratio, 3.0f, rgba8(215, 255, 225, 115));

    // Brasao losango esquerdo da barra de vida
    r.draw_diamond_2d(crest_x, crest_y, 8.0f, 9.0f, rgba8(16, 12, 20, 245));
    r.draw_diamond_2d(crest_x, crest_y, 6.0f, 7.0f,
                      d.devil_trigger_active ? rgba8(185, 78, 255, 245) : rgba8(196, 36, 46, 245));

    // 2. Runas de Devil Trigger (5 sigilos losango estilo DMC1)
    const float dt_y = hp_y + hp_h + 13.0f;
    const int segs = 5;
    const float rune_spacing = 24.0f;
    const float dt_ratio = clampf(d.dt_gauge / (d.max_dt > 0.0f ? d.max_dt : 1.0f), 0.0f, 1.0f);
    const float filled = dt_ratio * segs;
    const bool dt_ready = (filled >= 1.0f);

    for (int i = 0; i < segs; ++i) {
        const float rx = hp_x + 8.0f + i * rune_spacing;
        const float sf = clampf(filled - static_cast<float>(i), 0.0f, 1.0f);

        r.draw_diamond_2d(rx, dt_y, 9.5f, 7.0f, rgba8(14, 10, 20, 235));
        r.draw_diamond_2d(rx, dt_y, 7.5f, 5.2f, rgba8(34, 26, 48, 225));
        if (sf > 0.02f) {
            uint32_t rune_col = rgba8(92, 138, 212, 220);
            if (d.devil_trigger_active) {
                rune_col = rgba8(static_cast<uint8_t>(185 + 68 * pulse), 72, 255, 252);
            } else if (dt_ready && sf >= 0.99f) {
                rune_col = rgba8(122, 186, 255, 245);
            }
            const float scale_s = 0.35f + 0.65f * sf;
            r.draw_diamond_2d(rx, dt_y, 6.5f * scale_s, 4.5f * scale_s, rune_col);
            if (d.devil_trigger_active || sf >= 0.99f) {
                r.draw_diamond_2d(rx, dt_y, 2.8f, 2.0f, rgba8(235, 245, 255, 220));
            }
        }
    }

    if (d.devil_trigger_active) {
        font::draw_text_shadow(r, "DT ON", hp_x + segs * rune_spacing + 6.0f, dt_y - 4.0f, 1.15f,
                               rgba8(220, 140, 255, 250));
    }

    // 3. Contador de Red Orbs com icone rubi
    const float orb_y = dt_y + 13.0f;
    r.draw_diamond_2d(hp_x + 4.0f, orb_y + 3.0f, 4.5f, 5.5f, rgba8(20, 8, 12, 235));
    r.draw_diamond_2d(hp_x + 4.0f, orb_y + 3.0f, 3.2f, 4.0f, rgba8(245, 42, 54, 250));
    char orb_buf[24];
    std::snprintf(orb_buf, sizeof(orb_buf), "%d", d.red_orbs);
    font::draw_text_shadow(r, orb_buf, hp_x + 13.0f, orb_y, 1.25f, rgba8(248, 214, 214, 245));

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
    if (d.style_rank != StyleRank::None) {
        const float px = GuRenderer::kScrWidth - 102.0f;
        const float py = 10.0f;
        const float pw = 90.0f;
        const float ph = 58.0f;
        const uint32_t col = style_color(d.style_rank);
        char letter[2] = {style_char(d.style_rank), '\0'};

        r.draw_rect_2d(px, py, pw, ph, rgba8(14, 10, 18, 165));
        r.draw_rect_2d(px, py + ph - 2.0f, pw, 2.0f, rgba8(170, 28, 36, 210));

        const float pop_scale = 4.6f + (rank_pop_timer_ / 0.28f) * 1.4f;
        font::draw_text_centered(r, letter, px + pw * 0.5f, py + 4.0f, pop_scale, col);
        font::draw_text_centered(r, style_title(d.style_rank), px + pw * 0.5f, py + 38.0f, 1.15f, col);

        const float bx = px + 8.0f;
        const float by = py + 49.0f;
        const float bw = pw - 16.0f;
        r.draw_rect_2d(bx - 1.0f, by - 1.0f, bw + 2.0f, 6.0f, rgba8(12, 10, 16, 225));
        r.draw_rect_2d(bx, by, bw * clampf(d.style_meter / 100.0f, 0.0f, 1.0f), 4.0f, col);
    }

    // 6. Telemetria discreta (canto inferior esquerdo, alternavel com SELECT)
    if (d.show_debug) {
        char dbg[72];
        const char* lk = d.cam_dir_locked ? "*" : "";
        if (d.ram_tex_count > 0) {
            std::snprintf(dbg, sizeof(dbg), "R%d C%d/%d%s FPS:%d VRAM:%dK+R%d %s",
                          d.room_index + 1, d.active_cam + 1, d.total_cams, lk,
                          d.fps, d.vram_used_kb, d.ram_tex_count, d.dante_state);
        } else {
            std::snprintf(dbg, sizeof(dbg), "R%d C%d/%d%s FPS:%d VRAM:%dK %s",
                          d.room_index + 1, d.active_cam + 1, d.total_cams, lk,
                          d.fps, d.vram_used_kb, d.dante_state);
        }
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
