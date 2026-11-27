#include "game/title_menu.hpp"

#include <cmath>
#include <cstdio>
#include "core/audio.hpp"
#include "core/types.hpp"
#include "game/dante.hpp"
#include "game/room.hpp"
#include "gfx/font.hpp"
#include "gfx/gu_renderer.hpp"

namespace dmc {

namespace {

void draw_logo(GuRenderer& r, float cx, float y, float flash) {
    r.draw_rect_2d(cx - 196.0f, y + 18.0f, 392.0f, 4.0f, rgba8(170, 22, 30, 200));
    r.draw_rect_2d(cx - 154.0f, y + 25.0f, 308.0f, 2.0f, rgba8(230, 62, 68, 165));
    const uint32_t col = (flash > 0.05f) ? rgba8(255, 230, 230, 255) : rgba8(232, 34, 44, 255);
    font::draw_text_centered(r, "DEVIL MAY CRY", cx, y, 4.2f, col, rgba8(8, 4, 8, 240));
    font::draw_text_centered(r, "PS2 -> PSP-3001 ASSET ENGINE", cx, y + 36.0f, 1.3f,
                             rgba8(225, 218, 230, 220));
}

void draw_status_row(GuRenderer& r, float x, float y, const char* label, const char* path, bool ok) {
    font::draw_text_shadow(r, label, x, y, 1.3f, rgba8(220, 216, 230, 240));
    font::draw_text_shadow(r, path,  x + 76.0f, y, 1.2f, rgba8(165, 162, 178, 230));
    const uint32_t st_col = ok ? rgba8(72, 235, 128, 255) : rgba8(245, 162, 62, 255);
    font::draw_text_shadow(r, ok ? "LOADED" : "MISSING", 404.0f, y, 1.3f, st_col);
}

} // namespace

void TitleMenu::init() {
    open_title();
}

void TitleMenu::load_ui_assets(GuRenderer& renderer) {
    title_bg_.load_from_file("assets/ui/title_bg.dmct", renderer);
}

void TitleMenu::release_ui_assets() {
    title_bg_.release();
}

void TitleMenu::open_title() {
    screen_ = AppScreen::TitlePressStart;
    cursor_ = 0;
    flash_ = 0.4f;
}

void TitleMenu::open_pause() {
    screen_ = AppScreen::Paused;
    cursor_ = 0;
}

MenuCommand TitleMenu::update(float dt, const InputState& input, AudioEngine& audio) {
    if (flash_ > 0.0f) {
        flash_ = clampf(flash_ - dt * 1.8f, 0.0f, 1.0f);
    }

    const bool up      = input.is_pressed(PSP_CTRL_UP);
    const bool down    = input.is_pressed(PSP_CTRL_DOWN);
    const bool confirm = input.is_pressed(PSP_CTRL_CROSS) || input.is_pressed(PSP_CTRL_START);
    const bool back    = input.is_pressed(PSP_CTRL_CIRCLE);

    switch (screen_) {
        case AppScreen::TitlePressStart:
            if (confirm) {
                audio.play(AudioClip::TitleVoice);
                flash_ = 1.0f;
                screen_ = AppScreen::TitleMenu;
                cursor_ = 0;
            }
            break;

        case AppScreen::TitleMenu:
            if (up) {
                cursor_ = (cursor_ + 2) % 3;
                audio.play(AudioClip::MenuMove);
            } else if (down) {
                cursor_ = (cursor_ + 1) % 3;
                audio.play(AudioClip::MenuMove);
            } else if (confirm) {
                audio.play(AudioClip::MenuConfirm);
                if (cursor_ == 0) return MenuCommand::EnterRoom;
                if (cursor_ == 1) {
                    screen_ = AppScreen::AssetStatus;
                    break;
                }
                return MenuCommand::ExitApp;
            }
            break;

        case AppScreen::AssetStatus:
            if (input.is_pressed(PSP_CTRL_TRIANGLE)) {
                return MenuCommand::ReloadAssets;
            }
            if (confirm || back) {
                audio.play(AudioClip::MenuMove);
                screen_ = AppScreen::TitleMenu;
                cursor_ = 1;
            }
            break;

        case AppScreen::Paused:
            if (up) {
                cursor_ = (cursor_ + 3) % 4;
                audio.play(AudioClip::MenuMove);
            } else if (down) {
                cursor_ = (cursor_ + 1) % 4;
                audio.play(AudioClip::MenuMove);
            } else if (back || input.is_pressed(PSP_CTRL_START)) {
                audio.play(AudioClip::MenuMove);
                screen_ = AppScreen::InGame;
            } else if (input.is_pressed(PSP_CTRL_CROSS)) {
                audio.play(AudioClip::MenuConfirm);
                if (cursor_ == 0) screen_ = AppScreen::InGame;
                else if (cursor_ == 1) return MenuCommand::ReloadAssets;
                else if (cursor_ == 2) return MenuCommand::ReturnTitle;
                else return MenuCommand::ExitApp;
            }
            break;

        case AppScreen::InGame:
            break;
    }

    return MenuCommand::None;
}

void TitleMenu::render_title_3d(GuRenderer& renderer,
                                const Room& room,
                                const Dante& dante,
                                float elapsed_time) const {
    RoomLighting lit = room.lighting();
    lit.light0_pos = {std::sin(elapsed_time * 0.8f) * 2.0f, 2.8f, 2.5f};

    const float orbit = std::sin(elapsed_time * 0.35f) * 0.45f;
    const Vec3 eye{std::sin(orbit) * 3.0f + 0.55f, 1.45f, std::cos(orbit) * 3.0f};
    const Vec3 target{0.25f, 1.05f, 0.0f};

    renderer.begin_frame(lit.fog_color);
    renderer.set_projection(46.0f, 0.3f, 40.0f);
    renderer.set_view(eye, target, {0.0f, 1.0f, 0.0f});
    renderer.set_lighting(lit);

    room.render(renderer);
    dante.render_at(renderer, {-0.45f, 0.0f, 0.0f}, 0.25f);
}

void TitleMenu::render_2d(GuRenderer& r,
                          const AssetTelemetry& s,
                          bool show_ingame_overlay,
                          float elapsed_time) const {
    const float cx = GuRenderer::kScrWidth * 0.5f;
    r.begin_2d();

    switch (screen_) {
        case AppScreen::TitlePressStart: {
            if (title_bg_.is_valid()) {
                // Renderiza a tela titulo ORIGINAL do DMC1 (PS2 - Etc/tle_u.tm2) em tela cheia!
                r.draw_textured_rect_2d(title_bg_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f);
            } else {
                r.draw_rect_2d(0.0f, 0.0f, 480.0f, 22.0f, rgba8(0, 0, 0, 165));
                r.draw_rect_2d(0.0f, 240.0f, 480.0f, 32.0f, rgba8(0, 0, 0, 180));
                draw_logo(r, cx, 34.0f, flash_);
            }

            if (std::fmod(elapsed_time, 1.1f) < 0.72f) {
                font::draw_text_centered(r, "PRESS START BUTTON", cx, 214.0f, 1.8f,
                                         rgba8(248, 236, 228, 245));
            }
            break;
        }

        case AppScreen::TitleMenu: {
            if (title_bg_.is_valid()) {
                r.draw_textured_rect_2d(title_bg_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f, rgba8(190, 180, 185, 255));
            } else {
                draw_logo(r, cx, 22.0f, flash_);
            }

            const float mx = 264.0f;
            const float my = 122.0f;
            r.draw_rect_2d(mx - 14.0f, my - 10.0f, 200.0f, 96.0f, rgba8(10, 6, 12, 185));
            r.draw_rect_2d(mx - 14.0f, my - 10.0f, 3.0f, 96.0f, rgba8(215, 32, 42, 240));

            const char* items[3] = {"NEW GAME", "ASSET STATUS", "EXIT"};
            for (int i = 0; i < 3; ++i) {
                const float iy = my + i * 28.0f;
                const bool sel = (i == cursor_);
                if (sel) {
                    r.draw_rect_2d(mx - 8.0f, iy - 4.0f, 188.0f, 20.0f, rgba8(168, 22, 32, 170));
                    font::draw_text_shadow(r, ">", mx - 4.0f, iy, 1.7f, rgba8(255, 220, 140, 255));
                }
                const uint32_t col = sel ? rgba8(255, 248, 242, 255) : rgba8(178, 172, 185, 220);
                font::draw_text_shadow(r, items[i], mx + 12.0f, iy, 1.7f, col);
            }
            break;
        }

        case AppScreen::AssetStatus: {
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(8, 6, 12, 225));
            font::draw_text_centered(r, "DMC1 PS2 ASSETS STATUS", cx, 20.0f, 2.2f, rgba8(232, 38, 48, 255));
            r.draw_rect_2d(24.0f, 44.0f, 432.0f, 2.0f, rgba8(180, 28, 36, 200));

            draw_status_row(r, 20.0f,  58.0f, "DANTE",  "assets/dante/dante.dmcm",         s.dante_model_ok);
            draw_status_row(r, 20.0f,  80.0f, "SWORD",  "assets/dante/sword.dmcm",         s.sword_model_ok);
            draw_status_row(r, 20.0f, 102.0f, "ROOM",   "assets/rooms/r000_hall/room.dmcm",s.room_model_ok);
            draw_status_row(r, 20.0f, 124.0f, "CONFIG", "assets/rooms/r000_hall/room.cfg", s.room_cfg_ok);
            draw_status_row(r, 20.0f, 146.0f, "VOICE",  "assets/audio/dmc_title.wav",      s.title_voice_ok);
            draw_status_row(r, 20.0f, 168.0f, "BGM",    "assets/audio/bgm_hall.wav",       s.bgm_ok);

            char mem_line[80];
            std::snprintf(mem_line, sizeof(mem_line),
                          "VRAM: %d/%d KB   DANTE TRIS: %u   ROOM TRIS: %u",
                          s.vram_used_kb, s.vram_total_kb,
                          static_cast<unsigned>(s.dante_tris),
                          static_cast<unsigned>(s.room_tris));
            font::draw_text_centered(r, mem_line, cx, 204.0f, 1.3f, rgba8(150, 225, 245, 240));
            font::draw_text_centered(r, "TRIANGLE: RELOAD FROM HOST0   O/X: BACK", cx, 244.0f, 1.3f,
                                     rgba8(255, 215, 130, 240));
            break;
        }

        case AppScreen::Paused: {
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(6, 4, 10, 185));
            r.draw_rect_2d(122.0f, 46.0f, 236.0f, 178.0f, rgba8(14, 10, 18, 225));
            r.draw_rect_2d(122.0f, 46.0f, 236.0f, 3.0f, rgba8(215, 32, 42, 245));
            font::draw_text_centered(r, "PAUSED", cx, 62.0f, 2.5f, rgba8(240, 42, 52, 255));

            const char* items[4] = {"RESUME", "RELOAD ASSETS", "TITLE SCREEN", "EXIT TO PSPLINK"};
            for (int i = 0; i < 4; ++i) {
                const float iy = 104.0f + i * 26.0f;
                const bool sel = (i == cursor_);
                if (sel) r.draw_rect_2d(136.0f, iy - 4.0f, 208.0f, 20.0f, rgba8(168, 22, 32, 180));
                const uint32_t col = sel ? rgba8(255, 248, 240, 255) : rgba8(180, 174, 190, 220);
                font::draw_text_centered(r, items[i], cx, iy, 1.5f, col);
            }
            break;
        }

