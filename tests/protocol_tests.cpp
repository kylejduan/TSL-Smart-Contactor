#include "test.hpp"
#include "protocol.hpp"
#include <cstdlib>
#include <ctime>
using namespace tsl;
TEST(crc32_matches_previous_record_format) {
    REQUIRE(crc32("",0)==0);
    REQUIRE(crc32("123456789",9)==0xcbf43926u);
    // Compare with the bit-at-a-time implementation used by earlier builds.
    std::string bytes(6720,'\0');
    for(size_t i=0;i<bytes.size();++i)bytes[i]=char(i&255);
    uint32_t old=~0u;
    for(size_t i=0;i<bytes.size();++i) {
        old^=uint8_t(bytes[i]);
        for(unsigned bit=0;bit<8;++bit)old=(old>>1)^(0xedb88320u & (0u-(old&1)));
        if(i<256 || i%127==0 || i+1==6712 || i+1==bytes.size())
            REQUIRE(crc32(bytes.data(),i+1)==~old);
    }
}
TEST(config_accepts_bounded_ten_minute_source_age) {
    for(int age:{600,601}) {
        Json j;auto c=config();
        std::string text="{\"vin\":\"5YJ3E1EA7KF000001\",\"home_lat\":0,\"home_lon\":0,"
            "\"max_age_s\":"+std::to_string(age)+",\"lease_s\":600,\"poll_s\":540}";
        REQUIRE(j.parse(text));REQUIRE(parse_config(j,0,c)==(age==600));
        if(age==600)REQUIRE(c.max_age_s==600 && c.lease_s==600 && c.poll_s==540);
    }
}
static std::string body(const std::string& fields) {
    return "{\"response\":{\"vin\":\"5YJ3E1EA7KF000001\",\"state\":\"online\",\"drive_state\":{"+fields+"}}}";
}
TEST(real_parser_uses_drive_state_gps_source_only) {
    Observation o;
    REQUIRE(parse_vehicle(body("\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000,\"timestamp\":1800000600000"),config().vin,true,o)==Error::None);
    REQUIRE(o.source_s==epoch);REQUIRE(o.kind==Evidence::Location);
    REQUIRE(parse_vehicle(body("\"latitude\":0,\"longitude\":0,\"timestamp\":1800000000000"),config().vin,true,o)==Error::SourceTime);
}
TEST(missing_null_invalid_and_wrong_units_fail_closed) {
    for(auto fields:{"\"latitude\":null,\"longitude\":0,\"gps_as_of\":1800000000",
        "\"latitude\":0,\"gps_as_of\":1800000000", "\"latitude\":91,\"longitude\":0,\"gps_as_of\":1800000000",
        "\"latitude\":\"0\",\"longitude\":0,\"gps_as_of\":1800000000"}) {
        Observation o;REQUIRE(parse_vehicle(body(fields),config().vin,true,o)==Error::Malformed);
    }
    for(auto fields:{"\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000000",
        "\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000.5"}) {
        Observation o;REQUIRE(parse_vehicle(body(fields),config().vin,true,o)==Error::SourceTime);
    }
}
TEST(status_does_not_confuse_online_offline_sleep_or_home) {
    for(auto state:{"asleep","online","offline","unknown"}) {
        Observation o;std::string b="{\"response\":{\"vin\":\"5YJ3E1EA7KF000001\",\"state\":\""+std::string(state)+"\"}}";
        REQUIRE(parse_vehicle(b,config().vin,false,o)==Error::None);
        REQUIRE((o.kind==Evidence::Asleep)==(std::string(state)=="asleep"));
    }
}
TEST(location_diagnostics_distinguish_missing_null_and_invalid_source_without_values) {
    const std::string coordinates="\"latitude\":12.3456,\"longitude\":65.4321";
    for(const auto& item:{std::pair{"","gps_as_of_missing"},
        {",\"gps_as_of\":null","gps_as_of_null"},
        {",\"gps_as_of\":1800000000000","gps_as_of_millisecond_scale"},
        {",\"gps_as_of\":0","gps_as_of_out_of_range"},
        {",\"gps_as_of\":\"1800000000\"","gps_as_of_not_numeric"},
        {",\"gps_as_of\":1800000000.5","gps_as_of_fractional_seconds"}}) {
        Observation o;const char* detail=nullptr;double source=999;
        REQUIRE(parse_vehicle(body(coordinates+item.first),config().vin,true,o,&detail,&source)==Error::SourceTime);
        REQUIRE(std::string(detail)==item.second);REQUIRE(o.kind!=Evidence::Location);
        if(std::string(item.second)=="gps_as_of_millisecond_scale")REQUIRE(source==1800000000000.0);
        else if(std::string(item.second)=="gps_as_of_out_of_range")REQUIRE(source==0);
        else if(std::string(item.second)=="gps_as_of_fractional_seconds")REQUIRE(source==1800000000.5);
        else REQUIRE(source==-1);
    }
    Observation o;const char* detail=nullptr;
    REQUIRE(parse_vehicle("{\"response\":null,\"error\":\"private upstream text\"}",config().vin,true,o,&detail)==Error::Malformed);
    REQUIRE(std::string(detail)=="response_not_object");
    REQUIRE(parse_vehicle(body(coordinates+",\"gps_as_of\":1800000000"),config().vin,true,o,&detail)==Error::None);
    REQUIRE(std::string(detail)=="none");
}
TEST(gps_whole_second_json_number_notation_keeps_exact_source_deadline) {
    for(const char* number:{"1800000000.0","1.8e9","1800000000000e-3"}) {
        Observation o;const char* detail=nullptr;
        REQUIRE(parse_vehicle(body(std::string("\"latitude\":0,\"longitude\":0,\"gps_as_of\":")+number),config().vin,true,o,&detail)==Error::None);
        REQUIRE(o.source_s==epoch);REQUIRE(std::string(detail)=="gps_as_of_numeric_seconds");
        o.generation=1;o.request=1;
        Policy p;p.configure(config(),1,0);p.observe(o,0,epoch,true);
        REQUIRE(p.tick(899999).auto_home);REQUIRE(!p.tick(900000).auto_home);
    }
}
TEST(gps_wire_diagnostic_preserves_only_bounded_numeric_text) {
    for(const char* wire:{"-123456789.0","1.8e9","1800000000","1800000000000e-3"}) {
        Observation o;double parsed=0;char text[64]={};
        auto result=parse_vehicle(body(std::string("\"latitude\":0,\"longitude\":0,\"gps_as_of\":")+wire),
                                  config().vin,true,o,nullptr,&parsed,text,sizeof text);
        REQUIRE(std::string(text)==wire);
        if(wire[0]=='-') {REQUIRE(result==Error::SourceTime);REQUIRE(o.kind==Evidence::Unknown);REQUIRE(parsed<0);}
        else {REQUIRE(result==Error::None);REQUIRE(o.source_s==epoch);}
    }
    for(const auto& wire:{std::string("null"),std::string("\"private upstream text\""),std::string(80,'9')}) {
        Observation o;char text[64]="old value";
        REQUIRE(parse_vehicle(body("\"latitude\":0,\"longitude\":0,\"gps_as_of\":"+wire),
                              config().vin,true,o,nullptr,nullptr,text,sizeof text)==Error::SourceTime);
        REQUIRE(text[0]==0);
    }
    Json j;char small[3]="xx";REQUIRE(j.parse("123"));
    REQUIRE(!j.number_text(0,small,sizeof small));REQUIRE(small[0]==0);
    REQUIRE(!j.number_text(0,nullptr,0));
}
TEST(report_metadata_never_substitutes_for_gps_source_time) {
    Observation o;VehicleMetadata m;
    auto wire=body("\"latitude\":0,\"longitude\":0,\"gps_as_of\":-123456789,\"timestamp\":1800000000123");
    auto at=wire.find("\"state\"");wire.insert(at,"\"api_version\":83,");
    REQUIRE(parse_vehicle(wire,config().vin,true,o,nullptr,nullptr,nullptr,0,&m)==Error::SourceTime);
    REQUIRE(std::string(m.report_timestamp_text)=="1800000000123");REQUIRE(m.api_version==83);
    REQUIRE(o.kind==Evidence::Unknown);
    o.generation=1;o.request=1;Policy p;p.configure(config(),1,0);p.observe(o,30000,epoch,true);
    REQUIRE(!p.tick(30000).commanded);REQUIRE(!p.tick(30000).auto_home);
    for(const auto& value:{std::string("null"),std::string("\"private text\""),std::string(80,'9')}) {
        wire=body("\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000,\"timestamp\":"+value);
        REQUIRE(parse_vehicle(wire,config().vin,true,o,nullptr,nullptr,nullptr,0,&m)==Error::None);
        REQUIRE(m.report_timestamp_text[0]==0);REQUIRE(m.api_version==-1);
        REQUIRE(o.source_s==epoch);
    }
}
TEST(json_bounds_duplicates_and_hostile_input) {
    Json j;
    for(auto s:{"{\"vin\":1,\"vin\":2}","{\"v\\u0069n\":1}","[01]","[NaN]","{}garbage","{\"a\":}","[1,]","\"unterminated","[1e]"})REQUIRE(!j.parse(s));
    REQUIRE(!j.parse(std::string(14,'[')+"0"+std::string(14,']')));
    REQUIRE(!j.parse(std::string(17000,' ')));
    REQUIRE(j.parse("{\"big\":9007199254740993,\"x\":null,\"zero\":0}"));
    int64_t v=0;REQUIRE(j.integer(j.get(0,"big"),v));REQUIRE(v==9007199254740993LL);
    double d=1;REQUIRE(!j.number(j.get(0,"x"),d));REQUIRE(j.number(j.get(0,"zero"),d));REQUIRE(d==0);
}
TEST(json_offsets_cover_the_last_byte_and_token_at_the_input_limit) {
    Json j;
    const std::string text(16382,'x');
    const auto quoted="\""+text+"\"";
    REQUIRE(j.parse(quoted));REQUIRE(j.equal(0,text));
    std::string array="["+std::string(16384-2-510*2-1,' ');
    for(int i=0;i<510;++i)array+="0,";
    array+="7]";
    REQUIRE(j.parse(array));
    int64_t value=0;REQUIRE(j.integer(j.at(0,510),value));REQUIRE(value==7);
    REQUIRE(!j.parse(array+" "));REQUIRE(j.at(0,510)==-1);
    array.replace(1,2,"0,");
    REQUIRE(!j.parse(array));
}
TEST(unicode_and_escaped_secret_roundtrip) {
    Json j;REQUIRE(j.parse("{\"s\":\"caf\\u00e9\\n\\uD83D\\uDE00\"}"));char text[32]={};
    REQUIRE(j.string(j.get(0,"s"),text,sizeof text));REQUIRE(std::string(text)=="café\n😀");
    REQUIRE(j.parse("{\"s\":\"\\u0000\"}"));REQUIRE(!j.string(j.get(0,"s"),text,sizeof text));
}
TEST(tokens_expiry_scopes_and_redacted_error_categories) {
    Tokens t;
    std::string b="{\"access_token\":\"synthetic-access\",\"refresh_token\":\"synthetic-refresh\",\"token_type\":\"Bearer\",\"expires_in\":3210,\"scope\":\"openid offline_access vehicle_device_data vehicle_location\"}";
    REQUIRE(parse_tokens(b,t)==Error::None);REQUIRE(t.expires_s==3210);
    auto p=b.find("vehicle_location");b.erase(p,16);REQUIRE(parse_tokens(b,t)==Error::Permission);
    REQUIRE(parse_tokens("{\"error\":\"login_required\"}",t)==Error::Reauthorize);
    REQUIRE(http_error(401)==Error::Authentication);REQUIRE(http_error(403)==Error::Permission);
    REQUIRE(http_error(429)==Error::RateLimit);REQUIRE(http_error(402)==Error::Billing);
    REQUIRE(http_error(503)==Error::Server);REQUIRE(http_error(408)==Error::Timeout);
    REQUIRE(http_error(302)==Error::Redirect);REQUIRE(http_error(405)==Error::Unavailable);
    REQUIRE(std::string(error_name(Error::Authentication))=="authentication");
    REQUIRE(std::string(error_name(Error::SourceTime))=="gps_source_time_unusable");
}
TEST(chunked_decoded_body_and_oversize_guard) {
    BodyBuffer buffer;REQUIRE(buffer.append("{\"response\":",12));REQUIRE(buffer.append("null}",5));
    Json j;REQUIRE(j.parse(buffer.view()));
    std::string too_big(16384,'x');REQUIRE(!buffer.append(too_big.data(),too_big.size()));REQUIRE(buffer.overflow());
    REQUIRE(!buffer.append("a",1));
}
TEST(configuration_validation) {
    auto c=config();REQUIRE(valid_config(c));c.dwell_s=29;REQUIRE(!valid_config(c));
    c=config();c.enable_m=c.disable_m;REQUIRE(!valid_config(c));
    c=config();c.region=2;REQUIRE(!valid_config(c));c=config();c.home_lat=91;REQUIRE(!valid_config(c));
    c=config();c.lease_s=901;REQUIRE(!valid_config(c));c=config();c.monthly_cap=0;REQUIRE(!valid_config(c));
    c=config();c.vin[17]='X';REQUIRE(!valid_config(c));
}
TEST(configuration_basis_is_explicit_and_old_records_migrate_strict) {
    const std::string fields="\"vin\":\"5YJ3E1EA7KF000001\",\"home_lat\":0,\"home_lon\":0";
    for(uint8_t padding:{uint8_t(0),uint8_t(1),uint8_t(255)}) {
        auto c=config();c.version=1;c.position_basis=padding;
        const auto wire="{"+fields+"}";
        Json j;REQUIRE(j.parse(wire));REQUIRE(parse_config(j,0,c));
        REQUIRE(c.version==3);REQUIRE(c.position_basis==0);REQUIRE(valid_config(c));
    }
    auto c=config();Json j;
    auto wire="{"+fields+",\"position_basis\":\"vehicle_report\"}";
    REQUIRE(j.parse(wire));REQUIRE(parse_config(j,0,c));
    REQUIRE(effective_position_basis(c)==PositionBasis::VehicleReport);
    wire="{"+fields+"}";REQUIRE(j.parse(wire));REQUIRE(parse_config(j,0,c));
    REQUIRE(effective_position_basis(c)==PositionBasis::VehicleReport);
    wire="{"+fields+",\"position_basis\":\"gps_source\"}";
    REQUIRE(j.parse(wire));REQUIRE(parse_config(j,0,c));
    REQUIRE(effective_position_basis(c)==PositionBasis::GpsSource);
    for(const char* bad:{"null","1","\"report\"","\"receipt_time\""}) {
        wire="{"+fields+",\"position_basis\":"+bad+"}";
        REQUIRE(j.parse(wire));REQUIRE(!parse_config(j,0,c));
    }
    REQUIRE(std::string(position_basis_name(PositionBasis::GpsSource))=="gps_source");
    REQUIRE(std::string(position_basis_name(PositionBasis::VehicleReport))=="vehicle_report");
    REQUIRE(std::string(error_name(Error::ReportTime))=="vehicle_report_time_unusable");
}
TEST(report_basis_preserves_invalid_gps_diagnostics_and_floors_whole_milliseconds) {
    for(const char* numeric:{"1800000000123","1800000000123.0","1.800000000123e12","180000000012300e-2"}) {
        Observation o;o.vehicle=Vehicle::Online;
        double gps=0;char text[64]={};VehicleMetadata m;const char* detail=nullptr;
        auto wire=body(std::string("\"latitude\":0,\"longitude\":0,\"gps_as_of\":-123456789,\"timestamp\":")+numeric);
        REQUIRE(parse_vehicle(wire,config().vin,true,o,&detail,&gps,text,sizeof text,&m,
                              PositionBasis::VehicleReport)==Error::None);
        REQUIRE(o.kind==Evidence::Location);REQUIRE(o.source_s==epoch);
        REQUIRE(o.position_basis==PositionBasis::VehicleReport);REQUIRE(o.vehicle==Vehicle::Online);
        REQUIRE(gps==-123456789);REQUIRE(std::string(text)=="-123456789");
        REQUIRE(std::string(m.report_timestamp_text)==numeric);
        REQUIRE(std::string(detail)=="vehicle_report_timestamp");
    }
    for(const char* gps:{"null","\"private upstream text\"","1800000000000"}) {
        Observation o;o.vehicle=Vehicle::Online;
        REQUIRE(parse_vehicle(body(std::string("\"latitude\":0,\"longitude\":0,\"gps_as_of\":")+gps+
                    ",\"timestamp\":1800000000123"),config().vin,true,o,nullptr,nullptr,nullptr,0,nullptr,
                    PositionBasis::VehicleReport)==Error::None);
    }
}
TEST(report_basis_rejects_missing_malformed_units_and_fractional_milliseconds) {
    for(const char* timestamp:{"null","\"1800000000000\"","1800000000","1800000000000000","-1",
                              "1800000000000.5","1800000000000.0001","1.8000000000000001e12","1e999"}) {
        Observation o;o.vehicle=Vehicle::Online;
        REQUIRE(parse_vehicle(body(std::string("\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000,\"timestamp\":")+timestamp),
                    config().vin,true,o,nullptr,nullptr,nullptr,0,nullptr,PositionBasis::VehicleReport)==Error::ReportTime);
        REQUIRE(o.kind==Evidence::Unknown);
    }
    Observation o;o.vehicle=Vehicle::Online;
    REQUIRE(parse_vehicle(body("\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000"),
                config().vin,true,o,nullptr,nullptr,nullptr,0,nullptr,PositionBasis::VehicleReport)==Error::ReportTime);
    REQUIRE(o.kind==Evidence::Unknown);
}
TEST(report_parser_requires_online_preflight_and_rejects_contradicting_state) {
    const auto valid=body("\"latitude\":0,\"longitude\":0,\"timestamp\":1800000000000");
    Observation o;
    REQUIRE(parse_vehicle(valid,config().vin,true,o,nullptr,nullptr,nullptr,0,nullptr,
                          PositionBasis::VehicleReport)==Error::Unavailable);
    for(const char* state:{"asleep","offline","unknown"}) {
        auto wire=valid;wire.replace(wire.find("online"),6,state);o=Observation{};o.vehicle=Vehicle::Online;
        REQUIRE(parse_vehicle(wire,config().vin,true,o,nullptr,nullptr,nullptr,0,nullptr,
                              PositionBasis::VehicleReport)==Error::Unavailable);
        REQUIRE(o.kind==Evidence::Unknown);
    }
    auto missing=valid;missing.erase(missing.find("\"state\""),17);o=Observation{};o.vehicle=Vehicle::Online;
    REQUIRE(parse_vehicle(missing,config().vin,true,o,nullptr,nullptr,nullptr,0,nullptr,
                          PositionBasis::VehicleReport)==Error::None);
    REQUIRE(o.vehicle==Vehicle::Online);
}

