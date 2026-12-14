cmake_minimum_required(VERSION 3.20.0)

include($ENV{IDF_PATH}/tools/cmake/idf.cmake)
project(cvp-espnow-transmitter)

set(PLATFORM "ESP_IDF" CACHE STRING "Platform to target")

set(IDF_COMPONENTS
    freertos
    esptool_py
    nvs_flash
    esp_event
    esp_netif
    esp_wifi
    esp_timer
    esp_hw_support)

if(NOT DEFINED LF_MAIN)
  set(LF_MAIN "Main")
endif()

if(NOT DEFINED LOG_LEVEL)
  set(LOG_LEVEL "LF_LOG_LEVEL_INFO")
endif()

if(NOT DEFINED ESP_IDF_BOARD)
  if(DEFINED ENV{ESP_BOARD})
    set(ESP_IDF_BOARD $ENV{ESP_BOARD})
  else()
    set(ESP_IDF_BOARD "esp32c6")
  endif()
endif()

# Lab convenience only. Production: omit this and provision keys/local_*.h.
option(CVP_ALLOW_DEV_KEYS "Allow committed DEV-ONLY Ed25519 keys" OFF)
if(DEFINED ENV{CVP_ALLOW_DEV_KEYS} AND "$ENV{CVP_ALLOW_DEV_KEYS}" STREQUAL "1")
  set(CVP_ALLOW_DEV_KEYS ON CACHE BOOL "Allow committed DEV-ONLY Ed25519 keys" FORCE)
endif()

# Hardware validation attack modes (TX only). Default NORMAL; non-NORMAL requires enable.
option(CVP_ENABLE_HW_TEST_MODES "Enable transmitter hardware test/attack modes" OFF)
set(CVP_HW_TEST_MODE "NORMAL" CACHE STRING
    "TX hardware test mode: NORMAL|TAMPER_PAYLOAD|TAMPER_SIGNATURE|REPLAY|WRONG_KEY|UNSIGNED")
if(DEFINED ENV{CVP_ENABLE_HW_TEST_MODES} AND "$ENV{CVP_ENABLE_HW_TEST_MODES}" STREQUAL "1")
  set(CVP_ENABLE_HW_TEST_MODES ON CACHE BOOL "Enable transmitter hardware test/attack modes" FORCE)
endif()
if(DEFINED ENV{CVP_HW_TEST_MODE})
  set(CVP_HW_TEST_MODE "$ENV{CVP_HW_TEST_MODE}" CACHE STRING "TX hardware test mode" FORCE)
endif()

set(_CVP_HW_MODE_ID 0)
if(CVP_HW_TEST_MODE STREQUAL "NORMAL")
  set(_CVP_HW_MODE_ID 0)
elseif(CVP_HW_TEST_MODE STREQUAL "TAMPER_PAYLOAD")
  set(_CVP_HW_MODE_ID 1)
elseif(CVP_HW_TEST_MODE STREQUAL "TAMPER_SIGNATURE")
  set(_CVP_HW_MODE_ID 2)
elseif(CVP_HW_TEST_MODE STREQUAL "REPLAY")
  set(_CVP_HW_MODE_ID 3)
elseif(CVP_HW_TEST_MODE STREQUAL "WRONG_KEY")
  set(_CVP_HW_MODE_ID 4)
elseif(CVP_HW_TEST_MODE STREQUAL "UNSIGNED")
  set(_CVP_HW_MODE_ID 5)
else()
  message(FATAL_ERROR "Unknown CVP_HW_TEST_MODE=${CVP_HW_TEST_MODE}")
endif()
if(NOT _CVP_HW_MODE_ID EQUAL 0 AND NOT CVP_ENABLE_HW_TEST_MODES)
  message(FATAL_ERROR
    "CVP_HW_TEST_MODE=${CVP_HW_TEST_MODE} requires -DCVP_ENABLE_HW_TEST_MODES=ON")
endif()

# Where the people list comes from: SIM (simulated pedestrian) or PI (USB serial).
set(CVP_TX_SOURCE "SIM" CACHE STRING "TX input: SIM|PI")
if(CVP_TX_SOURCE STREQUAL "SIM")
  set(_CVP_TX_SOURCE_PI 0)
elseif(CVP_TX_SOURCE STREQUAL "PI")
  set(_CVP_TX_SOURCE_PI 1)
else()
  message(FATAL_ERROR "Unknown CVP_TX_SOURCE=${CVP_TX_SOURCE} (use SIM or PI)")
