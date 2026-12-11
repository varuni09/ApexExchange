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
struct Login {unsigned owner; std::uint64_t next;};
inline std::optional<std::uint64_t> decimal(std::string_view s){
    const auto start=s.find_first_not_of(' ');if(start==s.npos)return {};
    std::uint64_t n=0;for(char c:s.substr(start)){if(c<'0'||c>'9')return {};auto d=static_cast<unsigned>(c-'0');if(n>(std::numeric_limits<std::uint64_t>::max()-d)/10)return {};n=n*10+d;}return n;
}
// Login body (excluding 2-byte size): type, user[6], password[10], session[10], sequence[20].
inline std::optional<Login> parse_login(const Bytes& b,char& reason){
    reason='A';if(b.size()!=47||b[0]!='L')return {};
    const std::string_view s(reinterpret_cast<const char*>(b.data()),b.size());
    auto user=s.substr(1,6),pass=s.substr(7,10);if(user.substr(0,5)!="APEX0"||user[5]<'1'||user[5]>'8'||pass!="LABPASS001")return {};
    reason='S';auto requested=s.substr(17,10);if(requested!=session&&requested!="          ")return {};
    auto next=decimal(s.substr(27,20));if(!next)return {};
    return Login{static_cast<unsigned>(user[5]-'0'),*next};
}
inline Bytes accepted(std::uint64_t next){Bytes b{'A'};b.insert(b.end(),session.begin(),session.end());auto n=std::to_string(next);b.insert(b.end(),20-n.size(),' ');b.insert(b.end(),n.begin(),n.end());return b;}
inline Bytes data(const Bytes& framed){Bytes b{'S'};b.insert(b.end(),framed.begin()+2,framed.end());return b;}
}
