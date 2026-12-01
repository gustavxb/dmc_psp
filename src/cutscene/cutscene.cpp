#include "cutscene/cutscene.hpp"

#include <csetjmp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <pspjpeg.h>
#include <pspkernel.h>
#include <psprtc.h>
#include <psputility_avmodules.h>
#include "assets/room.hpp"
#include "combat/combat.hpp"
#include "render/font.hpp"
#include "render/gu_renderer.hpp"

extern "C" {
#include <jpeglib.h>
}

namespace dmc {

namespace {

constexpr int kTexStride = 512;
constexpr int kTexAllocHeight = 274; // 272 + 2 linhas de guarda para GU_LINEAR
constexpr float kFadeInDur = 0.38f;
constexpr float kFadeOutDur = 0.34f;

SceUID open_asset_ro(const char* rel_path) {
    char full[280];
    std::snprintf(full, sizeof(full), "host0:/%.255s", rel_path);
    SceUID fd = sceIoOpen(full, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    return sceIoOpen(rel_path, PSP_O_RDONLY, 0);
}

const char* slug_for_cutscene(CutsceneId id) {
    switch (id) {
        case CutsceneId::SpardaPrologue: return "sparda_prologue";
        case CutsceneId::TrishOffice:    return "trish_office";
        case CutsceneId::MalletArrival:  return "mallet_arrival";
        default:                         return "";
    }
}

struct JpegSafeErr {
    jpeg_error_mgr pub;
    jmp_buf env;
};

void jpeg_safe_error_exit(j_common_ptr cinfo) {
    auto* myerr = reinterpret_cast<JpegSafeErr*>(cinfo->err);
    std::longjmp(myerr->env, 1);
}

uint16_t pack_bgr565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(
        ((static_cast<uint16_t>(b) >> 3) << 11) |
        ((static_cast<uint16_t>(g) >> 2) << 5) |
        (static_cast<uint16_t>(r) >> 3)
    );
}

} // namespace

void CutsceneManager::shutdown_hw_jpeg() {
    if (hw_jpeg_created_) {
        sceJpegDeleteMJpeg();
        hw_jpeg_created_ = false;
    }
    if (hw_jpeg_inited_) {
        sceJpegFinishMJpeg();
        hw_jpeg_inited_ = false;
    }
    if (hw_avcodec_loaded_) {
        sceUtilityUnloadAvModule(PSP_AV_MODULE_AVCODEC);
        hw_avcodec_loaded_ = false;
    }
    use_hw_jpeg_ = false;
}

void CutsceneManager::release() {
    fmv_audio_.stop();
    shutdown_hw_jpeg();

    if (fmv_fd_ >= 0) {
        sceIoClose(fmv_fd_);
        fmv_fd_ = -1;
    }
    if (fmv_index_) {
        std::free(fmv_index_);
        fmv_index_ = nullptr;
    }
    if (jpeg_buf_) {
        std::free(jpeg_buf_);
        jpeg_buf_ = nullptr;
    }
    if (rgba_buf_) {
        std::free(rgba_buf_);
        rgba_buf_ = nullptr;
    }
    if (tex_5650_) {
        std::free(tex_5650_);
        tex_5650_ = nullptr;
    }

    fmv_hdr_ = {};
    decoded_frame_ = -1;
    started_fmv_audio_ = false;
    mode_ = Mode::Inactive;
    active_id_ = CutsceneId::None;
    elapsed_ = 0.0f;
    duration_ = 0.0f;
    skipping_ = false;
    skip_fade_ = 0.0f;
    cam_key_count_ = 0;
    actor_key_count_ = 0;
    subtitle_count_ = 0;
    audio_cue_count_ = 0;
    active_subtitle_ = -1;
}

void CutsceneManager::stop(AudioEngine& /*audio*/) {
    fmv_audio_.stop();
    started_fmv_audio_ = false;
    release();
}

bool CutsceneManager::try_start_fmv(const char* slug, AudioEngine& /*audio*/) {
    if (!slug || slug[0] == '\0') return false;

    char dmv_path[256];
    std::snprintf(dmv_path, sizeof(dmv_path), "assets/cutscenes/%.64s.dmv", slug);

    SceUID fd = open_asset_ro(dmv_path);
    if (fd < 0) return false;

    DmvHeader hdr{};
    if (sceIoRead(fd, &hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr)) ||
        std::memcmp(hdr.magic, "DMCV", 4) != 0 ||
        hdr.version != 1 ||
        hdr.width == 0 || hdr.width > 480 ||
        hdr.height == 0 || hdr.height > 272 ||
        hdr.frame_count == 0 || hdr.frame_count > 120000u ||
        hdr.fps_num == 0 || hdr.fps_den == 0 ||
        hdr.max_frame_bytes == 0 || hdr.max_frame_bytes > 512u * 1024u) {
        sceIoClose(fd);
        return false;
    }

