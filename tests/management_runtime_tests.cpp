// Real HTTP handlers, session and verifier. The profile harness supplies
// synthetic crypto, profile storage and task time. No sockets or real secrets.
#include "management_sdk_stubs.hpp"
#include "transport_sdk_stubs.hpp"
#include "network.hpp"
#include "ota.hpp"
#include "test.hpp"
#include <utility>
extern "C" {
extern const unsigned char _binary_index_html_start[]={0},_binary_index_html_end[]={0};
extern const unsigned char _binary_style_css_start[]={0},_binary_style_css_end[]={0};
extern const unsigned char _binary_app_js_start[]={0},_binary_app_js_end[]={0};
extern const unsigned char _binary_firmware_js_start[]={0},_binary_firmware_js_end[]={0};
}
namespace {
using Route=std::pair<httpd_method_t,std::string>;
std::map<Route,httpd_uri_t> routes;
TaskFunction_t worker=nullptr;
bool fail_task=false;
unsigned jobs=0,async_requests=0,completions=0;
const std::string origin="https://controller.invalid";
esp_tls_t tls;
const std::string synthetic_access(4096,'a');
const std::string wire="HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n"+std::string(1000,'x');
size_t received=0;
std::string cookie,csrf;
void exercise_current_login();
void call(httpd_req_t& r,httpd_method_t method,const char* uri) {
    r.content_len=r.input.size();
    REQUIRE(routes.at({method,uri}).handler(&r)==ESP_OK);
}
httpd_req_t login_request(const std::string& input) {
    httpd_req_t r;r.headers={{"Origin",origin},{"Content-Type","application/json"}};
    r.input=input;return r;
}
}
// Pause a live production transport frame at each simulated TLS read. Run a
// dashboard login and status request before delivering the next body byte.
esp_err_t esp_crt_bundle_attach(void*) {return ESP_OK;}
esp_tls_t* esp_tls_init() {return &tls;}
int esp_tls_conn_new_async(const char*,int,int,const esp_tls_cfg_t*,esp_tls_t*) {return 1;}
ssize_t esp_tls_conn_write(esp_tls_t*,const void* data,size_t n) {
    std::string_view header(static_cast<const char*>(data),n);
    REQUIRE(header.find("GET /api/1/vehicles/")==0 && header.find(synthetic_access)!=header.npos);
    return ssize_t(n);
}
ssize_t esp_tls_conn_read(esp_tls_t*,void* data,size_t n) {
    REQUIRE(n>0 && received<wire.size());
    if(received>=wire.size()-1000)exercise_current_login();
    *static_cast<char*>(data)=wire[received++];return 1;
}
esp_err_t esp_tls_get_conn_state(esp_tls_t*,esp_tls_conn_state_t* s) {*s=ESP_TLS_DONE;return ESP_OK;}
esp_err_t esp_tls_get_error_handle(esp_tls_t*,esp_tls_error_handle_t*) {return ESP_FAIL;}
esp_err_t esp_tls_get_and_clear_error_type(esp_tls_error_handle_t,esp_tls_error_type_t,int*) {return ESP_FAIL;}
int esp_tls_get_and_clear_last_error(esp_tls_error_handle_t,int*,int*) {return 0;}
int esp_tls_conn_destroy(esp_tls_t*) {return 0;}
namespace app {
std::atomic<bool> firmware_busy{false};
bool ota_begin(size_t,uint32_t) {return false;}
bool ota_finish(const char*) {return false;}
bool ota_abort(const char*) {return false;}
bool ota_chunk(const char*,size_t,const uint8_t*,size_t) {return false;}
uint32_t tesla_stack_min_bytes() {return 1;}
}
esp_err_t httpd_register_uri_handler(httpd_handle_t,const httpd_uri_t* uri) {
    REQUIRE(routes.emplace(Route{uri->method,uri->uri},*uri).second);return ESP_OK;
}
esp_err_t httpd_req_async_handler_begin(httpd_req_t* r,httpd_req_t** out) {
    ++async_requests;*out=r;return ESP_OK;
}
esp_err_t httpd_req_async_handler_complete(httpd_req_t*) {++completions;return ESP_OK;}
esp_err_t httpd_queue_work(httpd_handle_t,void (*fn)(void*),void* arg) {fn(arg);return ESP_OK;}
BaseType_t xTaskCreate(TaskFunction_t fn,const char* name,uint32_t,void*,UBaseType_t,TaskHandle_t*) {
    REQUIRE(!std::strcmp(name,"password_check"));
    if(fail_task)return pdFALSE;
    ++jobs;worker=fn;return pdPASS;
}
namespace {
const std::string hex=[] {std::string s;for(unsigned i=0;i<32;++i)s+="73";return s;}();
const auto valid="{\"material\":\""+hex+"\"}";
void exercise_current_login() {
    auto r=login_request(valid);call(r,HTTP_POST,"/api/login");
    REQUIRE(r.status=="200 OK" && r.output==R"({"ok":true})");
    if(!cookie.empty()) {
        httpd_req_t stale;stale.headers["Cookie"]=cookie;
        call(stale,HTTP_GET,"/api/status");REQUIRE(stale.status=="401 Unauthorized");
    }
    cookie=r.response.at("Set-Cookie");cookie.resize(cookie.find(';'));
    httpd_req_t status;status.headers["Cookie"]=cookie;
    call(status,HTTP_GET,"/api/status");REQUIRE(status.status=="200 OK");
    csrf=status.response.at("X-CSRF-Token");
    tsl::Json j;REQUIRE(csrf.size()==64 && j.parse(status.output) && j.equal(j.get(0,"firmware_version"),"0.2.99"));
    REQUIRE(status.output.find(hex)==std::string::npos && !app::critical_fault);
}
}
void exercise_management(app::Profile& p,app::Ms& now) {
    REQUIRE(app::start_management(p));
    auto legacy=login_request(R"({"password":"synthetic-password"})");
    auto no_stack=legacy;fail_task=true;call(no_stack,HTTP_POST,"/api/login");
    REQUIRE(no_stack.status=="503 Service Unavailable" && !worker && !app::critical_fault);
    REQUIRE(async_requests==1 && completions==1 && p.version==1);
    fail_task=false;
    call(legacy,HTTP_POST,"/api/login");
    REQUIRE(worker && legacy.output.empty() && p.version==1);
    auto concurrent=login_request(legacy.input);call(concurrent,HTTP_POST,"/api/login");
    REQUIRE(concurrent.status=="429 Too Many Requests");
    worker(nullptr);
    REQUIRE(legacy.status=="200 OK" && p.version==2 && !app::critical_fault);
    REQUIRE(jobs==1 && async_requests==2 && completions==2);
    auto foreign=login_request(valid);foreign.headers["Origin"]="https://other.invalid";
    call(foreign,HTTP_POST,"/api/login");REQUIRE(foreign.status=="403 Forbidden");
    for(const std::string& bad:{legacy.input,std::string(R"({"material":""})"),
            std::string(R"({"material":"bad"})"),"{\"material\":\""+std::string(64,'0')+"\"}",
            "{\"password\":false,\"material\":\""+hex+"\"}"}) {
        auto wrong=login_request(bad);call(wrong,HTTP_POST,"/api/login");
        REQUIRE(wrong.status=="401 Unauthorized" && !wrong.response.count("Set-Cookie"));
        auto throttled=login_request(valid);call(throttled,HTTP_POST,"/api/login");
        REQUIRE(throttled.status=="429 Too Many Requests");
        now+=301000;
    }
    // No spare task allocation for v2 logins during a Fleet response.
    fail_task=true;
    tsl::HttpResult result;
    app::network_busy=true;
    app::request(tsl::Endpoint::Location,p.config,synthetic_access.c_str(),nullptr,result);
    app::network_busy=false;
    REQUIRE(result.status==200 && result.error==tsl::Error::None);
    REQUIRE(received==wire.size() && result.body.view()==std::string(1000,'x'));
    REQUIRE(jobs==1 && async_requests==2 && completions==2);
    auto logout=login_request(R"({"action":"logout"})");logout.headers["Cookie"]=cookie;
    auto missing=logout;call(missing,HTTP_POST,"/api/action");REQUIRE(missing.status=="403 Forbidden");
    logout.headers["X-CSRF-Token"]=csrf;call(logout,HTTP_POST,"/api/action");REQUIRE(logout.status=="200 OK");
    httpd_req_t after;after.headers["Cookie"]=cookie;call(after,HTTP_GET,"/api/status");
    REQUIRE(after.status=="401 Unauthorized");
}
