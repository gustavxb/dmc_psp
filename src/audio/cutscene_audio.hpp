#pragma once

#include <cstdint>
#include <pspaudio.h>

namespace dmc {

// Player dedicado de audio PCM 44.1 kHz estereo para cutscenes FMV.
// Faz pre-carregamento integral em RAM (64 MB desbloqueados no PSP-3001) antes de iniciar
// o video (zero competicao com USBHostFS/Memory Stick durante a reproducao) e envia
// chunks alinhados em 64 bytes com sceKernelDcacheWritebackRange antes de cada DMA.
class CutsceneAudioStreamer {
public:
    static constexpr int kChunkFrames = PSP_AUDIO_SAMPLE_ALIGN(2048);
    static constexpr uint32_t kChunkBytes = static_cast<uint32_t>(kChunkFrames) * 4u;
    static constexpr uint32_t kMaxWavBytes = 24u * 1024u * 1024u;
    static constexpr int kHwMaxVol = 0x7800; // <= PSP_AUDIO_VOLUME_MAX (0x8000)

    CutsceneAudioStreamer() = default;
    ~CutsceneAudioStreamer() { stop(); }

    CutsceneAudioStreamer(const CutsceneAudioStreamer&) = delete;
    CutsceneAudioStreamer& operator=(const CutsceneAudioStreamer&) = delete;

    bool start(const char* wav_rel_path);
    void stop();

    void set_volume(float vol);
    float played_seconds() const;

    bool is_active() const { return active_; }
    bool is_playing() const { return active_ && !finished_; }
    bool is_finished() const { return finished_; }

private:
    bool preload_wav_to_ram(const char* wav_rel_path);

    static int out_thread_entry(unsigned int args, void* argp);
    void out_loop();

    int ch_ = -1;
    int out_thread_id_ = -1;

    int16_t* pcm_ram_ = nullptr;
    int16_t* dma_buf_[2]{};

    uint32_t total_frames_ = 0;
    volatile uint32_t pushed_frames_ = 0;
    volatile uint64_t last_push_tick_ = 0;
    float inv_tick_res_ = 1.0f / 1000000.0f;

    volatile float vol_scale_ = 1.0f;
    volatile bool active_ = false;
    volatile bool finished_ = false;
    volatile bool stop_requested_ = false;
};

} // namespace dmc