    const size_t idx_bytes = static_cast<size_t>(hdr.frame_count) * sizeof(DmvFrameEntry);
    auto* entries = static_cast<DmvFrameEntry*>(std::malloc(idx_bytes));
    if (!entries) {
        sceIoClose(fd);
        return false;
    }
    sceIoLseek(fd, hdr.index_offset, PSP_SEEK_SET);
    if (sceIoRead(fd, entries, static_cast<int>(idx_bytes)) != static_cast<int>(idx_bytes)) {
        std::free(entries);
        sceIoClose(fd);
        return false;
    }

    auto* jbuf = static_cast<uint8_t*>(memalign(64, hdr.max_frame_bytes));
    auto* rbuf = static_cast<uint8_t*>(memalign(64, static_cast<size_t>(hdr.width) * hdr.height * 4u));
    const size_t t_bytes = static_cast<size_t>(kTexStride) * kTexAllocHeight * sizeof(uint16_t);
    auto* tbuf = static_cast<uint16_t*>(memalign(64, t_bytes));
    if (!jbuf || !rbuf || !tbuf) {
        if (jbuf) std::free(jbuf);
        if (rbuf) std::free(rbuf);
        if (tbuf) std::free(tbuf);
        std::free(entries);
        sceIoClose(fd);
        return false;
    }
    std::memset(tbuf, 0, t_bytes);
    sceKernelDcacheWritebackRange(tbuf, static_cast<unsigned int>(t_bytes));

    fmv_fd_ = fd;
    fmv_hdr_ = hdr;
    fmv_index_ = entries;
    jpeg_buf_ = jbuf;
    rgba_buf_ = rbuf;
    tex_5650_ = tbuf;
    decoded_frame_ = -1;

    // Tenta inicializar decodificador JPEG via Media Engine (PSP_AV_MODULE_AVCODEC)
    const int mod_rc = sceUtilityLoadAvModule(PSP_AV_MODULE_AVCODEC);
    if (mod_rc == 0) {
        hw_avcodec_loaded_ = true;
    }
    if (mod_rc == 0 || static_cast<uint32_t>(mod_rc) == 0x80110F02u) {
        if (sceJpegInitMJpeg() >= 0) {
            hw_jpeg_inited_ = true;
            if (sceJpegCreateMJpeg(hdr.width, hdr.height) >= 0) {
                hw_jpeg_created_ = true;
                use_hw_jpeg_ = true;
            }
        }
    }
    if (!use_hw_jpeg_) {
        shutdown_hw_jpeg(); // Cai limpo para decodificacao por software via libjpeg
    }

    const uint32_t res = sceRtcGetTickResolution();
    inv_tick_res_ = (res > 0u) ? (1.0f / static_cast<float>(res)) : (1.0f / 1000000.0f);

