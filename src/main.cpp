#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <cmath>
#include <cstdint>

#include "audio/audio.hpp"
#include "core/input.hpp"
#include "core/types.hpp"
#include "camera/camera.hpp"
#include "player/dante.hpp"
#include "combat/combat.hpp"
#include "combat/combat_fsm.hpp"
#include "assets/room.hpp"
#include "render/title_menu.hpp"
#include "render/gu_renderer.hpp"
#include "render/hud.hpp"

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

enum class FadeState : uint8_t {
    None = 0,
    FadingOut,
    FadingIn
};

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
    dmc::EnemySystem enemies;
    dmc::LockOnSystem lock_on;
    dmc::StyleTracker style;
    dmc::Hud hud;
    dmc::TitleMenu menu;
    menu.init();

    dmc::VramPoolMark room_vram_mark{};

    auto load_all_dmc1_assets = [&]() {
        dante.release();
        enemies.release();
        room.release();
        menu.release_ui_assets();
        renderer.reset_vram_texture_pool();

        menu.load_ui_assets(renderer);
        dante.load_assets(renderer);
        enemies.load_assets(renderer);
        room_vram_mark = renderer.mark_vram_texture_pool();

        room.load_by_index(0, renderer);
        camera.set_zones(room.cameras(), room.camera_count());
        dante.spawn(room.spawn_pos(), room.spawn_yaw());
        camera.snap_to_player(dante.position());

        audio.load_default_dmc1_clips();
    };

    load_all_dmc1_assets();

    bool show_ingame_overlay = true;
    float showcase_orbit = 0.0f;
    float showcase_dist = 2.65f;

    FadeState fade_state = FadeState::None;
    float fade_alpha = 0.0f;
    int pending_room_idx = 0;
    float door_cooldown = 0.0f;

    dmc::HitstopController hitstop;
    float mission_timer = 0.0f;
    dmc::StyleRank best_style = dmc::StyleRank::D;
    float clear_delay = -1.0f;

    auto start_mission = [&]() {
        if (room.room_index() != 0) {
            // Libera texturas da sala anterior preservando UI/Dante/Inimigos na VRAM
            room.release();
            renderer.restore_vram_texture_pool(room_vram_mark);
            room.load_by_index(0, renderer);
        }
        camera.set_zones(room.cameras(), room.camera_count());
        dante.spawn(room.spawn_pos(), room.spawn_yaw());
        camera.snap_to_player(dante.position());
        enemies.reset_kills();
        enemies.reset_orbs();
        enemies.spawn_for_room(room);
        lock_on.reset();
        style.reset();
        hud.reset(dante.max_hp());

        fade_state = FadeState::FadingIn;
        fade_alpha = 1.0f;
        door_cooldown = 1.2f;
        hitstop.reset();
        mission_timer = 0.0f;
        best_style = dmc::StyleRank::D;
        clear_delay = -1.0f;
        audio.play(dmc::AudioClip::BgmHall);
        menu.set_screen(dmc::AppScreen::InGame);
    };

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

        if (scr != dmc::AppScreen::DanteShowcase && scr != dmc::AppScreen::InGame) {
            const dmc::MenuCommand cmd = menu.update(dt, pad, audio);
            if (cmd == dmc::MenuCommand::ExitApp) {
                break;
            } else if (cmd == dmc::MenuCommand::StartMission) {
                start_mission();
            } else if (cmd == dmc::MenuCommand::EnterShowcase) {
                dante.spawn({0.0f, 0.0f, 0.0f}, 0.0f);
                showcase_orbit = 0.0f;
                showcase_dist = 2.65f;
                menu.set_screen(dmc::AppScreen::DanteShowcase);
            } else if (cmd == dmc::MenuCommand::ReloadAssets) {
                const bool was_paused = (menu.screen() == dmc::AppScreen::Paused);
                lock_on.reset();
                hitstop.reset();
                load_all_dmc1_assets();
                if (was_paused) {
                    enemies.spawn_for_room(room);
                    hud.reset(dante.max_hp());
                }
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
                    if (showcase_dist < 2.0f) showcase_dist = 2.65f;
                    else if (showcase_dist < 3.2f) showcase_dist = 3.80f;
                    else showcase_dist = 1.55f;
                }
                if (pad.is_held(PSP_CTRL_LTRIGGER)) showcase_orbit -= 1.8f * dt;
                if (pad.is_held(PSP_CTRL_RTRIGGER)) showcase_orbit += 1.8f * dt;

                const float cs = std::cos(showcase_orbit);
                const float sn = std::sin(showcase_orbit);
                const float fwd = -pad.move.y;
                const float rgt =  pad.move.x;
                const dmc::Vec2 world_move{
                    rgt * cs - fwd * sn,
                    -rgt * sn - fwd * cs
                };
                dante.update(dt, pad, world_move, nullptr, nullptr, nullptr, audio, false);
            }
        } else {
            // InGame (Missao 1: Sala r100 <-> r101)
            if (pad.is_pressed(PSP_CTRL_START)) {
                audio.play(dmc::AudioClip::MenuMove);
                menu.open_pause(dmc::AppScreen::InGame);
            } else {
                if (pad.is_pressed(PSP_CTRL_SELECT)) {
                    show_ingame_overlay = !show_ingame_overlay;
                }
                if (door_cooldown > 0.0f) door_cooldown -= dt;
                mission_timer += dt;

                if (fade_state == FadeState::FadingOut) {
                    fade_alpha += dt * 3.0f;
                    if (fade_alpha >= 1.0f) {
                        fade_alpha = 1.0f;
                        // Troca de sala restaurando o pool de VRAM antes da nova sala
                        room.release();
                        renderer.restore_vram_texture_pool(room_vram_mark);
                        room.load_by_index(pending_room_idx, renderer);
                        camera.set_zones(room.cameras(), room.camera_count());
                        dante.set_pose(room.spawn_pos(), room.spawn_yaw());
                        camera.snap_to_player(dante.position());
                        enemies.spawn_for_room(room);
                        lock_on.reset();
                        door_cooldown = 1.2f;
                        hitstop.reset();
                        fade_state = FadeState::FadingIn;
                    }
                } else if (fade_state == FadeState::FadingIn) {
                    fade_alpha -= dt * 2.6f;
                    if (fade_alpha <= 0.0f) {
                        fade_alpha = 0.0f;
                        fade_state = FadeState::None;
                    }
                } else if (hitstop.active()) {
                    // Mantem buffer de combo/esquiva responsivo mesmo durante 3-4 frames de hitstop
                    dante.buffer_input(pad);
                    hitstop.tick(dt);
                } else {
                    camera.update(dt, dante.position(), pad.move);
                    const dmc::Vec2 world_move = camera.map_input_to_world_xz(pad.move);

                    lock_on.update(pad.is_held(PSP_CTRL_RTRIGGER), dante.position(), dante.yaw(), enemies);
                    const int hs_frames = dante.update(
                        dt, pad, world_move, &room, &enemies, &style, audio, true, lock_on.target_index()
                    );
                    if (hs_frames > 0) hitstop.trigger_frames(hs_frames);

                    const float dmg = enemies.update(dt, dante.position(), dante.is_invulnerable(), room);
                    if (dmg > 0.0f) {
                        dante.apply_damage(dmg, &style);
                    }
                    enemies.resolve_player_collisions(
                        dante.mutable_position(),
                        dmc::Dante::kBodyRadius,
                        dmc::Dante::kBodyHeight,
                        room
                    );

                    style.update(dt);
                    hud.update(dt, dante.hp(), style.rank());
                    if (static_cast<uint8_t>(style.rank()) > static_cast<uint8_t>(best_style)) {
                        best_style = style.rank();
                    }

                    // Porta para alternar entre r100 e r101 depois de limpar ou explorar
                    if (door_cooldown <= 0.0f) {
                        const int next_r = room.check_door_trigger(dante.position());
                        if (next_r >= 0) {
                            pending_room_idx = next_r;
                            fade_state = FadeState::FadingOut;
                        }
                    }

                    // Mission Clear ao eliminar 5 Marionettes no total
                    if (enemies.total_kills() >= 5) {
                        if (clear_delay < 0.0f) {
                            clear_delay = 1.1f;
                        } else {
                            clear_delay -= dt;
                            if (clear_delay <= 0.0f) {
                                dmc::MissionResults res{};
                                res.clear_time_sec = mission_timer;
                                res.best_style = best_style;
                                res.red_orbs = enemies.red_orbs();
                                audio.stop(dmc::AudioClip::BgmHall);
                                menu.open_mission_clear(res);
                            }
                        }
                    }
                }
            }
        }

        dmc::AssetTelemetry stats{};
        stats.dante_model_ok = dante.model_loaded();
        stats.skin_ok        = dante.skin_loaded();
        stats.anims_ok       = dante.anims_loaded();
        stats.sword_model_ok = dante.sword_loaded();
        stats.gun_model_ok   = dante.gun_loaded();
        stats.enemy_model_ok = enemies.model_loaded();
        stats.room_model_ok  = room.model_loaded();
        stats.room_cfg_ok    = room.cfg_loaded();
        stats.title_voice_ok = audio.is_loaded(dmc::AudioClip::TitleVoice);
        stats.dante_state    = dante.state_name();
        stats.dante_tris     = dante.body_model().total_vertices() / 3u;
        stats.room_tris      = room.model().total_vertices() / 3u;
        stats.vram_used_kb   = static_cast<int>(renderer.vram_stats().used_bytes() / 1024u);
        stats.vram_total_kb  = 2048;
        stats.active_cam     = camera.active_index();
        stats.total_cams     = camera.zone_count();
        stats.fps            = fps_display;

        const dmc::AppScreen rscr = menu.screen();
        if (rscr == dmc::AppScreen::CapcomSplash ||
            rscr == dmc::AppScreen::TitlePressStart ||
            rscr == dmc::AppScreen::TitleMenu ||
            rscr == dmc::AppScreen::MissionIntro ||
            rscr == dmc::AppScreen::AssetStatus ||
            rscr == dmc::AppScreen::MissionClear) {
            renderer.begin_frame(dmc::rgba8(6, 4, 8));
            menu.render_2d(renderer, stats, false, elapsed_time);
            renderer.end_frame();
        } else if (rscr == dmc::AppScreen::DanteShowcase) {
            dmc::RoomLighting studio{};
            studio.fog_color = dmc::rgba8(18, 14, 22);
            studio.fog_near = 9.0f;
            studio.fog_far = 28.0f;
            studio.ambient_color = dmc::rgba8(152, 144, 160);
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
            renderer.set_lighting(studio, elapsed_time, dante.devil_trigger());

            renderer.draw_lines_3d(g_showcase_grid, kStageGridLines * 2);
            dante.render(renderer);

            menu.render_2d(renderer, stats, show_ingame_overlay, elapsed_time);
            renderer.end_frame();
        } else {
            // InGame ou Paused
            const uint32_t bg_col = dante.devil_trigger()
                ? dmc::rgba8(28, 12, 36)
                : room.lighting().fog_color;

            const dmc::Vec3 shake = hitstop.shake_offset();
            renderer.begin_frame(bg_col);
            renderer.set_projection(camera.current_fov(), 0.3f, 60.0f);
            renderer.set_view(camera.current_eye() + shake,
                              camera.current_target() + shake,
                              camera.current_up());

            room.render(renderer, elapsed_time, dante.devil_trigger());
            enemies.render(renderer, lock_on.target_index());
            dante.render(renderer);

            dmc::HudData hd{};
            hd.hp = dante.hp();
            hd.max_hp = dante.max_hp();
            hd.dt_gauge = dante.dt_gauge();
            hd.max_dt = dante.max_dt();
            hd.devil_trigger_active = dante.devil_trigger();
            hd.red_orbs = enemies.red_orbs();
            hd.style_rank = style.rank();
            hd.style_meter = style.meter_percent();
            hd.show_debug = show_ingame_overlay;
            hd.room_index = room.room_index();
            hd.active_cam = camera.active_index();
            hd.total_cams = camera.zone_count();
            hd.cam_dir_locked = camera.is_direction_locked();
            hd.fps = fps_display;
            hd.vram_used_kb = static_cast<int>(renderer.vram_stats().used_bytes() / 1024u);
            hd.ram_tex_count = renderer.vram_stats().ram_fallback_count;
            hd.dante_state = dante.state_name();
            hd.fade_alpha = fade_alpha;
            if (const dmc::Marionette* tgt = enemies.get(lock_on.target_index())) {
                hd.locked_on = true;
                hd.locked_enemy_hp_ratio = tgt->hp / tgt->max_hp;
            }

            hud.render(renderer, hd, elapsed_time);
            if (rscr == dmc::AppScreen::Paused) {
                menu.render_2d(renderer, stats, false, elapsed_time);
            }
            renderer.end_frame();
        }
    }

    menu.release_ui_assets();
    dante.release();
    enemies.release();
    room.release();
    audio.shutdown();
    renderer.shutdown();
    sceKernelExitGame();
    return 0;
}
