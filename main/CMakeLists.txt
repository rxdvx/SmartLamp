# ---- gzip статики на этапе конфигурации ----
# CMAKE_CURRENT_SOURCE_DIR в script-mode = build/ -> используем CMAKE_CURRENT_LIST_DIR
set(WEB_DIR "${CMAKE_CURRENT_LIST_DIR}/data")
set(WEB_FILES index.html styles.css themes.css app.js)

find_program(GZIP_EXECUTABLE gzip)
if(NOT GZIP_EXECUTABLE)
    message(FATAL_ERROR "gzip not found. Install: sudo apt install gzip")
endif()

set(WEB_GZ)
foreach(f ${WEB_FILES})
    set(src "${WEB_DIR}/${f}")
    set(gz  "${WEB_DIR}/${f}.gz")
    execute_process(
        COMMAND ${GZIP_EXECUTABLE} -9 -k -f "${src}"
        RESULT_VARIABLE gz_res)
    if(NOT gz_res EQUAL 0)
        message(FATAL_ERROR "gzip failed for ${src} (code: ${gz_res})")
    endif()
    list(APPEND WEB_GZ "${gz}")
endforeach()

idf_component_register(
    SRCS
        "src/main.c"
        "src/dawn_core.c"
        "src/time_provider.c"
        "src/alarm_storage_nvs.c"
        "src/led_pwm.c"
        "src/wifi_ap.c"
        "src/http_server.c"
        "src/captive_portal.c"
    INCLUDE_DIRS
        "include"
    EMBED_FILES
        ${WEB_GZ}
    REQUIRES
        esp_driver_gpio
        esp_driver_ledc
        esp_driver_uart
        esp_driver_i2c
        esp_timer
        nvs_flash
        esp_wifi
        esp_netif
        esp_http_server
        esp_pm
)