cmake_minimum_required(VERSION 3.16)
project(dmc_psp C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(${PROJECT_NAME}
    src/main.cpp
    src/core/input.cpp
    src/audio/audio.cpp
    src/audio/cutscene_audio.cpp
    src/assets/texture.cpp
    src/assets/model.cpp
    src/assets/room.cpp
    src/render/gu_renderer.cpp
    src/render/font.cpp
    src/render/hud.cpp
    src/render/title_menu.cpp
    src/camera/camera.cpp
    src/player/dante.cpp
    src/combat/combat.cpp
    src/combat/combat_fsm.cpp
    src/cutscene/cutscene.cpp
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_options(${PROJECT_NAME} PRIVATE
    -Wall
    -Wextra
    -Wshadow
    -O2
    -G0
    -fno-exceptions
    -fno-rtti
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    pspgum
    pspgu
    pspge
    pspdisplay
    pspctrl
    pspaudio
    pspdebug
    psppower
    psprtc
    pspjpeg
    psputility
    jpeg
    vorbisidec
    ogg
    m
)

# MEMSIZE=1 habilita o modo 64 MB no PARAM.SFO para PSP-3001 + ARK-4
# BUILD_PRX gera dmc_psp.prx (para PSPLink USB) e empacota o PRX no EBOOT.PBP
# ICON0.PNG (144x80), PIC1.PNG (480x272) e SND0.AT3 (ATRAC3 WAV <500KB) embutidos para o menu XMB
set(DMC_XMB_ICON "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/ICON0.PNG")
set(DMC_XMB_PIC1 "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/PIC1.PNG")
set(DMC_XMB_SND0 "${CMAKE_CURRENT_SOURCE_DIR}/assets/xmb/SND0.AT3")
if(NOT EXISTS "${DMC_XMB_ICON}")
    set(DMC_XMB_ICON NULL)
endif()
if(NOT EXISTS "${DMC_XMB_PIC1}")
    set(DMC_XMB_PIC1 NULL)
endif()
if(NOT EXISTS "${DMC_XMB_SND0}")
    set(DMC_XMB_SND0 NULL)
endif()

create_pbp_file(
    TARGET ${PROJECT_NAME}
    ICON_PATH "${DMC_XMB_ICON}"
    BACKGROUND_PATH "${DMC_XMB_PIC1}"
    PREVIEW_PATH NULL
    MUSIC_PATH "${DMC_XMB_SND0}"
    TITLE "Devil May Cry"
    VERSION "01.00"
    MEMSIZE 1
    BUILD_PRX
)

# Copia automatica do PRX, EBOOT.PBP e pasta assets/ para o PSPLink no Windows apos cada build
set(PSPLINK_DEPLOY_DIR "/mnt/c/Users/Gustavo Bispo/Downloads/psplink/psplinkusb-windows"
    CACHE PATH "Pasta local do PSPLink no Windows para deploy automatico")

if(EXISTS "${PSPLINK_DEPLOY_DIR}")
    add_custom_command(
        TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${PROJECT_NAME}>.prx"
            "${PSPLINK_DEPLOY_DIR}/dmc_psp.prx"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>/EBOOT.PBP"
            "${PSPLINK_DEPLOY_DIR}/EBOOT.PBP"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "${PSPLINK_DEPLOY_DIR}/assets"
        COMMENT "Sincronizando dmc_psp.prx, EBOOT.PBP e assets/ para ${PSPLINK_DEPLOY_DIR}"
    )
endif()
