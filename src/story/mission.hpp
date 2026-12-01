#pragma once

#include <cstdint>

namespace dmc {

// Estados reais da campanha (ordem canonica do DMC1)
enum class GameState : uint8_t {
    TitleScreen = 0,
    CutsceneSparda,
    CutsceneTrishOffice,
    CutsceneMalletArrival,
    MissionStartScreen,
    Mission1Gameplay,
    MissionClearScreen,
    GameOverScreen
};

// Tabela orientada a dados das 23 missoes do DMC1 (cards reais extraidos de STATUS_U/MI_IMG_U.ITM)
struct MissionConfig {
    int id;                  // 1..23
    const char* title;       // titulo impresso no card original
    const char* card_path;   // textura T8 512x512 (512x448 util) gerada por tools/extract_mission_screens.py
    int first_room;          // indice de sala jogavel inicial (-1 = mapa da missao ainda nao extraido)
    int seal_orbs;           // Red Orbs exigidos pelo selo da porta final (0 = sem selo)
    bool playable;           // true somente quando salas/dados reais da missao ja foram extraidos
};

constexpr int kMissionCount = 23;

constexpr MissionConfig kMissions[kMissionCount] = {
    { 1, "CURSE OF THE BLOODY PUPPETS",       "assets/ui/mission_01.dmct",  0, 45, true},
    { 2, "JUDGE OF DEATH",                    "assets/ui/mission_02.dmct", -1,  0, false},
    { 3, "DESTROYER OF ARDOR",                "assets/ui/mission_03.dmct", -1,  0, false},
    { 4, "BLACK KNIGHT",                      "assets/ui/mission_04.dmct", -1,  0, false},
    { 5, "GUIDING OF THE SOUL",               "assets/ui/mission_05.dmct", -1,  0, false},
    { 6, "EVIL OF THE WATERWAYS",             "assets/ui/mission_06.dmct", -1,  0, false},
    { 7, "HOLDING THE KEY OF ARDOR",          "assets/ui/mission_07.dmct", -1,  0, false},
    { 8, "THE LEGENDARY KNIGHT RETURNS",      "assets/ui/mission_08.dmct", -1,  0, false},
    { 9, "NEW STRENGTH",                      "assets/ui/mission_09.dmct", -1,  0, false},
    {10, "CANYON OF MIST",                    "assets/ui/mission_10.dmct", -1,  0, false},
    {11, "FATE",                              "assets/ui/mission_11.dmct", -1,  0, false},
    {12, "GHOST SHIP",                        "assets/ui/mission_12.dmct", -1,  0, false},
    {13, "ABYSS",                             "assets/ui/mission_13.dmct", -1,  0, false},
    {14, "DEEP DARKNESS & TOWERING MOUNTAINS","assets/ui/mission_14.dmct", -1,  0, false},
    {15, "WHEEL OF DESTINY",                  "assets/ui/mission_15.dmct", -1,  0, false},
    {16, "NIGHTMARE OF DARKNESS",             "assets/ui/mission_16.dmct", -1,  0, false},
    {17, "PARTED MEMENTO",                    "assets/ui/mission_17.dmct", -1,  0, false},
    {18, "SPIRIT STONE \"ELIXIR\"",           "assets/ui/mission_18.dmct", -1,  0, false},
    {19, "ENTER THE CORRUPTED WORLD",         "assets/ui/mission_19.dmct", -1,  0, false},
    {20, "SHOWDOWN WITH NIGHTMARE",           "assets/ui/mission_20.dmct", -1,  0, false},
    {21, "LIVING CAVE",                       "assets/ui/mission_21.dmct", -1,  0, false},
    {22, "LEGENDARY BATTLE",                  "assets/ui/mission_22.dmct", -1,  0, false},
    {23, "MOTHER'S GUIDE",                    "assets/ui/mission_23.dmct", -1,  0, false},
};

inline const MissionConfig& mission_config(int id) {
    const int i = (id >= 1 && id <= kMissionCount) ? id - 1 : 0;
    return kMissions[i];
}

} // namespace dmc
