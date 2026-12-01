##
# @file CMakeLists.txt
# @brief Standalone VW553/H77 TCP upload benchmark.
#

set(APP_PATH ${CMAKE_CURRENT_LIST_DIR})
get_filename_component(APP_NAME ${APP_PATH} NAME)
aux_source_directory(${APP_PATH}/src APP_SRCS)

add_library(${EXAMPLE_LIB})
target_sources(${EXAMPLE_LIB} PRIVATE ${APP_SRCS})

if(DEFINED ENV{TCP_BENCH_WIFI_SSID})
    set(TCP_BENCH_WIFI_SSID "$ENV{TCP_BENCH_WIFI_SSID}")
endif()
if(DEFINED ENV{TCP_BENCH_WIFI_PASSWORD})
    set(TCP_BENCH_WIFI_PASSWORD "$ENV{TCP_BENCH_WIFI_PASSWORD}")
endif()

target_compile_definitions(${EXAMPLE_LIB} PRIVATE
    TCP_BENCH_WIFI_SSID="${TCP_BENCH_WIFI_SSID}"
    TCP_BENCH_WIFI_PASSWORD="${TCP_BENCH_WIFI_PASSWORD}"
)
