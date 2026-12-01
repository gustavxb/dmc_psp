#pragma once

#include <cstdint>
#include <tremor/ivorbisfile.h>

namespace dmc {

enum class AudioClip : uint8_t {
    TitleVoice = 0, // assets/audio/dmc_title.wav/.ogg ("Devil May Cry!")
    MenuMove,       // assets/audio/menu_move.wav/.ogg
    MenuConfirm,    // assets/audio/menu_ok.wav/.ogg
    SwordSlash,     // assets/audio/sword.wav/.ogg
    Gunshot,        // assets/audio/gun.wav/.ogg
    HitImpact,      // assets/audio/hit.wav/.ogg
    DevilTrigger,   // assets/audio/dt.wav/.ogg
    BgmHall,        // assets/bgm/bgm_hall.wav (pre-carregado na RAM 64MB, loop)
    BgmBattle,      // assets/bgm/bgm_battle.wav (pre-carregado na RAM 64MB, loop)
    Count
};

// Player leve para PSP-3001 suportando SFX em RAM (WAV PCM / OGG Vorbis via Tremor)
// e BGM em streaming direto (.ogg) ou loop em memoria (.wav) com suporte host0:/ e ms0:/
class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine() { shutdown(); }

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    void init();
    void shutdown();

    void load_default_dmc1_clips();
    bool load_clip(AudioClip clip, const char* rel_path, bool loop = false);
    bool load_wav(AudioClip clip, const char* rel_path, bool loop = false);
    bool load_ogg(AudioClip clip, const char* rel_path, bool loop = false);

    bool play_bgm_stream(const char* rel_path, bool loop = true);
    void stop_bgm_stream();
    void set_battle_music(bool battle);

    void set_sfx_volume(float vol); // 0.0 .. 1.0
    void set_bgm_volume(float vol); // 0.0 .. 1.0

    void play(AudioClip clip);
    void stop(AudioClip clip);
    bool is_loaded(AudioClip clip) const;
    bool is_bgm_streaming() const { return bgm_stream_loaded_; }

private:
    struct ClipData {
        int16_t* stereo_pcm = nullptr;
        uint32_t frames = 0;
        bool loop = false;
        volatile bool playing = false;
        volatile uint32_t cursor = 0;
    };

    struct IoDatasource {
        int fd = -1;
    };

    struct BgmStream {
        bool open = false;
        bool playing = false;
        bool loop = true;
        OggVorbis_File ov{};
        IoDatasource io{};
        int channels = 2;
        uint32_t sample_rate = 44100;
        uint32_t rate_step_q16 = 65536u;
        uint32_t phase_q16 = 0;
        int16_t pcm[2048]{}; // frames estereo intercalados (ate 1024 frames)
        uint32_t pcm_frames = 0;
        uint32_t pcm_index = 0;
        int16_t prev_l = 0;
        int16_t prev_r = 0;
        int16_t cur_l = 0;
        int16_t cur_r = 0;
        char path[256]{};
    };

    void close_bgm_stream_locked();
    bool refill_bgm_pcm_locked();
    void lock_audio() const;
    void unlock_audio() const;

    static int audio_thread_entry(unsigned int args, void* argp);
    void audio_loop();

    ClipData clips_[static_cast<int>(AudioClip::Count)]{};
    BgmStream bgm_stream_{};
    bool bgm_stream_loaded_ = false;
    bool battle_bgm_active_ = false;
    int sfx_vol_q8_ = 200;
    int bgm_vol_q8_ = 160;

    int16_t* dma_buf_[2]{nullptr, nullptr};
    int audio_sema_ = -1;
    int channel_ = -1;
    int thread_id_ = -1;
    volatile bool running_ = false;
};

} // namespace dmc
