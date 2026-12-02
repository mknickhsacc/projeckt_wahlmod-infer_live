//
// Created by as on 2026-06-16.
//

#include "wifi.h"


#include <esp_log.h>
#include <esp_wifi.h>
#include <esp_wifi_default.h>
#include <string.h>
#include <driver/i2s_common.h>

#include "freertos/FreeRTOS.h"


static const char *TAG = "wifi";

static void wifi_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data){
    printf("Event nr: %ld!\n", event_id);
}

void init_wifi(void) {

    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    wifi_config_t wifi_config = {
        .ap = {
            .ssid = WLAN_SSID,
            .ssid_len = strlen(WLAN_SSID),
            .channel = 0,
            .password = "Lnq10Y9TLiv52Jow",
            .max_connection = 10,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {.required = true}
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

}

