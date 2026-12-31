cmake_minimum_required(VERSION 3.13)
include(../cmake/parrotcart.cmake)
project(vzdiag C CXX ASM)
parrotcart_init()
add_executable(vzdiag main.c)
parrotcart_screen(vzdiag)
cvcart_features(vzdiag KEYBOARD CARD PSRAM)
cvcart_plugin(vzdiag ID craigwhitmore.vzdiag NAME "VZ Diag" VERSION 0.2.3
              BY "Muse for Craig" ICON icon.txt README README.md
              FILE VZDIAG.CVP USES standalone)
