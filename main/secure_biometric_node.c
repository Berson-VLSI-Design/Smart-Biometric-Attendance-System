#include <stdio.h>
#include <string.h> 
#include <stdbool.h> // Required for boolean logic
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "ssd1306.h"

// --- NETWORK & CLOUD HEADERS ---
#include "esp_wifi.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "protocol_examples_common.h"
#include "mqtt_client.h"
#include "cJSON.h"

// --- HARDWARE PINS ---
#define UART_NUM UART_NUM_1
#define TXD_PIN (GPIO_NUM_4) 
#define RXD_PIN (GPIO_NUM_5) 
#define BUF_SIZE (1024)

// --- GLOBALS ---
SSD1306_t dev;
uint8_t data_buf[128];
esp_mqtt_client_handle_t mqtt_client = NULL;

// --- STATE MACHINE VARIABLES ---
volatile bool enrollment_mode = false; // "volatile" prevents RTOS caching bugs
char pending_student_id[32] = {0};
char pending_student_name[64] = {0};
uint16_t next_finger_id = 2;

// --- R307S SENSOR COMMANDS ---
uint8_t cmd_gen_img[]  = {0xEF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x03, 0x01, 0x00, 0x05};
uint8_t cmd_img2tz_1[] = {0xEF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x04, 0x02, 0x01, 0x00, 0x08};
uint8_t cmd_img2tz_2[] = {0xEF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x04, 0x02, 0x02, 0x00, 0x09}; // Buffer 2
uint8_t cmd_regmodel[] = {0xEF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x03, 0x05, 0x00, 0x09}; // Combine buffers
uint8_t cmd_search[]   = {0xEF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x08, 0x04, 0x01, 0x00, 0x00, 0x03, 0xE8, 0x00, 0xF9};

// --- RAW HARDWARE COMMUNICATOR ---
int send_command_and_get_status(uint8_t* cmd, int cmd_len) {
    memset(data_buf, 0, sizeof(data_buf));
    uart_flush_input(UART_NUM); 
    uart_write_bytes(UART_NUM, (const char*)cmd, cmd_len);
    
    // 🚨 FIX: Reverted to 500ms. The physical camera needs ~300ms to expose and capture the image!
    int len = uart_read_bytes(UART_NUM, data_buf, 20, 500 / portTICK_PERIOD_MS);
    
    if (len >= 12 && data_buf[0] == 0xEF && data_buf[1] == 0x01) {
        return data_buf[9]; 
    }
    return -1; 
}
// Dynamically calculates the checksum to store a fingerprint at a specific ID
int store_fingerprint(uint16_t id) {
    uint8_t hi = (id >> 8) & 0xFF;
    uint8_t lo = id & 0xFF;
    
    // Exact Checksum = PkgID(0x01) + Len(0x00 + 0x06) + Inst(0x06) + Buff(0x01) + hi + lo
    uint16_t sum = 0x01 + 0x00 + 0x06 + 0x06 + 0x01 + hi + lo;
    uint8_t sum_hi = (sum >> 8) & 0xFF;
    uint8_t sum_lo = sum & 0xFF;
    
    // EXACTLY 15 bytes! (Removed the accidental 0x00)
    uint8_t cmd_store[] = {
        0xEF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 
        0x01, 0x00, 0x06, 
        0x06, 0x01, hi, lo, 
        sum_hi, sum_lo
    };
    
    return send_command_and_get_status(cmd_store, sizeof(cmd_store));
}

