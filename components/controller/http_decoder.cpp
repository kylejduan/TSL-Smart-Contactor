#include "http_decoder.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
namespace tsl {
uint32_t retry_after_seconds(std::string_view field,int64_t now_utc) {
    if(field.empty())return 0;
    bool numeric=true;
    uint32_t seconds=0;
    for(char c:field) {
        if(c<'0' || c>'9') {numeric=false;break;}
        seconds=std::min<uint32_t>(86400,seconds*10+uint32_t(c-'0'));
    }
    if(numeric)return seconds;
    if(field.size()!=29)return 3600;
    char wire[30]={};std::memcpy(wire,field.data(),field.size());
    std::tm parsed{};
    const char* end=strptime(wire,"%a, %d %b %Y %H:%M:%S GMT",&parsed);
    if(!end || *end)return 3600;
    char canonical[30]={};
    if(std::strftime(canonical,sizeof canonical,"%a, %d %b %Y %H:%M:%S GMT",&parsed)!=29 ||
       std::strcmp(canonical,wire)!=0)return 3600;
    const int year=parsed.tm_year+1900,month=parsed.tm_mon;
    if(year<1970 || year>2100 || month<0 || month>11 ||
       parsed.tm_hour>23 || parsed.tm_min>59 || parsed.tm_sec>59)return 3600;
    auto leap=[](int y) {return y%4==0 && (y%100!=0 || y%400==0);};
    constexpr int month_days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    int days_in_month=month_days[month]+(month==1 && leap(year) ? 1 : 0);
    if(parsed.tm_mday<1 || parsed.tm_mday>days_in_month)return 3600;
    int64_t days=0;
    for(int y=1970;y<year;++y)days+=leap(y) ? 366 : 365;
    for(int m=0;m<month;++m)days+=month_days[m]+(m==1 && leap(year) ? 1 : 0);
    days+=parsed.tm_mday-1;
    if(parsed.tm_wday!=(days+4)%7)return 3600; // 1970-01-01 was Thursday.
    int64_t absolute=days*86400+parsed.tm_hour*3600+parsed.tm_min*60+parsed.tm_sec;
    return uint32_t(std::clamp<int64_t>(absolute-now_utc,0,86400));
}
bool HttpDecoder::line() {
    line_[line_size_]=0;
    std::string_view s(line_,line_size_);
    if(state_==State::Status) {
        if(s.size()<12 || (s.substr(0,9)!="HTTP/1.1 " && s.substr(0,9)!="HTTP/1.0 ") ||
           !std::isdigit(static_cast<unsigned char>(s[9])) || !std::isdigit(static_cast<unsigned char>(s[10])) || !std::isdigit(static_cast<unsigned char>(s[11])) ||
           (s.size()>12 && s[12]!=' '))return fail();
        status_=(s[9]-'0')*100+(s[10]-'0')*10+s[11]-'0';
        if(status_<200 || status_>599)return fail();
        state_=State::Headers;return true;
    }
    if(state_==State::ChunkSize) {
        auto end=s.find(';');s=s.substr(0,end);
        if(s.empty() || s.size()>8)return fail();
        remaining_=0;
        for(char c:s) {
            unsigned v;
            if(c>='0' && c<='9')v=c-'0';
            else if(c>='a' && c<='f')v=c-'a'+10;
            else if(c>='A' && c<='F')v=c-'A'+10;
            else return fail();
            remaining_=remaining_*16+v;
            if(remaining_>kMaxJsonBytes)return fail(Error::TooLarge);
        }
        state_=remaining_ ? State::ChunkData : State::Trailers;return true;
    }
    if(s.empty()) {
        if(state_==State::Trailers) {state_=State::Done;return true;}
        if(chunked_ && has_length_)return fail();
        if(chunked_)state_=State::ChunkSize;
        else if(has_length_)state_=remaining_ ? State::Fixed : State::Done;
        else state_=State::Close;
        return true;
    }
    auto colon=s.find(':');
    if(colon==s.npos || colon==0)return fail();
    for(size_t i=0;i<colon;++i) {
        unsigned char c=line_[i];
        if(!std::isalnum(c) && c!='-')return fail();
        line_[i]=std::tolower(c);
    }
    auto name=s.substr(0,colon),v=s.substr(colon+1);
    while(!v.empty() && (v.front()==' ' || v.front()=='\t'))v.remove_prefix(1);
    while(!v.empty() && (v.back()==' ' || v.back()=='\t'))v.remove_suffix(1);
    if(state_==State::Trailers)return true;
    if(name=="content-length") {
        if(has_length_ || v.empty() || v.size()>10)return fail();
        has_length_=true;remaining_=0;
        for(char c:v) {
            if(c<'0' || c>'9')return fail();
            remaining_=remaining_*10+c-'0';
            if(remaining_>kMaxJsonBytes)return fail(Error::TooLarge);
        }
    } else if(name=="transfer-encoding") {
        if(chunked_ || v!="chunked")return fail();
        chunked_=true;
    } else if(name=="content-encoding" && v!="identity")return fail();
    else if(name=="retry-after") {
        if(v.size()>=sizeof retry_ || retry_[0])return fail();
        std::memcpy(retry_,v.data(),v.size());retry_[v.size()]=0;
    } else if(name=="x-txid") {
        bool valid=!saw_txid_ && !v.empty() && v.size()<sizeof txid_;
        saw_txid_=true;txid_[0]=0;
        for(unsigned char c:v)
            valid=valid && ((c>='0' && c<='9') || (c>='a' && c<='z') ||
                            (c>='A' && c<='Z') || c=='-' || c=='_' || c=='.' || c==':');
        if(valid) {std::memcpy(txid_,v.data(),v.size());txid_[v.size()]=0;}
    } else if(name=="date") {
        bool valid=!saw_date_ && v.size()==29 && v[3]==',' && v.substr(25)==" GMT";
        saw_date_=true;date_[0]=0;
        for(unsigned char c:v)
            valid=valid && ((c>='0' && c<='9') || (c>='a' && c<='z') ||
                            (c>='A' && c<='Z') || c==' ' || c==',' || c==':');
        if(valid) {std::memcpy(date_,v.data(),v.size());date_[v.size()]=0;}
    }
    return true;
}
bool HttpDecoder::feed(const char* data,size_t size) {
    if(error_!=Error::None)return false;
    for(size_t i=0;i<size;) {
        if(state_==State::Done)return fail(); // no pipelining or hidden trailing data
        if(state_==State::Fixed || state_==State::Close || state_==State::ChunkData) {
            // Copy only payload. A chunk delimiter or trailing byte in this
            // same read still goes through the framing checks below.
            size_t n=state_==State::Close ? size-i : std::min(remaining_,size-i);
            // Preserve the same bounded prefix on overflow for any read split.
            // Once full, append rejects the first excess byte and latches overflow.
            const size_t room=kMaxJsonBytes-body_.view().size();
            if(room)n=std::min(n,room);
            if(!body_.append(data+i,n))return fail(Error::TooLarge);
            i+=n;
            if(state_!=State::Close) {
                remaining_-=n;
                if(!remaining_)state_=state_==State::Fixed ? State::Done : State::ChunkCr;
            }
            continue;
        }
        const char c=data[i++];
        if(state_==State::ChunkCr) {
            if(c!='\r')return fail();
            state_=State::ChunkLf;
        } else if(state_==State::ChunkLf) {
            if(c!='\n')return fail();
            state_=State::ChunkSize;
        } else {
            if(++header_bytes_>8192)return fail(Error::TooLarge);
            if(saw_cr_) {
                if(c!='\n')return fail();
                saw_cr_=false;
                if(!line())return false;
                line_size_=0;
            } else if(c=='\r')saw_cr_=true;
            else {
                if((static_cast<unsigned char>(c)<32 && c!='\t') || line_size_+1>=sizeof line_)return fail();
                line_[line_size_++]=c;
            }
        }
    }
    return true;
}
bool HttpDecoder::eof() {
    if(state_==State::Close)state_=State::Done;
    if(state_!=State::Done)return fail();
    return error_==Error::None;
}
}
