#include "audio/audio.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <pspaudio.h>
#include <pspkernel.h>
#include "core/types.hpp"

namespace dmc {

namespace {

constexpr int kBufFrames = PSP_AUDIO_SAMPLE_ALIGN(1024);
constexpr size_t kBufBytes = static_cast<size_t>(kBufFrames) * 2u * sizeof(int16_t);

inline int16_t soft_limit_s16(int32_t v) {
    // Limiter suave acima de +-28000 para evitar clipping quadrado ao somar BGM + varios SFX
    constexpr int32_t kKnee = 28000;
    if (v > kKnee) {
        int32_t ex = v - kKnee;
        v = kKnee + (ex * 4767) / (ex + 4767);
        if (v > 32767) v = 32767;
    } else if (v < -kKnee) {
        int32_t ex = -v - kKnee;
        v = -kKnee - (ex * 4767) / (ex + 4767);
        if (v < -32768) v = -32768;
    }
    return static_cast<int16_t>(v);
}

SceUID open_asset_ro(const char* rel_path) {
    char full[256];
    std::snprintf(full, sizeof(full), "host0:/%s", rel_path);
    SceUID fd = sceIoOpen(full, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    return sceIoOpen(rel_path, PSP_O_RDONLY, 0);
}

uint16_t read_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t read_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

size_t psp_ov_read(void* ptr, size_t size, size_t nmemb, void* datasource) {
    auto* fd_ptr = static_cast<SceUID*>(datasource);
    if (!fd_ptr || *fd_ptr < 0 || size == 0 || nmemb == 0) return 0;
    const int want = static_cast<int>(size * nmemb);
    const int rd = sceIoRead(*fd_ptr, ptr, want);
    if (rd <= 0) return 0;
    return static_cast<size_t>(rd) / size;
}

int psp_ov_seek(void* datasource, ogg_int64_t offset, int whence) {
    auto* fd_ptr = static_cast<SceUID*>(datasource);
    if (!fd_ptr || *fd_ptr < 0) return -1;
    int psp_whence = PSP_SEEK_SET;
    if (whence == SEEK_CUR) psp_whence = PSP_SEEK_CUR;
    else if (whence == SEEK_END) psp_whence = PSP_SEEK_END;
    const SceOff pos = sceIoLseek(*fd_ptr, offset, psp_whence);
    return (pos >= 0) ? 0 : -1;
}

int psp_ov_close(void* datasource) {
    auto* fd_ptr = static_cast<SceUID*>(datasource);
    if (fd_ptr && *fd_ptr >= 0) {
        sceIoClose(*fd_ptr);
        *fd_ptr = -1;
    }
    return 0;
}

long psp_ov_tell(void* datasource) {
    auto* fd_ptr = static_cast<SceUID*>(datasource);
    if (!fd_ptr || *fd_ptr < 0) return -1L;
    return static_cast<long>(sceIoLseek(*fd_ptr, 0, PSP_SEEK_CUR));
}

ov_callbacks make_psp_ov_callbacks() {
    ov_callbacks cb{};
    cb.read_func = psp_ov_read;
    cb.seek_func = psp_ov_seek;
    cb.close_func = psp_ov_close;
    cb.tell_func = psp_ov_tell;
    return cb;
}

int16_t* resample_to_44100_stereo(const int16_t* src,
                                  uint32_t src_frames,
                                  int src_channels,
                                  uint32_t src_rate,
                                  uint32_t& out_frames) {
    if (!src || src_frames == 0 || src_rate == 0) return nullptr;
    out_frames = static_cast<uint32_t>(
        (static_cast<uint64_t>(src_frames) * 44100ULL + (src_rate / 2u)) / src_rate
    );
    if (out_frames == 0) return nullptr;

    auto* dst = static_cast<int16_t*>(std::malloc(static_cast<size_t>(out_frames) * 4u));
    if (!dst) return nullptr;

    const uint64_t step_q16 = (static_cast<uint64_t>(src_rate) << 16) / 44100ULL;
    uint64_t pos_q16 = 0;
    for (uint32_t i = 0; i < out_frames; ++i) {
        uint32_t si = static_cast<uint32_t>(pos_q16 >> 16);
        uint32_t frac = static_cast<uint32_t>(pos_q16 & 0xFFFFu);
        if (si >= src_frames) si = src_frames - 1u;
        uint32_t si1 = (si + 1u < src_frames) ? (si + 1u) : si;
        const int32_t l0 = (src_channels == 1) ? src[si]  : src[si * 2u];
        const int32_t r0 = (src_channels == 1) ? src[si]  : src[si * 2u + 1u];
        const int32_t l1 = (src_channels == 1) ? src[si1] : src[si1 * 2u];
        const int32_t r1 = (src_channels == 1) ? src[si1] : src[si1 * 2u + 1u];
        dst[i * 2u]      = static_cast<int16_t>(l0 + (((l1 - l0) * static_cast<int32_t>(frac)) >> 16));
        dst[i * 2u + 1u] = static_cast<int16_t>(r0 + (((r1 - r0) * static_cast<int32_t>(frac)) >> 16));
        pos_q16 += step_q16;
    }
    return dst;
}

} // namespace

void AudioEngine::lock_audio() const {
    if (audio_sema_ >= 0) {
        sceKernelWaitSema(audio_sema_, 1, nullptr);
    }
}

void AudioEngine::unlock_audio() const {
    if (audio_sema_ >= 0) {
        sceKernelSignalSema(audio_sema_, 1);
    }
}

void AudioEngine::init() {
    if (running_) return;

    audio_sema_ = sceKernelCreateSema("dmc_audio_lock", 0, 1, 1, nullptr);
    channel_ = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, kBufFrames, PSP_AUDIO_FORMAT_STEREO);
    if (channel_ < 0) {
        if (audio_sema_ >= 0) {
            sceKernelDeleteSema(audio_sema_);
            audio_sema_ = -1;
        }
        return;
    }

