#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <cmath>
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

// Grade minima de chao para o modo DANTE SHOWCASE (60 FPS)
constexpr int kStageGridHalf = 5;
constexpr int kStageGridLines = (kStageGridHalf * 2 + 1) * 2;
alignas(16) dmc::LineVertex g_showcase_grid[kStageGridLines * 2];

void init_showcase_grid() {
    int idx = 0;
    for (int i = -kStageGridHalf; i <= kStageGridHalf; ++i) {
        const float f = static_cast<float>(i);
        const uint32_t col = (i == 0) ? dmc::rgba8(165, 36, 44) : dmc::rgba8(48, 44, 58);
        g_showcase_grid[idx++] = {col, f, 0.0f, static_cast<float>(-kStageGridHalf)};
        g_showcase_grid[idx++] = {col, f, 0.0f, static_cast<float>( kStageGridHalf)};
        g_showcase_grid[idx++] = {col, static_cast<float>(-kStageGridHalf), 0.0f, f};
        g_showcase_grid[idx++] = {col, static_cast<float>( kStageGridHalf), 0.0f, f};
    }
    sceKernelDcacheWritebackRange(g_showcase_grid, sizeof(g_showcase_grid));
}

} // namespace

int main() {
    scePowerSetClockFrequency(333, 333, 166);
    setup_exit_callback();
    init_showcase_grid();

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

        dante.load_assets(renderer);
        room.load("assets/rooms/r000_hall/room.cfg", renderer);
        menu.load_ui_assets(renderer);
        camera.set_zones(room.cameras(), room.camera_count());
        dante.spawn({0.0f, 0.0f, 0.0f}, 0.0f);

        audio.load_default_dmc1_clips();
    };

    load_all_dmc1_assets();

    bool show_ingame_overlay = true;
    float showcase_orbit = 0.0f;
    float showcase_dist = 2.65f;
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

        if (scr == dmc::AppScreen::TitlePressStart ||
            scr == dmc::AppScreen::TitleMenu ||
            scr == dmc::AppScreen::AssetStatus ||
            scr == dmc::AppScreen::Paused) {
            const dmc::MenuCommand cmd = menu.update(dt, pad, audio);
            if (cmd == dmc::MenuCommand::ExitApp) {
                break;
            } else if (cmd == dmc::MenuCommand::EnterShowcase) {
                dante.spawn({0.0f, 0.0f, 0.0f}, 0.0f);
                showcase_orbit = 0.0f;
                showcase_dist = 2.65f;
                menu.set_screen(dmc::AppScreen::DanteShowcase);
            } else if (cmd == dmc::MenuCommand::EnterRoom) {
                dante.spawn(room.spawn_pos(), room.spawn_yaw());
                audio.play(dmc::AudioClip::BgmHall);
                menu.set_screen(dmc::AppScreen::InGame);
            } else if (cmd == dmc::MenuCommand::ReloadAssets) {
                load_all_dmc1_assets();
            } else if (cmd == dmc::MenuCommand::ReturnTitle) {
                audio.stop(dmc::AudioClip::BgmHall);
                menu.open_title();
            }
        } else if (scr == dmc::AppScreen::DanteShowcase) {
            if (pad.is_pressed(PSP_CTRL_START)) {
                audio.play(dmc::AudioClip::MenuMove);
                menu.open_pause(dmc::AppScreen::DanteShowcase);
            } else {
                if (pad.is_pressed(PSP_CTRL_SELECT)) {
                    // Alterna zoom Close-Up (1.55m) / Corpo Inteiro (2.65m) / Amplo (3.8m)
                    if (showcase_dist < 2.0f) showcase_dist = 2.65f;
                    else if (showcase_dist < 3.2f) showcase_dist = 3.80f;
                    else showcase_dist = 1.55f;
                }
                if (pad.is_held(PSP_CTRL_LTRIGGER)) showcase_orbit -= 1.8f * dt;
                if (pad.is_held(PSP_CTRL_RTRIGGER)) showcase_orbit += 1.8f * dt;

                // Movimento relativo a camera orbital do Showcase
                const float cs = std::cos(showcase_orbit);
                const float sn = std::sin(showcase_orbit);
                const float fwd = -pad.move.y;
                const float rgt =  pad.move.x;
                const dmc::Vec2 world_move{
                    rgt * cs - fwd * sn,
                    -rgt * sn - fwd * cs
                };
                dante.update(dt, pad, world_move, nullptr, audio);
            }
        } else {
            // InGame (Sala r002)
            if (pad.is_pressed(PSP_CTRL_START)) {
                audio.play(dmc::AudioClip::MenuMove);
                menu.open_pause(dmc::AppScreen::InGame);
            } else {
                if (pad.is_pressed(PSP_CTRL_SELECT)) {
                    show_ingame_overlay = !show_ingame_overlay;
                }
                if (pad.is_pressed(PSP_CTRL_RTRIGGER)) {
                    camera.cycle_manual_camera(1);
                }
                camera.update(dante.position(), pad.move);
                const dmc::Vec2 world_move = camera.map_input_to_world_xz(pad.move);
                dante.update(dt, pad, world_move, &room, audio);
            }
        }

        dmc::AssetTelemetry stats{};
        stats.dante_model_ok = dante.model_loaded();
        stats.sword_model_ok = dante.sword_loaded();
        stats.bones_ok       = dante.bones_loaded();
        stats.room_model_ok  = room.model_loaded();
        stats.room_cfg_ok    = room.cfg_loaded();
        stats.title_voice_ok = audio.is_loaded(dmc::AudioClip::TitleVoice);
        stats.bgm_ok         = audio.is_loaded(dmc::AudioClip::BgmHall);
        stats.dante_state    = dante.state_name();
        stats.dante_tris     = dante.body_model().total_vertices() / 3u;
        stats.room_tris      = room.model().total_vertices() / 3u;
        stats.vram_used_kb   = static_cast<int>(renderer.vram_stats().used_bytes() / 1024u);
        stats.vram_total_kb  = 2048;
        stats.active_cam     = camera.active_index();
        stats.total_cams     = camera.zone_count();
        stats.fps            = fps_display;

        const dmc::AppScreen rscr = menu.screen();
        if (rscr == dmc::AppScreen::TitlePressStart ||
            rscr == dmc::AppScreen::TitleMenu ||
            rscr == dmc::AppScreen::AssetStatus) {
            renderer.begin_frame(dmc::rgba8(8, 6, 12));
            menu.render_2d(renderer, stats, false, elapsed_time);
            renderer.end_frame();
        } else if (rscr == dmc::AppScreen::DanteShowcase ||
                   (rscr == dmc::AppScreen::Paused && stats.fps >= 0 && !room.model_loaded())) {
            // Estudio 60 FPS iluminado para inspecao do Dante real + Force Edge
            dmc::RoomLighting studio{};
            studio.fog_color = dmc::rgba8(18, 14, 22);
            studio.fog_near = 9.0f;
            studio.fog_far = 28.0f;
            studio.ambient_color = dmc::rgba8(145, 138, 152);
            studio.light0_pos = {std::sin(showcase_orbit + 0.6f) * 3.0f, 2.8f, std::cos(showcase_orbit + 0.6f) * 3.0f};
            studio.light0_diffuse = dmc::rgba8(255, 240, 225);
            studio.light1_dir = {-0.5f, 0.7f, -0.5f};
            studio.light1_diffuse = dmc::rgba8(145, 165, 225);

            const dmc::Vec3 dp = dante.position();
            const float target_y = (showcase_dist < 2.0f) ? (dp.y + 1.35f) : (dp.y + 0.95f);
            const dmc::Vec3 eye{
                dp.x + std::sin(showcase_orbit) * showcase_dist,
                dp.y + (showcase_dist < 2.0f ? 1.48f : 1.45f),
                dp.z + std::cos(showcase_orbit) * showcase_dist
            };

            renderer.begin_frame(studio.fog_color);
            renderer.set_projection(48.0f, 0.25f, 40.0f);
            renderer.set_view(eye, {dp.x, target_y, dp.z}, {0.0f, 1.0f, 0.0f});
            renderer.set_lighting(studio);

            renderer.draw_lines_3d(g_showcase_grid, kStageGridLines * 2);
            dante.render(renderer);

            menu.render_2d(renderer, stats, show_ingame_overlay, elapsed_time);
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
