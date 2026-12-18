#pragma once
// Host adapter for the production station event and reconnect paths.
#include "runtime_sdk_stubs.hpp"
#include <cstring>
#include <sys/time.h>
inline constexpr int CONFIG_LWIP_DNS_MAX_SERVERS=2;
using esp_event_base_t=int;
using EventHandler=void (*)(void*,esp_event_base_t,int32_t,void*);
inline constexpr int WIFI_EVENT=1,IP_EVENT=2,ESP_EVENT_ANY_ID=-1,WIFI_EVENT_STA_DISCONNECTED=1,
    IP_EVENT_STA_GOT_IP=2,IP_EVENT_STA_LOST_IP=3,WIFI_STORAGE_RAM=1,WIFI_MODE_STA=1,WIFI_IF_STA=1,
    WIFI_AUTH_WPA2_PSK=3,WPA3_SAE_PWE_BOTH=2;
struct wifi_event_sta_disconnected_t {int reason;};
struct wifi_init_config_t {};
struct wifi_config_t {
    struct {
        uint8_t ssid[32],password[64];
        struct {int authmode;} threshold;
        struct {bool capable;} pmf_cfg;
        int sae_pwe_h2e;
    } sta;
};
struct esp_sntp_config_t {bool start;void (*sync_cb)(timeval*);};
#define WIFI_INIT_CONFIG_DEFAULT() {}
#define ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(...) {true,nullptr}
inline esp_err_t esp_netif_init() {return ESP_OK;}
inline esp_err_t esp_event_loop_create_default() {return ESP_OK;}
inline int* esp_netif_create_default_wifi_sta() {static int station;return &station;}
inline esp_err_t esp_netif_set_hostname(int*,const char*) {return ESP_OK;}
inline esp_err_t esp_wifi_init(wifi_init_config_t*) {return ESP_OK;}
inline esp_err_t esp_wifi_set_storage(int mode) {return mode==WIFI_STORAGE_RAM ? ESP_OK : ESP_FAIL;}
inline esp_err_t esp_wifi_set_mode(int) {return ESP_OK;}
inline esp_err_t esp_wifi_set_config(int,wifi_config_t*) {return ESP_OK;}
inline esp_err_t esp_wifi_start() {return ESP_OK;}
inline void mbedtls_platform_zeroize(void* p,size_t n) {std::memset(p,0,n);}
esp_err_t esp_event_handler_register(esp_event_base_t,int,EventHandler,void*);
esp_err_t esp_netif_sntp_init(esp_sntp_config_t*);
esp_err_t esp_netif_sntp_start();
esp_err_t esp_wifi_connect();
