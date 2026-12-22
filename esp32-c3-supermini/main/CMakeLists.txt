idf_component_register(
    SRCS "main.c"
         "ble_midi.c"
         "uart_bridge.c"
         "download_mode.c"
         "led.c"
    INCLUDE_DIRS "."
    REQUIRES bt driver esp_system esp_timer freertos nvs_flash soc
)