// --- MQTT EVENT HANDLER (LISTENS FOR CLOUD COMMANDS) ---
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            // Subscribe to the command topic
            esp_mqtt_client_subscribe(event->client, "berson/ece/biometric/cmd", 1);
            break;
        case MQTT_EVENT_DATA:
            // Check if the message is on the command topic
            if (event->topic_len == strlen("berson/ece/biometric/cmd") && 
                strncmp(event->topic, "berson/ece/biometric/cmd", event->topic_len) == 0) {
                
                // 🚨 BUG FIX: ESP-IDF MQTT data is NOT null-terminated! 
                // We must copy it into a clean buffer first.
                char clean_payload[256] = {0}; // Initialize all with zeros
                
                // Prevent buffer overflow
                int copy_len = event->data_len < sizeof(clean_payload) - 1 ? event->data_len : sizeof(clean_payload) - 1;
                memcpy(clean_payload, event->data, copy_len);
                clean_payload[copy_len] = '\0'; // Explicitly terminate the string

                // Parse the clean string
                cJSON *root = cJSON_Parse(clean_payload);
                if (root) {
                    cJSON *cmd = cJSON_GetObjectItem(root, "command");
                    if (cmd && strcmp(cmd->valuestring, "ENROLL_NEW_USER") == 0) {
                        cJSON *s_id = cJSON_GetObjectItem(root, "student_id");
                        cJSON *s_name = cJSON_GetObjectItem(root, "name");
                        if (s_id && s_name) {
                            // Trigger the global state machine
                            strcpy(pending_student_id, s_id->valuestring);
                            strcpy(pending_student_name, s_name->valuestring);
                            enrollment_mode = true;
                            printf("\n[COMMAND] Switching to Enrollment Mode for %s\n", pending_student_name);
                        }
                    }
                    cJSON_Delete(root);
                } else {
                    printf("\n[ERROR] Failed to parse JSON command from dashboard.\n");
                }
            }
            break;
        default:
            break;
    }
}

