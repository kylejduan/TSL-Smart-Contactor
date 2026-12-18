// Production USB command handling and profile transactions with RAM-backed NVS.
#include "profile_sdk_stubs.hpp"
#include "network.hpp"
#include "ota.hpp"
#include "storage.hpp"
#include "test.hpp"
#include <algorithm>
#include <iostream>
#include <map>
void exercise_management(app::Profile&,app::Ms&);
namespace {
using namespace app;
std::map<std::string,std::vector<uint8_t>> records;
Snapshot state;
SemaphoreHandle_t nvs_lock=nullptr,config_lock=nullptr;
bool nvs_held=false,config_held=false,fail_profile_read=false,fail_write=false;
const void *usb_buffer=nullptr,*storage_buffer=nullptr;
std::string input,output;
size_t offset=0;
Ms usb_now=0;
bool stall=false;
struct EndOfInput {};
struct Restart {};

void check_wiped(const void* ptr) {
    REQUIRE(ptr);
    auto* bytes=static_cast<const uint8_t*>(ptr);
    REQUIRE(std::all_of(bytes,bytes+sizeof(Profile),[](uint8_t b){return b==0;}));
}
void command(const std::string& line,const char* expected,bool reboot=false) {
    input=line+"\n";offset=0;output.clear();
    bool restarted=false;
    try {usb_task(nullptr);}catch(const EndOfInput&) {}catch(const Restart&) {restarted=true;}
    REQUIRE(restarted==reboot);
    REQUIRE(output.find(expected)!=std::string::npos);
    REQUIRE(output.find("synthetic")==std::string::npos);
    check_wiped(usb_buffer);
    REQUIRE(!nvs_held && !config_held);
}
Profile saved() {
    Profile p;
    const auto& data=records.at("profile");REQUIRE(data.size()==sizeof p);
    std::memcpy(&p,data.data(),sizeof p);REQUIRE(intact_profile(p));return p;
}
}
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* lock) {
    (nvs_lock ? config_lock : nvs_lock)=lock;return lock;
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t lock,TickType_t) {
    REQUIRE(lock==config_lock || lock==nvs_lock);
    bool& held=lock==config_lock ? config_held : nvs_held;
    REQUIRE(!held);held=true;return pdTRUE;
}
void xSemaphoreGive(SemaphoreHandle_t lock) {
    if(lock==config_lock) {
        REQUIRE(config_held && !nvs_held);
        if(storage_buffer)check_wiped(storage_buffer);
        config_held=false;
    } else {REQUIRE(nvs_held);nvs_held=false;}
}
esp_err_t nvs_get_blob(nvs_handle_t,const char* key,void* out,size_t* n) {
    REQUIRE(nvs_held);
    if(!std::strcmp(key,"profile")) {
        auto& owner=config_held ? storage_buffer : usb_buffer;
        if(owner)REQUIRE(owner==out);
        owner=out;
        REQUIRE(!usb_buffer || !storage_buffer || usb_buffer!=storage_buffer);
    }
    const auto it=records.find(key);
    if(it==records.end())return ESP_ERR_NVS_NOT_FOUND;
    REQUIRE(*n==it->second.size());
    // A failed read can still leave sensitive bytes in the destination.
    if(fail_profile_read && !std::strcmp(key,"profile")) {
        std::memcpy(out,it->second.data(),*n/2);return ESP_FAIL;
    }
    std::memcpy(out,it->second.data(),*n);return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t,const char* key,const void* p,size_t n) {
    REQUIRE(nvs_held && config_held);
    if(fail_write)return ESP_FAIL;
    auto* bytes=static_cast<const uint8_t*>(p);records[key]={bytes,bytes+n};return ESP_OK;
}
int usb_serial_jtag_read_bytes(void* p,size_t n,TickType_t wait) {
    if(offset==0 || offset==input.size())REQUIRE(wait==portMAX_DELAY);
    if(offset==input.size())throw EndOfInput{};
    if(stall && offset==2) {
        REQUIRE(wait==pdMS_TO_TICKS(100));
        usb_now+=15100;stall=false;return 0;
    }
    REQUIRE(n==1);*static_cast<char*>(p)=input[offset++];return 1;
}
int usb_serial_jtag_write_bytes(const void* p,size_t n,TickType_t) {
    output.append(static_cast<const char*>(p),n);return int(n);
}
void esp_restart() {throw Restart{};}
void esp_fill_random(void* p,size_t n) {static unsigned seq=0;std::memset(p,++seq,n);}
void vTaskDelay(TickType_t) {}
void vTaskDelete(TaskHandle_t) {}
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) {return 0;}
esp_reset_reason_t esp_reset_reason() {return ESP_RST_POWERON;}
namespace app {
std::atomic<bool> critical_fault{false},wifi_connected{false},utc_synced{false},utc_continuity{false},
    provisioning{false},network_busy{false},check_requested{false};
std::atomic<const char*> fault_source{nullptr};
std::atomic<uint32_t> failed_allocation_bytes{0},control_max_gap_ms{0},utc_last_sync_uptime_s{0},
    wifi_disconnect_reason{0},wifi_connect_error{0},wifi_connect_attempts{0};
Snapshot snapshot() {return state;}
ControlSnapshot control_snapshot() {return state;}
void fail(const char* reason) {critical_fault=true;fault_source=reason;}
Ms now_ms() {return usb_now;}
uint32_t inhibit() {state.config.disabled=true;return ++state.generation;}
bool inhibit_current(uint32_t expected,uint32_t& epoch) {
    if(expected!=state.generation)return false;
    epoch=inhibit();return true;
}
bool begin_provision(uint32_t expected,uint32_t& epoch) {
    if(expected && expected!=state.generation)return false;
    epoch=inhibit();provisioning=true;return true;
}
bool configure(const Config& cfg,uint32_t epoch,AutoState,int64_t) {
    REQUIRE(state.generation==epoch);state.config=cfg;return true;
}
bool timed(uint32_t,uint32_t) {return false;}
size_t ota_status_json(char*,size_t) {return 0;}
void scan_unprovisioned_wifi(Profile& p,char* out,size_t capacity) {
    REQUIRE(usb_buffer==&p && capacity==3072);check_wiped(&p);
    std::memset(out,'x',capacity-1);out[capacity-1]=0;
}
}
int main() {
    using namespace app;
    try {
        REQUIRE(storage().initialize());
        Profile running;running.version=1;running.config=config();
        running.config.outage_policy=uint8_t(OutagePolicy::HoldLast);
        std::strcpy(running.ssid,"synthetic-first");
        std::strcpy(running.origin,"https://controller.invalid");
        std::strcpy(running.private_key,"synthetic-key");
        std::memset(running.password_hash,'s',sizeof running.password_hash);
        seal(running);
        const auto* bytes=reinterpret_cast<const uint8_t*>(&running);
        records["profile"]={bytes,bytes+sizeof running};
        state.ready=true;state.inhibited=false;state.config=running.config;
        state.decision.auto_state=AutoState::Away;
        command(R"({"op":"diagnostics"})","\"profile_integrity\":true");
        command(R"({"op":"hello"})","\"firmware\":\"0.2.99\"");
        command(R"({"op":"wifi_scan"})","xxx");
        REQUIRE(output==std::string(3071,'x')+"\n");
        stall=true;
        command(R"({"op":"hello"})","request_size_or_timeout");
        command(std::string(kMaxJsonBytes+1,'x'),"request_size_or_timeout");
        command(R"({"op":"hello"})","\"firmware\":\"0.2.99\"");
        REQUIRE(persist_auto_state(state)==Error::None);
        state.utc_ok=true;wifi_connected=true;
        exercise_management(running,usb_now);
        state.utc_ok=false;wifi_connected=false;
        REQUIRE(running.version==2 && saved().version==2);
        fail_profile_read=true;
        REQUIRE(persist_auto_state(state)==Error::Storage);
        command(R"({"op":"off","password":"synthetic-password"})","authentication_required");
        fail_profile_read=false;
        command(R"({"op":"off","password":"wrong-synthetic-password"})","authentication_required");
        command(R"({"op":"arm","generation":2,"password":"synthetic-password"})","stale_command");
        REQUIRE(!saved().config.disabled);
        command(R"({"op":"off","password":"synthetic-password"})","\"ok\":true");
        REQUIRE(saved().config.disabled && state.generation==2);
        command(R"({"op":"wifi_update","generation":2,"password":"synthetic-password","confirmation":"USB_WIFI_RECOVERY_KEEP_OUTPUT_OFF","wifi_ssid":"synthetic-next","wifi_password":"synthetic-update"})","rebooting",true);
        REQUIRE(saved().config.disabled && std::string(saved().ssid)=="synthetic-next");
        REQUIRE(std::string(saved().private_key)=="synthetic-key" && saved().version==2);
        REQUIRE(std::string(running.ssid)=="synthetic-first" && !critical_fault);
        command(R"({"op":"provision","confirmation":"REPLACE_CONFIG_USB_ONLY_MAINS_DISCONNECTED","profile":{}})","provision_failed");
        REQUIRE(std::string(saved().ssid)=="synthetic-next");
        const std::string replacement=
            R"({"op":"provision","confirmation":"REPLACE_CONFIG_USB_ONLY_MAINS_DISCONNECTED","profile":{)"
            R"("config":{"vin":"5YJ3E1EA7KF000001","home_lat":0,"home_lon":0},)"
            R"("wifi_ssid":"synthetic-replacement","wifi_password":"synthetic-wifi","client_id":"synthetic-client",)"
            R"("refresh_token":"synthetic-refresh","admin_password":"new-synthetic-password",)"
            R"("certificate":"synthetic-certificate","private_key":"synthetic-new-key","origin":"https://controller.invalid"}})";
        auto invalid=replacement;
        invalid.at(invalid.find("synthetic-certificate"))='X';
        command(invalid,"provision_failed");
        REQUIRE(std::string(saved().private_key)=="synthetic-key");
        command(replacement,"\"committed\":true",true);
        const auto next=saved();
        REQUIRE(next.version==2 && next.config.disabled && !next.config.commissioned && next.config.dry_run);
        REQUIRE(std::string(next.ssid)=="synthetic-replacement" && std::string(next.private_key)=="synthetic-new-key");
        REQUIRE(verify_password(next,"new-synthetic-password") && !verify_password(next,"synthetic-password"));
        REQUIRE(records.at("provisioning")==std::vector<uint8_t>{0});
        TokenJournal journal(storage());
        REQUIRE(journal.load()==Error::None && std::string(journal.current())=="synthetic-refresh");
        AutoState restored=AutoState::Home;int64_t source=1;
        REQUIRE(load_auto_state(next.config,restored,source,true)==Error::None);
        REQUIRE(restored==AutoState::Unknown && source==0);
        REQUIRE(std::string(running.private_key)=="synthetic-key" && !critical_fault);

        // Simulate the reboot into the replacement profile, still disabled.
        provisioning=false;state.config=next.config;state.generation=1;
        command(R"({"op":"enable_output","generation":1,"password":"new-synthetic-password","confirmation":"ALLOW_PHYSICAL_RELAY_AFTER_BENCH_CHECK"})","rejected");
        REQUIRE(state.generation==1 && saved().config.dry_run && !critical_fault);
        command(R"({"op":"arm","generation":1,"password":"new-synthetic-password","confirmation":"USB_BENCH_POLARITY_AND_STARTUP_VERIFIED"})","\"ok\":true");
        REQUIRE(saved().config.commissioned && saved().config.dry_run && saved().config.disabled);
        command(R"({"op":"enable_output","generation":2,"password":"new-synthetic-password","confirmation":"ALLOW_PHYSICAL_RELAY_AFTER_BENCH_CHECK"})","\"ok\":true");
        REQUIRE(saved().config.commissioned && !saved().config.dry_run && saved().config.disabled && !critical_fault);
        fail_write=true;
        REQUIRE(!change_config(Change::Auto,state.generation));
        REQUIRE(critical_fault && saved().config.disabled);
        check_wiped(storage_buffer);
        std::cout<<"PASS profile isolation and cleanup\n";return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