endif()

idf_build_process(
  ${ESP_IDF_BOARD}
  COMPONENTS
  ${IDF_COMPONENTS}
  SDKCONFIG
  ${CMAKE_CURRENT_LIST_DIR}/sdkconfig
  SDKCONFIG_DEFAULTS
  ${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults
  BUILD_DIR
  ${CMAKE_BINARY_DIR})

set(LF_MAIN_TARGET ${LF_MAIN})
add_executable(${LF_MAIN_TARGET})

include($ENV{REACTOR_UC_PATH}/cmake/ulfc.cmake)

lf_setup()
lf_run_lfc(OUTPUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/
           FILES ${CMAKE_CURRENT_SOURCE_DIR}/src/${LF_MAIN}.ulf)
lf_build_generated_code(${LF_MAIN_TARGET}
                        ${CMAKE_CURRENT_SOURCE_DIR}/src-gen/${LF_MAIN})

set(CVP_COMMON_DIR ${CMAKE_CURRENT_LIST_DIR}/../common)
set(CVP_KEYS_DIR ${CMAKE_CURRENT_LIST_DIR}/../keys)
set(CVP_MONOCYPHER_DIR ${CVP_COMMON_DIR}/third_party/monocypher)

target_sources(
  ${LF_MAIN_TARGET}
  PRIVATE ${CVP_COMMON_DIR}/packet.c
          ${CVP_COMMON_DIR}/pi_link.c
          ${CVP_COMMON_DIR}/espnow_transport.c
          ${CVP_COMMON_DIR}/crypto.c
          ${CVP_COMMON_DIR}/crypto_metrics.c
          ${CVP_COMMON_DIR}/replay.c
          ${CVP_COMMON_DIR}/tx_key_load.c
          ${CVP_COMMON_DIR}/hw_test_mode.c
          ${CVP_MONOCYPHER_DIR}/monocypher.c
          ${CVP_MONOCYPHER_DIR}/monocypher-ed25519.c)

target_include_directories(${LF_MAIN_TARGET} PRIVATE ${CVP_COMMON_DIR} ${CVP_KEYS_DIR})

# ESP-IDF only sets this for its own components. Without it, common/*.c silently
# builds its desktop test stubs: a session_id that never advances and no Pi input.
target_compile_definitions(${LF_MAIN_TARGET} PRIVATE ESP_PLATFORM=1)

if(CVP_ALLOW_DEV_KEYS)
  target_compile_definitions(${LF_MAIN_TARGET} PRIVATE CVP_ALLOW_DEV_KEYS=1)
  message(WARNING "CVP_ALLOW_DEV_KEYS=ON — DEV-ONLY signing keys may be linked (lab only)")
endif()

target_compile_definitions(${LF_MAIN_TARGET} PRIVATE CVP_HW_TEST_MODE=${_CVP_HW_MODE_ID})
target_compile_definitions(${LF_MAIN_TARGET} PRIVATE CVP_TX_SOURCE_PI=${_CVP_TX_SOURCE_PI})
if(CVP_ENABLE_HW_TEST_MODES)
  target_compile_definitions(${LF_MAIN_TARGET} PRIVATE CVP_ENABLE_HW_TEST_MODES=1)
  message(WARNING "CVP_ENABLE_HW_TEST_MODES=ON mode=${CVP_HW_TEST_MODE} (lab HW validation only)")
endif()

target_compile_options(${LF_MAIN_TARGET} PRIVATE -Wno-unused-parameter)

# The LF main target does not inherit ESP-IDF's optimization level, so these
# sources would otherwise build at -O0. Unoptimized Ed25519 takes ~68 ms to
# sign and ~240 ms to verify on the ESP32-C6, slower than the 100 ms packet
# interval, and needs ~2.7 KB of stack in fe_mul alone.
set_source_files_properties(
  ${CVP_MONOCYPHER_DIR}/monocypher.c
  ${CVP_MONOCYPHER_DIR}/monocypher-ed25519.c
  PROPERTIES COMPILE_OPTIONS "-O2")
target_compile_options(reactor-uc PRIVATE -Wno-unused-parameter)

target_link_libraries(
  ${LF_MAIN_TARGET}
  PRIVATE reactor-uc
          idf::nvs_flash
          idf::esp_event
          idf::esp_netif
          idf::esp_wifi
          idf::esp_timer
          idf::esp_hw_support
          idf::hal)

idf_build_executable(${LF_MAIN_TARGET})