#include "http_decoder.hpp"
TEST(http_support_metadata_is_bounded_unambiguous_and_json_safe) {
    const std::string date="Wed, 23 Sep 2026 10:56:00 GMT";
    auto decode=[&](const std::string& headers,const char* expected_id,const char* expected_date) {
        BodyBuffer body;HttpDecoder d(body);
        auto wire="HTTP/1.1 200 OK\r\nContent-Length: 2\r\n"+headers+"\r\n{}";
        for(char c:wire)REQUIRE(d.feed(&c,1));
        REQUIRE(d.done());REQUIRE(d.body()=="{}");
        REQUIRE(std::string(d.transaction_id())==expected_id);
        REQUIRE(std::string(d.response_date())==expected_date);
    };
    decode("X-TxId: synthetic-1234_ab.cd:01\r\nDate: "+date+"\r\n","synthetic-1234_ab.cd:01",date.c_str());
    decode("X-TxId: first\r\nX-TxId: second\r\nDate: "+date+"\r\nDate: "+date+"\r\n","","");
    for(const auto& bad:{std::string("private\"text"),std::string("private\\text"),std::string(129,'a')})
        decode("X-TxId: "+bad+"\r\n","","");
    decode("Date: private\"text\r\n","","");
    BodyBuffer body;HttpDecoder d(body);
    std::string wire="HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nX-TxId: original\r\n\r\n2\r\n{}\r\n0\r\nX-TxId: replacement\r\n\r\n";
    REQUIRE(d.feed(wire.data(),wire.size()));REQUIRE(d.done());
    REQUIRE(std::string(d.transaction_id())=="original");
}
TEST(http_chunked_arbitrary_fragments_and_retry_after) {
    std::string wire="HTTP/1.1 429 Too Many Requests\r\nTransfer-Encoding: chunked\r\nRetry-After: 120\r\n\r\n4\r\n{\"a\"\r\n3;ok=x\r\n:1}\r\n0\r\n\r\n";
    BodyBuffer d_body;HttpDecoder d(d_body);
    for(char c:wire)REQUIRE(d.feed(&c,1));
    REQUIRE(d.done());REQUIRE(d.status()==429);REQUIRE(d.body()=="{\"a\":1}");REQUIRE(std::string(d.retry_after())=="120");
}
TEST(http_retry_after_date_is_utc_and_strict) {
    struct RestoreTimezone {
        bool present=std::getenv("TZ")!=nullptr;
        std::string previous=present ? std::getenv("TZ") : "";
        ~RestoreTimezone() {
            if(present)setenv("TZ",previous.c_str(),1);
            else unsetenv("TZ");
            tzset();
        }
    } restore;
    setenv("TZ","America/Los_Angeles",1);tzset();
    constexpr int64_t now=1735729200;
    REQUIRE(retry_after_seconds("Wed, 01 Jan 2025 12:00:00 GMT",now)==3600);
    REQUIRE(retry_after_seconds("120",now)==120);
    REQUIRE(retry_after_seconds("999999999999999999",now)==86400);
    REQUIRE(retry_after_seconds("",now)==0);
    REQUIRE(retry_after_seconds("Wed, 01 Jan 2025 12:00:00 GMT",now+3480)==120);
    REQUIRE(retry_after_seconds("Wed, 01 Jan 2025 12:00:00 GMT",now+7200)==0);
    REQUIRE(retry_after_seconds("Wed, 01 Jan 2025 12:00:00 PST",now+3480)==3600);
    REQUIRE(retry_after_seconds("Fri, 30 Feb 2026 06:15:38 GMT",now+3480)==3600);
    REQUIRE(retry_after_seconds("+120",now+3480)==3600);
}
TEST(http_malformed_truncation_overflow_and_smuggling_rejected) {
    for(auto wire:{"HTTP/1.1 200 OK\r\nContent-Length: 20000\r\n\r\n",
                   "HTTP/1.1 200 OK\r\nContent-Length: 1\r\nContent-Length: 1\r\n\r\na",
                   "HTTP/1.1 200 OK\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n",
                   "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZ\r\n",
                   "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n"}) {
        BodyBuffer d_body;HttpDecoder d(d_body);REQUIRE(!d.feed(wire,std::strlen(wire)));
    }
    BodyBuffer short_body_body;HttpDecoder short_body(short_body_body);std::string b="HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nabc";
    REQUIRE(short_body.feed(b.data(),b.size()));REQUIRE(!short_body.eof());
    BodyBuffer huge_body;HttpDecoder huge(huge_body);std::string close="HTTP/1.1 200 OK\r\n\r\n"+std::string(16385,'a');
    REQUIRE(!huge.feed(close.data(),close.size()));REQUIRE(huge.error()==Error::TooLarge);
}
TEST(http_fixed_and_close_delimited_responses) {
    for(auto wire:{"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}","HTTP/1.0 200 OK\r\n\r\n{}"}) {
        BodyBuffer d_body;HttpDecoder d(d_body);REQUIRE(d.feed(wire,std::strlen(wire)));REQUIRE(d.eof());REQUIRE(d.body()=="{}");
    }
}
TEST(http_body_blocks_preserve_framing_at_every_split) {
    const std::string body("a\r\n\0b",5);
    for(const auto& message:{
            "Content-Length: 5\r\n\r\n"+body,
            "Transfer-Encoding: chunked\r\n\r\n2\r\na\r\r\n3;ext=1\r\n"+body.substr(2)+"\r\n0\r\nX-End: yes\r\n\r\n",
            "\r\n"+body}) {
        const auto wire="HTTP/1.1 200 OK\r\n"+message;
        for(size_t split=0;split<=wire.size();++split) {
            BodyBuffer buffer;HttpDecoder decoder(buffer);
            REQUIRE(decoder.feed(wire.data(),split));
            REQUIRE(decoder.feed(wire.data()+split,wire.size()-split));
            REQUIRE(decoder.eof());REQUIRE(decoder.body()==body);
        }
    }
}
TEST(http_body_blocks_enforce_total_limit_and_reject_trailing_bytes) {
    const std::string prefix="HTTP/1.1 200 OK\r\n";
    const std::string chunked=prefix+"Transfer-Encoding: chunked\r\n\r\n";
    const std::string first(8192,'a'),second(8192,'b');
    const auto body=first+second;
    const auto full=chunked+"2000\r\n"+first+"\r\n2000\r\n"+second+"\r\n";
    {
        const auto wire=full+"0\r\n\r\n";
        BodyBuffer buffer;HttpDecoder decoder(buffer);
        REQUIRE(decoder.feed(wire.data(),wire.size()));
        REQUIRE(decoder.done() && decoder.body()==body && !buffer.overflow());
    }
    for(const auto& wire:{prefix+"\r\n"+body+"x",full+"1\r\nx\r\n0\r\n\r\n",
                          chunked+"2000\r\n"+first+"\r\n2001\r\n"+second+"x\r\n0\r\n\r\n"}) {
        for(size_t split=0;split<=wire.size();++split) {
            BodyBuffer buffer;HttpDecoder decoder(buffer);
            if(decoder.feed(wire.data(),split))
                REQUIRE(!decoder.feed(wire.data()+split,wire.size()-split));
            REQUIRE(decoder.error()==Error::TooLarge && buffer.overflow());
            REQUIRE(!decoder.done() && decoder.body()==body);
        }
    }
    for(const auto& wire:{prefix+"Content-Length: 2\r\n\r\n{}x",
                          chunked+"2\r\n{}x\n0\r\n\r\n",chunked+"2\r\n{}\r\n0\r\n\r\nx"}) {
        BodyBuffer buffer;HttpDecoder decoder(buffer);
        REQUIRE(!decoder.feed(wire.data(),wire.size()));
        REQUIRE(decoder.error()==Error::Malformed);
    }
}
TEST(bearer_header_injection_rejected) {
    Tokens t;
    REQUIRE(parse_tokens("{\"access_token\":\"bad\\r\\nInjected: true\",\"refresh_token\":\"synthetic\",\"token_type\":\"Bearer\",\"expires_in\":900}",t)==Error::Malformed);
}
TEST(bounded_parser_mutation_corpus_no_crashes) {
    uint32_t random=0x31415926;
    auto next=[&](){random^=random<<13;random^=random>>17;random^=random<<5;return random;};
    const std::string seed=body("\"latitude\":0,\"longitude\":0,\"gps_as_of\":1800000000");
    for(int i=0;i<10000;++i) {
        std::string s=seed;
        for(unsigned j=0,n=1+next()%8;j<n;++j)s[next()%s.size()]=char(next()%256);
        if(next()%4==0)s.resize(next()%s.size());
        Json json;
        if(json.parse(s)) {double v=0;int64_t integer=0;char buf[128];
            json.number(json.get(0,"response"),v);json.integer(json.get(0,"response"),integer);
            json.string(json.get(0,"response"),buf,sizeof buf);}
        Observation o;parse_vehicle(s,config().vin,true,o);
        BodyBuffer out;HttpDecoder decoder(out);decoder.feed(s.data(),s.size());decoder.eof();
    }
}
