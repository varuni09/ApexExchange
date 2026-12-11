#pragma once
#include "business_reply.hpp"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <map>
#include <deque>
#include <limits>
namespace persistent_lab {
using namespace apex;
using B=EventBytes;
// Single simulated security. Logical time = global command index, not wall time.
class MoldFeed {
    std::uint64_t next_=1,match_=0;std::deque<B> history_;
    static constexpr std::size_t history_limit=4096;
    static void check(bool ok){if(!ok)throw std::runtime_error("ITCH projection invariant");}
    static B header(char type,std::uint64_t seq){check(seq>0&&seq<86400000000000ULL);B b{static_cast<std::uint8_t>(type)};wire_put(b,1,2);wire_put(b,0,2);wire_put(b,seq,6);return b;}
    static B packet(std::uint64_t seq,unsigned count){B b{'A','P','E','X','0','0','0','0','0','1'};wire_put(b,seq,8);wire_put(b,count,2);return b;}
public:
    template<class Trades> std::vector<B> build(std::uint64_t seq,const std::vector<Order>& before,const std::vector<Order>& after,const Trades& trades){
        std::map<std::uint64_t,Order> remaining,target;for(auto& o:before)check(remaining.emplace(o.id,o).second);for(auto& o:after)check(target.emplace(o.id,o).second);
        std::vector<B> messages;
        for(auto& t:trades){auto buy=remaining.find(t.buy_order_id),sell=remaining.find(t.sell_order_id);check((buy!=remaining.end())!=(sell!=remaining.end()));auto it=buy!=remaining.end()?buy:sell;auto& o=it->second;check(o.side==(buy!=remaining.end()?Side::Buy:Side::Sell)&&o.price==t.price&&t.quantity&&t.quantity<=o.quantity&&match_!=std::numeric_limits<std::uint64_t>::max());auto b=header('E',seq);wire_put(b,o.id,8);wire_put(b,t.quantity,4);wire_put(b,++match_,8);messages.push_back(std::move(b));o.quantity-=t.quantity;if(!o.quantity)remaining.erase(it);}
        // Cancellation after executions; a replacement is projected as delete + optional add.
        for(auto& old:before){auto it=remaining.find(old.id);if(it==remaining.end())continue;auto& o=it->second;auto n=target.find(o.id);if(n==target.end()){auto b=header('D',seq);wire_put(b,o.id,8);messages.push_back(std::move(b));remaining.erase(it);}else{check(o.price==n->second.price&&o.side==n->second.side&&n->second.quantity<=o.quantity);if(o.quantity!=n->second.quantity){auto b=header('X',seq);wire_put(b,o.id,8);wire_put(b,o.quantity-n->second.quantity,4);messages.push_back(std::move(b));o.quantity=n->second.quantity;}}}
        for(auto& o:after){if(remaining.contains(o.id))continue;check(o.quantity&&o.price>0&&static_cast<std::uint64_t>(o.price)<=std::numeric_limits<std::uint32_t>::max());auto b=header('A',seq);wire_put(b,o.id,8);b.push_back(o.side==Side::Buy?'B':'S');wire_put(b,o.quantity,4);for(char c:std::string("APEX    "))b.push_back(static_cast<std::uint8_t>(c));wire_put(b,static_cast<std::uint64_t>(o.price),4);messages.push_back(std::move(b));}
        std::vector<B> packets;std::size_t i=0;
        while(i<messages.size()){std::size_t end=i,bytes=20;while(end<messages.size()&&bytes+2+messages[end].size()<=1200){bytes+=2+messages[end].size();++end;}check(end>i&&next_<=std::numeric_limits<std::uint64_t>::max()-(end-i));auto b=packet(next_,static_cast<unsigned>(end-i));for(;i<end;++i){wire_put(b,messages[i].size(),2);b.insert(b.end(),messages[i].begin(),messages[i].end());++next_;}packets.push_back(std::move(b));}
        // Count-zero watermark after every command; does not consume a feed sequence.
        packets.push_back(packet(next_,0));
        for(auto& message:messages){history_.push_back(std::move(message));if(history_.size()>history_limit)history_.pop_front();}
        return packets;
    }
    B recover(const B& request)const{
        using apex::ouch_lab::be;
        if(request.size()!=20||!std::equal(request.begin(),request.begin()+10,"APEX000001"))return {};
        const auto first=be(request,10,8),count=be(request,18,2),oldest=next_-history_.size();
        if(!count||count==65535||first<oldest||first>=next_)return {};
        std::size_t i=static_cast<std::size_t>(first-oldest),end=i,bytes=20;
        while(end<history_.size()&&end-i<count&&bytes+2+history_[end].size()<=1200){bytes+=2+history_[end].size();++end;}
        auto b=packet(first,static_cast<unsigned>(end-i));for(;i<end;++i){wire_put(b,history_[i].size(),2);b.insert(b.end(),history_[i].begin(),history_[i].end());}return b;
    }
};
class MoldSocket {
    int fd_=-1; sockaddr_in dest_{};std::uint64_t failed_=0;
public:
    MoldSocket()=default;MoldSocket(const MoldSocket&)=delete;MoldSocket& operator=(const MoldSocket&)=delete;
    ~MoldSocket(){if(fd_>=0)::close(fd_);}
    void configure(unsigned port){if(!port||port>65535)throw std::runtime_error("invalid Mold UDP port");fd_=::socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);if(fd_<0)throw std::runtime_error("Mold UDP socket");sockaddr_in local{};local.sin_family=AF_INET;local.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(::bind(fd_,reinterpret_cast<sockaddr*>(&local),sizeof local)!=0)throw std::runtime_error("Mold UDP bind");dest_.sin_family=AF_INET;dest_.sin_port=htons(static_cast<std::uint16_t>(port));dest_.sin_addr.s_addr=htonl(INADDR_LOOPBACK);}
    bool enabled()const{return fd_>=0;}
    void publish(const std::vector<B>& packets){for(auto& b:packets){auto n=::sendto(fd_,b.data(),b.size(),MSG_NOSIGNAL,reinterpret_cast<const sockaddr*>(&dest_),sizeof dest_);if(n<0||static_cast<std::size_t>(n)!=b.size())++failed_;}}
    void service(const MoldFeed& feed){
        for(unsigned i=0;i<32;++i){std::uint8_t buf[21];sockaddr_in from{};socklen_t sz=sizeof from;auto n=::recvfrom(fd_,buf,sizeof buf,0,reinterpret_cast<sockaddr*>(&from),&sz);if(n<0){if(errno==EINTR)continue;return;}if(n!=20||from.sin_addr.s_addr!=dest_.sin_addr.s_addr||from.sin_port!=dest_.sin_port)continue;auto reply=feed.recover(B(buf,buf+20));if(!reply.empty())publish({reply});}
    }
    std::uint64_t failures()const{return failed_;}
};
}