    mode_ = Mode::Fmv;
    elapsed_ = 0.0f;
    const float fps = static_cast<float>(hdr.fps_num) / static_cast<float>(hdr.fps_den);
    duration_ = static_cast<float>(hdr.frame_count) / (fps > 0.1f ? fps : 30.0f);
    fade_alpha_ = 1.0f;
    skipping_ = false;
    skip_fade_ = 0.0f;

    decode_fmv_frame(0);

    // Pre-carrega o WAV inteiro nos 64 MB de RAM antes do playback do video (zero I/O concorrente)
    char wav_path[256];
    std::snprintf(wav_path, sizeof(wav_path), "assets/cutscenes/%.64s.wav", slug);
    started_fmv_audio_ = fmv_audio_.start(wav_path);
    sceRtcGetCurrentTick(&fmv_start_tick_);
    return true;
}

bool CutsceneManager::decode_fmv_frame(uint32_t frame_idx) {
    if (fmv_fd_ < 0 || !fmv_index_ || frame_idx >= fmv_hdr_.frame_count) {
        return false;
    }
    const DmvFrameEntry& fe = fmv_index_[frame_idx];
    if (fe.size == 0 || fe.size > fmv_hdr_.max_frame_bytes) {
        return false;
    }

    sceIoLseek(fmv_fd_, fe.offset, PSP_SEEK_SET);
    if (sceIoRead(fmv_fd_, jpeg_buf_, fe.size) != static_cast<int>(fe.size)) {
        return false;
    }

    const int fw = fmv_hdr_.width;
    const int fh = fmv_hdr_.height;
    bool decoded = false;
    int stride_bytes = 4;

    if (use_hw_jpeg_) {
        sceKernelDcacheWritebackRange(jpeg_buf_, fe.size);
        if (sceJpegDecodeMJpeg(jpeg_buf_, fe.size, rgba_buf_, 0) >= 0) {
            decoded = true;
            stride_bytes = 4;
        }
    }

    if (!decoded) {
        jpeg_decompress_struct cinfo{};
        JpegSafeErr jerr{};
        cinfo.err = jpeg_std_error(&jerr.pub);
        jerr.pub.error_exit = jpeg_safe_error_exit;

        if (setjmp(jerr.env) == 0) {
            jpeg_create_decompress(&cinfo);
            jpeg_mem_src(&cinfo, jpeg_buf_, fe.size);
            if (jpeg_read_header(&cinfo, TRUE) == JPEG_HEADER_OK) {
                cinfo.out_color_space = JCS_RGB;
                cinfo.dct_method = JDCT_IFAST;
                jpeg_start_decompress(&cinfo);
                const int row_bytes = static_cast<int>(cinfo.output_width) * 3;
                while (cinfo.output_scanline < cinfo.output_height) {
                    const int sy = static_cast<int>(cinfo.output_scanline);
                    if (sy < fh) {
                        JSAMPROW row_ptr = rgba_buf_ + static_cast<size_t>(sy) * row_bytes;
                        jpeg_read_scanlines(&cinfo, &row_ptr, 1);
                    } else {
                        break;
                    }
                }
                jpeg_finish_decompress(&cinfo);
                decoded = (static_cast<int>(cinfo.output_width) == fw &&
                           static_cast<int>(cinfo.output_height) == fh);
                stride_bytes = 3;
            }
            jpeg_destroy_decompress(&cinfo);
        } else {
            jpeg_destroy_decompress(&cinfo);
            return false;
        }
    }

    if (!decoded) return false;

    for (int y = 0; y < fh; ++y) {
        const uint8_t* src_row = rgba_buf_ + static_cast<size_t>(y) * fw * stride_bytes;
        uint16_t* dst_row = tex_5650_ + static_cast<size_t>(y) * kTexStride;
        for (int x = 0; x < fw; ++x) {
            const uint8_t* p = src_row + x * stride_bytes;
            dst_row[x] = pack_bgr565(p[0], p[1], p[2]);
        }
    }

    // Duplica ultima linha na linha de guarda para evitar sangramento na filtragem bilinear
    if (fh < kTexAllocHeight) {
        std::memcpy(
            tex_5650_ + static_cast<size_t>(fh) * kTexStride,
            tex_5650_ + static_cast<size_t>(fh - 1) * kTexStride,
            static_cast<size_t>(kTexStride) * sizeof(uint16_t)
        );
    }
    sceKernelDcacheWritebackRange(
        tex_5650_,
        static_cast<unsigned int>(static_cast<size_t>(kTexStride) * kTexAllocHeight * sizeof(uint16_t))
    );
    decoded_frame_ = static_cast<int32_t>(frame_idx);
    return true;
}

