#include "core/audio.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pspaudio.h>
#include <pspkernel.h>
#include "core/types.hpp"

namespace dmc {

namespace {

constexpr int kBufFrames = 512;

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

} // namespace

void AudioEngine::init() {
    if (running_) return;

    channel_ = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, kBufFrames, PSP_AUDIO_FORMAT_STEREO);
    if (channel_ < 0) return;

    load_default_dmc1_clips();

    running_ = true;
    AudioEngine* self = this;
    thread_id_ = sceKernelCreateThread("dmc_audio", audio_thread_entry, 0x12, 0x4000,
                                       PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU, nullptr);
    if (thread_id_ >= 0) {
        sceKernelStartThread(thread_id_, sizeof(self), &self);
    } else {
        running_ = false;
        sceAudioChRelease(channel_);
        channel_ = -1;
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
    for (int i = 0; i < static_cast<int>(AudioClip::Count); ++i) {
        if (clips_[i].stereo_pcm) {
            std::free(clips_[i].stereo_pcm);
            clips_[i].stereo_pcm = nullptr;
        }
        clips_[i].frames = 0;
        clips_[i].playing = false;
    }
}

void AudioEngine::load_default_dmc1_clips() {
    load_wav(AudioClip::TitleVoice,  "assets/audio/dmc_title.wav", false);
    load_wav(AudioClip::MenuMove,    "assets/audio/menu_move.wav", false);
    load_wav(AudioClip::MenuConfirm, "assets/audio/menu_ok.wav",   false);
    load_wav(AudioClip::SwordSlash,  "assets/audio/sword.wav",     false);
    load_wav(AudioClip::Gunshot,     "assets/audio/gun.wav",       false);
    load_wav(AudioClip::BgmHall,     "assets/audio/bgm_hall.wav",  true);
}

// Parser RIFF/WAVE completo (suporta chunks extras como LIST/INFO/JUNK de PSound/vgmstream/FFmpeg)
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
                (sample_rate != 44100 && sample_rate != 22050) ||
                chunk_size == 0 || chunk_size > 12u * 1024u * 1024u) {
                break;
            }
            raw_data = static_cast<uint8_t*>(std::malloc(chunk_size));
            if (!raw_data) break;
            if (sceIoRead(fd, raw_data, chunk_size) != static_cast<int>(chunk_size)) {
                std::free(raw_data);
                raw_data = nullptr;
                break;
            }
            data_bytes = chunk_size;
            break;
        } else {
            // Pula chunks auxiliares (LIST, INFO, fact, JUNK, etc.)
            const uint32_t skip = chunk_size + (chunk_size & 1u);
            sceIoLseek32(fd, static_cast<int>(skip), PSP_SEEK_CUR);
        }
    }
    sceIoClose(fd);

    if (!raw_data || data_bytes == 0) return false;

    const auto* src = reinterpret_cast<const int16_t*>(raw_data);
    const uint32_t src_frames = data_bytes / (channels * 2u);
    const uint32_t mult = (sample_rate == 22050) ? 2u : 1u;
    const uint32_t dst_frames = src_frames * mult;

    auto* stereo = static_cast<int16_t*>(std::malloc(dst_frames * 4u));
    if (!stereo) {
        std::free(raw_data);
        return false;
    }

    for (uint32_t i = 0; i < src_frames; ++i) {
        const int16_t l = (channels == 1) ? src[i] : src[i * 2u];
        const int16_t r = (channels == 1) ? src[i] : src[i * 2u + 1u];
        for (uint32_t k = 0; k < mult; ++k) {
            const uint32_t dst_i = (i * mult + k) * 2u;
            stereo[dst_i] = l;
            stereo[dst_i + 1u] = r;
        }
    }
    std::free(raw_data);

    clips_[idx].playing = false;
    if (clips_[idx].stereo_pcm) std::free(clips_[idx].stereo_pcm);
    clips_[idx].stereo_pcm = stereo;
    clips_[idx].frames = dst_frames;
    clips_[idx].loop = loop;
    clips_[idx].cursor = 0;
    return true;
}

void AudioEngine::play(AudioClip clip) {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return;
    if (!clips_[idx].stereo_pcm || clips_[idx].frames == 0) return;
    clips_[idx].cursor = 0;
    clips_[idx].playing = true;
}

void AudioEngine::stop(AudioClip clip) {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return;
    clips_[idx].playing = false;
}

bool AudioEngine::is_loaded(AudioClip clip) const {
    const int idx = static_cast<int>(clip);
    if (idx < 0 || idx >= static_cast<int>(AudioClip::Count)) return false;
    return clips_[idx].stereo_pcm != nullptr && clips_[idx].frames > 0;
}

int AudioEngine::audio_thread_entry(unsigned int /*args*/, void* argp) {
    AudioEngine* self = *static_cast<AudioEngine**>(argp);
    self->audio_loop();
    return 0;
}

void AudioEngine::audio_loop() {
    alignas(64) int16_t out_buf[kBufFrames * 2];

    while (running_) {
        for (int i = 0; i < kBufFrames; ++i) {
            int32_t mix_l = 0;
            int32_t mix_r = 0;

            for (int c = 0; c < static_cast<int>(AudioClip::Count); ++c) {
                ClipData& cd = clips_[c];
                if (!cd.playing || !cd.stereo_pcm) continue;
                const uint32_t cur = cd.cursor;
                if (cur < cd.frames) {
                    mix_l += cd.stereo_pcm[cur * 2u];
                    mix_r += cd.stereo_pcm[cur * 2u + 1u];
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

            if (mix_l > 32767) mix_l = 32767;
            if (mix_l < -32768) mix_l = -32768;
            if (mix_r > 32767) mix_r = 32767;
            if (mix_r < -32768) mix_r = -32768;

            out_buf[i * 2]     = static_cast<int16_t>(mix_l);
            out_buf[i * 2 + 1] = static_cast<int16_t>(mix_r);
        }

        sceAudioOutputBlocking(channel_, PSP_AUDIO_VOLUME_MAX, out_buf);
    }
}

} // namespace dmc
