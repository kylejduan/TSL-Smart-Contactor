#pragma once
// Only used by the host profile/management harness.
#include "profile_sdk_stubs.hpp"
#include <map>
#include <string>
struct wifi_ap_record_t {int rssi;};
inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*) {return ESP_FAIL;}
inline constexpr int MALLOC_CAP_SPIRAM=2,HTTPD_RESP_USE_STRLEN=-1;
inline size_t heap_caps_get_minimum_free_size(int) {return 0;}
using httpd_handle_t=void*;
enum httpd_method_t {HTTP_GET,HTTP_POST};
struct httpd_req_t {
    httpd_handle_t handle=nullptr;
    size_t content_len=0,offset=0;
    std::map<std::string,std::string> headers,response;
    std::string input,output,status;
};
struct httpd_uri_t {
    const char* uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t*);
};
struct httpd_ssl_config_t {
    struct {unsigned stack_size,max_open_sockets,max_uri_handlers,recv_wait_timeout,send_wait_timeout;bool lru_purge_enable;} httpd;
    const uint8_t *servercert,*prvtkey_pem;
    size_t servercert_len,prvtkey_len;
};
#define HTTPD_SSL_CONFIG_DEFAULT() {}
inline esp_err_t httpd_ssl_start(httpd_handle_t*,httpd_ssl_config_t*) {return ESP_OK;}
inline void httpd_ssl_stop(httpd_handle_t) {}
esp_err_t httpd_register_uri_handler(httpd_handle_t,const httpd_uri_t*);
esp_err_t httpd_req_async_handler_begin(httpd_req_t*,httpd_req_t**);
esp_err_t httpd_req_async_handler_complete(httpd_req_t*);
esp_err_t httpd_queue_work(httpd_handle_t,void (*)(void*),void*);
inline esp_err_t httpd_req_get_hdr_value_str(httpd_req_t* r,const char* key,char* out,size_t n) {
    auto it=r->headers.find(key);
    if(it==r->headers.end() || it->second.size()>=n)return ESP_FAIL;
    std::strcpy(out,it->second.c_str());return ESP_OK;
}
inline int httpd_req_recv(httpd_req_t* r,char* out,size_t n) {
    auto bytes=r->input.copy(out,std::min<size_t>(5,n),r->offset);
    r->offset+=bytes;return int(bytes);
}
inline void httpd_resp_set_hdr(httpd_req_t* r,const char* k,const char* v) {r->response[k]=v;}
inline void httpd_resp_set_status(httpd_req_t* r,const char* s) {r->status=s;}
inline void httpd_resp_set_type(httpd_req_t*,const char*) {}
inline esp_err_t httpd_resp_send(httpd_req_t* r,const char* data,int n) {
    r->output.assign(data,n==HTTPD_RESP_USE_STRLEN ? std::strlen(data) : size_t(n));return ESP_OK;
}