void CutsceneManager::start_in_engine(CutsceneId id) {
    mode_ = Mode::InEngine;
    elapsed_ = 0.0f;
    fade_alpha_ = 1.0f;
    skipping_ = false;
    skip_fade_ = 0.0f;
    active_subtitle_ = -1;
    subtitle_count_ = 0;
    for (int i = 0; i < kMaxAudioCues; ++i) cue_fired_[i] = false;

    if (id == CutsceneId::MarionetteAwaken) {
        // Panoramica real em R11C sobre a Rusty Key e as Marionettes despertando (sem legendas inventadas)
        duration_ = 3.2f;
        cam_key_count_ = 3;
        cam_keys_[0] = {0.0f, {7.40f, 1.85f, -1.80f}, {4.50f, 1.05f, -6.25f}, 48.0f, true};
        cam_keys_[1] = {1.6f, {2.80f, 1.55f, -3.20f}, {4.45f, 1.00f, -6.35f}, 46.0f, false};
        cam_keys_[2] = {3.2f, {6.90f, 1.65f, -7.80f}, {4.60f, 1.15f, -6.20f}, 50.0f, false};

        actor_key_count_ = 1;
        actor_keys_[0] = {0.0f, {7.49f, 0.0f, -3.70f}, -2.10f, DanteState::Idle};

        audio_cue_count_ = 1;
        audio_cues_[0] = {0.35f, AudioClip::DevilTrigger};
    } else {
        duration_ = 0.2f;
        cam_key_count_ = 0;
        actor_key_count_ = 0;
        audio_cue_count_ = 0;
    }

    if (cam_key_count_ > 0) {
        cam_eye_ = cam_keys_[0].eye;
        cam_target_ = cam_keys_[0].target;
        cam_fov_ = cam_keys_[0].fov_deg;
    }
}

bool CutsceneManager::start(CutsceneId id, AudioEngine& audio) {
    stop(audio);
    if (id == CutsceneId::None) return false;

    active_id_ = id;
    if (id == CutsceneId::MarionetteAwaken) {
        start_in_engine(id);
        return true;
    }
    const char* slug = slug_for_cutscene(id);
    if (try_start_fmv(slug, audio)) {
        return true;
    }
    active_id_ = CutsceneId::None;
    return false;
}

