#pragma once
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace persistent_lab::soup {
using Bytes=std::vector<std::uint8_t>;
constexpr std::string_view session="APEX000001";
constexpr std::string_view ouch_session="APEXOUCH01",drop_session="APEXDROP01";
struct Login {unsigned owner; std::uint64_t next; unsigned mode;};
inline std::optional<std::uint64_t> decimal(std::string_view s){
    const auto start=s.find_first_not_of(' ');if(start==s.npos)return {};
    std::uint64_t n=0;for(char c:s.substr(start)){if(c<'0'||c>'9')return {};auto d=static_cast<unsigned>(c-'0');if(n>(std::numeric_limits<std::uint64_t>::max()-d)/10)return {};n=n*10+d;}return n;
}
// Login body (excluding 2-byte size): type, user[6], password[10], session[10], sequence[20].
inline std::optional<Login> parse_login(const Bytes& b,char& reason){
    reason='A';if(b.size()!=47||b[0]!='L')return {};
    const std::string_view s(reinterpret_cast<const char*>(b.data()),b.size());
    auto user=s.substr(1,6),pass=s.substr(7,10);if(pass!="LABPASS001")return {};
    unsigned mode=0,owner=0;std::string_view sid=session;
    if(user=="APEXDC"){mode=2;sid=drop_session;}
    else {if(user[5]<'1'||user[5]>'8')return {};owner=static_cast<unsigned>(user[5]-'0');if(user.substr(0,5)=="OUCH0"){mode=1;sid=ouch_session;}else if(user.substr(0,5)!="APEX0")return {};}
    reason='S';auto requested=s.substr(17,10);if(requested!=sid&&requested!="          ")return {};
    auto next=decimal(s.substr(27,20));if(!next)return {};
    return Login{owner,*next,mode};
}
inline Bytes accepted(std::uint64_t next,std::string_view sid=session){Bytes b{'A'};b.insert(b.end(),sid.begin(),sid.end());auto n=std::to_string(next);b.insert(b.end(),20-n.size(),' ');b.insert(b.end(),n.begin(),n.end());return b;}
inline Bytes raw_data(const Bytes& payload){Bytes b{'S'};b.insert(b.end(),payload.begin(),payload.end());return b;}
inline Bytes data(const Bytes& framed){Bytes b{'S'};b.insert(b.end(),framed.begin()+2,framed.end());return b;}
}
