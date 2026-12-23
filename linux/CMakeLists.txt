cmake_minimum_required(VERSION 3.20)
project(autoime_linux CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(RIME REQUIRED IMPORTED_TARGET rime)
find_package(nlohmann_json CONFIG QUIET)
find_package(Fcitx5Core CONFIG QUIET)
option(AUTOIME_BUILD_FCITX5 "Build Fcitx 5 addon when Fcitx5Core is available" ON)

add_subdirectory(../core core_build)

add_library(autoime_linux_engine_lib STATIC
  engine/linux_deployment.cpp
  engine/linux_rime_engine.cpp
  engine/uds_transport.cpp
  engine/engine_client.cpp
)
target_include_directories(autoime_linux_engine_lib PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/engine
  ${CMAKE_CURRENT_SOURCE_DIR}/../core
)
target_link_libraries(autoime_linux_engine_lib PUBLIC
  autoime_core
  PkgConfig::RIME
  Threads::Threads
)
target_compile_options(autoime_linux_engine_lib PRIVATE -Wall -Wextra -Wno-unused-parameter)

if(DEFINED AUTOIME_DEFAULT_RESOURCES_DIR AND NOT "${AUTOIME_DEFAULT_RESOURCES_DIR}" STREQUAL "")
  target_compile_definitions(autoime_linux_engine_lib PRIVATE
    AUTOIME_DEFAULT_RESOURCES_DIR="${AUTOIME_DEFAULT_RESOURCES_DIR}"
  )
endif()
if(DEFINED AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR AND NOT "${AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR}" STREQUAL "")
  target_compile_definitions(autoime_linux_engine_lib PRIVATE
    AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR="${AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR}"
  )
endif()

add_executable(autoime-engine engine/engine_server.cpp)
target_link_libraries(autoime-engine PRIVATE autoime_linux_engine_lib)

add_executable(autoime-deploy engine/deploy_main.cpp)
target_link_libraries(autoime-deploy PRIVATE autoime_linux_engine_lib)

add_library(autoime_fcitx5_router STATIC fcitx5/xkb_key_router.cpp)
target_include_directories(autoime_fcitx5_router PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/fcitx5)
target_compile_options(autoime_fcitx5_router PRIVATE -Wall -Wextra)

if(AUTOIME_BUILD_FCITX5 AND Fcitx5Core_FOUND)
  add_library(autoinput MODULE fcitx5/autoinput_fcitx5.cpp)
  target_compile_features(autoinput PRIVATE cxx_std_20)
  target_link_libraries(autoinput PRIVATE
    Fcitx5::Core
    autoime_fcitx5_router
    autoime_linux_engine_lib
  )
  if(DEFINED AUTOIME_DEFAULT_ENGINE_BIN AND NOT "${AUTOIME_DEFAULT_ENGINE_BIN}" STREQUAL "")
    target_compile_definitions(autoinput PRIVATE
      AUTOIME_DEFAULT_ENGINE_BIN="${AUTOIME_DEFAULT_ENGINE_BIN}"
    )
  endif()
  target_compile_options(autoinput PRIVATE -Wall -Wextra -Wno-unused-parameter)
  install(TARGETS autoinput LIBRARY DESTINATION lib/fcitx5)
  install(FILES fcitx5/autoinput.conf DESTINATION share/fcitx5/addon)
  install(FILES fcitx5/autoinput-im.conf DESTINATION share/fcitx5/inputmethod RENAME autoinput.conf)
endif()

install(TARGETS autoime-engine autoime-deploy RUNTIME DESTINATION bin)
install(DIRECTORY ../shared/resources/
  DESTINATION share/auto-input/resources
  FILES_MATCHING
    PATTERN "*.yaml"
    PATTERN "*.txt"
    PATTERN "*.lua"
    PATTERN "*.inc"
    PATTERN "grammar-model.json"
    PATTERN "neural-model.json"
    PATTERN "README.md"
)

add_executable(linux_core_test tests/linux_core_test.cpp)
target_link_libraries(linux_core_test PRIVATE autoime_linux_engine_lib)
add_test(NAME linux_core_test COMMAND linux_core_test)

add_executable(linux_fcitx5_router_test tests/linux_fcitx5_router_test.cpp)
target_link_libraries(linux_fcitx5_router_test PRIVATE autoime_fcitx5_router)
add_test(NAME linux_fcitx5_router_test COMMAND linux_fcitx5_router_test)

add_executable(linux_fcitx5_integration_test tests/linux_fcitx5_integration_test.cpp)
target_link_libraries(linux_fcitx5_integration_test PRIVATE
  autoime_fcitx5_router
  autoime_linux_engine_lib
)
target_compile_definitions(linux_fcitx5_integration_test PRIVATE
  AUTOIME_TEST_ENGINE_BIN="$<TARGET_FILE:autoime-engine>"
  AUTOIME_TEST_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/resources"
)
add_test(NAME linux_fcitx5_integration_test COMMAND linux_fcitx5_integration_test)

add_executable(linux_uds_probe tests/linux_uds_probe.cpp)
target_link_libraries(linux_uds_probe PRIVATE autoime_linux_engine_lib)
target_compile_definitions(linux_uds_probe PRIVATE
  AUTOIME_TEST_ENGINE_BIN="$<TARGET_FILE:autoime-engine>"
  AUTOIME_TEST_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/resources"
)
add_test(NAME linux_uds_probe COMMAND linux_uds_probe)

if(nlohmann_json_FOUND)
  add_executable(linux_corpus_test tests/linux_corpus_test.cpp)
  target_link_libraries(linux_corpus_test PRIVATE
    autoime_linux_engine_lib
    nlohmann_json::nlohmann_json
  )
  target_compile_definitions(linux_corpus_test PRIVATE
    AUTOIME_TEST_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/resources"
    AUTOIME_TEST_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/tests"
  )
  add_test(NAME linux_corpus_test COMMAND linux_corpus_test)

  add_executable(linux_neural_test tests/linux_neural_test.cpp)
  target_link_libraries(linux_neural_test PRIVATE
    autoime_linux_engine_lib
    nlohmann_json::nlohmann_json
  )
  target_compile_definitions(linux_neural_test PRIVATE
    AUTOIME_TEST_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/resources"
    AUTOIME_TEST_ENGINE_BIN="$<TARGET_FILE:autoime-engine>"
  )
  add_dependencies(linux_neural_test autoime-engine)
  add_test(NAME linux_neural_test COMMAND linux_neural_test)

  add_executable(linux_grammar_probe tests/linux_grammar_probe.cpp)
  target_link_libraries(linux_grammar_probe PRIVATE
    autoime_linux_engine_lib
    nlohmann_json::nlohmann_json
  )
  target_compile_definitions(linux_grammar_probe PRIVATE
    AUTOIME_TEST_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/resources"
    AUTOIME_TEST_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../shared/tests"
  )
endif()
