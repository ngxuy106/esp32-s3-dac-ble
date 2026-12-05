#include "device_web.h"
#include "encoder.h"
#include "signal_output.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#define AP_NAME "ESP32-S3-DAC"
#define AP_PASSWORD "esp32s3dac"
#define PROFILE_LIMIT 4
#define CONNECT_TIMEOUT_MS 12000
#define EVENT_LIMIT 24

typedef struct { char ssid[33]; char password[65]; } profile_t;
typedef struct { uint32_t seconds; char message[96]; } event_t;
static const char *TAG = "device_web";
static atomic_bool *ble_state;
static atomic_bool station_connected;
static atomic_bool connect_requested;
static atomic_bool disconnect_requested;
static atomic_int wifi_phase; // 0: no profile, 1: connecting, 2: connected, 3: failed
static atomic_int wifi_reason_code;
static SemaphoreHandle_t status_lock;
static SemaphoreHandle_t event_lock;
static char connected_ssid[33];
static char connected_ip[16];
static event_t events[EVENT_LIMIT];
static unsigned event_count;
extern const uint8_t device_ui_html_start[] asm("_binary_device_ui_html_start");
extern const uint8_t device_ui_html_end[] asm("_binary_device_ui_html_end");

static void record_event(const char *message)
{
    if (!event_lock) return;
    xSemaphoreTake(event_lock, portMAX_DELAY);
    if (event_count < EVENT_LIMIT) ++event_count;
    memmove(&events[1], &events[0], (event_count - 1) * sizeof(events[0]));
    events[0].seconds = (uint32_t)(esp_timer_get_time() / 1000000);
    strlcpy(events[0].message, message, sizeof(events[0].message));
    xSemaphoreGive(event_lock);
}

void device_web_record_channel(int channel, int frequency_hz, int amplitude_percent, const char *source)
{
    char message[96];
    snprintf(message, sizeof(message), "%s lưu CH%d: %d Hz, %d%%", source, channel + 1,
             frequency_hz, amplitude_percent);
    record_event(message);
}

static void profile_key(char out[4], char type, int slot)
{
    out[0] = type;
    out[1] = '0' + slot;
    out[2] = 0;
}

static void load_profiles(profile_t profiles[PROFILE_LIMIT], int *preferred)
{
    memset(profiles, 0, sizeof(profile_t) * PROFILE_LIMIT);
    *preferred = 0;
    nvs_handle_t storage;
    if (nvs_open("wifi_places", NVS_READONLY, &storage) != ESP_OK) return;
    uint8_t current = 0;
    if (nvs_get_u8(storage, "preferred", &current) == ESP_OK && current < PROFILE_LIMIT) *preferred = current;
    for (int i = 0; i < PROFILE_LIMIT; ++i) {
        char key[4];
        size_t len = sizeof(profiles[i].ssid);
        profile_key(key, 's', i);
        if (nvs_get_str(storage, key, profiles[i].ssid, &len) != ESP_OK) continue;
        len = sizeof(profiles[i].password);
        profile_key(key, 'p', i);
        if (nvs_get_str(storage, key, profiles[i].password, &len) != ESP_OK) profiles[i].ssid[0] = 0;
    }
    nvs_close(storage);
}

static bool save_profile(const char *ssid, const char *password)
{
    profile_t profiles[PROFILE_LIMIT];
    int preferred;
    load_profiles(profiles, &preferred);
    int slot = -1;
    for (int i = 0; i < PROFILE_LIMIT; ++i) if (strcmp(profiles[i].ssid, ssid) == 0) slot = i;
    if (slot < 0) for (int i = 0; i < PROFILE_LIMIT; ++i) if (!profiles[i].ssid[0]) { slot = i; break; }
    if (slot < 0) slot = (preferred + 1) % PROFILE_LIMIT;
    nvs_handle_t storage;
    if (nvs_open("wifi_places", NVS_READWRITE, &storage) != ESP_OK) return false;
    char key[4];
    profile_key(key, 's', slot);
    esp_err_t err = nvs_set_str(storage, key, ssid);
    profile_key(key, 'p', slot);
    if (err == ESP_OK) err = nvs_set_str(storage, key, password);
    if (err == ESP_OK) err = nvs_set_u8(storage, "preferred", slot);
    if (err == ESP_OK) err = nvs_commit(storage);
    nvs_close(storage);
    if (err == ESP_OK) {
        char message[96];
        snprintf(message, sizeof(message), "Đã lưu Wi-Fi: %s", ssid);
        record_event(message);
    }
    return err == ESP_OK;
}

