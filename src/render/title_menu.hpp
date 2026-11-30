#pragma once

#include <cstdint>
#include "core/input.hpp"
#include "render/hud.hpp"
#include "assets/texture.hpp"

namespace dmc {

class AudioEngine;
class GuRenderer;

enum class AppScreen : uint8_t {
    CapcomSplash = 0,    // Logo Capcom original do PS2 (capcom.tm2)
    TitlePressStart,     // Tela titulo original do PS2 (tle_u.tm2) + "PRESS START BUTTON"
    TitleMenu,           // NEW GAME (MISSION 1) / DANTE SHOWCASE (60 FPS) / ASSET STATUS / EXIT
    MissionIntro,        // Cartao PS2 "MISSION 1 - CURSE OF THE BLOODY PUPPETS"
    AssetStatus,         // Diagnostico completo de assets reais
    DanteShowcase,       // Estudio 60 FPS focado no Dante + Force Edge + Ebony & Ivory
    InGame,              // Sala real r100 <-> r101 + Marionettes + HUD PS2
    Paused,              // START durante gameplay
    MissionClear         // Tela de resultados PS2 (Time, Style, Red Orbs)
};

enum class MenuCommand : uint8_t {
    None = 0,
    StartMission,
    EnterShowcase,
    ReloadAssets,
    ReturnTitle,
    ExitApp
};

struct AssetTelemetry {
    bool dante_model_ok = false;
    bool skin_ok = false;
    bool anims_ok = false;
    bool sword_model_ok = false;
    bool gun_model_ok = false;
    bool enemy_model_ok = false;
    bool room_model_ok = false;
    bool room_cfg_ok = false;
    bool title_voice_ok = false;

    const char* dante_state = "IDLE";
    uint32_t dante_tris = 0;
    uint32_t room_tris = 0;
    int vram_used_kb = 0;
    int vram_total_kb = 2048;
    int active_cam = 0;
    int total_cams = 0;
    int fps = 60;
};

struct MissionResults {
    float clear_time_sec = 0.0f;
    StyleRank best_style = StyleRank::D;
    int red_orbs = 0;
};

class TitleMenu {
public:
    TitleMenu() = default;
    ~TitleMenu() { release_ui_assets(); }

    TitleMenu(const TitleMenu&) = delete;
    TitleMenu& operator=(const TitleMenu&) = delete;

    void init();
    void load_ui_assets(GuRenderer& renderer);
    void release_ui_assets();

    AppScreen screen() const { return screen_; }
    void open_title();
    void open_mission_intro();
    void open_pause(AppScreen return_to);
    void open_mission_clear(const MissionResults& results);
    void set_screen(AppScreen s) { screen_ = s; }

    MenuCommand update(float dt, const InputState& input, AudioEngine& audio);

    void render_2d(GuRenderer& renderer,
                   const AssetTelemetry& stats,
                   bool show_ingame_overlay,
                   float elapsed_time) const;

private:
    AppScreen screen_ = AppScreen::CapcomSplash;
    AppScreen pause_return_ = AppScreen::InGame;
    int cursor_ = 0;
    float state_timer_ = 0.0f;
    float flash_ = 0.0f;
    Texture capcom_bg_{};
    Texture title_bg_{};
    MissionResults last_results_{};
};

} // namespace dmc