bool CutsceneManager::update(float dt, const InputState& input, Dante& dante, AudioEngine& audio) {
    if (mode_ == Mode::Inactive) return false;

    if (mode_ == Mode::Fmv) {
        if (fmv_audio_.is_active()) {
            elapsed_ = fmv_audio_.played_seconds();
        } else {
            uint64_t now_tick = 0ULL;
            sceRtcGetCurrentTick(&now_tick);
            elapsed_ = (now_tick >= fmv_start_tick_)
                ? static_cast<float>(now_tick - fmv_start_tick_) * inv_tick_res_
                : (elapsed_ + dt);
        }
    } else {
        elapsed_ += dt;
    }

    // Permite pular com START ou X / O (importante caso START esteja desgastado no console)
    const bool want_skip = (elapsed_ >= 0.35f) && (
        input.is_pressed(PSP_CTRL_START) ||
        input.is_pressed(PSP_CTRL_CROSS) ||
        input.is_pressed(PSP_CTRL_CIRCLE)
    );
    if (want_skip && !skipping_) {
        skipping_ = true;
        skip_fade_ = 0.0f;
        audio.play(AudioClip::MenuMove);
    }

    if (skipping_) {
        skip_fade_ += dt / 0.28f;
        fade_alpha_ = clampf(skip_fade_, 0.0f, 1.0f);
        if (mode_ == Mode::Fmv && fmv_audio_.is_active()) {
            fmv_audio_.set_volume(1.0f - fade_alpha_);
        }
        if (skip_fade_ >= 1.0f) {
            stop(audio);
            return false;
        }
    } else if (elapsed_ < kFadeInDur) {
        fade_alpha_ = 1.0f - (elapsed_ / kFadeInDur);
    } else if (elapsed_ > (duration_ - kFadeOutDur) && duration_ > kFadeOutDur) {
        fade_alpha_ = clampf((elapsed_ - (duration_ - kFadeOutDur)) / kFadeOutDur, 0.0f, 1.0f);
    } else {
        fade_alpha_ = 0.0f;
    }

    if (mode_ == Mode::Fmv) {
        const float fps = static_cast<float>(fmv_hdr_.fps_num) / static_cast<float>(fmv_hdr_.fps_den);
        const uint32_t target_frame = static_cast<uint32_t>(elapsed_ * fps);
        const bool audio_done = !fmv_audio_.is_active() || !fmv_audio_.is_playing();
        if (target_frame >= fmv_hdr_.frame_count && audio_done) {
            stop(audio);
            return false;
        }
        const uint32_t clamped_frame = (target_frame < fmv_hdr_.frame_count)
            ? target_frame
            : (fmv_hdr_.frame_count - 1u);
        if (static_cast<int32_t>(clamped_frame) != decoded_frame_) {
            decode_fmv_frame(clamped_frame);
        }
        return true;
    }

    // Modo In-Engine (timeline de camera, animacao do Dante, audio e legendas)
    if (elapsed_ >= duration_) {
        stop(audio);
        return false;
    }

    if (cam_key_count_ > 0) {
        int k = 0;
        while (k + 1 < cam_key_count_ && elapsed_ >= cam_keys_[k + 1].time) {
            ++k;
        }
        if (k + 1 < cam_key_count_ && !cam_keys_[k + 1].hard_cut) {
            const float span = cam_keys_[k + 1].time - cam_keys_[k].time;
            const float t = (span > 1e-4f) ? clampf((elapsed_ - cam_keys_[k].time) / span, 0.0f, 1.0f) : 0.0f;
            const float smooth = t * t * (3.0f - 2.0f * t);
            cam_eye_ = {
                lerpf(cam_keys_[k].eye.x, cam_keys_[k + 1].eye.x, smooth),
                lerpf(cam_keys_[k].eye.y, cam_keys_[k + 1].eye.y, smooth),
                lerpf(cam_keys_[k].eye.z, cam_keys_[k + 1].eye.z, smooth)
            };
            cam_target_ = {
                lerpf(cam_keys_[k].target.x, cam_keys_[k + 1].target.x, smooth),
                lerpf(cam_keys_[k].target.y, cam_keys_[k + 1].target.y, smooth),
                lerpf(cam_keys_[k].target.z, cam_keys_[k + 1].target.z, smooth)
            };
            cam_fov_ = lerpf(cam_keys_[k].fov_deg, cam_keys_[k + 1].fov_deg, smooth);
        } else {
            cam_eye_ = cam_keys_[k].eye;
            cam_target_ = cam_keys_[k].target;
            cam_fov_ = cam_keys_[k].fov_deg;
        }
    }

    if (actor_key_count_ > 0) {
        int a = 0;
        while (a + 1 < actor_key_count_ && elapsed_ >= actor_keys_[a + 1].time) {
            ++a;
        }
        Vec3 pos = actor_keys_[a].pos;
        float yaw = actor_keys_[a].yaw;
        if (a + 1 < actor_key_count_) {
            const float span = actor_keys_[a + 1].time - actor_keys_[a].time;
            const float t = (span > 1e-4f) ? clampf((elapsed_ - actor_keys_[a].time) / span, 0.0f, 1.0f) : 0.0f;
            pos = {
                lerpf(actor_keys_[a].pos.x, actor_keys_[a + 1].pos.x, t),
                lerpf(actor_keys_[a].pos.y, actor_keys_[a + 1].pos.y, t),
                lerpf(actor_keys_[a].pos.z, actor_keys_[a + 1].pos.z, t)
            };
            yaw = move_angle_towards(yaw, actor_keys_[a + 1].yaw, kPi);
        }
        dante.set_cutscene_pose(pos, yaw, actor_keys_[a].anim_state, dt);
    }

    for (int i = 0; i < audio_cue_count_; ++i) {
        if (!cue_fired_[i] && elapsed_ >= audio_cues_[i].time) {
            cue_fired_[i] = true;
            audio.play(audio_cues_[i].clip);
        }
    }

    active_subtitle_ = -1;
    for (int i = 0; i < subtitle_count_; ++i) {
        if (elapsed_ >= subtitles_[i].start_time && elapsed_ <= subtitles_[i].end_time) {
            active_subtitle_ = i;
            break;
        }
    }

    return true;
}

