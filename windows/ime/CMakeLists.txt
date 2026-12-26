cmake_minimum_required(VERSION 3.20)
project(autoime_windows_ime CXX)

set(AUTOIME_VOICE_ROOT "" CACHE PATH "Prepared offline speech SDK and model")
if(AUTOIME_VOICE_ROOT)
  add_subdirectory(../voice voice)
  add_executable(autoime_voice_trial WIN32 ../voice/trial.cpp voice_panel.cpp ../../core/diag.cpp)
  target_compile_features(autoime_voice_trial PRIVATE cxx_std_17)
  target_compile_definitions(autoime_voice_trial PRIVATE UNICODE _UNICODE)
  target_compile_options(autoime_voice_trial PRIVATE /W4 /permissive- /EHsc /utf-8)
  add_dependencies(autoime_voice_trial autoime_voice)
endif()

add_library(autoime_ime SHARED
  dllmain.cpp
  classfactory.cpp
  textservice.cpp
  key_router.cpp
  ../../core/diag.cpp
  edit_model.cpp
  deployment.cpp
  rime_engine.cpp
  vocabulary_learning.cpp
  ../../core/user_settings.cpp
  candidate_layout.cpp
  candidate_window.cpp
  lang_bar_item.cpp
  ../engine/engine_client.cpp
  register.cpp
  autoime.rc
  autoime_ime.def
)
target_sources(autoime_ime PRIVATE stroke_panel.cpp english_candidates.cpp emoji_panel.cpp symbol_panel.cpp voice_panel.cpp ai_panel.cpp ../engine/ai_assistant.cpp ../engine/lookup_contract.cpp ../engine/lookup_bridge.cpp)
target_compile_features(autoime_ime PRIVATE cxx_std_17)
target_compile_definitions(autoime_ime PRIVATE _CRT_SECURE_NO_WARNINGS
                                            UNICODE _UNICODE)
target_link_libraries(autoime_ime PRIVATE uuid advapi32 user32 comctl32 d2d1 dwrite uiautomationcore)
set_target_properties(autoime_ime PROPERTIES OUTPUT_NAME "autoime_ime")

