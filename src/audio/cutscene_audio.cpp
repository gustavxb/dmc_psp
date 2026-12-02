#include "audio/cutscene_audio.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <pspkernel.h>
#include <psprtc.h>
#include "core/types.hpp"

namespace dmc {

namespace {

int open_asset_ro(const char* rel_path) {
    int fd = sceIoOpen(rel_path, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;
    char full[280];
    std::snprintf(full, sizeof(full), "host0:/%.255s", rel_path);
    return sceIoOpen(full, PSP_O_RDONLY, 0);
}

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

bool CutsceneAudioStreamer::preload_wav_to_ram(const char* wav_rel_path) {
    if (!wav_rel_path || wav_rel_path[0] == '\0') return false;

    int fd = open_asset_ro(wav_rel_path);
    if (fd < 0) return false;

    uint8_t riff[12]{};
    if (sceIoRead(fd, riff, 12) != 12 ||
        std::memcmp(riff, "RIFF", 4) != 0 ||
        std::memcmp(riff + 8, "WAVE", 4) != 0) {
        sceIoClose(fd);
        return false;
    }

    bool got_fmt = false;
    bool got_data = false;
    uint16_t fmt_tag = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    uint32_t data_bytes = 0;

    while (true) {
        uint8_t chdr[8]{};
        if (sceIoRead(fd, chdr, 8) != 8) break;
        const uint32_t chunk_sz = read_u32_le(chdr + 4);

        if (std::memcmp(chdr, "fmt ", 4) == 0 && chunk_sz >= 16u) {
            uint8_t fmt[16]{};
            if (sceIoRead(fd, fmt, 16) != 16) break;
            fmt_tag = read_u16_le(fmt + 0);
            channels = read_u16_le(fmt + 2);
            sample_rate = read_u32_le(fmt + 4);
            bits_per_sample = read_u16_le(fmt + 14);
            got_fmt = true;
            if (chunk_sz > 16u) {
                sceIoLseek32(fd, static_cast<int>(chunk_sz - 16u), PSP_SEEK_CUR);
            }
        } else if (std::memcmp(chdr, "data", 4) == 0) {
            if (got_fmt && fmt_tag == 1u && channels == 2u &&
                sample_rate == 44100u && bits_per_sample == 16u &&
                chunk_sz >= 4u && chunk_sz <= kMaxWavBytes) {
                data_bytes = chunk_sz & ~3u;
                got_data = true;
            }
            break;
        } else {
            const uint32_t skip = chunk_sz + (chunk_sz & 1u);
            sceIoLseek32(fd, static_cast<int>(skip), PSP_SEEK_CUR);
        }
    }

    if (!got_data || data_bytes == 0u) {
        sceIoClose(fd);
        return false;
    }

    auto* buf = static_cast<int16_t*>(memalign(64, data_bytes));
    if (!buf) {
        sceIoClose(fd);
        return false;
    }

    uint32_t off = 0u;
    constexpr uint32_t kReadBlock = 131072u;
    uint8_t* dst = reinterpret_cast<uint8_t*>(buf);
    while (off < data_bytes) {
        const uint32_t rem = data_bytes - off;
        const int want = static_cast<int>(rem < kReadBlock ? rem : kReadBlock);
        const int rd = sceIoRead(fd, dst + off, want);
        if (rd <= 0) break;
        off += static_cast<uint32_t>(rd);
    }
    sceIoClose(fd);

    off &= ~3u;
    if (off == 0u) {
        std::free(buf);
        return false;
    }

    pcm_ram_ = buf;
    total_frames_ = off / 4u;
    return true;
}

bool CutsceneAudioStreamer::start(const char* wav_rel_path) {
    stop();

    if (!preload_wav_to_ram(wav_rel_path)) {
        return false;
    }

    ch_ = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, kChunkFrames, PSP_AUDIO_FORMAT_STEREO);
    if (ch_ < 0) {
        stop();
        return false;
    }

    dma_buf_[0] = static_cast<int16_t*>(memalign(64, kChunkBytes));
    dma_buf_[1] = static_cast<int16_t*>(memalign(64, kChunkBytes));
    if (!dma_buf_[0] || !dma_buf_[1]) {
        stop();
        return false;
    }
    std::memset(dma_buf_[0], 0, kChunkBytes);
    std::memset(dma_buf_[1], 0, kChunkBytes);
    sceKernelDcacheWritebackRange(dma_buf_[0], kChunkBytes);
    sceKernelDcacheWritebackRange(dma_buf_[1], kChunkBytes);

    pushed_frames_ = 0u;
    last_push_tick_ = 0ULL;
    const uint32_t res = sceRtcGetTickResolution();
    inv_tick_res_ = (res > 0u) ? (1.0f / static_cast<float>(res)) : (1.0f / 1000000.0f);

    vol_scale_ = 1.0f;
    finished_ = false;
    stop_requested_ = false;

    CutsceneAudioStreamer* self = this;
    out_thread_id_ = sceKernelCreateThread(
        "dmc_cs_audio", out_thread_entry, 0x10, 0x4000, PSP_THREAD_ATTR_USER, nullptr);
    if (out_thread_id_ < 0) {
        stop();
        return false;
    }

    active_ = true;
    sceKernelStartThread(out_thread_id_, sizeof(self), &self);
    return true;
}

void CutsceneAudioStreamer::stop() {
    stop_requested_ = true;
    vol_scale_ = 0.0f;
    __sync_synchronize();

    if (out_thread_id_ >= 0) {
        sceKernelWaitThreadEnd(out_thread_id_, nullptr);
        sceKernelDeleteThread(out_thread_id_);
        out_thread_id_ = -1;
    }
    if (ch_ >= 0) {
        sceAudioChRelease(ch_);
        ch_ = -1;
    }
    if (dma_buf_[0]) {
        std::free(dma_buf_[0]);
        dma_buf_[0] = nullptr;
    }
    if (dma_buf_[1]) {
        std::free(dma_buf_[1]);
        dma_buf_[1] = nullptr;
    }
    if (pcm_ram_) {
        std::free(pcm_ram_);
        pcm_ram_ = nullptr;
    }

    total_frames_ = 0u;
    pushed_frames_ = 0u;
    last_push_tick_ = 0ULL;
    active_ = false;
    finished_ = false;
    stop_requested_ = false;
}

void CutsceneAudioStreamer::set_volume(float vol) {
    vol_scale_ = clampf(vol, 0.0f, 1.0f);
}

float CutsceneAudioStreamer::played_seconds() const {
    if (!active_) return 0.0f;

    __sync_synchronize();
    const uint32_t pushed = pushed_frames_;
    if (pushed == 0u) return 0.0f;

    const uint32_t chunk = static_cast<uint32_t>(kChunkFrames);
    const uint32_t base_frames = (pushed > chunk) ? (pushed - chunk) : 0u;
    float sec = static_cast<float>(base_frames) / 44100.0f;

    if (!finished_) {
        uint64_t now_tick = 0ULL;
        sceRtcGetCurrentTick(&now_tick);
        const uint64_t prev = last_push_tick_;
        if (now_tick >= prev) {
            const float dt_sub = static_cast<float>(now_tick - prev) * inv_tick_res_;
            sec += clampf(dt_sub, 0.0f, static_cast<float>(kChunkFrames) / 44100.0f);
        }
    }

    const float max_sec = static_cast<float>(total_frames_) / 44100.0f;
    return clampf(sec, 0.0f, max_sec);
}

int CutsceneAudioStreamer::out_thread_entry(unsigned int /*args*/, void* argp) {
    CutsceneAudioStreamer* self = *static_cast<CutsceneAudioStreamer**>(argp);
    self->out_loop();
    return 0;
}

void CutsceneAudioStreamer::out_loop() {
    int buf_idx = 0;
    uint32_t cursor = 0u;
    uint64_t tick = 0ULL;
    sceRtcGetCurrentTick(&tick);
    last_push_tick_ = tick;

    while (!stop_requested_ && cursor < total_frames_) {
        const uint32_t rem = total_frames_ - cursor;
        const uint32_t chunk = static_cast<uint32_t>(kChunkFrames);
        const uint32_t got = (rem < chunk) ? rem : chunk;
        int16_t* dst = dma_buf_[buf_idx];

        std::memcpy(dst, pcm_ram_ + static_cast<size_t>(cursor) * 2u, got * 4u);
        if (got < chunk) {
            std::memset(dst + static_cast<size_t>(got) * 2u, 0, (chunk - got) * 4u);
        }

        // Garante coerencia entre D-cache da CPU e DMA de audio do PSP
        sceKernelDcacheWritebackRange(dst, kChunkBytes);

        const float vs = clampf(vol_scale_, 0.0f, 1.0f);
        const int hw_vol = static_cast<int>(static_cast<float>(kHwMaxVol) * vs);
        sceAudioOutputPannedBlocking(ch_, hw_vol, hw_vol, dst);

        sceRtcGetCurrentTick(&tick);
        last_push_tick_ = tick;
        pushed_frames_ += got;
        cursor += got;
        buf_idx ^= 1;
    }

    if (cursor >= total_frames_) {
        finished_ = true;
    }

    // Descarrega silencio com writeback antes de liberar o canal de hardware
    std::memset(dma_buf_[buf_idx], 0, kChunkBytes);
    sceKernelDcacheWritebackRange(dma_buf_[buf_idx], kChunkBytes);
    sceAudioOutputPannedBlocking(ch_, 0, 0, dma_buf_[buf_idx]);
}

} // namespace dmc
