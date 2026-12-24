cmake_minimum_required(VERSION 3.20)
project(autoime_core CXX)

find_package(Threads REQUIRED)

add_library(autoime_core STATIC
  diag.cpp
  user_settings.cpp
  programming_vocabulary.cpp
  offline_lookup.cpp
  deploy_manifest.cpp
  neural_rank.cpp
  neural_ort.cpp
  neural_job.cpp
)
target_compile_features(autoime_core PUBLIC cxx_std_17)
target_include_directories(autoime_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(autoime_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
  target_compile_definitions(autoime_core PRIVATE _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
endif()
