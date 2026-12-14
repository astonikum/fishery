idf_component_register(SRCS "main.c" "update.c" "radio.c" "social.c" "settings.c" "../../Sources/FishCore/fish.c" "../../Sources/FishCore/aquarium.c"
    INCLUDE_DIRS "../../Sources/FishCore/include"
    REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_driver_uart nvs_flash esp_timer esp_adc bootloader_support esp_app_format
             lwip esp_wifi esp_event esp_netif esp_https_ota app_update mbedtls)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    $<$<BOOL:${FISH_DEV}>:FISH_DEV>
    $<$<BOOL:${FISH_QEMU}>:FISH_QEMU>
    $<$<BOOL:${FISH_PANEL}>:FISH_PANEL=${FISH_PANEL}>)

# Leave the source default in effect unless explicitly enabled for a build.
if(FISH_BATTERY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FISH_BATTERY=1)
endif()
