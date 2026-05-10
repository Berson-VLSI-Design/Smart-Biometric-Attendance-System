idf_component_register(SRCS "secure_biometric_node.c"
                    INCLUDE_DIRS "."
                    REQUIRES driver esp_timer freertos mqtt esp_wifi nvs_flash protocol_examples_common json ssd1306)