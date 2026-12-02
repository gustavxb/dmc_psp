#pragma once

#include <cstdint>
#include "assets/model.hpp"
#include "audio/audio.hpp"
#include "audio/cutscene_audio.hpp"
#include "core/input.hpp"
#include "core/types.hpp"
#include "player/dante.hpp"
#include "render/gu_renderer.hpp"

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
    TitleIntro,         // FMV 0: TITLE.PSS (title_intro.dmv + .wav, logo/abertura antes da tela titulo)
    DemoAttract0,       // FMV Attract 0: DEMO0.PSS (demo_attract_0.dmv + .wav)
    DemoAttract1,       // FMV Attract 1: DEMO1U.PSS (demo_attract_1.dmv + .wav)
    SpardaPrologue,     // FMV 1: S01_1.PSS 0..37.95s (sparda_prologue.dmv + .wav)
    TrishOffice,        // FMV 2: S01_1.PSS 37.95..63.9s (trish_office.dmv + .wav)
    TrishOfficeFight,   // In-Engine: R002.FSD (Dante vs Trish no escritorio + moto + raios)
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

struct CutscenePropKey {
    float time = 0.0f;
    Vec3 pos{};
    Vec3 rot{};
    bool visible = true;
};

struct CutsceneFlashEvent {
    float start_time = 0.0f;
    float duration = 0.12f;
    uint32_t color = 0xFFFFFFFF;
};

class CutsceneManager {
public:
    CutsceneManager() = default;
    ~CutsceneManager() { release(); }

    CutsceneManager(const CutsceneManager&) = delete;
    CutsceneManager& operator=(const CutsceneManager&) = delete;

    // Tenta iniciar FMV real (assets/cutscenes/<slug>.dmv + .wav) ou cutscene in-engine (R00D/R11C)
    bool start(CutsceneId id, AudioEngine& audio, GuRenderer* renderer = nullptr);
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
    void start_in_engine(CutsceneId id, GuRenderer* renderer);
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
    static constexpr int kMaxCamKeys = 16;
    static constexpr int kMaxActorKeys = 16;
    static constexpr int kMaxPropKeys = 12;
    static constexpr int kMaxSubtitles = 10;
    static constexpr int kMaxAudioCues = 16;
    static constexpr int kMaxFlashes = 10;

    CutsceneCamKey cam_keys_[kMaxCamKeys]{};
    int cam_key_count_ = 0;
    CutsceneActorKey actor_keys_[kMaxActorKeys]{};
    int actor_key_count_ = 0;
    CutscenePropKey trish_keys_[kMaxPropKeys]{};
    int trish_key_count_ = 0;
    CutscenePropKey bike_keys_[kMaxPropKeys]{};
    int bike_key_count_ = 0;
    CutsceneSubtitle subtitles_[kMaxSubtitles]{};
    int subtitle_count_ = 0;
    CutsceneAudioCue audio_cues_[kMaxAudioCues]{};
    bool cue_fired_[kMaxAudioCues]{};
    int audio_cue_count_ = 0;
    CutsceneFlashEvent flashes_[kMaxFlashes]{};
    int flash_count_ = 0;

    // Atores 3D opcionais para cutscenes in-engine (Trish EM28 + Moto EM40)
    Model trish_model_{};
    Model bike_model_{};
    GuRenderer* prop_renderer_ = nullptr;
    VramPoolMark prop_vram_mark_{};
    bool prop_vram_marked_ = false;

    Vec3 trish_pos_{};
    Vec3 trish_rot_{};
    bool trish_visible_ = false;
    Vec3 bike_pos_{};
    Vec3 bike_rot_{};
    bool bike_visible_ = false;
    bool lightning_active_ = false;
    uint32_t active_flash_color_ = 0;

    Vec3 cam_eye_{0.0f, 2.0f, 4.0f};
    Vec3 cam_target_{0.0f, 1.0f, 0.0f};
    float cam_fov_ = 50.0f;
    int active_subtitle_ = -1;
};

} // namespace dmc
