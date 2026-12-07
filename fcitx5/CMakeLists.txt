cmake_minimum_required(VERSION 3.16)
project(gimex_fcitx5 LANGUAGES CXX)

find_package(Fcitx5Core REQUIRED)
include(GNUInstallDirs)

add_library(gimex MODULE engine.cpp)
target_compile_features(gimex PRIVATE cxx_std_17)
target_compile_options(gimex PRIVATE -Wall -Wextra)
target_link_libraries(gimex PRIVATE Fcitx5::Core)
target_compile_definitions(gimex PRIVATE GIMEX_LAUNCHER="${CMAKE_INSTALL_FULL_LIBEXECDIR}/gimex/gimex")

install(TARGETS gimex LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/fcitx5")
install(FILES addon.conf DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/addon" RENAME gimex.conf)
install(FILES inputmethod.conf DESTINATION "${CMAKE_INSTALL_DATADIR}/fcitx5/inputmethod" RENAME gimex.conf)
install(PROGRAMS ../gimex DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/gimex")
install(FILES ../gimex-converter.exe DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/gimex")
