#pragma once

#include <cstdint>
#include "audio/audio.hpp"
#include "audio/cutscene_audio.hpp"
#include "core/input.hpp"
#include "core/types.hpp"
#include "player/dante.hpp"

namespace dmc {

class EnemySystem;
class GuRenderer;
class Room;

// Formato binario FMV proprietario leve (.dmv): MJPEG baseline 480x272 + audio .ogg sincronizado
struct DmvHeader {
    char magic[4];            // "DMCV"
    uint16_t version;         // 1
    uint16_t width;           // 480
    uint16_t height;          // 272
    uint16_t flags;           // 0
    uint32_t frame_count;
    uint32_t fps_num;         // ex: 30000
    uint32_t fps_den;         // ex: 1001
    uint32_t max_frame_bytes;
    uint32_t index_offset;    // sizeof(DmvHeader) == 32 (alinhado em 16 bytes)
};
static_assert(sizeof(DmvHeader) == 32, "DmvHeader must be 32 bytes");

struct DmvFrameEntry {
    uint32_t offset;
    uint32_t size;
};
static_assert(sizeof(DmvFrameEntry) == 8, "DmvFrameEntry must be 8 bytes");

enum class CutsceneId : uint8_t {
    None = 0,
    SpardaPrologue,     // FMV 1: S01_1.PSS 0..39s (sparda_prologue.dmv + .wav)
    TrishOffice,        // FMV 2: S01_1.PSS 39..63.9s (trish_office.dmv + .wav)
    MalletArrival,      // FMV 3: S0101_3.PSS (mallet_arrival.dmv + .wav)
    MarionetteAwaken    // Panoramica in-engine real em R11C ao despertar as Marionettes (sem dialogo falso)
};

struct CutsceneCamKey {
    float time = 0.0f;
    Vec3 eye{};
    Vec3 target{};
    float fov_deg = 50.0f;
    bool hard_cut = false;
};

struct CutsceneActorKey {
    float time = 0.0f;
    Vec3 pos{};
    float yaw = 0.0f;
    DanteState anim_state = DanteState::Idle;
};

struct CutsceneSubtitle {
    float start_time = 0.0f;
    float end_time = 0.0f;
    const char* speaker = "";
    const char* text = "";
};

struct CutsceneAudioCue {
    float time = 0.0f;
    AudioClip clip = AudioClip::SwordSlash;
};

class CutsceneManager {
public:
    CutsceneManager() = default;
    ~CutsceneManager() { release(); }

    CutsceneManager(const CutsceneManager&) = delete;
    CutsceneManager& operator=(const CutsceneManager&) = delete;

    // Tenta iniciar FMV real (assets/cutscenes/<slug>.dmv + .ogg); caso ausente, cai no fallback in-engine
    bool start(CutsceneId id, AudioEngine& audio);
    void stop(AudioEngine& audio);
    void release();

    // Retorna true enquanto a cutscene estiver rodando; false quando encerrar e liberar memoria
    bool update(float dt, const InputState& input, Dante& dante, AudioEngine& audio);

    void render(GuRenderer& renderer,
                const Room& room,
                const Dante& dante,
                const EnemySystem& enemies,
                float elapsed_time) const;

    bool is_active() const { return mode_ != Mode::Inactive; }
    bool is_fmv_mode() const { return mode_ == Mode::Fmv; }
    CutsceneId active_id() const { return active_id_; }

private:
    enum class Mode : uint8_t {
        Inactive = 0,
        Fmv,
        InEngine
    };

    bool try_start_fmv(const char* slug, AudioEngine& audio);
    void start_in_engine(CutsceneId id);
    bool decode_fmv_frame(uint32_t frame_idx);
    void shutdown_hw_jpeg();

    Mode mode_ = Mode::Inactive;
    CutsceneId active_id_ = CutsceneId::None;

    float elapsed_ = 0.0f;
    float duration_ = 0.0f;
    float fade_alpha_ = 1.0f;
    bool skipping_ = false;
    float skip_fade_ = 0.0f;

    // Estado FMV (.dmv + sceJpeg / libjpeg fallback)
    int fmv_fd_ = -1;
    DmvHeader fmv_hdr_{};
    DmvFrameEntry* fmv_index_ = nullptr;
    uint8_t* jpeg_buf_ = nullptr;
    uint8_t* rgba_buf_ = nullptr;   // Buffer RGBA8888 decodificado pelo sceJpeg/libjpeg
    uint16_t* tex_5650_ = nullptr;  // 512 x 274 x 2 bytes em RAM alinhada em 64B (0 bytes de VRAM!)
    int32_t decoded_frame_ = -1;
    bool hw_avcodec_loaded_ = false;
    bool hw_jpeg_inited_ = false;
    bool hw_jpeg_created_ = false;
    bool use_hw_jpeg_ = false;
    bool started_fmv_audio_ = false;
    CutsceneAudioStreamer fmv_audio_{};
    uint64_t fmv_start_tick_ = 0;
    float inv_tick_res_ = 1.0f / 1000000.0f;

    // Estado timeline in-engine
    static constexpr int kMaxCamKeys = 8;
    static constexpr int kMaxActorKeys = 8;
    static constexpr int kMaxSubtitles = 6;
    static constexpr int kMaxAudioCues = 6;

    CutsceneCamKey cam_keys_[kMaxCamKeys]{};
    int cam_key_count_ = 0;
    CutsceneActorKey actor_keys_[kMaxActorKeys]{};
    int actor_key_count_ = 0;
    CutsceneSubtitle subtitles_[kMaxSubtitles]{};
    int subtitle_count_ = 0;
    CutsceneAudioCue audio_cues_[kMaxAudioCues]{};
    bool cue_fired_[kMaxAudioCues]{};
    int audio_cue_count_ = 0;

    Vec3 cam_eye_{0.0f, 2.0f, 4.0f};
    Vec3 cam_target_{0.0f, 1.0f, 0.0f};
    float cam_fov_ = 50.0f;
    int active_subtitle_ = -1;
};

} // namespace dmc
