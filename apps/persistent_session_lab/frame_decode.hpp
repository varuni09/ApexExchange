#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
namespace persistent_lab {
inline constexpr std::size_t max_tcp_frame=8192;
// Consume complete length-prefixed bodies, preserving a partial suffix.
// A false return requires closing the connection, just as before extraction.
template<class Handler> bool consume_frames(std::vector<std::uint8_t>& in,Handler&& handle){
    std::size_t off=0;
    while(in.size()-off>=2){
        const auto len=(static_cast<std::size_t>(in[off])<<8)|in[off+1];
        if(!len||len>max_tcp_frame)return false;
        if(in.size()-off<len+2)break;
        std::vector<std::uint8_t> body(in.begin()+static_cast<std::ptrdiff_t>(off+2),in.begin()+static_cast<std::ptrdiff_t>(off+2+len));
        if(!handle(body))return false;
        off+=len+2;
    }
    in.erase(in.begin(),in.begin()+static_cast<std::ptrdiff_t>(off));
    return in.size()<=max_tcp_frame+2;
}
}
