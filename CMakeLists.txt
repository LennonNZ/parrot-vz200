cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(vz200 C CXX ASM)
parrotcart_init()
add_executable(vz200 src/main.c src/vz.c src/z80.c src/vfat.c src/zip.c)
parrotcart_frames(vz200 BACK_TO_BACK CONTROLLER2)
cvfont_use(vz200)
cvcart_features(vz200 KEYBOARD CARD PSRAM)
cvcart_plugin(vz200 ID craigwhitmore.vz200 NAME "VZ200 VZ300" VERSION 0.9.3
              BY "Muse for Craig" ICON src/icon.txt FILE_ICON src/file_icon.txt README README.md
              FILE VZ200.CVP HOME /VZ200 OPENS .vz .zip
              USES standalone)
set_property(TARGET vz200 APPEND PROPERTY LINK_DEPENDS
             ${CMAKE_CURRENT_SOURCE_DIR}/src/icon.txt ${CMAKE_CURRENT_SOURCE_DIR}/src/file_icon.txt ${CMAKE_CURRENT_SOURCE_DIR}/README.md)