    dma_buf_[0] = static_cast<int16_t*>(memalign(64, kBufBytes));
    dma_buf_[1] = static_cast<int16_t*>(memalign(64, kBufBytes));
    if (!dma_buf_[0] || !dma_buf_[1]) {
        if (dma_buf_[0]) { std::free(dma_buf_[0]); dma_buf_[0] = nullptr; }
        if (dma_buf_[1]) { std::free(dma_buf_[1]); dma_buf_[1] = nullptr; }
        sceAudioChRelease(channel_);
        channel_ = -1;
        if (audio_sema_ >= 0) {
            sceKernelDeleteSema(audio_sema_);
            audio_sema_ = -1;
        }
        return;
    }
    std::memset(dma_buf_[0], 0, kBufBytes);
    std::memset(dma_buf_[1], 0, kBufBytes);
    sceKernelDcacheWritebackRange(dma_buf_[0], static_cast<unsigned int>(kBufBytes));
    sceKernelDcacheWritebackRange(dma_buf_[1], static_cast<unsigned int>(kBufBytes));

    running_ = true;
    AudioEngine* self = this;
    thread_id_ = sceKernelCreateThread("dmc_audio", audio_thread_entry, 0x11, 0x6000,
                                       PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU, nullptr);
    if (thread_id_ >= 0) {
        sceKernelStartThread(thread_id_, sizeof(self), &self);
    } else {
        running_ = false;
        std::free(dma_buf_[0]); dma_buf_[0] = nullptr;
        std::free(dma_buf_[1]); dma_buf_[1] = nullptr;
        sceAudioChRelease(channel_);
        channel_ = -1;
        if (audio_sema_ >= 0) {
            sceKernelDeleteSema(audio_sema_);
            audio_sema_ = -1;
        }
    }
}

void AudioEngine::shutdown() {
    if (running_) {
        running_ = false;
        if (thread_id_ >= 0) {
            sceKernelWaitThreadEnd(thread_id_, nullptr);
            sceKernelDeleteThread(thread_id_);
            thread_id_ = -1;
        }
        if (channel_ >= 0) {
            sceAudioChRelease(channel_);
            channel_ = -1;
        }
    }
    if (dma_buf_[0]) { std::free(dma_buf_[0]); dma_buf_[0] = nullptr; }
    if (dma_buf_[1]) { std::free(dma_buf_[1]); dma_buf_[1] = nullptr; }

    lock_audio();
    close_bgm_stream_locked();
    for (int i = 0; i < static_cast<int>(AudioClip::Count); ++i) {
        if (clips_[i].stereo_pcm) {
            std::free(clips_[i].stereo_pcm);
            clips_[i].stereo_pcm = nullptr;
        }
        clips_[i].frames = 0;
        clips_[i].playing = false;
    }
    unlock_audio();

    if (audio_sema_ >= 0) {
        sceKernelDeleteSema(audio_sema_);
        audio_sema_ = -1;
    }
}

void AudioEngine::load_default_dmc1_clips() {
    auto load_pair = [&](AudioClip c, const char* wav_p, const char* ogg_p, bool loop) {
        if (!load_wav(c, wav_p, loop)) {
            load_ogg(c, ogg_p, loop);
        }
    };

    load_pair(AudioClip::TitleVoice,   "assets/audio/dmc_title.wav", "assets/audio/dmc_title.ogg", false);
    load_pair(AudioClip::MenuMove,     "assets/audio/menu_move.wav", "assets/audio/menu_move.ogg", false);
    load_pair(AudioClip::MenuConfirm,  "assets/audio/menu_ok.wav",   "assets/audio/menu_ok.ogg",   false);
    load_pair(AudioClip::SwordSlash,   "assets/audio/sword.wav",     "assets/audio/sword.ogg",     false);
    load_pair(AudioClip::Gunshot,      "assets/audio/gun.wav",       "assets/audio/gun.ogg",       false);
    load_pair(AudioClip::HitImpact,    "assets/audio/hit.wav",       "assets/audio/hit.ogg",       false);
    load_pair(AudioClip::DevilTrigger, "assets/audio/dt.wav",        "assets/audio/dt.ogg",        false);

    // Pre-carrega BGMs inteiras em RAM (64 MB) — zero I/O concorrente via usbhostfs durante o jogo!
    lock_audio();
    close_bgm_stream_locked();
    unlock_audio();
    battle_bgm_active_ = false;

    const bool hall_ram = load_wav(AudioClip::BgmHall, "assets/bgm/bgm_hall.wav", true) ||
                          load_ogg(AudioClip::BgmHall, "assets/bgm/bgm_hall.ogg", true);
    load_wav(AudioClip::BgmBattle, "assets/bgm/bgm_battle.wav", true) ||
        load_ogg(AudioClip::BgmBattle, "assets/bgm/bgm_battle.ogg", true);

    if (!hall_ram) {
        // Fallback legado para stream OGG apenas se nao couber ou faltar WAV/OGG em RAM
        if (play_bgm_stream("assets/bgm/bgm_hall.ogg", true)) {
            lock_audio();
            bgm_stream_.playing = false;
            unlock_audio();
        }
    }
}

bool AudioEngine::load_clip(AudioClip clip, const char* rel_path, bool loop) {
    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;
    uint8_t magic[4]{};
    const int rd = sceIoRead(fd, magic, 4);
    sceIoClose(fd);
    if (rd != 4) return false;

    if (std::memcmp(magic, "RIFF", 4) == 0) {
        return load_wav(clip, rel_path, loop);
    }
    if (std::memcmp(magic, "OggS", 4) == 0) {
        return load_ogg(clip, rel_path, loop);
    }
    return false;
}

bool AudioEngine::load_wav(AudioClip clip, const char* rel_path, bool loop) {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return false;

    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    uint8_t riff[12];
    if (sceIoRead(fd, riff, 12) != 12 ||
        std::memcmp(riff, "RIFF", 4) != 0 ||
        std::memcmp(riff + 8, "WAVE", 4) != 0) {
        sceIoClose(fd);
        return false;
    }

    uint16_t audio_fmt = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    bool got_fmt = false;

    uint8_t* raw_data = nullptr;
    uint32_t data_bytes = 0;

    while (true) {
        uint8_t chunk_hdr[8];
        if (sceIoRead(fd, chunk_hdr, 8) != 8) break;
        const uint32_t chunk_size = read_u32(chunk_hdr + 4);

        if (std::memcmp(chunk_hdr, "fmt ", 4) == 0 && chunk_size >= 16) {
            uint8_t fmt[16];
            if (sceIoRead(fd, fmt, 16) != 16) break;
            audio_fmt = read_u16(fmt + 0);
            channels = read_u16(fmt + 2);
            sample_rate = read_u32(fmt + 4);
            bits_per_sample = read_u16(fmt + 14);
            got_fmt = true;
            if (chunk_size > 16) {
                sceIoLseek32(fd, static_cast<int>(chunk_size - 16), PSP_SEEK_CUR);
            }
        } else if (std::memcmp(chunk_hdr, "data", 4) == 0) {
            if (!got_fmt || audio_fmt != 1 || bits_per_sample != 16 ||
                (channels != 1 && channels != 2) ||
                sample_rate == 0 || chunk_size == 0 || chunk_size > 16u * 1024u * 1024u) {
                break;
            }
            raw_data = static_cast<uint8_t*>(memalign(64, chunk_size));
            if (!raw_data) break;
            uint32_t off = 0u;
            constexpr uint32_t kReadBlock = 131072u;
            while (off < chunk_size) {
                const uint32_t rem = chunk_size - off;
                const int want = static_cast<int>(rem < kReadBlock ? rem : kReadBlock);
                const int rd = sceIoRead(fd, raw_data + off, want);
                if (rd <= 0) break;
                off += static_cast<uint32_t>(rd);
            }
            if (off != chunk_size) {
                std::free(raw_data);
                raw_data = nullptr;
                break;
            }
            data_bytes = chunk_size;
            break;
        } else {
            const uint32_t skip = chunk_size + (chunk_size & 1u);
            sceIoLseek32(fd, static_cast<int>(skip), PSP_SEEK_CUR);
        }
    }
    sceIoClose(fd);

    if (!raw_data || data_bytes == 0) return false;

    const auto* src = reinterpret_cast<const int16_t*>(raw_data);
    const uint32_t src_frames = data_bytes / (channels * 2u);
    uint32_t dst_frames = 0;
    int16_t* stereo = resample_to_44100_stereo(src, src_frames, channels, sample_rate, dst_frames);
    std::free(raw_data);
    if (!stereo) return false;

    lock_audio();
    clips_[idx].playing = false;
    if (clips_[idx].stereo_pcm) std::free(clips_[idx].stereo_pcm);
    clips_[idx].stereo_pcm = stereo;
    clips_[idx].frames = dst_frames;
    clips_[idx].loop = loop;
    clips_[idx].cursor = 0;
    unlock_audio();
    return true;
}

bool AudioEngine::load_ogg(AudioClip clip, const char* rel_path, bool loop) {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return false;

    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    OggVorbis_File ov{};
    if (ov_open_callbacks(&fd, &ov, nullptr, 0, make_psp_ov_callbacks()) != 0) {
        sceIoClose(fd);
        return false;
    }

    const vorbis_info* vi = ov_info(&ov, -1);
    if (!vi || (vi->channels != 1 && vi->channels != 2) || vi->rate <= 0) {
        ov_clear(&ov);
        return false;
    }
    const int src_channels = vi->channels;
    const uint32_t src_rate = static_cast<uint32_t>(vi->rate);

    const ogg_int64_t total_pcm = ov_pcm_total(&ov, -1);
    if (total_pcm <= 0 || total_pcm > 44100LL * 45LL) { // SFX max ~45s em RAM
        ov_clear(&ov);
        return false;
    }

    const size_t raw_bytes = static_cast<size_t>(total_pcm) * static_cast<size_t>(src_channels) * 2u;
    auto* raw_pcm = static_cast<int16_t*>(std::malloc(raw_bytes));
    if (!raw_pcm) {
        ov_clear(&ov);
        return false;
    }

    size_t decoded_bytes = 0;
    int bitstream = 0;
    while (decoded_bytes < raw_bytes) {
        const int rd = static_cast<int>(ov_read(
            &ov,
            reinterpret_cast<char*>(raw_pcm) + decoded_bytes,
            static_cast<int>(raw_bytes - decoded_bytes),
            &bitstream
        ));
        if (rd <= 0) break;
        decoded_bytes += static_cast<size_t>(rd);
    }
    ov_clear(&ov);

    const uint32_t src_frames = static_cast<uint32_t>(decoded_bytes / (static_cast<size_t>(src_channels) * 2u));
    uint32_t dst_frames = 0;
    int16_t* stereo = resample_to_44100_stereo(raw_pcm, src_frames, src_channels, src_rate, dst_frames);
    std::free(raw_pcm);
    if (!stereo) return false;

    lock_audio();
    clips_[idx].playing = false;
    if (clips_[idx].stereo_pcm) std::free(clips_[idx].stereo_pcm);
    clips_[idx].stereo_pcm = stereo;
    clips_[idx].frames = dst_frames;
    clips_[idx].loop = loop;
    clips_[idx].cursor = 0;
    unlock_audio();
    return true;
}

void AudioEngine::close_bgm_stream_locked() {
    if (bgm_stream_.open) {
        ov_clear(&bgm_stream_.ov);
        bgm_stream_.open = false;
    }
    bgm_stream_.playing = false;
    bgm_stream_.pcm_frames = 0;
    bgm_stream_.pcm_index = 0;
    bgm_stream_.phase_q16 = 0;
    bgm_stream_loaded_ = false;
}

bool AudioEngine::refill_bgm_pcm_locked() {
    if (!bgm_stream_.open) return false;
    char raw[2048];
    int bitstream = 0;
    long rd = ov_read(&bgm_stream_.ov, raw, sizeof(raw), &bitstream);
    if (rd == 0 && bgm_stream_.loop) {
        ov_pcm_seek(&bgm_stream_.ov, 0);
        rd = ov_read(&bgm_stream_.ov, raw, sizeof(raw), &bitstream);
    }
    if (rd <= 0) {
        bgm_stream_.playing = false;
        return false;
    }

    const int16_t* src = reinterpret_cast<const int16_t*>(raw);
    const int n_samples = static_cast<int>(rd / 2);
    if (bgm_stream_.channels == 2) {
        const uint32_t frames = static_cast<uint32_t>(n_samples / 2);
        std::memcpy(bgm_stream_.pcm, src, frames * 4u);
        bgm_stream_.pcm_frames = frames;
    } else {
        const uint32_t frames = static_cast<uint32_t>(n_samples <= 1024 ? n_samples : 1024);
        for (uint32_t i = 0; i < frames; ++i) {
            bgm_stream_.pcm[i * 2u] = src[i];
            bgm_stream_.pcm[i * 2u + 1u] = src[i];
        }
        bgm_stream_.pcm_frames = frames;
    }
    bgm_stream_.pcm_index = 0;
    return bgm_stream_.pcm_frames > 0;
}

bool AudioEngine::play_bgm_stream(const char* rel_path, bool loop) {
    SceUID fd = open_asset_ro(rel_path);
    if (fd < 0) return false;

    lock_audio();
    close_bgm_stream_locked();
    bgm_stream_.io.fd = fd;
    if (ov_open_callbacks(&bgm_stream_.io.fd, &bgm_stream_.ov, nullptr, 0, make_psp_ov_callbacks()) != 0) {
        if (bgm_stream_.io.fd >= 0) {
            sceIoClose(bgm_stream_.io.fd);
            bgm_stream_.io.fd = -1;
        }
        unlock_audio();
        return false;
    }

    const vorbis_info* vi = ov_info(&bgm_stream_.ov, -1);
    if (!vi || (vi->channels != 1 && vi->channels != 2) || vi->rate <= 0) {
        ov_clear(&bgm_stream_.ov);
        unlock_audio();
        return false;
    }

    bgm_stream_.open = true;
    bgm_stream_.playing = true;
    bgm_stream_.loop = loop;
    bgm_stream_.channels = vi->channels;
    bgm_stream_.sample_rate = static_cast<uint32_t>(vi->rate);
    bgm_stream_.rate_step_q16 = static_cast<uint32_t>(
        (static_cast<uint64_t>(bgm_stream_.sample_rate) << 16) / 44100ULL
    );
    bgm_stream_.phase_q16 = 0;
    bgm_stream_.pcm_frames = 0;
    bgm_stream_.pcm_index = 0;
    bgm_stream_.prev_l = bgm_stream_.prev_r = 0;
    bgm_stream_.cur_l = bgm_stream_.cur_r = 0;
    std::snprintf(bgm_stream_.path, sizeof(bgm_stream_.path), "%s", rel_path);
    bgm_stream_loaded_ = true;
    unlock_audio();
    return true;
}

void AudioEngine::stop_bgm_stream() {
    lock_audio();
    if (bgm_stream_.open) {
        bgm_stream_.playing = false;
        ov_pcm_seek(&bgm_stream_.ov, 0);
        bgm_stream_.pcm_frames = 0;
        bgm_stream_.pcm_index = 0;
        bgm_stream_.phase_q16 = 0;
    }
    unlock_audio();
}

void AudioEngine::set_battle_music(bool battle) {
    const int hall_idx = static_cast<int>(AudioClip::BgmHall);
    const int bat_idx = static_cast<int>(AudioClip::BgmBattle);
    const bool has_ram_hall = (clips_[hall_idx].stereo_pcm != nullptr && clips_[hall_idx].frames > 0);
    const bool has_ram_bat = (clips_[bat_idx].stereo_pcm != nullptr && clips_[bat_idx].frames > 0);

    if (has_ram_hall || has_ram_bat) {
        const bool want_bat = battle && has_ram_bat;
        lock_audio();
        if (want_bat != battle_bgm_active_) {
            clips_[hall_idx].playing = false;
            clips_[bat_idx].playing = false;
            if (want_bat) {
                clips_[bat_idx].cursor = 0;
                clips_[bat_idx].playing = true;
            } else if (has_ram_hall) {
                clips_[hall_idx].cursor = 0;
                clips_[hall_idx].playing = true;
            }
            battle_bgm_active_ = want_bat;
        } else {
            const int active_idx = want_bat ? bat_idx : hall_idx;
            if (clips_[active_idx].stereo_pcm && !clips_[active_idx].playing) {
                clips_[active_idx].playing = true;
            }
        }
        unlock_audio();
        return;
    }

    if (battle == battle_bgm_active_ && bgm_stream_loaded_) {
        if (!bgm_stream_.playing) play(AudioClip::BgmHall);
        return;
    }
    const char* target = battle ? "assets/bgm/bgm_battle.ogg" : "assets/bgm/bgm_hall.ogg";
    if (play_bgm_stream(target, true)) {
        battle_bgm_active_ = battle;
    } else if (battle) {
        if (play_bgm_stream("assets/bgm/bgm_hall.ogg", true)) {
            battle_bgm_active_ = false;
        }
    }
}

void AudioEngine::set_sfx_volume(float vol) {
    sfx_vol_q8_ = static_cast<int>(clampf(vol, 0.0f, 1.0f) * 256.0f + 0.5f);
}

void AudioEngine::set_bgm_volume(float vol) {
    bgm_vol_q8_ = static_cast<int>(clampf(vol, 0.0f, 1.0f) * 256.0f + 0.5f);
}

void AudioEngine::play(AudioClip clip) {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return;
    if (clip == AudioClip::BgmHall && bgm_stream_loaded_) {
        lock_audio();
        if (bgm_stream_.open) {
            ov_pcm_seek(&bgm_stream_.ov, 0);
            bgm_stream_.pcm_frames = 0;
            bgm_stream_.pcm_index = 0;
            bgm_stream_.phase_q16 = 0;
            bgm_stream_.playing = true;
        }
        unlock_audio();
        return;
    }
    if (!clips_[idx].stereo_pcm || clips_[idx].frames == 0) return;
    clips_[idx].cursor = 0;
    clips_[idx].playing = true;
}

void AudioEngine::stop(AudioClip clip) {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return;
    if (clip == AudioClip::BgmHall) {
        if (bgm_stream_loaded_) stop_bgm_stream();
        clips_[static_cast<int>(AudioClip::BgmBattle)].playing = false;
    }
    clips_[idx].playing = false;
}

bool AudioEngine::is_loaded(AudioClip clip) const {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return false;
    if (clip == AudioClip::BgmHall && bgm_stream_loaded_) return true;
    return clips_[idx].stereo_pcm != nullptr && clips_[idx].frames > 0;
}

int AudioEngine::audio_thread_entry(unsigned int /*args*/, void* argp) {
    AudioEngine* self = *static_cast<AudioEngine**>(argp);
    self->audio_loop();
    return 0;
}

void AudioEngine::audio_loop() {
    int buf_idx = 0;

    while (running_) {
        int16_t* out_buf = dma_buf_[buf_idx];
        lock_audio();
        for (int i = 0; i < kBufFrames; ++i) {
            int32_t mix_l = 0;
            int32_t mix_r = 0;

            for (int c = 0; c < static_cast<int>(AudioClip::Count); ++c) {
                ClipData& cd = clips_[c];
                if (!cd.playing || !cd.stereo_pcm) continue;
                const uint32_t cur = cd.cursor;
                if (cur < cd.frames) {
                    const bool is_bgm = (c == static_cast<int>(AudioClip::BgmHall) ||
                                         c == static_cast<int>(AudioClip::BgmBattle));
                    const int vol_q8 = is_bgm ? bgm_vol_q8_ : sfx_vol_q8_;
                    mix_l += (static_cast<int32_t>(cd.stereo_pcm[cur * 2u]) * vol_q8) >> 8;
                    mix_r += (static_cast<int32_t>(cd.stereo_pcm[cur * 2u + 1u]) * vol_q8) >> 8;
                    const uint32_t next = cur + 1u;
                    if (next >= cd.frames) {
                        if (cd.loop) cd.cursor = 0;
                        else cd.playing = false;
                    } else {
                        cd.cursor = next;
                    }
                } else {
                    cd.playing = false;
                }
            }

            if (bgm_stream_.open && bgm_stream_.playing) {
                while (bgm_stream_.pcm_index >= bgm_stream_.pcm_frames) {
                    if (!refill_bgm_pcm_locked()) break;
                }
                if (bgm_stream_.playing && bgm_stream_.pcm_index < bgm_stream_.pcm_frames) {
                    const int16_t sl = bgm_stream_.pcm[bgm_stream_.pcm_index * 2u];
                    const int16_t sr = bgm_stream_.pcm[bgm_stream_.pcm_index * 2u + 1u];
                    mix_l += (static_cast<int32_t>(sl) * bgm_vol_q8_) >> 8;
                    mix_r += (static_cast<int32_t>(sr) * bgm_vol_q8_) >> 8;

                    bgm_stream_.phase_q16 += bgm_stream_.rate_step_q16;
                    const uint32_t adv = bgm_stream_.phase_q16 >> 16;
                    bgm_stream_.phase_q16 &= 0xFFFFu;
                    bgm_stream_.pcm_index += adv;
                }
            }

            out_buf[i * 2]     = soft_limit_s16(mix_l);
            out_buf[i * 2 + 1] = soft_limit_s16(mix_r);
        }
        unlock_audio();

        sceKernelDcacheWritebackRange(out_buf, static_cast<unsigned int>(kBufBytes));
        sceAudioOutputBlocking(channel_, PSP_AUDIO_VOLUME_MAX, out_buf);
        buf_idx ^= 1;
    }
}

} // namespace dmc