void CutsceneManager::render(GuRenderer& r,
                             const Room& room,
                             const Dante& dante,
                             const EnemySystem& enemies,
                             float elapsed_time) const {
    if (mode_ == Mode::Inactive) return;

    if (mode_ == Mode::Fmv) {
        r.begin_2d();
        if (tex_5650_) {
            r.draw_raw_5650_fullscreen(tex_5650_);
        }
        if (elapsed_ > 0.6f && elapsed_ < 3.4f) {
            font::draw_text_shadow(r, "START / X / O: SKIP", 336.0f, 10.0f, 1.15f,
                                   rgba8(225, 220, 232, 195));
        }
        if (fade_alpha_ > 0.005f) {
            const uint8_t a = static_cast<uint8_t>(clampf(fade_alpha_, 0.0f, 1.0f) * 255.0f);
            r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, a));
        }
        r.end_2d();
        return;
    }

    // Modo In-Engine 3D + barras letterbox cinematograficas + legendas
    r.set_projection(cam_fov_, 0.25f, 60.0f);
    r.set_view(cam_eye_, cam_target_, {0.0f, 1.0f, 0.0f});
    room.render(r, elapsed_time, false);
    enemies.render(r, -1);
    dante.render(r);

    r.begin_2d();
    r.draw_rect_2d(0.0f, 0.0f, 480.0f, 26.0f, rgba8(0, 0, 0, 255));
    r.draw_rect_2d(0.0f, 246.0f, 480.0f, 26.0f, rgba8(0, 0, 0, 255));

    if (active_subtitle_ >= 0 && active_subtitle_ < subtitle_count_) {
        const CutsceneSubtitle& sub = subtitles_[active_subtitle_];
        char line[128];
        if (sub.speaker && sub.speaker[0] != '\0') {
            std::snprintf(line, sizeof(line), "%.24s: %.96s", sub.speaker, sub.text);
        } else {
            std::snprintf(line, sizeof(line), "%.120s", sub.text);
        }
        font::draw_text_centered(r, line, 240.0f, 253.0f, 1.25f, rgba8(245, 240, 225, 250));
    }

    font::draw_text_shadow(r, "START / X / O: SKIP", 336.0f, 9.0f, 1.1f, rgba8(190, 185, 200, 185));

    if (fade_alpha_ > 0.005f) {
        const uint8_t a = static_cast<uint8_t>(clampf(fade_alpha_, 0.0f, 1.0f) * 255.0f);
        r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, a));
    }
    r.end_2d();
}

} // namespace dmc
