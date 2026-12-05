idf_component_register(SRCS "main.c" "connectivity/device_web.c" "connectivity/ota_ble.c" "controls/oled_test.c" "controls/encoder.c" "waveform/signal_output.c" PRIV_INCLUDE_DIRS "." "connectivity" "controls" "waveform"
    EMBED_TXTFILES "connectivity/device_ui.html"
    PRIV_REQUIRES app_update bt esp_driver_gpio esp_driver_gptimer esp_driver_i2c esp_driver_ledc
                  esp_driver_spi esp_hw_support esp_timer esp_event esp_http_server esp_netif esp_wifi nvs_flash json)