static void network_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        if (atomic_load(&wifi_phase) != 0 && atomic_load(&wifi_phase) != 4) {
            atomic_store(&wifi_reason_code, event->reason);
            atomic_store(&wifi_phase, 3);
        }
        if (atomic_exchange(&station_connected, false)) record_event("Wi-Fi chung đã ngắt kết nối");
        xSemaphoreTake(status_lock, portMAX_DELAY);
        connected_ip[0] = 0;
        xSemaphoreGive(status_lock);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = data;
        char ip_copy[sizeof(connected_ip)];
        char ssid_copy[sizeof(connected_ssid)];
        xSemaphoreTake(status_lock, portMAX_DELAY);
        snprintf(connected_ip, sizeof(connected_ip), IPSTR, IP2STR(&event->ip_info.ip));
        strlcpy(ip_copy, connected_ip, sizeof(ip_copy));
        strlcpy(ssid_copy, connected_ssid, sizeof(ssid_copy));
        xSemaphoreGive(status_lock);
        atomic_store(&station_connected, true);
        atomic_store(&wifi_reason_code, 0);
        atomic_store(&wifi_phase, 2);
        ESP_LOGI(TAG, "Connected to LAN at %s", ip_copy);
        char message[96];
        snprintf(message, sizeof(message), "Wi-Fi chung đã kết nối: %s", ssid_copy);
        record_event(message);
    }
}

static void wifi_worker(void *arg)
{
    for (;;) {
        if (atomic_exchange(&disconnect_requested, false)) {
            atomic_store(&connect_requested, false);
            atomic_store(&wifi_phase, 4);
            atomic_store(&wifi_reason_code, 0);
            esp_wifi_disconnect();
            record_event("Đã ngắt Wi-Fi chung theo lệnh người dùng");
        }
        if (!atomic_exchange(&connect_requested, false)) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        profile_t profiles[PROFILE_LIMIT];
        int preferred;
        load_profiles(profiles, &preferred);
        if (!profiles[preferred].ssid[0]) {
            atomic_store(&wifi_phase, 0);
            record_event("Chưa lưu mạng Wi-Fi để kết nối");
            continue;
        }
        if (atomic_load(&station_connected)) {
            atomic_store(&wifi_phase, 4);
            esp_wifi_disconnect();
            for (int wait = 0; wait < 10 && atomic_load(&station_connected); ++wait)
                vTaskDelay(pdMS_TO_TICKS(100));
        }
        wifi_config_t sta = {0};
        memcpy(sta.sta.ssid, profiles[preferred].ssid, strlen(profiles[preferred].ssid));
        strlcpy((char *)sta.sta.password, profiles[preferred].password, sizeof(sta.sta.password));
        xSemaphoreTake(status_lock, portMAX_DELAY);
        strlcpy(connected_ssid, profiles[preferred].ssid, sizeof(connected_ssid));
        xSemaphoreGive(status_lock);
        atomic_store(&wifi_reason_code, 0);
        atomic_store(&wifi_phase, 1);
        if (esp_wifi_set_config(WIFI_IF_STA, &sta) != ESP_OK || esp_wifi_connect() != ESP_OK) {
            atomic_store(&wifi_phase, 3);
            continue;
        }
        record_event("Đang kết nối Wi-Fi chung theo lệnh người dùng");
        for (int elapsed = 0; elapsed < CONNECT_TIMEOUT_MS; elapsed += 100) {
            if (atomic_load(&station_connected) || atomic_load(&disconnect_requested) || atomic_load(&connect_requested)) break;
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (atomic_load(&disconnect_requested) || atomic_load(&connect_requested)) continue;
        if (!atomic_load(&station_connected)) atomic_store(&wifi_phase, 3);
    }
}

static esp_err_t send_json(httpd_req_t *request, cJSON *json)
{
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!body) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    esp_err_t result = httpd_resp_sendstr(request, body);
    free(body);
    return result;
}

static esp_err_t page_handler(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, (const char *)device_ui_html_start,
                           device_ui_html_end - device_ui_html_start - 1);
}

