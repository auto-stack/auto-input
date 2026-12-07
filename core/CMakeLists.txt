cmake_minimum_required(VERSION 3.20)
project(autoime_core CXX)

add_library(autoime_core STATIC
  diag.cpp
  user_settings.cpp
  offline_lookup.cpp
  deploy_manifest.cpp
)
target_compile_features(autoime_core PUBLIC cxx_std_17)
target_include_directories(autoime_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(WIN32)
  target_compile_definitions(autoime_core PRIVATE _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
endif()
