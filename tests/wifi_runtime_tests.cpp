#include "wifi_runtime_sdk.hpp"
#include "runtime.hpp"
#include "test.hpp"
#include <iostream>
namespace {
struct Stop {};
EventHandler station=nullptr,got_ip=nullptr,lost_ip=nullptr;
TaskFunction_t retry=nullptr;
void (*sync_time)(timeval*)=nullptr;
tsl::Ms now=0;
unsigned step=0,syncs=0,connects=0;
}
namespace app {
std::atomic<bool> wifi_connected{false},utc_synced{false},utc_continuity{false},provisioning{false};
std::atomic<uint32_t> utc_last_sync_uptime_s{0},wifi_disconnect_reason{0},wifi_connect_error{0},wifi_connect_attempts{0};
Ms now_ms() {return now;}
void fail(const char* reason) {throw std::runtime_error(reason);}
}
esp_err_t esp_event_handler_register(esp_event_base_t base,int id,EventHandler callback,void*) {
    if(base==WIFI_EVENT && id==ESP_EVENT_ANY_ID)station=callback;
    else if(base==IP_EVENT && id==IP_EVENT_STA_GOT_IP)got_ip=callback;
    else if(base==IP_EVENT && id==IP_EVENT_STA_LOST_IP)lost_ip=callback;
    else return ESP_FAIL;
    return ESP_OK;
}
esp_err_t esp_netif_sntp_init(esp_sntp_config_t* cfg) {
    REQUIRE(!cfg->start);sync_time=cfg->sync_cb;return ESP_OK;
}
esp_err_t esp_netif_sntp_start() {
    REQUIRE(app::wifi_connected && !app::utc_synced);++syncs;return ESP_OK;
}
esp_err_t esp_wifi_connect() {++connects;return ESP_OK;}
BaseType_t xTaskCreate(TaskFunction_t fn,const char* name,uint32_t,void*,UBaseType_t,TaskHandle_t*) {
    REQUIRE(!std::strcmp(name,"wifi_retry"));retry=fn;return pdPASS;
}
void vTaskDelay(TickType_t ticks) {
    using namespace app;
    constexpr unsigned waits[]={4,8,16,32,60,60,2,4,2,2,4};
    REQUIRE(step<sizeof waits/sizeof waits[0] && ticks==1000*waits[step]);now+=ticks;
    switch(++step) {
    case 6:case 8:case 11:
        got_ip(nullptr,IP_EVENT,IP_EVENT_STA_GOT_IP,nullptr);
        REQUIRE(wifi_connected && !utc_synced);
        sync_time(nullptr);
        REQUIRE(utc_synced && utc_continuity && utc_last_sync_uptime_s==now/1000);
        if(step==11)throw Stop{};
        break;
    case 7: {
        wifi_event_sta_disconnected_t loss{42};
        station(nullptr,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,&loss);
        sync_time(nullptr); // A delayed callback while offline cannot reopen admission.
        REQUIRE(!wifi_connected && !utc_synced && wifi_disconnect_reason==42);
        break;
    }
    case 9:
        lost_ip(nullptr,IP_EVENT,IP_EVENT_STA_LOST_IP,nullptr);
        REQUIRE(!wifi_connected && !utc_synced);provisioning=true;break;
    case 10:
        REQUIRE(connects==7);provisioning=false;break;
    }
}
int main() {
    try {
        app::Profile profile;app::start_wifi(profile);
        REQUIRE(retry && sync_time && station && got_ip && lost_ip && !syncs);
        try {retry(nullptr);}catch(const Stop&) {}
        REQUIRE(connects==8 && app::wifi_connect_attempts==8 && syncs==3);
        std::cout<<"PASS Wi-Fi retry and UTC readiness\n";return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
