#pragma once

#include <cstdio>
#include <pspkernel.h>

namespace dmc {

// Abre asset em modo leitura suportando todos os modos de execucao do PSP:
// 1) Caminho relativo (EBOOT.PBP em ms0:/PSP/GAME/DMC1_PSP/)
// 2) Imagem UMD ISO/CSO/ZSO (disc0:/PSP_GAME/USRDIR/)
// 3) PSPLink USB (host0:/)
inline SceUID open_asset_ro(const char* rel_path) {
    if (!rel_path || rel_path[0] == '\0') return -1;

    SceUID fd = sceIoOpen(rel_path, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;

    char full[300];
    std::snprintf(full, sizeof(full), "disc0:/PSP_GAME/USRDIR/%.255s", rel_path);
    fd = sceIoOpen(full, PSP_O_RDONLY, 0);
    if (fd >= 0) return fd;

    std::snprintf(full, sizeof(full), "host0:/%.255s", rel_path);
    return sceIoOpen(full, PSP_O_RDONLY, 0);
}

} // namespace dmc
