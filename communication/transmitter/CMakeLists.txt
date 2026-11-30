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
lf_run_lfc(OUTPUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/ FILES src/${LF_MAIN}.ulf)
lf_build_generated_code(${LF_MAIN_TARGET}
                        ${CMAKE_CURRENT_SOURCE_DIR}/src-gen/${LF_MAIN})

set(CVP_COMMON_DIR ${CMAKE_CURRENT_LIST_DIR}/../common)
target_sources(${LF_MAIN_TARGET} PRIVATE ${CVP_COMMON_DIR}/packet.c
                                         ${CVP_COMMON_DIR}/espnow_transport.c)
target_include_directories(${LF_MAIN_TARGET} PRIVATE ${CVP_COMMON_DIR})

target_compile_options(${LF_MAIN_TARGET} PRIVATE -Wno-unused-parameter)
target_compile_options(reactor-uc PRIVATE -Wno-unused-parameter)

target_link_libraries(
  ${LF_MAIN_TARGET}
  PRIVATE reactor-uc
          idf::nvs_flash
          idf::esp_event
          idf::esp_netif
          idf::esp_wifi
          idf::esp_timer)

idf_build_executable(${LF_MAIN_TARGET})
