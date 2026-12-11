#pragma once
#include "business_reply.hpp"
#include <deque>
#include <optional>
#include <string_view>
namespace persistent_lab {
// OUCH 5.0 outbound layout subset; logical clock and local reject reasons.
class OuchOutput {
    using U=std::uint64_t;using N=std::uint32_t;using B=EventBytes;
public:
    struct Report {N owner; B bytes;};
    struct Stream {
        U next=1;std::deque<B> history;
        void append(const B& b){if(next==std::numeric_limits<U>::max())throw std::overflow_error("output sequence");history.push_back(b);++next;if(history.size()>256)history.pop_front();}
        U first()const{return next-history.size();}
        const B& at(U n)const{return history.at(static_cast<std::size_t>(n-first()));}
    };
private:
    U command_=0,match_=0;std::array<Stream,8> accounts_;Stream drop_;
    std::vector<Report> batch_;
    B header(char type,N ref)const{B b{static_cast<std::uint8_t>(type)};wire_put(b,command_,8);wire_put(b,ref,4);return b;}
    void emit(N owner,B b){accounts_.at(owner-1).append(b);B copy;wire_put(copy,owner,4);copy.insert(copy.end(),b.begin(),b.end());drop_.append(copy);batch_.push_back({owner,std::move(b)});}
    static void text(B& b,std::string_view s){for(char c:s)b.push_back(static_cast<std::uint8_t>(c));}
    static void clord(B& b,apex::ouch_lab::Bytes req,std::size_t off){if(off<=req.size()&&req.size()-off>=14){for(auto c:req.subspan(off,14))b.push_back(apex::ouch_lab::alpha(c)?c:' ');}else text(b,"              ");}
    void cancel(N owner,N ref,N qty,char reason){auto b=header('C',ref);wire_put(b,qty,4);b.push_back(reason);wire_put(b,0,2);emit(owner,std::move(b));}
public:
    const Stream& stream(N owner)const{return owner?accounts_.at(owner-1):drop_;}
    const std::vector<Report>& batch()const{return batch_;}
    void build(N owner,const B& request,const B& reply,std::optional<bool> replace_buy,const std::vector<apex::Trade>& trades){
        using namespace apex::ouch_lab;
        if(command_==std::numeric_limits<U>::max())throw std::overflow_error("logical clock");
        ++command_;batch_.clear();apex::ouch_lab::Bytes req(request.data()+10,request.size()-10);Request r{};const bool valid=decode(req,r);
        const auto code=static_cast<Code>(be(reply,11,2));const U id=be(reply,13,8);const N filled=static_cast<N>(be(reply,21,4)),resting=static_cast<N>(be(reply,25,4)),cancelled=static_cast<N>(be(reply,29,4));
        const auto kind=static_cast<char>(req[0]);const N ref=req.size()>=5?static_cast<N>(be(req,1,4)):0;
        if(code==Code::Accepted){
            if(!valid||(r.type!='O'&&r.type!='U')||(r.type=='U'&&!replace_buy))throw std::logic_error("output accepted request");
            const bool replacing=r.type=='U';const bool buy=replacing?*replace_buy:r.buy;
            auto b=header(replacing?'U':'A',r.ref);if(replacing)wire_put(b,r.replacement_ref,4);
            b.push_back(buy?'B':'S');wire_put(b,U{filled}+resting+cancelled,4);text(b,"APEX    ");wire_put(b,r.px,8);b.push_back(r.ioc?'3':'0');b.push_back('Y');wire_put(b,id,8);text(b,"PNNL");clord(b,req,replacing?24:31);wire_put(b,0,2);emit(owner,std::move(b));
            for(const auto& t:trades){
                if(match_==std::numeric_limits<U>::max())throw std::overflow_error("match number");
                ++match_;for(U leg:{t.buy_order_id,t.sell_order_id}){auto e=header('E',static_cast<N>(leg));wire_put(e,t.quantity,4);wire_put(e,static_cast<U>(t.price),8);e.push_back(leg==id?'R':'A');wire_put(e,match_,8);wire_put(e,0,2);emit(static_cast<N>(leg>>32),std::move(e));}
            }
            if(cancelled)cancel(owner,static_cast<N>(id),cancelled,'T');
        }else if(code==Code::Cancelled){cancel(owner,ref,cancelled,'U');}
        else if(kind=='X'){auto b=header('I',ref);wire_put(b,0,2);emit(owner,std::move(b));}
        else {auto b=header('J',kind=='U'&&req.size()>=9?static_cast<N>(be(req,5,4)):ref);wire_put(b,0x8000u+static_cast<unsigned>(code),2);clord(b,req,kind=='U'?24:kind=='O'?31:req.size());wire_put(b,0,2);emit(owner,std::move(b));}
    }
};
}
