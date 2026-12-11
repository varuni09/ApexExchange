#pragma once
#include "apex/orderbook/order_book.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>
namespace apex::ouch_lab {
using U=std::uint64_t; using N=std::uint32_t; using Bytes=std::span<const std::uint8_t>;
constexpr U max_price=1999999900ULL;
struct Request {char type{};N ref{};bool buy{},ioc{};N qty{};U px{};N replacement_ref{};};
inline U be(Bytes b,std::size_t off,std::size_t n){U v=0;for(std::size_t i=0;i<n;++i)v=(v<<8)|b[off+i];return v;}
inline bool alpha(std::uint8_t x){return x==' '||(x>='0'&&x<='9')||(x>='A'&&x<='Z')||(x>='a'&&x<='z');}
inline bool decode(Bytes b,Request& out){
    if(b.empty())return false;
    Request r{}; r.type=static_cast<char>(b[0]);
    if(r.type=='O'){
        constexpr std::array<std::uint8_t,8> symbol{'A','P','E','X',' ',' ',' ',' '};
        if(b.size()!=47||be(b,45,2)!=0||!std::equal(symbol.begin(),symbol.end(),b.begin()+10))return false;
        if((b[5]!='B'&&b[5]!='S')||(b[26]!='0'&&b[26]!='3')||b[27]!='Y'||b[28]!='P'||b[29]!='N'||b[30]!='N')return false;
        if(!std::all_of(b.begin()+31,b.begin()+45,alpha))return false;
        r.ref=static_cast<N>(be(b,1,4));r.buy=b[5]=='B';r.ioc=b[26]=='3';r.qty=static_cast<N>(be(b,6,4));r.px=be(b,18,8);
        if(!r.ref||!r.qty||r.qty>=1000000||!r.px||r.px>max_price)return false;
    }else if(r.type=='U'){
        if(b.size()!=40||be(b,38,2)!=0||(b[21]!='0'&&b[21]!='3')||b[22]!='Y'||b[23]!='N'||!std::all_of(b.begin()+24,b.begin()+38,alpha))return false;
        r.ref=static_cast<N>(be(b,1,4));r.replacement_ref=static_cast<N>(be(b,5,4));r.qty=static_cast<N>(be(b,9,4));r.px=be(b,13,8);r.ioc=b[21]=='3';
        if(!r.ref||!r.replacement_ref||!r.qty||r.qty>=1000000||!r.px||r.px>max_price)return false;
    }else if(r.type=='X'){
        if((b.size()!=9&&b.size()!=11)||(b.size()==11&&be(b,9,2)!=0))return false;
        r.ref=static_cast<N>(be(b,1,4));r.qty=static_cast<N>(be(b,5,4));if(!r.ref)return false;
    }else return false;
    out=r;return true;
}
enum class Code {Accepted,Cancelled,Malformed,UnknownAccount,Duplicate,UnknownOrder,Disabled,Quantity,Price,Notional,Outstanding,Capacity,NoChange,WouldCross,InsufficientLiquidity,SelfTrade,InvalidPolicy,Position,DirectionalNotional,Turnover};
// Local gateway controls, NOT OUCH wire fields. Default preserves Phase 13B behaviour.
enum class ExecutionMode { Normal, FillOrKill, PostOnly };
struct Policy {ExecutionMode mode=ExecutionMode::Normal;bool prevent_self_trade=false;};
struct Result {Code code;U id{};N filled{},resting{},cancelled{};bool operator==(const Result&)const=default;};
struct Limits {N max_qty=100;U min_price=1,max_price_ticks=max_price,max_order_notional=10000000,max_open_notional=20000000;N max_open_orders=32;
    U max_long_qty=1000000000000ULL,max_short_qty=1000000000000ULL;
    U max_buy_open_notional=std::numeric_limits<U>::max(),max_sell_open_notional=std::numeric_limits<U>::max();
    bool operator==(const Limits&)const=default;
    U max_execution_notional=std::numeric_limits<U>::max(); // lifetime gross turnover, including worst-case open commitments
};
struct Account {Limits limits{};N high{},open{};U reserved{};bool disabled{};
    std::int64_t position{};
    U buy_qty{},sell_qty{},buy_reserved{},sell_reserved{},turnover_reserved{},bought_notional{},sold_notional{};
    bool operator==(const Account&)const=delete;};
struct Resting {N owner;U px;N qty;bool buy;N chain_filled{};};
// Single writer. Account identity is supplied by a trusted in-process caller, not by an authenticated network session.
template<class Book=apex::OrderBook> class Gateway {
    Book& book_; std::vector<Account> accounts_; std::map<U,Resting> active_; std::vector<Trade> trades_;std::size_t cap_;bool poisoned_=false;
    static U id_for(N a,N ref){return (U{a}<<32)|ref;}
    static U turnover_cost(bool buy,U px,N qty){return (buy?px:max_price)*qty;}
    void release(U id,N qty,U execution_price=0){
        auto it=active_.find(id);if(it==active_.end()||!qty||qty>it->second.qty)throw std::logic_error("risk ledger fill mismatch");
        auto& o=it->second;auto& a=accounts_.at(o.owner-1);a.reserved-=o.px*qty;o.qty-=qty;
        (o.buy?a.buy_qty:a.sell_qty)-=qty;
        (o.buy?a.buy_reserved:a.sell_reserved)-=o.px*qty;
        a.turnover_reserved-=turnover_cost(o.buy,o.px,qty);
        if(execution_price){
            if(execution_price>max_price||(o.buy?execution_price>o.px:execution_price<o.px))throw std::logic_error("execution price outside limit");
            o.chain_filled+=qty;
            a.position+=o.buy?static_cast<std::int64_t>(qty):-static_cast<std::int64_t>(qty);
            auto& gross=o.buy?a.bought_notional:a.sold_notional;
            const U actual=execution_price*qty;
            if(actual>a.limits.max_execution_notional-a.bought_notional-a.sold_notional-a.turnover_reserved)throw std::logic_error("turnover reservation mismatch");
            gross+=actual;
        }
        if(!o.qty){--a.open;active_.erase(it);}
    }
    Code admit(const Account& a,bool buy,N qty,U px,N old_qty=0,U old_px=0,N count_credit=0)const{
        const U credit=old_px*old_qty;
        const auto& l=a.limits;
        if(a.disabled)return Code::Disabled;
        if(qty>l.max_qty)return Code::Quantity;
        if(px<l.min_price||px>l.max_price_ticks)return Code::Price;
        const U cost=px*qty;
        if(cost>l.max_order_notional||cost>l.max_open_notional-(a.reserved-credit))return Code::Notional;
        if(a.open-count_credit>=l.max_open_orders)return Code::Outstanding;
        if(active_.size()-count_credit>=cap_)return Code::Capacity;
        const U side_qty=(buy?a.buy_qty:a.sell_qty)-old_qty+qty;
        const auto exposure=buy?a.position+static_cast<std::int64_t>(side_qty):static_cast<std::int64_t>(side_qty)-a.position;
        if(exposure>static_cast<std::int64_t>(buy?l.max_long_qty:l.max_short_qty))return Code::Position;
        const U side_reserved=(buy?a.buy_reserved:a.sell_reserved)-credit;
        const U directional_limit=buy?l.max_buy_open_notional:l.max_sell_open_notional;
        if(cost>directional_limit-side_reserved)return Code::DirectionalNotional;
        const U turnover_remaining=l.max_execution_notional-a.bought_notional-a.sold_notional-(a.turnover_reserved-turnover_cost(buy,old_px,old_qty));
        if(turnover_cost(buy,px,qty)>turnover_remaining)return Code::Turnover;
        return Code::Accepted;
    }
    // The book snapshot is best-price/FIFO ordered. Only one writer can mutate it.
    // Reject the whole aggressor if it would reach its own resting order.
    // No maker cancellation, no partial execution, and no book mutation during preflight.
    Code preflight(N owner,bool buy,N qty,U px,Policy policy) const {
        if(policy.mode==ExecutionMode::Normal&&!policy.prevent_self_trade)return Code::Accepted;
        N remaining=qty;
        Code result=Code::Accepted;
        auto visit=[&](const Order& o){
            if(policy.mode==ExecutionMode::PostOnly){result=Code::WouldCross;return false;}
            if(policy.prevent_self_trade&&(o.id>>32)==owner){result=Code::SelfTrade;return false;}
            remaining-=std::min(remaining,o.quantity);return remaining!=0;
        };
        if constexpr(requires{book_.visit_crossing(Side::Buy,std::int64_t{},visit);}){
            book_.visit_crossing(buy?Side::Buy:Side::Sell,static_cast<std::int64_t>(px),visit);
        }else{
            for(const auto& o:book_.snapshot()){
                if((o.side==Side::Buy)==buy)continue;
                if(buy?static_cast<U>(o.price)>px:static_cast<U>(o.price)<px)break;
                if(!visit(o))break;
            }
        }
        if(result!=Code::Accepted)return result;
        if(policy.mode==ExecutionMode::FillOrKill&&remaining)return Code::InsufficientLiquidity;
        return Code::Accepted;
    }
    Result submit_checked(N owner,U id,bool buy,N qty,U px,bool ioc,N prior_fills=0,Policy policy={}){
        auto& a=accounts_[owner-1];
        if(!active_.emplace(id,Resting{owner,px,qty,buy,prior_fills}).second)throw std::logic_error("duplicate internal id");
        ++a.open;a.reserved+=px*qty;
        (buy?a.buy_qty:a.sell_qty)+=qty;
        (buy?a.buy_reserved:a.sell_reserved)+=px*qty;
        a.turnover_reserved+=turnover_cost(buy,px,qty);
        const auto s=book_.submit(Order{id,buy?Side::Buy:Side::Sell,OrderType::Limit,static_cast<std::int64_t>(px),qty},trades_);
        if(s.status!=SubmitStatus::Accepted||U{s.filled}+s.resting!=qty||s.cancelled)throw std::logic_error("unexpected engine outcome");
        if(policy.mode==ExecutionMode::FillOrKill&&(s.filled!=qty||s.resting))throw std::logic_error("FOK preflight mismatch");
        if(policy.mode==ExecutionMode::PostOnly&&(s.filled||!trades_.empty()))throw std::logic_error("post-only preflight mismatch");
        U sum=0;for(const auto& t:trades_){if(policy.prevent_self_trade&&(t.buy_order_id>>32)==(t.sell_order_id>>32))throw std::logic_error("self-trade preflight mismatch");if((t.buy_order_id==id)==(t.sell_order_id==id))throw std::logic_error("unexpected trade");if(t.price<=0)throw std::logic_error("invalid execution price");release(t.buy_order_id,t.quantity,static_cast<U>(t.price));release(t.sell_order_id,t.quantity,static_cast<U>(t.price));sum+=t.quantity;}
        if(sum!=s.filled)throw std::logic_error("fill count mismatch");
        if(ioc&&s.resting){if(!book_.cancel(id))throw std::logic_error("IOC cancel mismatch");release(id,s.resting);return {Code::Accepted,id,s.filled,0,s.resting};}
        return {Code::Accepted,id,s.filled,s.resting,0};
    }
    Result execute(N owner,const Request& r,Policy policy){
        auto& a=accounts_[owner-1];const U id=id_for(owner,r.ref);
        if(r.type=='X'){
            const auto it=active_.find(id);if(it==active_.end())return {Code::UnknownOrder};
            const auto old=it->second;
            const N remaining=r.qty>old.chain_filled?r.qty-old.chain_filled:0;
            if(remaining>=old.qty)return {Code::NoChange,id,0,old.qty,0};
            const N removed=old.qty-remaining;
            if(!book_.reduce_quantity(id,remaining))throw std::logic_error("reduce mismatch");
            release(id,removed);return {Code::Cancelled,id,0,remaining,removed};
        }
        const N next_ref=r.type=='U'?r.replacement_ref:r.ref;
        if(next_ref<=a.high)return {Code::Duplicate};
        a.high=next_ref;
        if(r.type=='U'){
            const auto it=active_.find(id);if(it==active_.end())return {Code::UnknownOrder};
            const auto old=it->second;
            if(r.qty<=old.chain_filled)return {Code::Quantity}; // explicit local reject policy
            const N qty=r.qty-old.chain_filled;
            const auto code=admit(a,old.buy,qty,r.px,old.qty,old.px,1);
            if(code!=Code::Accepted)return {code}; // old order and priority remain intact
            const auto check=preflight(owner,old.buy,qty,r.px,policy);
            if(check!=Code::Accepted)return {check};
            if(!book_.cancel(id))throw std::logic_error("replace cancel mismatch");
            release(id,old.qty);
            return submit_checked(owner,id_for(owner,next_ref),old.buy,qty,r.px,r.ioc,old.chain_filled,policy);
        }
        const auto code=admit(a,r.buy,r.qty,r.px);
        if(code!=Code::Accepted)return {code};
        const auto check=preflight(owner,r.buy,r.qty,r.px,policy);
        if(check!=Code::Accepted)return {check};
        return submit_checked(owner,id,r.buy,r.qty,r.px,r.ioc,0,policy);
    }
public:
    Gateway(Book& book,std::vector<Limits> limits,std::size_t cap):book_(book),cap_(cap){if(!cap||limits.empty()||limits.size()>10000)throw std::invalid_argument("capacity/accounts");for(auto l:limits){if(!l.max_qty||l.min_price>l.max_price_ticks||l.max_price_ticks>max_price||!l.max_open_orders||l.max_long_qty>1000000000000ULL||l.max_short_qty>1000000000000ULL)throw std::invalid_argument("limits");accounts_.push_back(Account{l});}trades_.reserve(cap);if(!book_.snapshot().empty())throw std::invalid_argument("requires empty book");}
    Result handle(N owner,Bytes b,Policy policy={}){if(poisoned_)throw std::logic_error("gateway poisoned");trades_.clear();if(!owner||owner>accounts_.size())return {Code::UnknownAccount};Request r;if(!decode(b,r))return {Code::Malformed};if((policy.mode!=ExecutionMode::Normal&&policy.mode!=ExecutionMode::FillOrKill&&policy.mode!=ExecutionMode::PostOnly)||(r.type=='X'&&(policy.mode!=ExecutionMode::Normal||policy.prevent_self_trade))||(r.ioc&&policy.mode!=ExecutionMode::Normal))return {Code::InvalidPolicy};try{return execute(owner,r,policy);}catch(...){poisoned_=true;throw;}}
    void disable(N owner,bool disabled){if(poisoned_)throw std::logic_error("gateway poisoned");if(!owner)throw std::out_of_range("account");accounts_.at(owner-1).disabled=disabled;}
    // Trusted control-plane call: disable entries and cancel all current orders in ID order.
    // Not a wire message and not crash-atomic. Any unexpected engine failure poisons the gateway.
    N kill_switch(N owner){
        disable(owner,true); trades_.clear(); N removed=0;
        try{for(auto it=active_.begin();it!=active_.end();){const auto id=it->first;const auto o=it->second;++it;if(o.owner!=owner)continue;
            if(!book_.cancel(id))throw std::logic_error("kill switch cancel mismatch");
            release(id,o.qty);++removed;
        }}catch(...){poisoned_=true;throw;}return removed;
    }
    // Logical checkpoint: priority-ordered live orders and complete participant ledgers.
    struct Checkpoint {std::vector<Account> accounts;std::vector<std::pair<U,Resting>> orders;};
    Checkpoint checkpoint()const{
        if(!check())throw std::logic_error("checkpoint invariants");
        Checkpoint c{accounts_,{}};for(const auto& o:book_.snapshot())c.orders.emplace_back(o.id,active_.at(o.id));return c;
    }
    void restore_checkpoint(const Checkpoint& c){
        if(poisoned_||!active_.empty()||!book_.snapshot().empty()||c.accounts.size()!=accounts_.size()||c.orders.size()>cap_)throw std::logic_error("checkpoint state/capacity");
        try{
            for(std::size_t i=0;i<c.accounts.size();++i){const auto& a=c.accounts[i];const auto& l=accounts_[i].limits;
                if(!(a.limits==l)||a.position < -static_cast<std::int64_t>(l.max_short_qty)||a.position>static_cast<std::int64_t>(l.max_long_qty)||a.buy_qty>U{l.max_open_orders}*l.max_qty||a.sell_qty>U{l.max_open_orders}*l.max_qty)throw std::logic_error("checkpoint account configuration/state");}
            accounts_=c.accounts;
            for(const auto& [id,o]:c.orders){
                if(!o.owner||o.owner>accounts_.size()||(id>>32)!=o.owner||!static_cast<N>(id)||static_cast<N>(id)>accounts_[o.owner-1].high||!o.qty||o.qty>accounts_[o.owner-1].limits.max_qty||!o.px||o.px>max_price||U{o.chain_filled}+o.qty>=1000000||!active_.emplace(id,o).second)throw std::logic_error("checkpoint order invalid");
                trades_.clear();const auto r=book_.submit(Order{id,o.buy?Side::Buy:Side::Sell,OrderType::Limit,static_cast<std::int64_t>(o.px),o.qty},trades_);
                if(r.status!=SubmitStatus::Accepted||r.resting!=o.qty||r.filled||r.cancelled||!trades_.empty())throw std::logic_error("checkpoint crossed book");
            }
            auto orders=book_.snapshot();if(orders.size()!=c.orders.size())throw std::logic_error("checkpoint book size");
            for(std::size_t i=0;i<orders.size();++i)if(orders[i].id!=c.orders[i].first)throw std::logic_error("checkpoint priority mismatch");
            if(!check())throw std::logic_error("checkpoint ledger mismatch");
        }catch(...){poisoned_=true;throw;}
    }
    const Account& account(N owner)const{if(!owner)throw std::out_of_range("account");return accounts_.at(owner-1);}
    const std::vector<Trade>& trades()const{return trades_;}
    bool check()const{if(poisoned_||!book_.check_invariants())return false;std::vector<U> sums(accounts_.size()),bq(sums),sq(sums),br(sums),sr(sums),tr(sums);std::vector<N> counts(accounts_.size());auto snap=book_.snapshot();if(snap.size()!=active_.size())return false;
        for(const auto& o:snap){auto it=active_.find(o.id);if(it==active_.end())return false;const auto& v=it->second;if(v.chain_filled>=1000000||U{v.chain_filled}+v.qty>=1000000||v.qty!=o.quantity||v.px!=static_cast<U>(o.price)||v.buy!=(o.side==Side::Buy))return false;const auto j=v.owner-1; sums[j]+=v.px*v.qty;++counts[j];
            (v.buy?bq[j]:sq[j])+=v.qty;(v.buy?br[j]:sr[j])+=v.px*v.qty;tr[j]+=turnover_cost(v.buy,v.px,v.qty);}
        for(std::size_t i=0;i<accounts_.size();++i){const auto& a=accounts_[i];if(sums[i]!=a.reserved||counts[i]!=a.open||a.reserved>a.limits.max_open_notional||a.open>a.limits.max_open_orders||bq[i]!=a.buy_qty||sq[i]!=a.sell_qty||br[i]!=a.buy_reserved||sr[i]!=a.sell_reserved||tr[i]!=a.turnover_reserved||br[i]>a.limits.max_buy_open_notional||sr[i]>a.limits.max_sell_open_notional)return false;
            if(a.position+static_cast<std::int64_t>(bq[i])>static_cast<std::int64_t>(a.limits.max_long_qty)||static_cast<std::int64_t>(sq[i])-a.position>static_cast<std::int64_t>(a.limits.max_short_qty))return false;
            if(a.bought_notional>a.limits.max_execution_notional||a.sold_notional>a.limits.max_execution_notional-a.bought_notional||tr[i]>a.limits.max_execution_notional-a.bought_notional-a.sold_notional)return false;}return true;}
};
}
