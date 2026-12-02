#include "render/title_menu.hpp"

#include <cmath>
#include <cstdio>
#include "audio/audio.hpp"
#include "core/types.hpp"
#include "render/font.hpp"
#include "render/gu_renderer.hpp"
#include "story/mission.hpp"

namespace dmc {

namespace {

void draw_status_row(GuRenderer& r, float x, float y, const char* label, const char* path, bool ok) {
    font::draw_text_shadow(r, label, x, y, 1.25f, rgba8(220, 216, 230, 240));
    font::draw_text_shadow(r, path,  x + 74.0f, y, 1.15f, rgba8(165, 162, 178, 230));
    const uint32_t st_col = ok ? rgba8(72, 235, 128, 255) : rgba8(245, 162, 62, 255);
    font::draw_text_shadow(r, ok ? "LOADED" : "MISSING", 404.0f, y, 1.25f, st_col);
}

char rank_char(StyleRank r) {
    switch (r) {
        case StyleRank::S: return 'S';
        case StyleRank::A: return 'A';
        case StyleRank::B: return 'B';
        case StyleRank::C: return 'C';
        default:           return 'D';
    }
}

} // namespace

void TitleMenu::init() {
    screen_ = AppScreen::CapcomSplash;
    cursor_ = 0;
    state_timer_ = 0.0f;
    flash_ = 0.0f;
    intro_played_ = false;
}

void TitleMenu::load_ui_assets(GuRenderer& renderer) {
    // Telas de splash 512x512 (512 KB cada) ficam na RAM de 64 MB para preservar a VRAM de 2 MB
    capcom_bg_.load_from_file("assets/ui/capcom.dmct", renderer, false);
    title_bg_.load_from_file("assets/ui/title_bg.dmct", renderer, false);
}

void TitleMenu::release_ui_assets() {
    capcom_bg_.release();
    title_bg_.release();
    mission_card_.release();
}

void TitleMenu::open_title() {
    screen_ = AppScreen::TitlePressStart;
    cursor_ = 0;
    state_timer_ = 0.0f;
    flash_ = 0.4f;
}

bool TitleMenu::open_mission_card(GuRenderer& renderer, int mission_id) {
    mission_card_.release();
    mission_id_ = mission_id;
    const MissionConfig& mc = mission_config(mission_id);
    if (!mission_card_.load_from_file(mc.card_path, renderer, false)) {
        return false;
    }
    screen_ = AppScreen::MissionIntro;
    state_timer_ = 0.0f;
    card_leaving_ = false;
    card_leave_t_ = 0.0f;
    return true;
}

void TitleMenu::release_mission_card() {
    mission_card_.release();
}

void TitleMenu::open_pause(AppScreen return_to) {
    pause_return_ = return_to;
    screen_ = AppScreen::Paused;
    cursor_ = 0;
    state_timer_ = 0.0f;
}

void TitleMenu::open_first_red_orb(GuRenderer& renderer) {
    mission_card_.load_from_file("assets/ui/first_red_orb.dmct", renderer, false);
    screen_ = AppScreen::FirstRedOrb;
    state_timer_ = 0.0f;
}

void TitleMenu::open_mission_clear(GuRenderer& renderer, const MissionResults& results) {
    last_results_ = results;
    mission_card_.load_from_file("assets/ui/mission_clear.dmct", renderer, false);
    screen_ = AppScreen::MissionClear;
    state_timer_ = 0.0f;
}

void TitleMenu::open_game_over(GuRenderer& renderer) {
    mission_card_.load_from_file("assets/ui/dead.dmct", renderer, false);
    screen_ = AppScreen::GameOver;
    cursor_ = 0;
    state_timer_ = 0.0f;
}

MenuCommand TitleMenu::update(float dt, const InputState& input, AudioEngine& audio) {
    state_timer_ += dt;
    if (flash_ > 0.0f) {
        flash_ = clampf(flash_ - dt * 1.8f, 0.0f, 1.0f);
    }

    const bool up      = input.is_pressed(PSP_CTRL_UP);
    const bool down    = input.is_pressed(PSP_CTRL_DOWN);
    const bool confirm = input.is_pressed(PSP_CTRL_CROSS) || input.is_pressed(PSP_CTRL_CIRCLE) ||
                         input.is_pressed(PSP_CTRL_START);
    const bool back    = input.is_pressed(PSP_CTRL_CIRCLE);

    switch (screen_) {
        case AppScreen::CapcomSplash:
            if (!capcom_bg_.is_valid() || state_timer_ >= 1.8f || (state_timer_ >= 0.25f && confirm)) {
                if (!intro_played_) {
                    intro_played_ = true;
                    return MenuCommand::PlayTitleIntro;
                }
                open_title();
            }
            break;

        case AppScreen::TitlePressStart:
            if (confirm) {
                audio.play(AudioClip::TitleVoice);
                flash_ = 1.0f;
                screen_ = AppScreen::TitleMenu;
                cursor_ = 0;
                state_timer_ = 0.0f;
            } else if (state_timer_ >= 18.0f) {
                state_timer_ = 0.0f;
                return MenuCommand::PlayAttractDemo;
            }
            break;

        case AppScreen::TitleMenu:
            if (up) {
                cursor_ = (cursor_ + 3) % 4;
                audio.play(AudioClip::MenuMove);
            } else if (down) {
                cursor_ = (cursor_ + 1) % 4;
                audio.play(AudioClip::MenuMove);
            } else if (confirm) {
                audio.play(AudioClip::MenuConfirm);
                if (cursor_ == 0) {
                    return MenuCommand::StartMission;
                } else if (cursor_ == 1) {
                    return MenuCommand::EnterShowcase;
                } else if (cursor_ == 2) {
                    screen_ = AppScreen::AssetStatus;
                    state_timer_ = 0.0f;
                } else {
                    return MenuCommand::ExitApp;
                }
            }
            break;

        case AppScreen::MissionIntro:
            if (!card_leaving_) {
                if (state_timer_ >= 5.0f || (state_timer_ >= 0.50f && confirm)) {
                    card_leaving_ = true;
                    card_leave_t_ = 0.0f;
                }
            } else {
                card_leave_t_ += dt;
                if (card_leave_t_ >= 0.45f) {
                    return MenuCommand::MissionCardDone;
                }
            }
            break;

        case AppScreen::AssetStatus:
            if (input.is_pressed(PSP_CTRL_TRIANGLE)) {
                return MenuCommand::ReloadAssets;
            }
            if (confirm || back) {
                audio.play(AudioClip::MenuMove);
                screen_ = AppScreen::TitleMenu;
                cursor_ = 2;
            }
            break;

        case AppScreen::Paused:
            if (up) {
                cursor_ = (cursor_ + 3) % 4;
                audio.play(AudioClip::MenuMove);
            } else if (down) {
                cursor_ = (cursor_ + 1) % 4;
                audio.play(AudioClip::MenuMove);
            } else if (back || input.is_pressed(PSP_CTRL_START) || input.is_pressed(PSP_CTRL_SELECT)) {
                audio.play(AudioClip::MenuMove);
                screen_ = pause_return_;
            } else if (input.is_pressed(PSP_CTRL_CROSS)) {
                audio.play(AudioClip::MenuConfirm);
                if (cursor_ == 0) screen_ = pause_return_;
                else if (cursor_ == 1) return MenuCommand::ReloadAssets;
                else if (cursor_ == 2) return MenuCommand::ReturnTitle;
                else return MenuCommand::ExitApp;
            }
            break;

        case AppScreen::FirstRedOrb:
            if (state_timer_ >= 0.45f && confirm) {
                audio.play(AudioClip::MenuConfirm);
                mission_card_.release();
                screen_ = AppScreen::InGame;
            }
            break;

        case AppScreen::MissionClear:
            if (state_timer_ >= 0.6f && confirm) {
                audio.play(AudioClip::MenuConfirm);
                mission_card_.release();
                return MenuCommand::MissionClearDone;
            }
            break;

        case AppScreen::GameOver:
            if (up || down) {
                cursor_ = (cursor_ + 1) % 2;
                audio.play(AudioClip::MenuMove);
            } else if (state_timer_ >= 0.8f && confirm) {
                audio.play(AudioClip::MenuConfirm);
                mission_card_.release();
                return (cursor_ == 0) ? MenuCommand::RetryMission : MenuCommand::ReturnTitle;
            }
            break;

        case AppScreen::DanteShowcase:
        case AppScreen::Cutscene:
        case AppScreen::InGame:
            break;
    }

    return MenuCommand::None;
}

void TitleMenu::render_2d(GuRenderer& r,
                          const AssetTelemetry& s,
                          bool show_ingame_overlay,
                          float elapsed_time) const {
    const float cx = GuRenderer::kScrWidth * 0.5f;
    r.begin_2d();

    switch (screen_) {
        case AppScreen::CapcomSplash: {
            if (capcom_bg_.is_valid()) {
                r.draw_textured_rect_2d(capcom_bg_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f);
            }
            // Fade-in / fade-out suave estilo PS2
            float fade = 0.0f;
            if (state_timer_ < 0.35f) fade = 1.0f - (state_timer_ / 0.35f);
            else if (state_timer_ > 1.45f) fade = clampf((state_timer_ - 1.45f) / 0.35f, 0.0f, 1.0f);
            if (fade > 0.01f) {
                r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f,
                               rgba8(0, 0, 0, static_cast<uint8_t>(fade * 255.0f)));
            }
            break;
        }

        case AppScreen::TitlePressStart: {
            if (title_bg_.is_valid()) {
                r.draw_textured_rect_2d(title_bg_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f);
            }
            if (std::fmod(elapsed_time, 1.1f) < 0.72f) {
                font::draw_text_centered(r, "PRESS X OR O", cx, 214.0f, 1.8f,
                                         rgba8(248, 236, 228, 245));
            }
            break;
        }

        case AppScreen::TitleMenu: {
            if (title_bg_.is_valid()) {
                r.draw_textured_rect_2d(title_bg_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f, rgba8(185, 175, 182, 255));
            }

            const float mx = 236.0f;
            const float my = 114.0f;
            r.draw_rect_2d(mx - 12.0f, my - 10.0f, 238.0f, 118.0f, rgba8(10, 6, 12, 200));
            r.draw_rect_2d(mx - 12.0f, my - 10.0f, 3.0f, 118.0f, rgba8(215, 32, 42, 240));

            const char* items[4] = {"NEW GAME", "DANTE SHOWCASE", "ASSET STATUS", "EXIT"};
            for (int i = 0; i < 4; ++i) {
                const float iy = my + i * 26.0f;
                const bool sel = (i == cursor_);
                if (sel) {
                    r.draw_rect_2d(mx - 6.0f, iy - 4.0f, 226.0f, 20.0f, rgba8(168, 22, 32, 175));
                    font::draw_text_shadow(r, ">", mx - 2.0f, iy, 1.6f, rgba8(255, 220, 140, 255));
                }
                const uint32_t col = sel ? rgba8(255, 248, 242, 255) : rgba8(178, 172, 185, 220);
                font::draw_text_shadow(r, items[i], mx + 14.0f, iy, 1.6f, col);
            }
            break;
        }

        case AppScreen::MissionIntro: {
            // Card REAL do PS2 (512x448) mantendo proporcao: 311x272 centralizado, bordas pretas laterais
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, 255));
            if (mission_card_.is_valid()) {
                r.draw_textured_rect_2d(mission_card_, 84.5f, 0.0f, 311.0f, 272.0f,
                                        0.0f, 0.0f, 512.0f, 448.0f);
            }
            float fade = 0.0f;
            if (card_leaving_) fade = clampf(card_leave_t_ / 0.45f, 0.0f, 1.0f);
            else if (state_timer_ < 0.60f) fade = 1.0f - state_timer_ / 0.60f;
            if (fade > 0.01f) {
                r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, static_cast<uint8_t>(fade * 255.0f)));
            }
            break;
        }

        case AppScreen::AssetStatus: {
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(8, 6, 12, 235));
            font::draw_text_centered(r, "DMC1 PS2 ASSETS STATUS", cx, 14.0f, 2.1f, rgba8(232, 38, 48, 255));
            r.draw_rect_2d(20.0f, 36.0f, 440.0f, 2.0f, rgba8(180, 28, 36, 200));

            draw_status_row(r, 16.0f,  46.0f, "DANTE",  "assets/dante/dante.dmcm",         s.dante_model_ok);
            draw_status_row(r, 16.0f,  64.0f, "SKIN",   "assets/dante/dante_skin.bin",     s.skin_ok);
            draw_status_row(r, 16.0f,  82.0f, "ANIMS",  "assets/dante/dante_anims.bin",    s.anims_ok);
            draw_status_row(r, 16.0f, 100.0f, "SWORD",  "assets/dante/sword.dmcm",         s.sword_model_ok);
            draw_status_row(r, 16.0f, 118.0f, "GUN",    "assets/dante/gun.dmcm",           s.gun_model_ok);
            draw_status_row(r, 16.0f, 136.0f, "ENEMY",  "assets/enemies/marionette.dmcm",  s.enemy_model_ok);
            draw_status_row(r, 16.0f, 154.0f, "ROOM",   "assets/rooms/r121_exterior/room.dmcm",s.room_model_ok);
            draw_status_row(r, 16.0f, 172.0f, "VOICE",  "assets/audio/dmc_title.wav",      s.title_voice_ok);

            char mem_line[80];
            std::snprintf(mem_line, sizeof(mem_line),
                          "VRAM: %d/%d KB   DANTE: %uT   ROOM: %uT",
                          s.vram_used_kb, s.vram_total_kb,
                          static_cast<unsigned>(s.dante_tris),
                          static_cast<unsigned>(s.room_tris));
            font::draw_text_centered(r, mem_line, cx, 204.0f, 1.3f, rgba8(150, 225, 245, 240));
            font::draw_text_centered(r, "TRIANGLE: RELOAD ASSETS   O/X: BACK", cx, 244.0f, 1.3f,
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
            font::draw_text_centered(r, "X: CONFIRM   O / SELECT: RESUME", cx, 232.0f, 1.2f,
                                     rgba8(215, 205, 140, 235));
            break;
        }

        case AppScreen::FirstRedOrb: {
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(6, 2, 4, 255));
            if (mission_card_.is_valid()) {
                r.draw_textured_rect_2d(mission_card_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f);
            }
            r.draw_rect_2d(194.0f, 38.0f, 268.0f, 188.0f, rgba8(10, 4, 8, 190));
            r.draw_rect_2d(194.0f, 38.0f, 268.0f, 3.0f, rgba8(225, 36, 46, 245));
            font::draw_text_shadow(r, "RED ORB", 210.0f, 52.0f, 2.4f, rgba8(255, 68, 72, 255));
            font::draw_text_shadow(r, "CRYSTALLIZED DEMON BLOOD.", 210.0f, 94.0f, 1.25f, rgba8(242, 232, 224, 250));
            font::draw_text_shadow(r, "COLLECT THEM TO BREAK SEALS", 210.0f, 118.0f, 1.2f, rgba8(225, 215, 210, 240));
            font::draw_text_shadow(r, "AND POWER UP YOUR SKILLS.", 210.0f, 138.0f, 1.2f, rgba8(225, 215, 210, 240));
            if (std::fmod(elapsed_time, 1.0f) < 0.72f) {
                font::draw_text_shadow(r, "PRESS X OR O TO CONTINUE", 210.0f, 190.0f, 1.25f,
                                       rgba8(255, 222, 132, 250));
            }
            float fade = (state_timer_ < 0.25f) ? (1.0f - state_timer_ / 0.25f) : 0.0f;
            if (fade > 0.01f) {
                r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, static_cast<uint8_t>(fade * 255.0f)));
            }
            break;
        }

        case AppScreen::MissionClear: {
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, 255));
            if (mission_card_.is_valid()) {
                r.draw_textured_rect_2d(mission_card_, 0.0f, 0.0f, 480.0f, 272.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f, rgba8(135, 130, 140, 255));
            }
            r.draw_rect_2d(68.0f, 22.0f, 344.0f, 222.0f, rgba8(8, 4, 10, 178));
            r.draw_rect_2d(68.0f, 66.0f, 344.0f, 3.0f, rgba8(225, 36, 46, 245));
            font::draw_text_centered(r, "MISSION CLEAR", cx, 28.0f, 3.2f, rgba8(245, 198, 72, 255));

            const int secs = static_cast<int>(last_results_.clear_time_sec);
            char time_line[48], style_line[48], orb_line[48];
            std::snprintf(time_line, sizeof(time_line),  "CLEAR TIME   : %02d:%02d", secs / 60, secs % 60);
            std::snprintf(style_line, sizeof(style_line), "BEST STYLE   : %c", rank_char(last_results_.best_style));
            std::snprintf(orb_line, sizeof(orb_line),   "RED ORBS     : %d", last_results_.red_orbs);

            font::draw_text_shadow(r, time_line,  94.0f,  94.0f, 1.85f, rgba8(235, 232, 242, 255));
            font::draw_text_shadow(r, style_line, 94.0f, 128.0f, 1.85f, rgba8(255, 118, 56, 255));
            font::draw_text_shadow(r, orb_line,   94.0f, 162.0f, 1.85f, rgba8(245, 58, 66, 255));
            font::draw_text_centered(r, "PRESS X OR O TO CONTINUE", cx, 218.0f, 1.55f,
                                     rgba8(255, 224, 130, 245));
            break;
        }

        case AppScreen::GameOver: {
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(8, 2, 4, 255));
            if (mission_card_.is_valid()) {
                r.draw_textured_rect_2d(mission_card_, 20.0f, 36.0f, 440.0f, 136.0f,
                                        0.0f, 0.0f, 480.0f, 272.0f);
            } else {
                font::draw_text_centered(r, "YOU ARE DEAD", cx, 78.0f, 3.0f, rgba8(220, 28, 38, 255));
            }
            const char* items[2] = {"RETRY MISSION", "TITLE SCREEN"};
            for (int i = 0; i < 2; ++i) {
                const float iy = 186.0f + i * 26.0f;
                const bool sel = (i == cursor_);
                if (sel) r.draw_rect_2d(140.0f, iy - 4.0f, 200.0f, 20.0f, rgba8(168, 22, 32, 180));
                font::draw_text_centered(r, items[i], cx, iy, 1.5f,
                                         sel ? rgba8(255, 248, 240, 255) : rgba8(180, 174, 190, 220));
            }
            break;
        }

        case AppScreen::DanteShowcase: {
            if (show_ingame_overlay) {
                r.draw_rect_2d(8.0f, 8.0f, 336.0f, 54.0f, rgba8(8, 6, 12, 175));
                char l1[72], l2[72];
                std::snprintf(l1, sizeof(l1), "DANTE SHOWCASE  FPS:%d  STATE:%s",
                              s.fps, s.dante_state);
                std::snprintf(l2, sizeof(l2), "TRIS:%u  ANIMS:%s  GUNS:%s  VRAM:%dKB",
                              static_cast<unsigned>(s.dante_tris),
                              s.anims_ok ? "PS2" : "PROC",
                              s.gun_model_ok ? "OK" : "NO",
                              s.vram_used_kb);
                font::draw_text_shadow(r, l1, 14.0f, 14.0f, 1.2f, rgba8(170, 240, 190, 235));
                font::draw_text_shadow(r, l2, 14.0f, 30.0f, 1.2f, rgba8(235, 220, 175, 235));
                font::draw_text_shadow(r, "L/R:ORBIT  L1+SEL:ZOOM  SEL:PAUSE  TRI/SQ/O",
                                       14.0f, 46.0f, 1.05f, rgba8(190, 186, 208, 225));
            }
            break;
        }

        case AppScreen::Cutscene:
        case AppScreen::InGame:
            break;
    }

    if (flash_ > 0.02f) {
        const uint8_t a = static_cast<uint8_t>(clampf(flash_, 0.0f, 1.0f) * 180.0f);
        r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(255, 220, 220, a));
    }

    r.end_2d();
}

} // namespace dmc