void app_main(void) {
    printf("\n--- SECURE BIOMETRIC NODE: DISTRIBUTED CLOUD MODE ---\n");

    // 1. Initialize NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      ESP_ERROR_CHECK(nvs_flash_erase());
      ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 2. Initialize OLED
    i2c_master_init(&dev, 1, 2, -1); 
    ssd1306_init(&dev, 128, 64);
    ssd1306_clear_screen(&dev, false);
    ssd1306_display_text(&dev, 0, " CONNECTING... ", 15, true);

    // 3. Connect WiFi
    printf("[NETWORK] Connecting to Mobile WiFi Hotspot...\n");
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(example_connect()); 

    // 4. Connect MQTT and Register Event Handler
    printf("[CLOUD] Connecting to HiveMQ Broker...\n");
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = "mqtt://broker.hivemq.com",
    };
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);
    vTaskDelay(2000 / portTICK_PERIOD_MS); 

    // 5. Initialize UART for R307
    const uart_config_t uart_config = {
        .baud_rate = 57600, 
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    uart_driver_install(UART_NUM, BUF_SIZE * 2, 0, 0, NULL, 0);
    uart_param_config(UART_NUM, &uart_config);
    uart_set_pin(UART_NUM, TXD_PIN, RXD_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

    ssd1306_clear_screen(&dev, false);
while(1) {
        // ==========================================
        // STATE 1: ENROLLMENT MODE (SINGLE-SCAN HACK)
        // ==========================================
        if (enrollment_mode) {
            ssd1306_clear_screen(&dev, false);
            ssd1306_display_text(&dev, 0, " ENROLLMENT MODE ", 17, true);
            ssd1306_display_text(&dev, 2, pending_student_name, strlen(pending_student_name), false);
            ssd1306_display_text(&dev, 4, " Place Finger    ", 17, false);

            // 1. Wait for finger placement
            while (send_command_and_get_status(cmd_gen_img, sizeof(cmd_gen_img)) != 0x00) { 
                vTaskDelay(100 / portTICK_PERIOD_MS); 
            }
            
            ssd1306_display_text(&dev, 4, " PROCESSING...   ", 17, false);
            
            // 🚨 THE SINGLE-SCAN HACK 🚨
            // Step A: Load the single picture into Buffer 1
            send_command_and_get_status(cmd_img2tz_1, sizeof(cmd_img2tz_1)); 
            
            // Step B: Load the EXACT SAME picture into Buffer 2
            send_command_and_get_status(cmd_img2tz_2, sizeof(cmd_img2tz_2)); 

            // Step C: Combine them. Since Buffer 1 == Buffer 2, this is guaranteed to return 0x00 (Match!)
            int reg_status = send_command_and_get_status(cmd_regmodel, sizeof(cmd_regmodel));
            
            if (reg_status == 0x00) {
                int store_status = store_fingerprint(next_finger_id);
                
                if (store_status == 0x00) {
                    ssd1306_clear_screen(&dev, false);
                    ssd1306_display_text(&dev, 2, " ENROLL SUCCESS! ", 17, true);
                    
                    // Transmit ENROLL_SUCCESS back to Python Backend
                    cJSON *root = cJSON_CreateObject();
                    cJSON_AddStringToObject(root, "event", "ENROLL_SUCCESS");
                    cJSON_AddNumberToObject(root, "id", next_finger_id);
                    cJSON_AddStringToObject(root, "student_id", pending_student_id);
                    cJSON_AddStringToObject(root, "name", pending_student_name);
                    
                    char *payload_string = cJSON_PrintUnformatted(root);
                    esp_mqtt_client_publish(mqtt_client, "berson/ece/biometric/auth", payload_string, 0, 1, 0);
                    printf("\n🎉 [CLOUD] Enrollment payload sent for ID %d!\n", next_finger_id);
                    
                    cJSON_Delete(root);
                    free(payload_string);
                    
                    next_finger_id++; // Increment for the next person
                } else {
                    printf("\n❌ [HARDWARE ERROR] Flash Storage Failed! Error Code: 0x%02X\n", store_status);
                    ssd1306_clear_screen(&dev, false);
                    ssd1306_display_text(&dev, 2, " ENROLL FAILED!  ", 17, true);
                }
            } else {
                // This should theoretically never trigger now, but kept for safety
                printf("\n❌ [HARDWARE ERROR] Fingerprints didn't match! Error Code: 0x%02X\n", reg_status);
                ssd1306_clear_screen(&dev, false);
                ssd1306_display_text(&dev, 2, " ENROLL FAILED!  ", 17, true);
            }

            // Wait until they physically remove their finger before returning to normal mode
            ssd1306_display_text(&dev, 4, " Remove Finger   ", 17, false);
            while (send_command_and_get_status(cmd_gen_img, sizeof(cmd_gen_img)) == 0x00) { 
                vTaskDelay(100 / portTICK_PERIOD_MS); 
            }

            vTaskDelay(2000 / portTICK_PERIOD_MS);
            enrollment_mode = false; // Exit enrollment mode
            ssd1306_clear_screen(&dev, false);
        }
        // ==========================================
        // STATE 2: NORMAL ATTENDANCE MODE
        // ==========================================
        else {
            ssd1306_display_text(&dev, 0, " SYSTEM ARMED   ", 15, true);
            ssd1306_display_text(&dev, 3, " SCAN FINGER    ", 15, false);

            if (send_command_and_get_status(cmd_gen_img, sizeof(cmd_gen_img)) == 0x00) {
                ssd1306_display_text(&dev, 3, " PROCESSING...  ", 15, false);
                
                if (send_command_and_get_status(cmd_img2tz_1, sizeof(cmd_img2tz_1)) == 0x00) {
                    
                    int search_status = send_command_and_get_status(cmd_search, sizeof(cmd_search));
                    cJSON *root = cJSON_CreateObject();
                    cJSON_AddStringToObject(root, "event", "AUTH_ATTEMPT");
                    cJSON_AddStringToObject(root, "node", "ESP32_MAIN_ENTRANCE");

                    if (search_status == 0x00) {
                        uint16_t matched_id = (data_buf[10] << 8) | data_buf[11];
                        uint16_t match_score = (data_buf[12] << 8) | data_buf[13];
                        
                        printf("\n[SECURITY] ACCESS GRANTED! ID: %d, Score: %d\n", matched_id, match_score);
                        char msg[32];
                        sprintf(msg, " GRANTED: ID %d ", matched_id);
                        ssd1306_display_text(&dev, 5, msg, strlen(msg), true);
                        
                        cJSON_AddStringToObject(root, "status", "ACCESS_GRANTED");
                        cJSON_AddNumberToObject(root, "id", matched_id);
                        cJSON_AddNumberToObject(root, "confidence", match_score);

                    } else {
                        printf("\n[SECURITY] ACCESS DENIED! Fingerprint not recognized.\n");
                        ssd1306_display_text(&dev, 5, " ACCESS DENIED ", 15, true);
                        
                        cJSON_AddStringToObject(root, "status", "ACCESS_DENIED");
                        cJSON_AddNumberToObject(root, "id", 0);
                        cJSON_AddNumberToObject(root, "confidence", 0);
                    }

                    char *payload_string = cJSON_PrintUnformatted(root);
                    esp_mqtt_client_publish(mqtt_client, "berson/ece/biometric/auth", payload_string, 0, 1, 0);
                    
                    cJSON_Delete(root);
                    free(payload_string);
                }
                vTaskDelay(2000 / portTICK_PERIOD_MS); 
                ssd1306_clear_screen(&dev, false);
            }
        }
        
        vTaskDelay(100 / portTICK_PERIOD_MS); 
    }
}