#pragma once

#include <cstdint>

namespace dmc {

enum class AudioClip : uint8_t {
    TitleVoice = 0, // assets/audio/dmc_title.wav ("Devil May Cry!")
    MenuMove,       // assets/audio/menu_move.wav
    MenuConfirm,    // assets/audio/menu_ok.wav
    SwordSlash,     // assets/audio/sword.wav
    Gunshot,        // assets/audio/gun.wav
    BgmHall,        // assets/audio/bgm_hall.wav (loop)
    Count
};

class AudioEngine {
public:
    void init();
    void shutdown();

    void load_default_dmc1_clips();
    bool load_wav(AudioClip clip, const char* rel_path, bool loop = false);

    void play(AudioClip clip);
    void stop(AudioClip clip);
    bool is_loaded(AudioClip clip) const;

private:
    struct ClipData {
        int16_t* stereo_pcm = nullptr;
        uint32_t frames = 0;
        bool loop = false;
        volatile bool playing = false;
        volatile uint32_t cursor = 0;
    };

    static int audio_thread_entry(unsigned int args, void* argp);
    void audio_loop();

    ClipData clips_[static_cast<int>(AudioClip::Count)]{};
    int channel_ = -1;
    int thread_id_ = -1;
    volatile bool running_ = false;
};

} // namespace dmc
