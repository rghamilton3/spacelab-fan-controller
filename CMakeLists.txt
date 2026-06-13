# Top-level project CMakeLists for the SpaceLab Fan Controller.
#
# Scaffolded from the LilyGO T-Encoder-Pro (esp32s3) reference and ported to
# ESP-IDF v6.x. Requires the IDF_PATH environment to be exported
# (e.g. `. $HOME/.espressif/v6.0.1/esp-idf/export.sh`).
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(spacelab-fan-controller)
