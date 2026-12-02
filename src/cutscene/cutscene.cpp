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
    SceUID fd = sceIoOpen(rel_path, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    char full[280];
    std::snprintf(full, sizeof(full), "host0:/%.255s", rel_path);
    return sceIoOpen(full, PSP_O_RDONLY, 0);
}

const char* slug_for_cutscene(CutsceneId id) {
    switch (id) {
        case CutsceneId::TitleIntro:     return "title_intro";
        case CutsceneId::DemoAttract0:   return "demo_attract_0";
        case CutsceneId::DemoAttract1:   return "demo_attract_1";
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

    trish_model_.release();
    bike_model_.release();
    if (prop_vram_marked_ && prop_renderer_) {
        prop_renderer_->restore_vram_texture_pool(prop_vram_mark_);
    }
    prop_renderer_ = nullptr;
    prop_vram_marked_ = false;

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
    trish_key_count_ = 0;
    bike_key_count_ = 0;
    subtitle_count_ = 0;
    audio_cue_count_ = 0;
    flash_count_ = 0;
    trish_visible_ = false;
    bike_visible_ = false;
    lightning_active_ = false;
    active_flash_color_ = 0;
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

static void sample_prop_keys(const CutscenePropKey* keys, int count, float t_now,
                             Vec3& out_pos, Vec3& out_rot, bool& out_vis) {
    if (count <= 0) {
        out_vis = false;
        return;
    }
    int k = 0;
    while (k + 1 < count && t_now >= keys[k + 1].time) {
        ++k;
    }
    out_vis = keys[k].visible;
    out_pos = keys[k].pos;
    out_rot = keys[k].rot;
    if (k + 1 < count && keys[k].visible && keys[k + 1].visible) {
        const float span = keys[k + 1].time - keys[k].time;
        const float u = (span > 1e-4f) ? clampf((t_now - keys[k].time) / span, 0.0f, 1.0f) : 0.0f;
        out_pos = {
            lerpf(keys[k].pos.x, keys[k + 1].pos.x, u),
            lerpf(keys[k].pos.y, keys[k + 1].pos.y, u),
            lerpf(keys[k].pos.z, keys[k + 1].pos.z, u)
        };
        out_rot = {
            lerpf(keys[k].rot.x, keys[k + 1].rot.x, u),
            lerpf(keys[k].rot.y, keys[k + 1].rot.y, u),
            lerpf(keys[k].rot.z, keys[k + 1].rot.z, u)
        };
    }
}

void CutsceneManager::start_in_engine(CutsceneId id, GuRenderer* renderer) {
    mode_ = Mode::InEngine;
    elapsed_ = 0.0f;
    fade_alpha_ = 1.0f;
    skipping_ = false;
    skip_fade_ = 0.0f;
    active_subtitle_ = -1;
    subtitle_count_ = 0;
    trish_key_count_ = 0;
    bike_key_count_ = 0;
    flash_count_ = 0;
    trish_visible_ = false;
    bike_visible_ = false;
    lightning_active_ = false;
    active_flash_color_ = 0;
    for (int i = 0; i < kMaxAudioCues; ++i) cue_fired_[i] = false;

    if (id == CutsceneId::TrishOfficeFight) {
        // Cena In-Engine no Escritorio do Dante (R00D.FSD): invasao de moto da Trish + tiroteio + raios
        if (renderer) {
            prop_renderer_ = renderer;
            prop_vram_mark_ = renderer->mark_vram_texture_pool();
            prop_vram_marked_ = true;
            trish_model_.load_from_file("assets/cutscenes/trish.dmcm", *renderer);
            bike_model_.load_from_file("assets/cutscenes/trish_bike.dmcm", *renderer);
        }

        // Tenta tocar a faixa de audio real da cutscene adaptada para 44.1 kHz (RAM)
        started_fmv_audio_ = fmv_audio_.start("assets/cutscenes/trish_office_fight.wav");

        constexpr float kFloorY = 0.00f;
        duration_ = 19.5f;

        // 1) Cameras cinematograficas no interior real de R002.FSD (X=[-12.4..1.8], Y=[0.0..3.6], Z=[-5.0..5.0])
        cam_key_count_ = 10;
        // Shot 1: Dante tranquilo no escritorio antes da invasao
        cam_keys_[0] = {0.0f,  {-7.80f, kFloorY + 1.55f, 2.80f}, {-4.80f, kFloorY + 1.25f, 0.00f}, 46.0f, true};
        cam_keys_[1] = {2.8f,  {-7.10f, kFloorY + 1.45f, 2.40f}, {-4.20f, kFloorY + 1.20f, 0.00f}, 44.0f, false};
        // Shot 2: Trish atravessa o escritorio com a moto em alta velocidade
        cam_keys_[2] = {3.0f,  {-3.80f, kFloorY + 1.15f, 3.10f}, {-0.50f, kFloorY + 0.90f, 0.00f}, 54.0f, true};
        cam_keys_[3] = {6.2f,  {-6.60f, kFloorY + 1.35f, 2.90f}, {-3.40f, kFloorY + 1.00f, 0.00f}, 50.0f, false};
        // Shot 3: Dante salta e dispara Ebony & Ivory contra a moto no ar
        cam_keys_[4] = {6.5f,  {-8.30f, kFloorY + 1.75f, 1.80f}, {-3.70f, kFloorY + 1.35f, 0.00f}, 48.0f, true};
        cam_keys_[5] = {10.2f, {-7.40f, kFloorY + 1.90f, -1.60f}, {-3.60f, kFloorY + 1.30f, 0.00f}, 46.0f, false};
        // Shot 4: Trish dispara raios e avanca contra Dante (Force Edge vs Trish)
        cam_keys_[6] = {10.5f, {-1.40f, kFloorY + 1.50f, 2.50f}, {-4.90f, kFloorY + 1.25f, 0.00f}, 44.0f, true};
        cam_keys_[7] = {14.6f, {-2.80f, kFloorY + 1.45f, 2.90f}, {-4.60f, kFloorY + 1.25f, 0.00f}, 42.0f, false};
        // Shot 5: Encarada final / contrato para a Ilha Mallet
        cam_keys_[8] = {15.0f, {-4.80f, kFloorY + 1.50f, 2.65f}, {-4.10f, kFloorY + 1.30f, 0.00f}, 40.0f, true};
        cam_keys_[9] = {19.5f, {-4.00f, kFloorY + 1.55f, 2.30f}, {-3.85f, kFloorY + 1.35f, 0.00f}, 38.0f, false};

        // 2) Coreografia do Dante (PL00.PLD)
        actor_key_count_ = 9;
        actor_keys_[0] = {0.0f,  {-5.20f, kFloorY, 0.00f},  1.57f, DanteState::Idle};
        actor_keys_[1] = {3.0f,  {-5.20f, kFloorY, 0.00f},  1.57f, DanteState::Idle};
        actor_keys_[2] = {4.6f,  {-6.30f, kFloorY, 0.45f},  1.45f, DanteState::Dodge};
        actor_keys_[3] = {6.5f,  {-6.45f, kFloorY + 0.95f, 0.35f}, 1.57f, DanteState::AirShoot};
        actor_keys_[4] = {9.4f,  {-6.40f, kFloorY, 0.10f},  1.57f, DanteState::Shoot};
        actor_keys_[5] = {10.8f, {-5.60f, kFloorY, 0.00f},  1.57f, DanteState::Stinger};
        actor_keys_[6] = {12.4f, {-5.10f, kFloorY, 0.00f},  1.57f, DanteState::SwordCombo2};
        actor_keys_[7] = {14.2f, {-5.50f, kFloorY, 0.00f},  1.57f, DanteState::Shoot};
        actor_keys_[8] = {19.5f, {-5.50f, kFloorY, 0.00f},  1.57f, DanteState::Idle};

        // 3) Coreografia da Trish (EM24.EMD)
        trish_key_count_ = 8;
        trish_keys_[0] = {0.0f,  {1.20f,  kFloorY, 0.00f}, {0.0f, -1.57f, 0.0f}, false};
        trish_keys_[1] = {3.0f,  {0.80f,  kFloorY + 0.35f, 0.00f}, {0.0f, -1.57f, 0.0f}, true};
        trish_keys_[2] = {5.8f,  {-2.60f, kFloorY + 0.35f, 0.00f}, {0.0f, -1.57f, 0.0f}, true};
        trish_keys_[3] = {6.6f,  {-2.30f, kFloorY + 1.10f, -0.30f}, {0.0f, -1.57f, 0.0f}, true};
        trish_keys_[4] = {8.2f,  {-2.50f, kFloorY, -0.05f}, {0.0f, -1.57f, 0.0f}, true};
        trish_keys_[5] = {11.0f, {-3.75f, kFloorY, 0.00f}, {0.0f, -1.57f, 0.0f}, true};
        trish_keys_[6] = {13.6f, {-3.10f, kFloorY, 0.00f}, {0.0f, -1.57f, 0.0f}, true};
        trish_keys_[7] = {19.5f, {-3.10f, kFloorY, 0.00f}, {0.0f, -1.57f, 0.0f}, true};

        // 4) Coreografia da Moto da Trish (EM40.EMD)
        bike_key_count_ = 6;
        bike_keys_[0] = {0.0f,  {1.20f,  kFloorY, 0.00f}, {0.0f, -1.57f, 0.0f}, false};
        bike_keys_[1] = {3.0f,  {0.80f,  kFloorY, 0.00f}, {0.0f, -1.57f, 0.0f}, true};
        bike_keys_[2] = {5.8f,  {-2.80f, kFloorY, 0.00f}, {0.0f, -1.57f, 0.18f}, true};
        bike_keys_[3] = {7.2f,  {-4.40f, kFloorY + 1.35f, 0.05f}, {0.35f, -1.10f, 0.55f}, true};
        bike_keys_[4] = {9.2f,  {-1.60f, kFloorY + 0.15f, -1.25f}, {0.0f, -0.45f, 1.25f}, true};
        bike_keys_[5] = {19.5f, {-1.60f, kFloorY + 0.15f, -1.25f}, {0.0f, -0.45f, 1.25f}, true};

        // 5) SFX sincronizados (tocam sempre para reforcar impacto ou como fallback sem WAV)
        audio_cue_count_ = 10;
        audio_cues_[0] = {3.15f,  AudioClip::HitImpact};     // Impacto da porta/moto
        audio_cues_[1] = {6.65f,  AudioClip::Gunshot};       // Ebony & Ivory
        audio_cues_[2] = {7.05f,  AudioClip::Gunshot};
        audio_cues_[3] = {7.45f,  AudioClip::Gunshot};
        audio_cues_[4] = {7.85f,  AudioClip::Gunshot};
        audio_cues_[5] = {8.40f,  AudioClip::HitImpact};     // Explosao/queda da moto
        audio_cues_[6] = {10.65f, AudioClip::DevilTrigger};  // Raios da Trish
        audio_cues_[7] = {11.35f, AudioClip::SwordSlash};    // Force Edge
        audio_cues_[8] = {12.50f, AudioClip::SwordSlash};
        audio_cues_[9] = {14.25f, AudioClip::Gunshot};

        // 6) Flashes de tiro e raios da Trish
        flash_count_ = 6;
        flashes_[0] = {6.65f,  0.09f, rgba8(255, 235, 175, 130)};
        flashes_[1] = {7.45f,  0.09f, rgba8(255, 235, 175, 130)};
        flashes_[2] = {8.38f,  0.22f, rgba8(255, 180, 95,  175)};
        flashes_[3] = {10.65f, 0.28f, rgba8(120, 210, 255, 195)};
        flashes_[4] = {11.05f, 0.18f, rgba8(140, 225, 255, 150)};
        flashes_[5] = {14.25f, 0.10f, rgba8(255, 235, 175, 120)};

        // 7) Legendas curtas do confronto no escritorio
        subtitle_count_ = 4;
        subtitles_[0] = {0.8f,  3.0f,  "DANTE", "Sorry, we're not open for business yet."};
        subtitles_[1] = {8.6f,  10.8f, "DANTE", "A little too flashy for a customer!"};
        subtitles_[2] = {14.6f, 17.0f, "TRISH", "Mundus is about to return on Mallet Island."};
        subtitles_[3] = {17.1f, 19.2f, "DANTE", "Looks like it's time to go to work."};
    } else if (id == CutsceneId::MarionetteAwaken) {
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
    sample_prop_keys(trish_keys_, trish_key_count_, 0.0f, trish_pos_, trish_rot_, trish_visible_);
    sample_prop_keys(bike_keys_, bike_key_count_, 0.0f, bike_pos_, bike_rot_, bike_visible_);
}

bool CutsceneManager::start(CutsceneId id, AudioEngine& audio, GuRenderer* renderer) {
    stop(audio);
    if (id == CutsceneId::None) return false;

    active_id_ = id;
    if (id == CutsceneId::MarionetteAwaken || id == CutsceneId::TrishOfficeFight) {
        start_in_engine(id, renderer);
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
        if (fmv_audio_.is_active()) {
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
        // Encerra suavemente no fim do video/audio sem congelar no ultimo frame
        if (target_frame >= fmv_hdr_.frame_count || (audio_done && elapsed_ >= duration_ - 0.5f)) {
            stop(audio);
            return false;
        }
        if (static_cast<int32_t>(target_frame) != decoded_frame_) {
            decode_fmv_frame(target_frame);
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

    sample_prop_keys(trish_keys_, trish_key_count_, elapsed_, trish_pos_, trish_rot_, trish_visible_);
    sample_prop_keys(bike_keys_, bike_key_count_, elapsed_, bike_pos_, bike_rot_, bike_visible_);
    lightning_active_ = (active_id_ == CutsceneId::TrishOfficeFight && elapsed_ >= 10.55f && elapsed_ <= 11.45f);

    active_flash_color_ = 0;
    for (int i = 0; i < flash_count_; ++i) {
        const CutsceneFlashEvent& fe = flashes_[i];
        if (elapsed_ >= fe.start_time && elapsed_ <= fe.start_time + fe.duration) {
            const float u = 1.0f - clampf((elapsed_ - fe.start_time) / fe.duration, 0.0f, 1.0f);
            const uint8_t r_c = static_cast<uint8_t>(fe.color & 0xFFu);
            const uint8_t g_c = static_cast<uint8_t>((fe.color >> 8) & 0xFFu);
            const uint8_t b_c = static_cast<uint8_t>((fe.color >> 16) & 0xFFu);
            const uint8_t a_c = static_cast<uint8_t>(static_cast<float>((fe.color >> 24) & 0xFFu) * u);
            active_flash_color_ = rgba8(r_c, g_c, b_c, a_c);
            break;
        }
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
            font::draw_text_shadow(r, "X OR O: SKIP", 360.0f, 10.0f, 1.15f,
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
    if (active_id_ != CutsceneId::TrishOfficeFight) {
        enemies.render(r, -1);
    }
    dante.render(r);

    if (trish_visible_ && trish_model_.is_loaded()) {
        r.draw_model(trish_model_, trish_pos_, trish_rot_);
    }
    if (bike_visible_ && bike_model_.is_loaded()) {
        r.draw_model(bike_model_, bike_pos_, bike_rot_);
    }

    // Raios eletricos 3D da Trish em R00D.FSD
    if (lightning_active_) {
        const float jitter = std::sin(elapsed_time * 75.0f) * 0.22f;
        const Vec3 p0 = {trish_pos_.x - 0.15f, trish_pos_.y + 1.25f, trish_pos_.z};
        const Vec3 p1 = {lerpf(trish_pos_.x, dante.position().x, 0.35f), trish_pos_.y + 1.45f + jitter, trish_pos_.z - jitter};
        const Vec3 p2 = {lerpf(trish_pos_.x, dante.position().x, 0.70f), trish_pos_.y + 1.05f - jitter, trish_pos_.z + jitter};
        const Vec3 p3 = {dante.position().x, dante.position().y + 1.15f, dante.position().z};
        const uint32_t c_bolt = rgba8(140, 225, 255, 255);
        const LineVertex bolt[6] = {
            {c_bolt, p0.x, p0.y, p0.z}, {c_bolt, p1.x, p1.y, p1.z},
            {c_bolt, p1.x, p1.y, p1.z}, {c_bolt, p2.x, p2.y, p2.z},
            {c_bolt, p2.x, p2.y, p2.z}, {c_bolt, p3.x, p3.y, p3.z},
        };
        r.draw_lines_3d(bolt, 6);
    }

    r.begin_2d();
    if (active_flash_color_ != 0) {
        r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, active_flash_color_);
    }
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

    font::draw_text_shadow(r, "X OR O: SKIP", 360.0f, 9.0f, 1.1f, rgba8(190, 185, 200, 185));

    if (fade_alpha_ > 0.005f) {
        const uint8_t a = static_cast<uint8_t>(clampf(fade_alpha_, 0.0f, 1.0f) * 255.0f);
        r.draw_rect_2d(0.0f, 0.0f, 480.0f, 272.0f, rgba8(0, 0, 0, a));
    }
    r.end_2d();
}

} // namespace dmc
