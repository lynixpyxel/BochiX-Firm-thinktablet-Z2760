cmake_minimum_required(VERSION 3.16)
project(tpt2-lvgl-demo C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra -O2")

find_path(LVGL_INCLUDE_DIR lvgl/lvgl.h REQUIRED)
find_library(LVGL_LIB lvgl REQUIRED)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)

add_executable(tpt2-lvgl-demo
    main.c
    m3_shapes.c
    wifi_mgr.c
    ntp_sync.c
    mini_json.c
    bochix_net.c
    bochix_cfg.c
    ha_client.c
    web_cfg.c
    emmc_inst.c
)
target_include_directories(tpt2-lvgl-demo PRIVATE
    ${LVGL_INCLUDE_DIR}
    ${LVGL_INCLUDE_DIR}/lvgl
)
target_link_libraries(tpt2-lvgl-demo PRIVATE
    ${LVGL_LIB}
    m
    Threads::Threads
    OpenSSL::SSL
    OpenSSL::Crypto
)

install(TARGETS tpt2-lvgl-demo RUNTIME DESTINATION bin)