static esp_err_t status_handler(httpd_req_t *request)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    cJSON_AddBoolToObject(root, "wifiConnected", atomic_load(&station_connected));
    cJSON_AddNumberToObject(root, "wifiPhase", atomic_load(&wifi_phase));
    cJSON_AddNumberToObject(root, "wifiReasonCode", atomic_load(&wifi_reason_code));
    profile_t saved_profiles[PROFILE_LIMIT];
    int preferred;
    load_profiles(saved_profiles, &preferred);
    cJSON_AddStringToObject(root, "wifiSaved", saved_profiles[preferred].ssid);
    cJSON_AddBoolToObject(root, "bleConnected", ble_state && atomic_load(ble_state));
    cJSON_AddStringToObject(root, "apName", AP_NAME);
    cJSON_AddNumberToObject(root, "uptimeSeconds", (double)(esp_timer_get_time() / 1000000));
    const esp_partition_t *running = esp_ota_get_running_partition();
    cJSON_AddStringToObject(root, "bootPartition", running ? running->label : "unknown");
    const char *reset_reason = "OTHER";
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: reset_reason = "POWER_ON"; break;
    case ESP_RST_EXT: reset_reason = "EXTERNAL"; break;
    case ESP_RST_SW: reset_reason = "SOFTWARE"; break;
    case ESP_RST_PANIC: reset_reason = "PANIC"; break;
    case ESP_RST_INT_WDT: reset_reason = "INT_WATCHDOG"; break;
    case ESP_RST_TASK_WDT: reset_reason = "TASK_WATCHDOG"; break;
    case ESP_RST_WDT: reset_reason = "WATCHDOG"; break;
    case ESP_RST_DEEPSLEEP: reset_reason = "DEEP_SLEEP"; break;
    case ESP_RST_BROWNOUT: reset_reason = "BROWNOUT"; break;
    default: break;
    }
    cJSON_AddStringToObject(root, "resetReason", reset_reason);
    xSemaphoreTake(status_lock, portMAX_DELAY);
    cJSON_AddStringToObject(root, "ssid", atomic_load(&station_connected) ? connected_ssid : "");
    cJSON_AddStringToObject(root, "wifiTarget", connected_ssid);
    cJSON_AddStringToObject(root, "ip", connected_ip);
    xSemaphoreGive(status_lock);
    cJSON *channels = cJSON_AddArrayToObject(root, "channels");
    for (int i = 0; i < CHANNEL_COUNT; ++i) {
        cJSON *channel = cJSON_CreateObject();
        cJSON_AddNumberToObject(channel, "frequency", encoder_output_value(i, FREQUENCY));
        cJSON_AddNumberToObject(channel, "amplitude", encoder_output_value(i, AMPLITUDE));
        cJSON_AddItemToArray(channels, channel);
    }
    cJSON *history = cJSON_AddArrayToObject(root, "events");
    xSemaphoreTake(event_lock, portMAX_DELAY);
    for (unsigned i = 0; i < event_count; ++i) {
        cJSON *entry = cJSON_CreateObject();
        cJSON_AddNumberToObject(entry, "seconds", events[i].seconds);
        cJSON_AddStringToObject(entry, "message", events[i].message);
        cJSON_AddItemToArray(history, entry);
    }
    xSemaphoreGive(event_lock);
    return send_json(request, root);
}

static cJSON *read_request(httpd_req_t *request)
{
    char body[257];
    if (request->content_len <= 0 || request->content_len > 256) return NULL;
    char type[48], host[80], origin[96], expected[104];
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strncmp(type, "application/json", 16) != 0 ||
        httpd_req_get_hdr_value_str(request, "Host", host, sizeof(host)) != ESP_OK ||
        httpd_req_get_hdr_value_str(request, "Origin", origin, sizeof(origin)) != ESP_OK) return NULL;
    snprintf(expected, sizeof(expected), "http://%s", host);
    if (strcmp(origin, expected) != 0) return NULL;
    size_t received = 0;
    while (received < request->content_len) {
        int n = httpd_req_recv(request, body + received, request->content_len - received);
        if (n <= 0) return NULL;
        received += n;
    }
    body[received] = 0;
    return cJSON_Parse(body);
}

static esp_err_t wifi_handler(httpd_req_t *request)
{
    cJSON *data = read_request(request);
    if (!data) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid request");
    const cJSON *ssid = cJSON_GetObjectItemCaseSensitive(data, "ssid");
    const cJSON *password = cJSON_GetObjectItemCaseSensitive(data, "password");
    bool valid = cJSON_IsString(ssid) && cJSON_IsString(password) &&
        strlen(ssid->valuestring) >= 1 && strlen(ssid->valuestring) <= 32 &&
        (strlen(password->valuestring) == 0 ||
         (strlen(password->valuestring) >= 8 && strlen(password->valuestring) <= 63));
    bool saved = valid && save_profile(ssid->valuestring, password->valuestring);
    cJSON_Delete(data);
    if (!valid) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid Wi-Fi name or password");
    if (!saved) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save network");
    cJSON *reply = cJSON_CreateObject();
    cJSON_AddBoolToObject(reply, "saved", true);
    return send_json(request, reply);
}

