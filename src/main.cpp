#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <cstdint>

#include "core/audio.hpp"
#include "core/input.hpp"
#include "core/types.hpp"
#include "game/camera.hpp"
#include "game/dante.hpp"
#include "game/room.hpp"
#include "game/title_menu.hpp"
#include "gfx/gu_renderer.hpp"

PSP_MODULE_INFO("DMC1_PSP_Port", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

namespace {

volatile bool g_running = true;

int exit_callback(int /*arg1*/, int /*arg2*/, void* /*common*/) {
    g_running = false;
    return 0;
}

int callback_thread(SceSize /*args*/, void* /*argp*/) {
    int cbid = sceKernelCreateCallback("Exit Callback", exit_callback, nullptr);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

void setup_exit_callback() {
    int thid = sceKernelCreateThread("update_thread", callback_thread, 0x11, 0xFA0, 0, nullptr);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, nullptr);
    }
}

} // namespace

int main() {
    // PSP-3001 + ARK-4: clock maximo 333/166 MHz e 64 MB RAM via MEMSIZE=1 + PSP_HEAP_SIZE_KB(-1024)
    scePowerSetClockFrequency(333, 333, 166);
    setup_exit_callback();

    dmc::GuRenderer renderer;
    renderer.init();

    dmc::Input input;
    input.init();

    dmc::AudioEngine audio;
    audio.init();

    dmc::Room room;
    dmc::CameraDirector camera;
    dmc::Dante dante;
    dmc::TitleMenu menu;
    menu.init();

    auto load_all_dmc1_assets = [&]() {
        dante.release();
        room.release();
        menu.release_ui_assets();
        renderer.reset_vram_texture_pool();

        // Carrega Dante real (assets/dante/dante.dmcm), Sala real (r002.fsd) e Tela Titulo real (tle_u.tm2)
        dante.load_assets(renderer);
        room.load("assets/rooms/r000_hall/room.cfg", renderer);
        menu.load_ui_assets(renderer);
        camera.set_zones(room.cameras(), room.camera_count());
        dante.spawn(room.spawn_pos(), room.spawn_yaw());

        audio.load_default_dmc1_clips();
    };

    load_all_dmc1_assets();

    bool show_ingame_overlay = true;
    float elapsed_time = 0.0f;
    int fps_display = 60;
    float fps_accum = 0.0f;
    int fps_frames = 0;

    uint64_t prev_tick = 0;
    sceRtcGetCurrentTick(&prev_tick);
    const float inv_tick_res = 1.0f / static_cast<float>(sceRtcGetTickResolution());

    while (g_running) {
        uint64_t curr_tick = 0;
        sceRtcGetCurrentTick(&curr_tick);
        float dt = static_cast<float>(curr_tick - prev_tick) * inv_tick_res;
        prev_tick = curr_tick;
        dt = dmc::clampf(dt, 0.001f, 0.05f);

        elapsed_time += dt;
        fps_accum += dt;
        ++fps_frames;
        if (fps_accum >= 0.5f) {
            fps_display = static_cast<int>(fps_frames / fps_accum + 0.5f);
            fps_accum = 0.0f;
            fps_frames = 0;
        }

        input.poll();
        const dmc::InputState& pad = input.state();
        const dmc::AppScreen scr = menu.screen();

        if (scr != dmc::AppScreen::InGame) {
            const dmc::MenuCommand cmd = menu.update(dt, pad, audio);
            if (cmd == dmc::MenuCommand::ExitApp) {
                break;
            } else if (cmd == dmc::MenuCommand::EnterRoom) {
                dante.spawn(room.spawn_pos(), room.spawn_yaw());
                audio.play(dmc::AudioClip::BgmHall);
                menu.set_in_game();
            } else if (cmd == dmc::MenuCommand::ReloadAssets) {
                load_all_dmc1_assets();
            } else if (cmd == dmc::MenuCommand::ReturnTitle) {
                audio.stop(dmc::AudioClip::BgmHall);
                menu.open_title();
            }
        } else {
            if (pad.is_pressed(PSP_CTRL_START)) {
                audio.play(dmc::AudioClip::MenuMove);
                menu.open_pause();
            } else {
                if (pad.is_pressed(PSP_CTRL_SELECT)) {
                    show_ingame_overlay = !show_ingame_overlay;
                }
                if (pad.is_pressed(PSP_CTRL_RTRIGGER)) {
                    camera.cycle_manual_camera(1);
                }

                camera.update(dante.position(), pad.move);
                const dmc::Vec2 world_move = camera.map_input_to_world_xz(pad.move);
                dante.update(dt, pad, world_move, room, audio);
            }
        }

        // Telemetria real de VRAM e assets carregados
        dmc::AssetTelemetry stats{};
        stats.dante_model_ok = dante.model_loaded();
        stats.sword_model_ok = dante.sword_loaded();
        stats.room_model_ok  = room.model_loaded();
        stats.room_cfg_ok    = room.cfg_loaded();
        stats.title_voice_ok = audio.is_loaded(dmc::AudioClip::TitleVoice);
        stats.bgm_ok         = audio.is_loaded(dmc::AudioClip::BgmHall);
        stats.dante_tris     = dante.body_model().total_vertices() / 3u;
        stats.room_tris      = room.model().total_vertices() / 3u;
        stats.vram_used_kb   = static_cast<int>(renderer.vram_stats().used_bytes() / 1024u);
        stats.vram_total_kb  = 2048;
        stats.active_cam     = camera.active_index();
        stats.total_cams     = camera.zone_count();
        stats.fps            = fps_display;

        // Renderizacao 3D + 2D
        const dmc::AppScreen rscr = menu.screen();
        if (rscr == dmc::AppScreen::TitlePressStart ||
            rscr == dmc::AppScreen::TitleMenu ||
            rscr == dmc::AppScreen::AssetStatus) {
            menu.render_title_3d(renderer, room, dante, elapsed_time);
            menu.render_2d(renderer, stats, false, elapsed_time);
            renderer.end_frame();
        } else {
            const dmc::CameraZone& zone = camera.active_zone();
            renderer.begin_frame(room.lighting().fog_color);
            renderer.set_projection(zone.fov_deg, 0.3f, 60.0f);
            renderer.set_view(zone.position, zone.target, zone.up);

            room.render(renderer);
            dante.render(renderer);

            menu.render_2d(renderer, stats, show_ingame_overlay, elapsed_time);
            renderer.end_frame();
        }
    }

    menu.release_ui_assets();
    dante.release();
    room.release();
    audio.shutdown();
    renderer.shutdown();
    sceKernelExitGame();
    return 0;
}
