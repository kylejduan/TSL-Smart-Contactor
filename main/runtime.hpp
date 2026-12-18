#pragma once
#include "policy.hpp"
#include "reliability.hpp"
#include "client.hpp"
#include "events.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <atomic>
namespace app {
using namespace tsl;
struct Profile {
    uint32_t version=2;
    Config config{};
    char ssid[33]={}, wifi_password[65]={}, client_id[129]={};
    uint8_t salt[16]={}, password_hash[32]={};
    char certificate[2049]={}, private_key[4097]={}, origin[193]={};
    uint32_t crc=0;
};
// Config schemas 2/3 use former padding bytes without changing NVS layout/CRC.
// Schema 1 always uses GPS time; schemas 1/2 always expire AUTO authorization.
static_assert(sizeof(Profile)==6720 && offsetof(Profile,config)==8 &&
              offsetof(Profile,ssid)==96 && offsetof(Profile,crc)==6712,
              "Stored profile layout changed; an explicit migration is required");
// Control and storage never need to copy the Fleet diagnostics or event log.
struct ControlSnapshot {
    Config config{};
    Decision decision{};
    uint32_t generation=1;
    uint32_t auto_saved_generation=0;
    AutoState auto_saved=AutoState::Unknown;
    bool ready=false, utc_ok=false, inhibited=true;
};
struct Snapshot : ControlSnapshot {
    bool polling_paused=false;
    Vehicle vehicle=Vehicle::Unknown;
    Error error=Error::None;
    Ms last_poll=0,next_poll=0;
    BudgetRecord budget{};
    FleetDiagnostics fleet{};
    EventLog events{};
};
extern std::atomic<bool> critical_fault, wifi_connected, utc_synced, utc_continuity, provisioning, network_busy;
extern std::atomic<bool> check_requested;
extern std::atomic<const char*> fault_source;
extern std::atomic<uint32_t> failed_allocation_bytes, control_max_gap_ms;
extern std::atomic<uint32_t> utc_last_sync_uptime_s;
extern std::atomic<uint32_t> wifi_disconnect_reason, wifi_connect_error, wifi_connect_attempts;
void fail(const char* static_reason);
Ms now_ms();
Snapshot snapshot();
ControlSnapshot control_snapshot();
uint32_t inhibit(); // Immediate OFF + invalidates in-flight and queued requests
bool inhibit_current(uint32_t expected,uint32_t& acquired); // Reject stale non-OFF commands
bool begin_provision(uint32_t expected,uint32_t& acquired); // 0 only for full USB replacement
bool configure(const Config&,uint32_t epoch,AutoState restored=AutoState::Unknown,int64_t order_source_s=0);
void auto_commit_ack(const ControlSnapshot&);
void auto_storage_step();
bool start_auto_storage();
bool timed(uint32_t seconds,uint32_t epoch);
bool submit(const Observation&);
bool network_status(uint32_t generation,Vehicle,Error,Ms last,Ms next,const BudgetRecord&,bool paused,const FleetDiagnostics&);
void start_wifi(const Profile&);
void start_tesla(const Profile&);
uint32_t tesla_stack_min_bytes();
bool start_management(Profile&);
void usb_task(void*);
size_t status_json(char* out,size_t capacity);
}