        case AppScreen::InGame: {
            if (show_ingame_overlay) {
                r.draw_rect_2d(8.0f, 8.0f, 256.0f, 54.0f, rgba8(8, 6, 12, 165));
                char l1[64];
                std::snprintf(l1, sizeof(l1), "FPS:%d  CAM:%d/%d  VRAM:%d/%dKB",
                              s.fps, s.active_cam + 1, s.total_cams, s.vram_used_kb, s.vram_total_kb);
                char l2[64];
                std::snprintf(l2, sizeof(l2), "DANTE:%s (%uT)  ROOM:%s (%uT)",
                              s.dante_model_ok ? "OK" : "WAIT", static_cast<unsigned>(s.dante_tris),
                              s.room_model_ok ? "OK" : "WAIT", static_cast<unsigned>(s.room_tris));
                font::draw_text_shadow(r, l1, 14.0f, 14.0f, 1.2f, rgba8(170, 240, 190, 235));
                font::draw_text_shadow(r, l2, 14.0f, 30.0f, 1.2f, rgba8(235, 220, 175, 235));
                font::draw_text_shadow(r, "SELECT:HUD  R:CAM  START:PAUSE", 14.0f, 46.0f, 1.1f,
                                       rgba8(175, 170, 190, 215));
            }
            break;
        }
    }

    if (flash_ > 0.02f) {
        const uint8_t a = static_cast<uint8_t>(clampf(flash_, 0.0f, 1.0f) * 180.0f);
        r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(255, 220, 220, a));
    }

    r.end_2d();
}

} // namespace dmc
