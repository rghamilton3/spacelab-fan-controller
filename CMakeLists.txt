# Top-level project CMakeLists for the SpaceLab Fan Controller.
#
# Scaffolded from the LilyGO T-Encoder-Pro (esp32s3) reference and ported to
# ESP-IDF v6.x. Requires the IDF_PATH environment to be exported
# (e.g. `. $HOME/.espressif/v6.0.1/esp-idf/export.sh`).
cmake_minimum_required(VERSION 3.16)

# Wi-Fi credentials and the NAS API token live in the gitignored
# sdkconfig.secrets (copy sdkconfig.secrets.example). It is layered on top of
# sdkconfig.defaults when present; without it the build runs rack-only.
# Defaults only apply when sdkconfig is (re)generated: after editing secrets,
# delete sdkconfig (or run `idf.py fullclean`) so they are picked up.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.secrets")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.secrets")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(spacelab-fan-controller)
