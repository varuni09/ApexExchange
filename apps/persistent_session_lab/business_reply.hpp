#pragma once
#include "../ouch_gateway_lab/gateway.hpp"
namespace persistent_lab {
using EventBytes=std::vector<std::uint8_t>;
inline void wire_put(EventBytes& v,std::uint64_t n,unsigned bytes){for(unsigned i=bytes;i>0;--i)v.push_back(static_cast<std::uint8_t>(n>>((i-1)*8)));}
// Shared live/replay business serializer. Transport framing is part of exact reply.
template<class Gateway> EventBytes business_reply(Gateway& gateway,std::uint32_t owner,const EventBytes& b,std::uint64_t next){
    using namespace apex::ouch_lab;
    if(b.size()<11||b.size()>57||b[0]!='C'||be(b,1,8)!=next||next==std::numeric_limits<U>::max())throw std::runtime_error("invalid journal sequence");
    const auto flags=b[9];if((flags&~7u)||(flags&3u)==3)throw std::runtime_error("invalid journal flags");
    Policy p{static_cast<ExecutionMode>(flags&3u),bool(flags&4u)};
    const auto r=gateway.handle(owner,apex::ouch_lab::Bytes(b.data()+10,b.size()-10),p);
    const auto& trades=gateway.trades();EventBytes reply{'R'};wire_put(reply,next,8);wire_put(reply,static_cast<unsigned>(r.code),2);wire_put(reply,r.id,8);wire_put(reply,r.filled,4);wire_put(reply,r.resting,4);wire_put(reply,r.cancelled,4);wire_put(reply,trades.size(),2);
    for(const auto& t:trades){wire_put(reply,t.buy_order_id,8);wire_put(reply,t.sell_order_id,8);wire_put(reply,static_cast<U>(t.price),8);wire_put(reply,t.quantity,4);}
    if(reply.size()>8192)throw std::logic_error("frame size");
    EventBytes out;out.reserve(reply.size()+2);wire_put(out,reply.size(),2);out.insert(out.end(),reply.begin(),reply.end());return out;
}
}
