#pragma once

#include <cstdint>
#include "core/input.hpp"
#include "gfx/texture.hpp"

namespace dmc {

class AudioEngine;
class Dante;
class GuRenderer;
class Room;

enum class AppScreen : uint8_t {
    TitlePressStart = 0, // Tela titulo original do PS2 (tle_u.tm2) + "PRESS START BUTTON"
    TitleMenu,           // DANTE SHOWCASE (60 FPS) / CASTLE ROOM / ASSET STATUS / EXIT
    AssetStatus,         // Diagnostico de assets reais carregados
    DanteShowcase,       // Estudio 60 FPS focado no Dante real + Force Edge + animacoes
    InGame,              // Sala real r002 + camera fixa + Dante
    Paused               // Menu de pausa (START)
};

enum class MenuCommand : uint8_t {
    None = 0,
    EnterShowcase,
    EnterRoom,
    ReloadAssets,
    ReturnTitle,
    ExitApp
};

struct AssetTelemetry {
    bool dante_model_ok = false;
    bool sword_model_ok = false;
    bool bones_ok = false;
    bool room_model_ok = false;
    bool room_cfg_ok = false;
    bool title_voice_ok = false;
    bool bgm_ok = false;

    const char* dante_state = "IDLE";
    uint32_t dante_tris = 0;
    uint32_t room_tris = 0;
    int vram_used_kb = 0;
    int vram_total_kb = 2048;
    int active_cam = 0;
    int total_cams = 0;
    int fps = 60;
};

class TitleMenu {
public:
    void init();
    void load_ui_assets(GuRenderer& renderer);
    void release_ui_assets();
    bool title_bg_loaded() const { return title_bg_.is_valid(); }

    AppScreen screen() const { return screen_; }
    void open_title();
    void open_pause(AppScreen return_to);
    void set_screen(AppScreen s) { screen_ = s; }

    MenuCommand update(float dt, const InputState& input, AudioEngine& audio);

    void render_2d(GuRenderer& renderer,
                   const AssetTelemetry& stats,
                   bool show_ingame_overlay,
                   float elapsed_time) const;

private:
    AppScreen screen_ = AppScreen::TitlePressStart;
    AppScreen pause_return_ = AppScreen::DanteShowcase;
    int cursor_ = 0;
    float flash_ = 0.0f;
    Texture title_bg_{};
};

} // namespace dmc
