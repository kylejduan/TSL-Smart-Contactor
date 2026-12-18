#pragma once
#include "runtime.hpp"
#include "nvs.h"
namespace app {
class NvsStore : public Store {
public:
    bool initialize();
    ReadResult read(const char*,void*,size_t) override;
    bool write(const char*,const void*,size_t) override;
private:
    nvs_handle_t handle_=0;
    SemaphoreHandle_t mutex_=nullptr;
    StaticSemaphore_t mutex_data_{};
};
NvsStore& storage();
ReadResult load_profile(Profile&);
Error load_auto_state(const Config&,AutoState&,int64_t& order_source_s,bool allow_restore);
Error persist_auto_state(const ControlSnapshot&);
// Caller validates the profile, stops the runtime refresh owner and wipes inputs.
// Serialize all provisioning records with OFF/settings/password profile writers.
bool provision_profile(Profile& next,const char* refresh,const char*& stage);
bool update_wifi(const char* ssid,const char* password,uint32_t epoch);
bool valid_profile(const Profile&);
bool intact_profile(const Profile&);
bool verify_password(const Profile&,const char* password);
bool password_hash(const char*,const uint8_t* salt,uint8_t* output);
bool password_verifier(const uint8_t* material,uint8_t* output);
bool verify_derived(const Profile&,const char* material_hex);
bool migrate_password(Profile&);
enum class Change { Settings, Disabled, Auto, Arm, EnableOutput };
bool change_config(Change,uint32_t epoch,const Config* settings=nullptr);
}
