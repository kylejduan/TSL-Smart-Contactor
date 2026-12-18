#include "client.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
namespace tsl {
bool TransportRecovery::observe(Error error,const TransportDiagnostics& d,Ms now) {
    const bool eligible=(error==Error::Timeout || error==Error::Transport) &&
        !d.request_may_have_been_sent && !std::strcmp(d.phase,"connect") &&
        !d.mbedtls_error && !d.verify_flags;
    if(!eligible || now<0) {failures_=0;return false;}
    failures_=std::min<uint32_t>(3,failures_+1);
    if(failures_<3 || now<next_allowed_)return false;
    failures_=0;next_allowed_=now+3600000;
    if(attempts_!=UINT32_MAX)++attempts_;
    return true;
}
void wipe(void* p,size_t n) {
    auto* bytes=static_cast<volatile unsigned char*>(p);
    while(n--)*bytes++=0;
}
Error FleetClient::initialize() {
    auto e=journal_.load();
    return budget_.load()!=Error::None ? Error::Storage : e;
}
void FleetClient::diagnose(const char* endpoint,const HttpResult& result) {
    const auto previous_failure=diagnostic_.last_failure;
    diagnostic_={endpoint,error_name(result.error),result.status};
    diagnostic_.last_failure=previous_failure;
    std::memcpy(diagnostic_.transaction_id,result.transaction_id,sizeof diagnostic_.transaction_id);
    std::memcpy(diagnostic_.response_date,result.response_date,sizeof diagnostic_.response_date);
    diagnostic_.received_utc_s=result.received_utc_s;
    diagnostic_.transport=result.transport;
    diagnostic_.transport.request_may_have_been_sent=result.request_may_have_been_sent;
    if(result.error!=Error::None) {
        diagnostic_.last_failure={diagnostic_.transport,endpoint,error_name(result.error),result.status,result.received_utc_s};
    }
}
void FleetClient::request(Endpoint endpoint,const Config& cfg,const char* access,const char* form,HttpResult& result) {
    auto& count=attempts_[static_cast<size_t>(endpoint)];
    if(count<UINT32_MAX)++count;
    io_.request(endpoint,cfg,access,form,result);
}
Error FleetClient::account(Endpoint endpoint,const Config& cfg) {
    if(!io_.ready())return Error::Clock;
    time_t utc=io_.utc();tm t{};
    if(!gmtime_r(&utc,&t))return Error::Clock;
    return budget_.take(endpoint,utc/86400,(t.tm_year+1900)*12+t.tm_mon+1,cfg.daily_cap,cfg.monthly_cap);
}
// Never inline the large refresh frame into get(): its token and response
// buffers must not stay reserved while a status/location response is live.
[[gnu::noinline]] Error FleetClient::refresh(const Config& cfg) {
    // Also called independently between polls. Retry-After belongs to this
    // operation; a previous response must not postpone an unrelated later retry.
    retry_=0;
    auto e=account(Endpoint::Refresh,cfg);
    if(e!=Error::None)return e;
    e=journal_.begin(io_.utc());
    if(e!=Error::None)return e;
    HttpResult result;
    // Keep the encoded form, decoded tokens and error parser in disjoint
    // scopes so the compiler can reuse their stack space after each wipe.
    {
        static constexpr char kClient[]="grant_type=refresh_token&client_id=",kToken[]="&refresh_token=";
        char form[6656]={};size_t n=sizeof kClient-1;
        std::memcpy(form,kClient,n);
        size_t id=url_encode(id_,form+n,385);n+=id;
        if(id)std::memcpy(form+n,kToken,sizeof kToken),n+=sizeof kToken-1;
        if(!id || !url_encode(journal_.current(),form+n,std::min<size_t>(6145,sizeof form-n))) {
            wipe(form,sizeof form);
            auto restored=journal_.cancel_unsent();
            return restored==Error::None ? Error::Malformed : restored;
        }
        request(Endpoint::Refresh,cfg,nullptr,form,result);
        wipe(form,sizeof form);
    }
    diagnose("refresh",result);
    retry_=std::max(retry_,result.retry_s);
    if(!result.request_may_have_been_sent) {
        // DNS/TLS/connect failures cannot rotate a token when no HTTP write was
        // attempted. Preserve any uncertainty that predates this failed attempt.
        e=journal_.cancel_unsent();
        if(e==Error::None)e=result.error==Error::None ? Error::Malformed : result.error;
        wipe(&result,sizeof result);return e;
    }
    e=result.error;
    if(e==Error::None) {
        Tokens tokens;
        e=parse_tokens(result.body.view(),tokens);
        if(e!=Error::None)diagnostic_.detail="token_response_rejected";
        else {
            e=journal_.finish(tokens.refresh);
            if(e==Error::None) {
                std::strcpy(access_,tokens.access);
                auto margin=std::min<uint32_t>(300u,tokens.expires_s/10);
                access_until_=io_.now()+Ms(tokens.expires_s-margin)*1000;
            }
        }
        wipe(&tokens,sizeof tokens);
    } else if(result.status==400 || result.status==401) {
        Json j;
        if(j.parse(result.body.view()) && (j.equal(j.get(0,"error"),"login_required") ||
           j.equal(j.get(0,"error"),"invalid_grant")))e=Error::Reauthorize;
        else if(result.status==401)e=Error::Reauthorize;
    }
    if(e==Error::Reauthorize || e==Error::Permission)e=journal_.revoke();
    journal_.release();wipe(&result,sizeof result);
    return e;
}
// One request and its response frame. HTTP 401 returns Authentication so get()
// can refresh after this frame is released instead of nesting both on the stack.
[[gnu::noinline]] Error FleetClient::fetch(Endpoint endpoint,const Config& cfg,Observation& o) {
    // OFF or a home/VIN change also prevents a queued 401 retry from starting.
    if(!io_.current(o.generation))return Error::Unavailable;
    auto e=account(endpoint,cfg);if(e!=Error::None)return e;
    HttpResult result;request(endpoint,cfg,access_,nullptr,result);
    // A request can finish after OFF or a VIN/home change. Discard its body,
    // status and diagnostic fields before they can reach the current view.
    if(!io_.current(o.generation))return Error::Unavailable;
    diagnose(endpoint==Endpoint::Location?"location":"status",result);
    retry_=std::max(retry_,result.retry_s);
    if(result.error!=Error::None)return result.error;
    auto parsed=parse_vehicle(result.body.view(),cfg.vin,endpoint==Endpoint::Location,o,
                         &diagnostic_.detail,&diagnostic_.gps_source_value,
                         diagnostic_.gps_source_text,sizeof diagnostic_.gps_source_text,&diagnostic_.vehicle_metadata,
                         effective_position_basis(cfg));
    if(diagnostic_.vehicle_metadata.coordinates_valid)
        diagnostic_.reported_distance_m=distance_m(cfg.home_lat,cfg.home_lon,o.lat,o.lon);
    return parsed;
}
Error FleetClient::get(Endpoint endpoint,const Config& cfg,Observation& o) {
    auto e=fetch(endpoint,cfg,o);
    if(e!=Error::Authentication)return e;
    if(!io_.current(o.generation))return Error::Unavailable;
    const auto request_retry=retry_;
    e=refresh(cfg);retry_=std::max(retry_,request_retry);
    if(e!=Error::None)return e;
    return fetch(endpoint,cfg,o);
}
Error FleetClient::poll(const Config& cfg,uint32_t generation,Observation& o) {
    retry_=0;
    if(journal_.needs_reauth())return Error::Reauthorize;
    if(!io_.ready())return Error::Clock;
    if(!io_.current(generation))return Error::Unavailable;
    // Once the live-data allowance is reserved, skip even the otherwise free
    // status call. This also prevents sleep replies from renewing a lease at cap.
    time_t utc=io_.utc();tm month{};
    if(!gmtime_r(&utc,&month))return Error::Clock;
    const auto period=static_cast<uint32_t>((month.tm_year+1900)*12+month.tm_mon+1);
    const auto& counts=budget_.counts();
    if(counts.month==period && counts.monthly[static_cast<size_t>(Endpoint::Location)]>=kMonthlyDataRequestCap)
        return Error::Budget;
    if(access_until_<=io_.now()) {auto e=refresh(cfg);if(e!=Error::None)return e;}
    auto e=get(Endpoint::Status,cfg,o);
    if(e!=Error::None || o.vehicle!=Vehicle::Online)return e;
    if(!io_.current(generation))return Error::Unavailable;
    const auto status_vehicle=o.vehicle;
    e=get(Endpoint::Location,cfg,o);
    // Keep the last explicit connectivity check distinct from GPS acceptance.
    // The location response may omit state or contain unusable source time.
    o.vehicle=status_vehicle;
    return e;
}
}