add_executable(verify_registered verify_registered.cpp)
target_compile_features(verify_registered PRIVATE cxx_std_17)
target_compile_definitions(verify_registered PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(verify_registered PRIVATE uuid ole32 user32 version)

# PLAN-070 T-01 automated fixture: replays the TSF callback shapes against the
# production KeyRouter and checks the diagnostics contract. PLAN-073 T-07 also
# drives the production KeysymForVk mapping through the real librime engine.
add_executable(autoime_fixture
  tests/key_router_test.cpp
  stroke_panel.cpp
  tests/stroke_panel_test.cpp
  tests/segment_tsf_test.cpp
  textservice.cpp
  lang_bar_item.cpp
  key_router.cpp
  ../../core/diag.cpp
  edit_model.cpp
  deployment.cpp
  rime_engine.cpp
  ../../core/user_settings.cpp
  candidate_layout.cpp
  candidate_window.cpp
  ../engine/engine_client.cpp
  ../engine/personal_lexicon.cpp
  ../engine/personal_reading.cpp
  ../engine/personal_service.cpp
  # PLAN-003 review F4/F12: the quick-add window and the UI-thread request are
  # driven by the fixture (quickadd_window_save, personal_headless_owner).
  ../engine/engine_dialogs.cpp
  ../engine/engine_ui.cpp
  ../engine/programming_vocabulary_store.cpp
  vocabulary_learning.cpp
  tests/programming_vocabulary_test.cpp
)
target_sources(autoime_fixture PRIVATE english_candidates.cpp emoji_panel.cpp symbol_panel.cpp voice_panel.cpp ai_panel.cpp ../engine/ai_assistant.cpp ../engine/profile_backup.cpp tests/ai_fixture_test.cpp tests/ai_provider_fixture.cpp tests/voice_stream_test.cpp tests/lookup_fixture_test.cpp ../engine/lookup_contract.cpp tests/lookup_bridge_test.cpp ../engine/lookup_bridge.cpp)
target_compile_features(autoime_fixture PRIVATE cxx_std_17)
target_compile_definitions(autoime_fixture PRIVATE _CRT_SECURE_NO_WARNINGS AUTOIME_VOICE_FIXTURE
                                                UNICODE _UNICODE)
target_compile_definitions(autoime_fixture PRIVATE AUTOIME_LOOKUP_FIXTURE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../../shared/tests/quick-lookup-contract.json")
target_compile_definitions(autoime_fixture PRIVATE AUTOIME_PROGRAMMING_VOCABULARY_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/../../shared/tests/programming-vocabulary.json")
target_link_libraries(autoime_fixture PRIVATE advapi32 user32 shell32 comdlg32 uuid ole32 bcrypt comctl32 d2d1 dwrite uiautomationcore)

# PLAN-070 T-04 deployment CLI: synchronous deploy + schema validation with
# rollback/fallback, first-deploy timing and key-to-candidate latency.
add_executable(autoime_deploy
  tools/deploy_main.cpp
  deployment.cpp
  ../../core/diag.cpp
  edit_model.cpp
  rime_engine.cpp
  ../../core/user_settings.cpp
  ../engine/engine_client.cpp
  ../engine/profile_backup.cpp
)
target_sources(autoime_deploy PRIVATE english_candidates.cpp)
target_compile_features(autoime_deploy PRIVATE cxx_std_17)
target_compile_definitions(autoime_deploy PRIVATE _CRT_SECURE_NO_WARNINGS
                                               UNICODE _UNICODE)
target_link_libraries(autoime_deploy PRIVATE advapi32 user32 bcrypt)

# PLAN-003/PLAN-004: per-user engine owner. It owns librime, the writable user
# dictionary, the personal Chinese lexicon file, the user settings and the
# desktop entry (tray icon + quick-add/settings windows).
add_executable(autoime_engine
  ../engine/engine_server.cpp
  ../engine/engine_client.cpp
  ../engine/engine_ui.cpp
  ../engine/engine_dialogs.cpp
  ../engine/personal_lexicon.cpp
  ../engine/personal_reading.cpp
  ../engine/personal_service.cpp
  ../engine/profile_backup.cpp
  ../engine/programming_vocabulary_store.cpp
  ../../core/user_settings.cpp
  key_router.cpp
  deployment.cpp
  ../../core/diag.cpp
  edit_model.cpp
  rime_engine.cpp
)
target_sources(autoime_engine PRIVATE english_candidates.cpp)
target_compile_features(autoime_engine PRIVATE cxx_std_17)
target_compile_definitions(autoime_engine PRIVATE _CRT_SECURE_NO_WARNINGS
                                                 UNICODE _UNICODE)
target_link_libraries(autoime_engine PRIVATE advapi32 user32 shell32 comdlg32 bcrypt)

# PLAN-019 T-02: standalone resource/owner fixture (no TSF or interactive UI).
add_executable(autoime_offline_lookup_fixture
  tests/offline_lookup_test.cpp
  deployment.cpp ../../core/diag.cpp edit_model.cpp rime_engine.cpp
  ../engine/engine_client.cpp
)
target_compile_features(autoime_offline_lookup_fixture PRIVATE cxx_std_17)
target_compile_definitions(autoime_offline_lookup_fixture PRIVATE _CRT_SECURE_NO_WARNINGS
                                                                 UNICODE _UNICODE)
target_link_libraries(autoime_offline_lookup_fixture PRIVATE advapi32 user32)

foreach(target autoime_ime autoime_fixture autoime_deploy autoime_engine
               autoime_offline_lookup_fixture)
  target_sources(${target} PRIVATE ../../core/programming_vocabulary.cpp
                                   ../../core/offline_lookup.cpp
                                   ../../core/neural_rank.cpp
                                   ../../core/neural_ort.cpp
                                   ../../core/neural_job.cpp)
endforeach()

if(MSVC)
  target_compile_options(autoime_offline_lookup_fixture PRIVATE /W4 /permissive- /EHsc /utf-8)
  target_compile_options(autoime_ime PRIVATE /W4 /permissive- /EHsc /utf-8)
  target_compile_options(verify_registered PRIVATE /W4 /permissive- /EHsc /utf-8)
  target_compile_options(autoime_fixture PRIVATE /W4 /permissive- /EHsc /utf-8)
  target_compile_options(autoime_deploy PRIVATE /W4 /permissive- /EHsc /utf-8)
  target_compile_options(autoime_engine PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()
