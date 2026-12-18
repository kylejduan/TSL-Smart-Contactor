#pragma once
// Host-only adapters for exercising profile lifetimes. No real cryptography,
// Wi-Fi, serial port or flash storage is used.
#include "runtime_sdk_stubs.hpp"
#include <cstring>

struct esp_app_desc_t {char version[32];char idf_ver[32];};
inline const esp_app_desc_t* esp_app_get_description() {
    static const esp_app_desc_t desc{"0.2.99","synthetic-sdk"};return &desc;
}

inline constexpr int NVS_READWRITE=1,ESP_ERR_NVS_NOT_FOUND=2;
inline esp_err_t nvs_flash_init() {return ESP_OK;}
inline esp_err_t nvs_open(const char*,int,nvs_handle_t* h) {*h=1;return ESP_OK;}
inline esp_err_t nvs_commit(nvs_handle_t) {return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t,const char*,void*,size_t*);
esp_err_t nvs_set_blob(nvs_handle_t,const char*,const void*,size_t);
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t*);
BaseType_t xSemaphoreTake(SemaphoreHandle_t,TickType_t);
void xSemaphoreGive(SemaphoreHandle_t);

inline void mbedtls_platform_zeroize(void* p,size_t size) {std::memset(p,0,size);}
inline constexpr int MBEDTLS_MD_SHA256=1;
inline int mbedtls_pkcs5_pbkdf2_hmac_ext(int,const unsigned char* in,size_t n,const uint8_t*,size_t,
                                        unsigned,unsigned size,uint8_t* out) {
    std::memset(out,n ? in[0] : 0,size);return 0;
}
inline int mbedtls_sha256(const uint8_t* in,size_t n,uint8_t* out,int) {
    std::memset(out,in[n-1]^1,32);return 0;
}
struct mbedtls_pk_context {};
struct mbedtls_x509_crt {mbedtls_pk_context pk;};
inline void mbedtls_x509_crt_init(mbedtls_x509_crt*) {}
inline void mbedtls_x509_crt_free(mbedtls_x509_crt*) {}
inline void mbedtls_pk_init(mbedtls_pk_context*) {}
inline void mbedtls_pk_free(mbedtls_pk_context*) {}
inline int mbedtls_x509_crt_parse(mbedtls_x509_crt*,const uint8_t* data,size_t n) {
    constexpr char cert[]="synthetic-certificate";
    return n==sizeof cert && !std::memcmp(data,cert,n) ? 0 : -1;
}
inline int mbedtls_pk_parse_key(mbedtls_pk_context*,const uint8_t* data,size_t n,const uint8_t*,size_t,
                                int (*)(void*,unsigned char*,size_t),void*) {
    constexpr char key[]="synthetic-new-key";
    return n==sizeof key && !std::memcmp(data,key,n) ? 0 : -1;
}
inline int mbedtls_pk_check_pair(const mbedtls_pk_context*,const mbedtls_pk_context*,
                                 int (*)(void*,unsigned char*,size_t),void*) {return 0;}

struct usb_serial_jtag_driver_config_t {int tx_buffer_size,rx_buffer_size;};
inline esp_err_t usb_serial_jtag_driver_install(const usb_serial_jtag_driver_config_t*) {return ESP_OK;}
inline void usb_serial_jtag_wait_tx_done(TickType_t) {}
int usb_serial_jtag_read_bytes(void*,size_t,TickType_t);
int usb_serial_jtag_write_bytes(const void*,size_t,TickType_t);
void esp_restart();

inline constexpr int ESP_NETIF_DNS_MAIN=0,ESP_MAC_WIFI_STA=0,MALLOC_CAP_INTERNAL=1;
struct esp_netif_ip_info_t {unsigned ip,gw;};
struct esp_netif_dns_info_t {struct {struct {unsigned ip4;} u_addr;} ip;};
#define IPSTR "%u"
#define IP2STR(address) (*(address))
inline void* esp_netif_get_handle_from_ifkey(const char*) {return nullptr;}
inline void esp_netif_get_ip_info(void*,esp_netif_ip_info_t*) {}
inline void esp_netif_get_dns_info(void*,int,esp_netif_dns_info_t*) {}
inline bool esp_sntp_enabled() {return false;}
inline void esp_read_mac(uint8_t*,int) {}
inline size_t heap_caps_get_free_size(int) {return 0;}
inline size_t heap_caps_get_largest_free_block(int) {return 0;}