static esp_err_t wifi_connect_handler(httpd_req_t *request)
{
    cJSON *data = read_request(request);
    if (!data) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid request");
    cJSON_Delete(data);
    profile_t profiles[PROFILE_LIMIT];
    int preferred;
    load_profiles(profiles, &preferred);
    if (!profiles[preferred].ssid[0])
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "No saved Wi-Fi");
    atomic_store(&connect_requested, true);
    cJSON *reply = cJSON_CreateObject();
    cJSON_AddBoolToObject(reply, "connecting", true);
    return send_json(request, reply);
}

static esp_err_t wifi_disconnect_handler(httpd_req_t *request)
{
    cJSON *data = read_request(request);
    if (!data) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid request");
    cJSON_Delete(data);
    atomic_store(&connect_requested, false);
    atomic_store(&disconnect_requested, true);
    cJSON *reply = cJSON_CreateObject();
    cJSON_AddBoolToObject(reply, "disconnecting", true);
    return send_json(request, reply);
}

static esp_err_t channel_handler(httpd_req_t *request)
{
    cJSON *data = read_request(request);
    if (!data) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid request");
    const cJSON *channel = cJSON_GetObjectItemCaseSensitive(data, "channel");
    const cJSON *frequency = cJSON_GetObjectItemCaseSensitive(data, "frequency");
    const cJSON *amplitude = cJSON_GetObjectItemCaseSensitive(data, "amplitude");
    bool valid = cJSON_IsNumber(channel) && cJSON_IsNumber(frequency) && cJSON_IsNumber(amplitude) &&
        channel->valuedouble == channel->valueint &&
        frequency->valuedouble == frequency->valueint &&
        amplitude->valuedouble == amplitude->valueint &&
        channel->valueint >= 0 && channel->valueint < CHANNEL_COUNT &&
        frequency->valueint >= MIN_FREQUENCY_HZ && frequency->valueint <= MAX_FREQUENCY_HZ &&
        frequency->valueint % FREQUENCY_STEP_HZ == 0 &&
        amplitude->valueint >= 0 && amplitude->valueint <= 100;
    int previous_frequency = valid ? encoder_output_value(channel->valueint, FREQUENCY) : 0;
    int previous_amplitude = valid ? encoder_output_value(channel->valueint, AMPLITUDE) : 0;
    bool saved = valid && encoder_set_channel(channel->valueint, frequency->valueint, amplitude->valueint);
    if (saved && (previous_frequency != frequency->valueint || previous_amplitude != amplitude->valueint))
        device_web_record_channel(channel->valueint, frequency->valueint, amplitude->valueint, "Web");
    cJSON_Delete(data);
    if (!valid) return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid channel settings");
    if (!saved) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save channel");
    signal_output_update();
    return status_handler(request);
}

bool device_web_station_connected(void) { return atomic_load(&station_connected); }

void device_web_start(atomic_bool *ble_connected)
{
    ble_state = ble_connected;
    status_lock = xSemaphoreCreateMutex();
    event_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(status_lock && event_lock ? ESP_OK : ESP_ERR_NO_MEM);
    atomic_store(&wifi_phase, 4);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_ap() ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_sta() ? ESP_OK : ESP_FAIL);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    wifi_config_t ap = {.ap = {.ssid = AP_NAME, .password = AP_PASSWORD,
                               .channel = 1, .max_connection = 4,
                               .authmode = WIFI_AUTH_WPA2_PSK}};
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, network_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, network_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_start());
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 6;
    ESP_ERROR_CHECK(httpd_start(&server, &config));
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_handler},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status_handler},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = wifi_handler},
        {.uri = "/api/wifi/connect", .method = HTTP_POST, .handler = wifi_connect_handler},
        {.uri = "/api/wifi/disconnect", .method = HTTP_POST, .handler = wifi_disconnect_handler},
        {.uri = "/api/channel", .method = HTTP_POST, .handler = channel_handler},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i)
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
    BaseType_t started = xTaskCreate(wifi_worker, "wifi_places", 4096, NULL, 3, NULL);
    ESP_ERROR_CHECK(started == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_LOGI(TAG, "Device web ready at http://192.168.4.1");
}
