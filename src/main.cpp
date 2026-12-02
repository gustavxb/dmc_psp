#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "audio/audio.hpp"
#include "core/input.hpp"
#include "core/types.hpp"
#include "camera/camera.hpp"
#include "player/dante.hpp"
#include "combat/combat.hpp"
#include "combat/combat_fsm.hpp"
#include "cutscene/cutscene.hpp"
#include "assets/room.hpp"
#include "render/title_menu.hpp"
#include "render/gu_renderer.hpp"
#include "render/hud.hpp"
#include "render/font.hpp"
#include "story/mission.hpp"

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

enum class FadeState : uint8_t {
    None = 0,
    FadingOut,
    FadingIn
};

} // namespace

int main() {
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
    dmc::EnemySystem enemies;
    dmc::LockOnSystem lock_on;
    dmc::StyleTracker style;
    dmc::Hud hud;
    dmc::CutsceneManager cutscenes;
    dmc::TitleMenu menu;
    menu.init();

    dmc::VramPoolMark room_vram_mark{};

    auto load_all_dmc1_assets = [&]() {
        cutscenes.stop(audio);
        dante.release();
        enemies.release();
        room.release();
        hud.release();
        menu.release_ui_assets();
        renderer.reset_vram_texture_pool();

        menu.load_ui_assets(renderer);
        hud.load_assets(renderer);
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
    bool pending_has_spawn = false;
    dmc::Vec3 pending_spawn{};
    float pending_yaw = 0.0f;
    float door_cooldown = 0.0f;

    dmc::HitstopController hitstop;
    float mission_timer = 0.0f;
    dmc::StyleRank best_style = dmc::StyleRank::D;
    float clear_delay = -1.0f;

    int current_mission = 1;
    bool seal_broken = false;
    bool has_rusty_key = false;
    bool first_red_orb_shown = false;
    bool r11c_cleared = false;
    bool r11b_cleared = false;
    bool prev_had_enemies = false;
    bool near_door = false;
    bool near_key = false;
    char hud_msg[72] = "";
    float hud_msg_timer = 0.0f;

    auto set_hud_msg = [&](const char* msg, float dur = 2.5f) {
        std::snprintf(hud_msg, sizeof(hud_msg), "%s", msg);
        hud_msg_timer = dur;
    };

    // MISSION_1_GAMEPLAY: carrega R121 (Exterior do Castelo) APOS cutscenes + card
    auto begin_gameplay = [&]() {
        menu.release_mission_card();
        cutscenes.stop(audio);
        const dmc::MissionConfig& mc = dmc::mission_config(current_mission);
        room.release();
        renderer.restore_vram_texture_pool(room_vram_mark);
        room.load_by_index(mc.first_room, renderer);
        camera.set_zones(room.cameras(), room.camera_count());
        dante.spawn(room.spawn_pos(), room.spawn_yaw());
        camera.snap_to_player(dante.position());
        enemies.reset_kills();
        enemies.reset_orbs();
        enemies.spawn_for_room(room, false, false);
        lock_on.reset();
        style.reset();
        hud.reset(dante.max_hp());

        fade_state = FadeState::FadingIn;
        fade_alpha = 1.0f;
        pending_has_spawn = false;
        door_cooldown = 1.2f;
        hitstop.reset();
        mission_timer = 0.0f;
        best_style = dmc::StyleRank::D;
        clear_delay = -1.0f;
        seal_broken = false;
        has_rusty_key = false;
        first_red_orb_shown = false;
        r11c_cleared = false;
        r11b_cleared = false;
        prev_had_enemies = false;
        near_door = false;
        near_key = false;
        hud_msg[0] = '\0';
        hud_msg_timer = 0.0f;
        audio.set_battle_music(false);
        audio.play(dmc::AudioClip::BgmHall);
        menu.set_screen(dmc::AppScreen::InGame);
    };

    // MISSION_START_SCREEN: card real extraido da ISO; se o arquivo faltar, nao inventa tela
    auto show_mission_card = [&](int id) {
        if (menu.open_mission_card(renderer, id)) {
            audio.play(dmc::AudioClip::MenuConfirm);
        } else if (dmc::mission_config(id).playable) {
            begin_gameplay();
        } else {
            menu.open_title();
        }
    };

    // Carrega o escritorio real R00D.FSD e inicia a cena in-engine Dante vs Trish
    auto start_office_fight_cutscene = [&]() -> bool {
        room.release();
        renderer.restore_vram_texture_pool(room_vram_mark);
        room.load("assets/rooms/r00d_office/room.cfg", renderer);
        if (!room.model_loaded()) {
            room.release();
            renderer.restore_vram_texture_pool(room_vram_mark);
            return false;
        }
        dante.spawn(room.spawn_pos(), room.spawn_yaw());
        if (cutscenes.start(dmc::CutsceneId::TrishOfficeFight, audio, &renderer)) {
            return true;
        }
        room.release();
        renderer.restore_vram_texture_pool(room_vram_mark);
        return false;
    };

    // TITLE (NEW GAME) -> Sparda -> TrishOffice -> TrishOfficeFight (R00D) -> MalletArrival -> Mission 1 Card -> R121
    auto start_mission = [&]() {
        current_mission = 1;
        // Libera a geometria 3D da sala antes das cutscenes (RAM/VRAM limpas)
        room.release();
        renderer.restore_vram_texture_pool(room_vram_mark);
        audio.stop_bgm_stream();
        lock_on.reset();
        hitstop.reset();
        if (cutscenes.start(dmc::CutsceneId::SpardaPrologue, audio) ||
            cutscenes.start(dmc::CutsceneId::TrishOffice, audio) ||
            start_office_fight_cutscene() ||
            cutscenes.start(dmc::CutsceneId::MalletArrival, audio)) {
            menu.set_screen(dmc::AppScreen::Cutscene);
        } else {
            show_mission_card(current_mission);
        }
    };

    int attract_demo_idx = 0;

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

        if (scr == dmc::AppScreen::Cutscene) {
            const dmc::CutsceneId cid = cutscenes.active_id();
            if (!cutscenes.update(dt, pad, dante, audio)) {
                // Encadeia SpardaPrologue -> TrishOffice -> TrishOfficeFight (R00D) -> MalletArrival -> Mission 1 Card
                if (cid == dmc::CutsceneId::TitleIntro ||
                    cid == dmc::CutsceneId::DemoAttract0 ||
                    cid == dmc::CutsceneId::DemoAttract1) {
                    menu.open_title();
                } else if (cid == dmc::CutsceneId::SpardaPrologue &&
                    (cutscenes.start(dmc::CutsceneId::TrishOffice, audio) ||
                     start_office_fight_cutscene() ||
                     cutscenes.start(dmc::CutsceneId::MalletArrival, audio))) {
                } else if (cid == dmc::CutsceneId::TrishOffice &&
                           (start_office_fight_cutscene() ||
                            cutscenes.start(dmc::CutsceneId::MalletArrival, audio))) {
                } else if (cid == dmc::CutsceneId::TrishOfficeFight) {
                    // Libera R00D.FSD e restaura VRAM antes de MalletArrival / Mission 1 Card
                    room.release();
                    renderer.restore_vram_texture_pool(room_vram_mark);
                    if (!cutscenes.start(dmc::CutsceneId::MalletArrival, audio)) {
                        show_mission_card(current_mission);
                    }
                } else if (cid == dmc::CutsceneId::SpardaPrologue ||
                           cid == dmc::CutsceneId::TrishOffice ||
                           cid == dmc::CutsceneId::MalletArrival) {
                    show_mission_card(current_mission);
                } else {
                    // Retorno de panoramica in-engine (MarionetteAwaken em R11C)
                    dante.set_pose(dante.position(), dante.yaw());
                    camera.snap_to_player(dante.position());
                    fade_state = FadeState::FadingIn;
                    fade_alpha = 1.0f;
                    audio.set_battle_music(enemies.alive_count() > 0);
                    audio.play(dmc::AudioClip::BgmHall);
                    menu.set_screen(dmc::AppScreen::InGame);
                }
            }
        } else if (scr != dmc::AppScreen::DanteShowcase && scr != dmc::AppScreen::InGame) {
            const dmc::MenuCommand cmd = menu.update(dt, pad, audio);
            if (cmd == dmc::MenuCommand::ExitApp) {
                break;
            } else if (cmd == dmc::MenuCommand::PlayTitleIntro) {
                audio.stop_bgm_stream();
                if (cutscenes.start(dmc::CutsceneId::TitleIntro, audio)) {
                    menu.set_screen(dmc::AppScreen::Cutscene);
                } else {
                    menu.open_title();
                }
            } else if (cmd == dmc::MenuCommand::PlayAttractDemo) {
                audio.stop_bgm_stream();
                const dmc::CutsceneId demo_id = (attract_demo_idx == 0)
                    ? dmc::CutsceneId::DemoAttract0
                    : dmc::CutsceneId::DemoAttract1;
                const dmc::CutsceneId alt_id = (attract_demo_idx == 0)
                    ? dmc::CutsceneId::DemoAttract1
                    : dmc::CutsceneId::DemoAttract0;
                attract_demo_idx ^= 1;
                if (cutscenes.start(demo_id, audio) || cutscenes.start(alt_id, audio)) {
                    menu.set_screen(dmc::AppScreen::Cutscene);
                }
            } else if (cmd == dmc::MenuCommand::StartMission) {
                start_mission();
            } else if (cmd == dmc::MenuCommand::MissionCardDone) {
                menu.release_mission_card();
                if (dmc::mission_config(current_mission).playable) {
                    begin_gameplay();
                } else {
                    menu.open_title();  // mapa real desta missao ainda nao extraido
                }
            } else if (cmd == dmc::MenuCommand::MissionClearDone) {
                current_mission = (current_mission < dmc::kMissionCount) ? current_mission + 1 : 1;
                show_mission_card(current_mission);
            } else if (cmd == dmc::MenuCommand::RetryMission) {
                begin_gameplay();
            } else if (cmd == dmc::MenuCommand::EnterShowcase) {
                dante.spawn({0.0f, 0.0f, 0.0f}, 0.0f);
                showcase_orbit = 0.0f;
                showcase_dist = 2.65f;
                menu.set_screen(dmc::AppScreen::DanteShowcase);
            } else if (cmd == dmc::MenuCommand::ReloadAssets) {
                const bool was_paused = (menu.screen() == dmc::AppScreen::Paused);
                const int prev_room = room.room_index();
                const dmc::Vec3 prev_pos = dante.position();
                const float prev_yaw = dante.yaw();
                lock_on.reset();
                hitstop.reset();
                load_all_dmc1_assets();
                if (was_paused) {
                    if (prev_room != 0) {
                        room.release();
                        renderer.restore_vram_texture_pool(room_vram_mark);
                        room.load_by_index(prev_room, renderer);
                        camera.set_zones(room.cameras(), room.camera_count());
                    }
                    dante.set_pose(prev_pos, prev_yaw);
                    camera.snap_to_player(dante.position());
                    const bool spawn_enemies =
                        (prev_room == 4) ? (has_rusty_key && !r11c_cleared) :
                        (prev_room == 5) ? !r11b_cleared : false;
                    const bool spawn_key = (prev_room == 4) && !has_rusty_key;
                    enemies.spawn_for_room(room, spawn_enemies, spawn_key);
                    audio.set_battle_music(enemies.alive_count() > 0);
                    audio.play(dmc::AudioClip::BgmHall);
                    hud.reset(dante.max_hp());
                }
            } else if (cmd == dmc::MenuCommand::ReturnTitle) {
                audio.stop_bgm_stream();
                audio.stop(dmc::AudioClip::BgmHall);
                menu.open_title();
            }
        } else if (scr == dmc::AppScreen::DanteShowcase) {
            const bool pause_req = pad.is_pressed(PSP_CTRL_START) ||
                                   (pad.is_pressed(PSP_CTRL_SELECT) && !pad.is_held(PSP_CTRL_LTRIGGER));
            if (pause_req) {
                audio.play(dmc::AudioClip::MenuMove);
                menu.open_pause(dmc::AppScreen::DanteShowcase);
            } else {
                if (pad.is_pressed(PSP_CTRL_SELECT) && pad.is_held(PSP_CTRL_LTRIGGER)) {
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
            // InGame (Missao 1 canonica: R121 <-> R100 <-> R101 <-> R103 <-> R11C <-> R11B)
            const bool pause_req = pad.is_pressed(PSP_CTRL_START) ||
                                   (pad.is_pressed(PSP_CTRL_SELECT) && !pad.is_held(PSP_CTRL_LTRIGGER));
            if (pause_req) {
                audio.play(dmc::AudioClip::MenuMove);
                menu.open_pause(dmc::AppScreen::InGame);
            } else {
                if (pad.is_pressed(PSP_CTRL_SELECT) && pad.is_held(PSP_CTRL_LTRIGGER)) {
                    show_ingame_overlay = !show_ingame_overlay;
                }
                if (door_cooldown > 0.0f) door_cooldown -= dt;
                if (hud_msg_timer > 0.0f) hud_msg_timer -= dt;
                mission_timer += dt;

                if (fade_state == FadeState::FadingOut) {
                    fade_alpha += dt * 3.0f;
                    if (fade_alpha >= 1.0f) {
                        fade_alpha = 1.0f;
                        // Troca de sala restaurando 100% o pool de VRAM antes da nova sala
                        room.release();
                        renderer.restore_vram_texture_pool(room_vram_mark);
                        room.load_by_index(pending_room_idx, renderer);
                        camera.set_zones(room.cameras(), room.camera_count());
                        const dmc::Vec3 sp = pending_has_spawn ? pending_spawn : room.spawn_pos();
                        const float sy = pending_has_spawn ? pending_yaw : room.spawn_yaw();
                        dante.set_pose(sp, sy);
                        camera.snap_to_player(dante.position());

                        const bool spawn_enemies =
                            (pending_room_idx == 4) ? (has_rusty_key && !r11c_cleared) :
                            (pending_room_idx == 5) ? !r11b_cleared : false;
                        const bool spawn_key = (pending_room_idx == 4) && !has_rusty_key;
                        enemies.spawn_for_room(room, spawn_enemies, spawn_key);
                        prev_had_enemies = (enemies.alive_count() > 0);
                        audio.set_battle_music(prev_had_enemies);
                        lock_on.reset();
                        pending_has_spawn = false;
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

                    const float dmg = enemies.update(dt, dante.position(), dante.is_invulnerable(), room, &audio);
                    if (dmg > 0.0f) {
                        dante.apply_damage(dmg, &style);
                        if (dante.is_dead()) {
                            audio.stop_bgm_stream();
                            audio.stop(dmc::AudioClip::BgmHall);
                            menu.open_game_over(renderer);
                        }
                    }

                    if (!dante.is_dead()) {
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

                        // Tela classica ao coletar o PRIMEIRO Red Orb da campanha (0 bytes de VRAM)
                        if (!first_red_orb_shown && enemies.red_orbs() > 0 && fade_state == FadeState::None) {
                            first_red_orb_shown = true;
                            hitstop.reset();
                            lock_on.reset();
                            audio.play(dmc::AudioClip::MenuConfirm);
                            menu.open_first_red_orb(renderer);
                        }

                        // Monitora estado do combate para musica e liberacao da sala
                        const int alive = enemies.alive_count();
                        if (prev_had_enemies && alive == 0) {
                            if (room.room_index() == 4) r11c_cleared = true;
                            if (room.room_index() == 5) r11b_cleared = true;
                            audio.set_battle_music(false);
                            set_hud_msg("THE EVIL SEAL IS BROKEN!", 2.4f);
                        }
                        prev_had_enemies = (alive > 0);

                        const bool interact = pad.is_pressed(PSP_CTRL_CROSS) || pad.is_pressed(PSP_CTRL_CIRCLE);
                        near_key = enemies.is_near_key(dante.position());
                        if (enemies.try_collect_key(dante.position(), interact)) {
                            has_rusty_key = true;
                            audio.play(dmc::AudioClip::DevilTrigger);
                            enemies.trigger_room_ambush(room);
                            prev_had_enemies = (enemies.alive_count() > 0);
                            audio.set_battle_music(true);
                            set_hud_msg("ACQUIRED RUSTY KEY!", 2.8f);
                            hitstop.reset();
                            lock_on.reset();
                            if (cutscenes.start(dmc::CutsceneId::MarionetteAwaken, audio)) {
                                menu.set_screen(dmc::AppScreen::Cutscene);
                            }
                        }

                        // Portas: X ou O perto da porta. Verifica selo de Red Orbs, Rusty Key ou inimigos vivos
                        const int di = room.check_door_trigger(dante.position());
                        near_door = (di >= 0) && clear_delay < 0.0f && !near_key;
                        if (near_door && door_cooldown <= 0.0f && fade_state == FadeState::None && interact) {
                            const dmc::DoorTrigger& dr = room.door(di);
                            bool blocked = false;
                            if (dr.requires_clear && enemies.alive_count() > 0) {
                                blocked = true;
                                set_hud_msg("SEALED BY EVIL - DEFEAT ALL PUPPETS", 2.4f);
                                audio.play(dmc::AudioClip::MenuMove);
                            } else if (dr.requires_key && !has_rusty_key) {
                                blocked = true;
                                set_hud_msg("LOCKED - A RUSTY KEY MAY HELP", 2.4f);
                                audio.play(dmc::AudioClip::MenuMove);
                            } else if (dr.seal_orbs > 0 && !seal_broken) {
                                if (enemies.red_orbs() >= dr.seal_orbs) {
                                    enemies.spend_orbs(dr.seal_orbs);
                                    seal_broken = true;
                                    audio.play(dmc::AudioClip::DevilTrigger);
                                    set_hud_msg("SEAL BROKEN!", 2.0f);
                                } else {
                                    blocked = true;
                                    char smsg[64];
                                    std::snprintf(smsg, sizeof(smsg), "SEALED - NEED %d RED ORBS", dr.seal_orbs);
                                    set_hud_msg(smsg, 2.5f);
                                    audio.play(dmc::AudioClip::MenuMove);
                                }
                            }

                            if (!blocked) {
                                audio.play(dmc::AudioClip::MenuConfirm);
                                if (dr.mission_end) {
                                    clear_delay = 1.0f;
                                } else {
                                    pending_room_idx = dr.target_room_idx;
                                    pending_has_spawn = dr.has_target_spawn;
                                    pending_spawn = dr.target_spawn;
                                    pending_yaw = dr.target_yaw;
                                    fade_state = FadeState::FadingOut;
                                }
                            }
                        }

                        // MISSION_CLEAR_SCREEN ao abrir a porta final da Missao 1 (R11B)
                        if (clear_delay >= 0.0f) {
                            clear_delay -= dt;
                            if (clear_delay <= 0.0f) {
                                dmc::MissionResults res{};
                                res.clear_time_sec = mission_timer;
                                res.best_style = best_style;
                                res.red_orbs = enemies.red_orbs();
                                audio.stop_bgm_stream();
                                audio.stop(dmc::AudioClip::BgmHall);
                                menu.open_mission_clear(renderer, res);
                                clear_delay = -1.0f;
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
        if (rscr == dmc::AppScreen::Cutscene) {
            renderer.begin_frame(dmc::rgba8(0, 0, 0));
            cutscenes.render(renderer, room, dante, enemies, elapsed_time);
            renderer.end_frame();
        } else if (rscr == dmc::AppScreen::CapcomSplash ||
            rscr == dmc::AppScreen::TitlePressStart ||
            rscr == dmc::AppScreen::TitleMenu ||
            rscr == dmc::AppScreen::MissionIntro ||
            rscr == dmc::AppScreen::AssetStatus ||
            rscr == dmc::AppScreen::FirstRedOrb ||
            rscr == dmc::AppScreen::MissionClear ||
            rscr == dmc::AppScreen::GameOver) {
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
            renderer.set_projection(camera.current_fov(), 0.35f, 110.0f);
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
            hd.dante_state = dante.state_name();
            hd.fade_alpha = fade_alpha;
            if (const dmc::Marionette* tgt = enemies.get(lock_on.target_index())) {
                hd.locked_on = true;
                hd.locked_enemy_hp_ratio = tgt->hp / tgt->max_hp;
            }

            hud.render(renderer, hd, elapsed_time);
            if (rscr == dmc::AppScreen::InGame && (near_door || near_key || hud_msg_timer > 0.0f)) {
                renderer.begin_2d();
                if (hud_msg_timer > 0.0f) {
                    dmc::font::draw_text_centered(renderer, hud_msg, 240.0f, 196.0f, 1.35f, dmc::rgba8(255, 118, 96, 255));
                } else if (near_key) {
                    dmc::font::draw_text_centered(renderer, "X OR O: TAKE RUSTY KEY", 240.0f, 196.0f, 1.3f, dmc::rgba8(255, 224, 128, 255));
                } else {
                    dmc::font::draw_text_centered(renderer, "X OR O: OPEN", 240.0f, 196.0f, 1.3f, dmc::rgba8(255, 232, 150, 255));
                }
                renderer.end_2d();
            }
            if (rscr == dmc::AppScreen::Paused) {
                menu.render_2d(renderer, stats, false, elapsed_time);
            }
            renderer.end_frame();
        }
    }

    cutscenes.stop(audio);
    hud.release();
    menu.release_ui_assets();
    dante.release();
    enemies.release();
    room.release();
    audio.shutdown();
    renderer.shutdown();
    sceKernelExitGame();
    return 0;
}
