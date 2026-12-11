#include "gateway.hpp"
#include "flat_book.hpp"
#include "../allocation_audit/probe.hpp"
#include <iostream>
#include <random>
#include <string_view>
using namespace apex;
using namespace apex::ouch_lab;
using V=std::vector<std::uint8_t>;
void need(bool v,const char* msg){if(!v)throw std::runtime_error(msg);}
void put(V& v,std::size_t off,U x,std::size_t len){for(std::size_t i=0;i<len;++i){v[off+len-1-i]=static_cast<std::uint8_t>(x&255);x>>=8;}}
V enter(N ref,bool buy,N q,U px,bool ioc=false){V v(47,' ');v[0]='O';put(v,1,ref,4);v[5]=buy?'B':'S';put(v,6,q,4);v[10]='A';v[11]='P';v[12]='E';v[13]='X';put(v,18,px,8);v[26]=ioc?'3':'0';v[27]='Y';v[28]='P';v[29]='N';v[30]='N';put(v,45,0,2);return v;}
V cancel(N ref,N intended=0){V v(11,0);v[0]='X';put(v,1,ref,4);put(v,5,intended,4);return v;}
V replace(N old,N next,N total,U px,bool ioc=false){V v(40,' ');v[0]='U';put(v,1,old,4);put(v,5,next,4);put(v,9,total,4);put(v,13,px,8);v[21]=ioc?'3':'0';v[22]='Y';v[23]='N';put(v,38,0,2);return v;}
template<class B> void directed(){
    // Independent literal byte fixture: ref 1, buy 5, price 1000000 ticks, Day.
    const V golden={'O',0,0,0,1,'B',0,0,0,5,'A','P','E','X',' ',' ',' ',' ',0,0,0,0,0,15,66,64,'0','Y','P','N','N',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',0,0};
    Request r;need(golden==enter(1,true,5,1000000)&&decode(golden,r)&&r.ref==1&&r.qty==5&&r.px==1000000,"golden O");
    const V x={'X',0,0,0,1,0,0,0,0};need(decode(x,r)&&r.ref==1,"golden X");
    for(std::size_t n=0;n<golden.size();++n)need(!decode(Bytes(golden.data(),n),r),"truncated entry");
    auto bad=golden;bad[45]=1;need(!decode(bad,r),"unsupported appendage");bad=golden;bad.push_back(0);need(!decode(bad,r),"trailing byte");bad=golden;bad[5]='T';need(!decode(bad,r),"unsupported side");bad=golden;put(bad,18,~U{0},8);need(!decode(bad,r),"price overflow");bad=x;bad[8]=1;need(decode(bad,r)&&r.qty==1,"partial cancel decode");
    B b(64);Limits l;l.max_qty=10;l.min_price=900;l.max_price_ticks=1100;l.max_order_notional=10000;l.max_open_notional=12000;l.max_open_orders=2;Gateway g(b,{l,l,l},64);
    auto h=[&](N a,const V& v){auto result=g.handle(a,v);need(g.check(),"ledger/book mismatch");return result;};
    need(h(0,golden).code==Code::UnknownAccount,"account");need(h(1,enter(1,false,5,1000)).resting==5,"maker");need(h(2,enter(1,false,5,1000)).resting==5,"second maker");
    need(h(2,enter(1,false,5,1000)).code==Code::Duplicate,"duplicate");need(h(3,cancel(1)).code==Code::UnknownOrder,"owner isolation");
    auto res=h(3,enter(1,true,7,1000,true));need(res.filled==7&&res.resting==0&&g.trades().size()==2&&g.trades()[0].sell_order_id==(U{1}<<32|1)&&g.trades()[1].sell_order_id==(U{2}<<32|1),"FIFO");
    need(g.account(1).reserved==0&&g.account(2).reserved==3000&&g.account(3).reserved==0,"fill releases");
    res=h(3,enter(2,true,5,1000,true));need(res.filled==3&&res.cancelled==2&&res.resting==0,"IOC remainder");
    need(h(1,enter(2,true,11,1000)).code==Code::Quantity,"qty");need(h(1,enter(2,true,1,1000)).code==Code::Duplicate,"reject consumes ref");
    need(h(1,enter(3,true,1,899)).code==Code::Price,"collar");need(h(1,enter(4,true,10,1100)).code==Code::Notional,"single notional");
    need(h(1,enter(5,true,6,1000)).resting==6,"rest");need(h(1,enter(6,true,7,1000)).code==Code::Notional,"aggregate notional");
    need(h(1,enter(7,true,1,1000)).resting==1,"second rest");need(h(1,enter(8,true,1,1000)).code==Code::Outstanding,"open count");
    g.disable(1,true);need(h(1,enter(9,true,1,1000)).code==Code::Disabled,"entry disable");need(h(1,cancel(5)).cancelled==6,"cancel while disabled");need(h(1,cancel(5)).code==Code::UnknownOrder,"repeat cancel");
    g.disable(1,false);need(h(1,enter(10,true,1,1000)).code==Code::Accepted,"enable");
    B small(4);Gateway limited(small,{l,l},1);need(limited.handle(1,enter(1,true,1,1000)).code==Code::Accepted,"cap setup");need(limited.handle(2,enter(1,false,1,1000)).code==Code::Capacity&&limited.check(),"cap no mutate");
    std::cout<<"directed codec, FIFO, IOC, duplicate, risk, owner isolation, capacity and disable tests passed\n";
}
template<class B> void replacements(){
    Request req;const V golden={'U',0,0,0,1,0,0,0,2,0,0,0,8,0,0,0,0,0,0,3,232,'0','Y','N',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',0,0};
    need(golden==replace(1,2,8,1000)&&decode(golden,req)&&req.ref==1&&req.replacement_ref==2&&req.qty==8&&req.px==1000,"golden U");
    for(std::size_t n=0;n<golden.size();++n)need(!decode(Bytes(golden.data(),n),req),"truncated U");
    auto bad=golden;bad[39]=1;need(!decode(bad,req),"U appendage");bad=golden;bad[22]='N';need(!decode(bad,req),"U display");
    B b(32);Limits l;l.max_qty=20;l.max_open_orders=2;l.max_open_notional=30000;l.max_order_notional=20000;l.min_price=900;l.max_price_ticks=1100;
    Gateway g(b,{l,l,l},3);auto h=[&](N a,const V& v){auto z=g.handle(a,v);need(g.check(),"replace ledger");return z;};
    need(h(1,enter(1,false,10,1000)).resting==10,"first");need(h(2,enter(1,false,10,1000)).resting==10,"second");
    need(h(3,enter(1,true,3,1000,true)).filled==3,"initial fill");
    auto z=h(1,cancel(1,8));need(z.cancelled==2&&z.resting==5&&g.account(1).reserved==5000,"intended total less prior fills");
    need(h(1,cancel(1,9)).code==Code::NoChange,"no quantity increase");
    need(h(3,enter(2,true,1,1000,true)).filled==1&&g.trades()[0].sell_order_id==(U{1}<<32|1),"reduce preserves priority");
    auto before=b.snapshot();need(h(1,replace(1,2,10,1200)).code==Code::Price&&b.snapshot()==before&&g.account(1).reserved==4000,"reject replace retains original");
    need(h(1,replace(1,2,8,1000)).code==Code::Duplicate,"replace reject consumes ref");
    z=h(1,replace(1,3,8,1000));need(z.resting==4&&z.id==(U{1}<<32|3)&&g.account(1).open==1,"replacement chain remaining");
    need(h(1,cancel(1)).code==Code::UnknownOrder,"old ref gone");need(h(3,enter(3,true,1,1000,true)).filled==1&&g.trades()[0].sell_order_id==(U{2}<<32|1),"U loses priority");
    z=h(1,cancel(3,6));need(z.resting==2&&z.cancelled==2,"chain fill preserved across replace");
    z=h(1,replace(3,4,7,990));need(z.resting==3,"price change");
    need(h(3,enter(4,true,2,990,true)).filled==2&&g.trades()[0].sell_order_id==(U{1}<<32|4),"price priority");
    need(h(1,cancel(4,6)).resting==0&&g.account(1).reserved==0,"target at cumulative fills removes all");
    need(h(1,enter(5,true,3,950)).resting==3,"crossing replace setup");
    z=h(1,replace(5,6,5,1000,true));need(z.filled==5&&z.resting==0&&g.account(1).reserved==0,"marketable replace");
    need(h(1,enter(7,true,2,950)).resting==2,"disabled setup");g.disable(1,true);before=b.snapshot();need(h(1,replace(7,8,2,960)).code==Code::Disabled&&b.snapshot()==before,"disabled replace");need(h(1,cancel(7,1)).cancelled==1,"disabled partial cancel");
    B small(4);Limits tight=l;tight.max_open_orders=1;tight.max_open_notional=5000;Gateway cap(small,{tight},1);
    need(cap.handle(1,enter(1,true,5,1000)).resting==5,"capacity setup");need(cap.handle(1,replace(1,2,5,1000)).resting==5&&cap.check(),"replace credits old slot and reservation");
    auto snap=small.snapshot();need(cap.handle(1,replace(2,3,6,1000)).code==Code::Notional&&small.snapshot()==snap&&cap.check(),"notional rejection unchanged");
    need(!small.reduce_quantity(U{1}<<32|2,6)&&small.snapshot()==snap,"native reduce cannot increase");
    std::cout<<"directed U/X fixtures, cumulative fills, priority, reject atomicity and capacity credit passed\n";
}
template<class B> void execution_policies(){
    const Policy fok{ExecutionMode::FillOrKill,false},post{ExecutionMode::PostOnly,false},stp{ExecutionMode::Normal,true},fok_stp{ExecutionMode::FillOrKill,true};
    B b(64);Limits l;l.max_qty=100;l.max_open_orders=16;l.max_open_notional=1000000;l.max_order_notional=100000;
    Gateway g(b,{l,l,l},64);
    auto h=[&](N owner,const V& v,Policy policy=Policy{}){auto z=g.handle(owner,v,policy);need(g.check(),"policy ledger");return z;};
    auto reject=[&](N owner,const V& v,Policy policy,Code expected){auto before=b.snapshot();auto a=g.account(owner).reserved;auto n=g.account(owner).open;auto z=h(owner,v,policy);need(z.code==expected&&b.snapshot()==before&&g.trades().empty()&&g.account(owner).reserved==a&&g.account(owner).open==n,"policy rejection mutated state");};
    need(h(2,enter(1,false,3,990)).resting==3,"maker one");
    need(h(1,enter(1,false,4,1000)).resting==4,"own maker");
    need(h(3,enter(1,false,5,1000)).resting==5,"maker three");
    reject(1,enter(2,true,1,990),post,Code::WouldCross);
    reject(1,enter(3,true,4,990),fok,Code::InsufficientLiquidity);
    reject(1,enter(4,true,4,1000),stp,Code::SelfTrade); // external fill would precede own: reject all
    reject(1,enter(5,true,12,1000),fok_stp,Code::SelfTrade);
    need(h(1,enter(6,true,3,1000),fok_stp).filled==3&&g.trades().size()==1&&g.trades()[0].sell_order_id==(U{2}<<32|1),"own beyond fill not blocked");
    reject(1,enter(7,true,1,1000,true),stp,Code::SelfTrade);
    need(h(2,enter(2,true,9,1000),fok_stp).filled==9&&g.trades().size()==2&&g.trades()[0].sell_order_id==(U{1}<<32|1),"exact FOK FIFO");
    reject(2,enter(3,true,1,1000),fok,Code::InsufficientLiquidity);
    need(h(1,enter(8,true,6,990),post).resting==6&&g.trades().empty(),"post rests");
    need(h(2,enter(4,true,2,990),post).resting==2,"post FIFO setup");
    reject(1,enter(9,false,1,990),post,Code::WouldCross);
    reject(1,enter(10,false,7,990),stp,Code::SelfTrade);
    need(h(3,enter(2,false,7,990),fok_stp).filled==7&&g.trades().size()==2&&g.trades()[0].buy_order_id==(U{1}<<32|8),"sell FOK FIFO");
    need(h(1,enter(11,true,2,970),post).resting==2,"replace setup");
    need(h(3,enter(3,false,3,1000)).resting==3,"replace maker");
    reject(1,replace(11,12,2,1000),post,Code::WouldCross);
    reject(1,replace(11,13,4,1000),fok,Code::InsufficientLiquidity);
    need(h(1,replace(11,14,2,1000),fok).filled==2,"FOK replace");
    need(h(1,enter(15,true,1,970)).resting==1,"own bid");
    need(h(1,enter(16,false,1,1010)).resting==1,"own ask");
    reject(1,replace(15,17,2,1010),stp,Code::SelfTrade); // would fill external then own
    reject(1,enter(18,true,1,970,true),fok,Code::InvalidPolicy);
    reject(1,cancel(15),post,Code::InvalidPolicy);
    need(h(1,cancel(15)).code==Code::Cancelled,"normal cancel after rejected replacement");
    std::cout<<"directed FOK, post-only, self-trade prevention, both sides and replacement atomicity passed\n";
}
template<class B> void exposure_controls(){
    B b(64);Limits limited;limited.max_long_qty=5;limited.max_short_qty=4;limited.max_buy_open_notional=5000;limited.max_sell_open_notional=3500;
    Limits broad;Gateway g(b,{limited,broad,broad},64);
    auto h=[&](N a,const V& v,Policy p=Policy{}){auto r=g.handle(a,v,p);need(g.check(),"exposure ledger");return r;};
    need(h(1,enter(1,true,5,1000)).resting==5,"long reserve");
    auto before=b.snapshot();need(h(1,enter(2,true,1,900)).code==Code::Position&&b.snapshot()==before,"long limit");
    need(h(1,enter(3,false,4,1100)).code==Code::DirectionalNotional,"sell direction cap");
    need(h(1,enter(4,false,3,1100)).resting==3,"opposite open reserve");
    need(h(1,enter(5,true,1,900)).code==Code::Position,"cannot net pending sides");
    need(h(2,enter(1,false,2,900,true)).filled==2,"maker fill");
    need(g.account(1).position==2&&g.account(1).bought_notional==2000&&g.account(1).buy_qty==3,"maker accounting at execution price");
    need(h(1,cancel(1,4)).resting==2&&g.account(1).buy_qty==2,"partial release");
    before=b.snapshot();need(h(1,replace(1,6,6,1000)).code==Code::Position&&b.snapshot()==before,"replace position atomicity");
    need(h(1,replace(1,7,5,1000)).resting==3,"replace credits open quantity");
    need(h(3,enter(1,false,4,1050)).resting==4,"external ask");
    need(h(1,cancel(7)).cancelled==3,"full release");
    need(h(1,enter(8,true,3,1090,true)).filled==3&&g.account(1).position==5&&g.account(1).bought_notional==5150,"taker price improvement");
    need(h(1,enter(9,true,1,1000,true)).code==Code::Position,"position includes IOC");
    need(h(2,enter(2,true,4,1100,true)).filled==4&&g.account(1).position==2&&g.account(1).sold_notional==3300,"sell fill accounting");
    need(h(1,enter(10,false,3,1100)).resting==3,"kill setup sell");
    need(h(1,enter(11,true,2,900)).resting==2,"kill setup buy");
    need(h(2,enter(3,true,1,800)).resting==1,"other owner survives");
    need(g.kill_switch(1)==2&&g.check()&&g.account(1).disabled&&g.account(1).reserved==0&&g.account(1).position==2,"kill switch releases commitments");
    need(g.kill_switch(1)==0&&g.check(),"kill repeat");
    need(h(1,enter(12,true,1,900)).code==Code::Disabled,"kill blocks entry");
    need(g.account(2).open==1,"kill isolation");
    g.disable(1,false);need(h(1,enter(13,true,1,900)).resting==1,"trusted reenable");
    // Gross turnover charges both sides at actual price; reserve sell at global maximum execution price.
    B c(16);Limits t;t.max_execution_notional=max_price+2000;Gateway q(c,{t,broad},16);
    need(q.handle(1,enter(1,false,1,1000)).resting==1&&q.account(1).turnover_reserved==max_price,"conservative sell reserve");
    need(q.handle(1,enter(2,false,1,1100)).code==Code::Turnover,"turnover bound");
    need(q.handle(1,enter(3,true,1,1000)).filled==1&&q.account(1).position==0&&q.account(1).bought_notional==1000&&q.account(1).sold_notional==1000&&q.account(1).turnover_reserved==0&&q.check(),"self trade gross accounting");
    need(q.handle(1,enter(4,false,1,1000)).resting==1,"exact turnover budget");
    need(q.handle(1,enter(5,true,1,900)).code==Code::Turnover,"budget fully reserved");
    need(q.handle(1,cancel(4)).cancelled==1&&q.check(),"turnover release");
    // Worst-case short bound, even with pending opposite liquidity.
    B d(16);Limits short_l;short_l.max_short_qty=2;Gateway short_g(d,{short_l,broad},16);
    need(short_g.handle(1,enter(1,false,2,1000)).resting==2,"short reserve");
    need(short_g.handle(1,enter(2,false,1,1100)).code==Code::Position,"short bound");
    need(short_g.handle(2,enter(1,true,2,1000,true)).filled==2&&short_g.account(1).position==-2&&short_g.check(),"short execution");
    need(short_g.handle(1,enter(3,false,1,1000)).code==Code::Position,"filled short bound");
    std::cout<<"directed position, directional notional, gross turnover, actual execution price and kill switch tests passed\n";
}
void randomized(U seed,N n){
    OrderBook a(4096);FlatBook b(4096);Limits l;l.max_qty=20;l.min_price=900;l.max_price_ticks=1100;l.max_order_notional=20000;l.max_open_notional=100000;l.max_open_orders=32;l.max_long_qty=40;l.max_short_qty=40;l.max_buy_open_notional=40000;l.max_sell_open_notional=40000;
    Gateway g(a,std::vector<Limits>(8,l),4096);Gateway replay(b,std::vector<Limits>(8,l),4096);std::mt19937_64 rng(seed);std::array<N,8> seq{};U accepted=0,rejected=0,trades=0,replace_count=0,partial_count=0,fok_count=0,post_count=0,stp_count=0,policy_rejections=0,exposure_rejections=0;std::array<std::int64_t,8> positions{};std::array<U,8> bought{},sold{};
    for(N i=0;i<n;++i){N owner=static_cast<N>(rng()%8)+1;auto& ref=seq[owner-1];auto kind=rng()%100;V v;
        if(kind<40&&ref){N target=1+static_cast<N>(rng()%ref);std::vector<N> live;for(const auto& o:a.snapshot())if((o.id>>32)==owner)live.push_back(static_cast<N>(o.id));if(!live.empty()&&rng()%4!=0)target=live[rng()%live.size()];
            if(kind<20){const N intended=kind<8?0:1+static_cast<N>(rng()%30);v=cancel(target,intended);if(intended)++partial_count;}
            else{++ref;v=replace(target,ref,1+static_cast<N>(rng()%30),850+rng()%301,rng()%3==0);++replace_count;}
        }else if(kind<50&&ref)v=enter(ref,true,1,1000);else{++ref;const bool buy=rng()%2;const N qty=1+static_cast<N>(rng()%30);const U px=850+rng()%301;const bool ioc=rng()%3==0;v=enter(ref,buy,qty,px,ioc);}
        if(kind>=95)v.resize(rng()%v.size());
        Policy policy{};Request request;
        if(decode(v,request)&&request.type!='X'){
            const auto choice=rng()%4;
            if(!request.ioc&&choice==1){policy.mode=ExecutionMode::FillOrKill;++fok_count;}
            if(!request.ioc&&choice==2){policy.mode=ExecutionMode::PostOnly;++post_count;}
            policy.prevent_self_trade=rng()%2==0;if(policy.prevent_self_trade)++stp_count;
        }
        const auto before=a.snapshot();const auto reserved=g.account(owner).reserved;const auto open=g.account(owner).open;
        auto x=g.handle(owner,v,policy),y=replay.handle(owner,v,policy);
        if(x.code==Code::WouldCross||x.code==Code::InsufficientLiquidity||x.code==Code::SelfTrade){++policy_rejections;need(a.snapshot()==before&&g.trades().empty()&&g.account(owner).reserved==reserved&&g.account(owner).open==open,"random policy rejection mutation");}
        if(x.code==Code::Position||x.code==Code::DirectionalNotional||x.code==Code::Turnover){++exposure_rejections;need(a.snapshot()==before&&g.trades().empty()&&g.account(owner).reserved==reserved&&g.account(owner).open==open,"exposure rejection mutation");}
        for(const auto& t:g.trades()){const auto buyer=(t.buy_order_id>>32)-1,seller=(t.sell_order_id>>32)-1;positions.at(buyer)+=t.quantity;positions.at(seller)-=t.quantity;bought.at(buyer)+=static_cast<U>(t.price)*t.quantity;sold.at(seller)+=static_cast<U>(t.price)*t.quantity;}
        for(N j=1;j<=8;++j){const auto& acct=g.account(j);const auto& other=replay.account(j);need(acct.position==positions[j-1]&&acct.bought_notional==bought[j-1]&&acct.sold_notional==sold[j-1],"independent execution ledger");need(acct.position==other.position&&acct.bought_notional==other.bought_notional&&acct.sold_notional==other.sold_notional&&acct.buy_qty==other.buy_qty&&acct.sell_qty==other.sell_qty&&acct.buy_reserved==other.buy_reserved&&acct.sell_reserved==other.sell_reserved&&acct.turnover_reserved==other.turnover_reserved,"exposure replay");}
        if(x.code==Code::Accepted&&policy.mode==ExecutionMode::FillOrKill)need(x.resting==0&&x.cancelled==0&&x.filled>0&&(request.type!='O'||x.filled==request.qty),"random FOK");
        if(x.code==Code::Accepted&&policy.mode==ExecutionMode::PostOnly)need(g.trades().empty()&&x.filled==0&&x.resting>0,"random post-only");
        if(policy.prevent_self_trade)for(const auto& t:g.trades())need((t.buy_order_id>>32)!=(t.sell_order_id>>32),"random self-trade");
        need(x==y&&g.trades()==replay.trades(),"determinism");trades+=g.trades().size();if(x.code==Code::Accepted||x.code==Code::Cancelled)++accepted;else ++rejected;
        if(true){need(g.check()&&replay.check()&&a.snapshot()==b.snapshot(),"random ledger or replay");for(N j=1;j<=8;++j)need(g.account(j).high==replay.account(j).high&&g.account(j).reserved==replay.account(j).reserved&&g.account(j).open==replay.account(j).open,"account replay");}
    }
    std::cout<<"seed="<<seed<<" commands="<<n<<" accepted_or_cancelled="<<accepted<<" other_outcomes="<<rejected<<" trades="<<trades<<" replace_attempts="<<replace_count<<" partial_cancel_attempts="<<partial_count<<" fok_attempts="<<fok_count<<" post_attempts="<<post_count<<" stp_attempts="<<stp_count<<" policy_rejections="<<policy_rejections<<" exposure_rejections="<<exposure_rejections<<" replay=identical\n";
}
// Direct core comparison: market/limit, cancellation, quantity reduction, broad price range.
void native_core(U seed,N n){
    OrderBook ref(256);FlatBook flat(256);std::vector<Trade> a,b;a.reserve(256);b.reserve(256);std::vector<Order> crossing,expected;crossing.reserve(256);expected.reserve(256);
    std::mt19937_64 rng(seed);U allocations=0,frees=0,market=0,limits=0,cancels=0,reductions=0;
    for(N i=0;i<n;++i){
        auto snap=ref.snapshot();auto k=rng()%100;const bool existing=!snap.empty();
        if(snap.size()>=200)k=0;
        if(existing&&k<35){
            const auto o=snap[rng()%snap.size()];const auto id=(rng()%5==0)?U{0}:o.id;
            if(k<20){const auto x=ref.cancel(id);audit::Scope scope;const auto y=flat.cancel(id);auto c=scope.finish();allocations+=c.calls;frees+=c.frees;need(x==y,"direct cancel");++cancels;}
            else{const auto q=static_cast<N>(rng()%(o.quantity+2));const auto x=ref.reduce_quantity(id,q);audit::Scope scope;const auto y=flat.reduce_quantity(id,q);auto c=scope.finish();allocations+=c.calls;frees+=c.frees;need(x==y,"direct reduce");++reductions;}
        }else{
            const bool m=k>=85;const auto side=rng()%2?Side::Buy:Side::Sell;const auto qty=static_cast<N>(1+rng()%100);
            const std::int64_t px=m?0:static_cast<std::int64_t>(1+rng()%max_price);
            const auto id=existing&&rng()%20==0?snap[rng()%snap.size()].id:U{i}+1;
            const Order o{id,side,m?OrderType::Market:OrderType::Limit,px,qty};a.clear();b.clear();
            expected.clear();crossing.clear();N remaining=qty;
            const auto limit=m?(side==Side::Buy?std::numeric_limits<std::int64_t>::max():0):px;
            for(const auto& maker:snap){if(maker.side==side)continue;if(side==Side::Buy?maker.price>limit:maker.price<limit)break;expected.push_back(maker);remaining-=std::min(remaining,maker.quantity);if(!remaining)break;}
            const auto x=ref.submit(o,a);audit::Scope scope;
            N left=qty;flat.visit_crossing(side,limit,[&](const Order& maker){crossing.push_back(maker);left-=std::min(left,maker.quantity);return left!=0;});
            const auto y=flat.submit(o,b);
            auto c=scope.finish();allocations+=c.calls;frees+=c.frees;
            need(crossing==expected&&left==remaining,"direct crossing traversal");
            need(x.status==y.status&&x.filled==y.filled&&x.resting==y.resting&&x.cancelled==y.cancelled&&a==b,"direct submit/trades");if(m)++market;else ++limits;
        }
        need(ref.snapshot()==flat.snapshot()&&ref.check_invariants()&&flat.check_invariants(),"direct snapshot/invariants");
    }
    need(!allocations&&!frees,"allocation in flat matching/preflight scope");
    std::cout<<"native-core seed="<<seed<<" commands="<<n<<" market="<<market<<" limit="<<limits<<" cancel="<<cancels<<" reduce="<<reductions<<" observed_cpp_allocations="<<allocations<<" observed_cpp_frees="<<frees<<" exact=pass\n";
}
int main(int argc,char** argv){try{directed<OrderBook>();replacements<OrderBook>();execution_policies<OrderBook>();exposure_controls<OrderBook>();directed<FlatBook>();replacements<FlatBook>();execution_policies<FlatBook>();exposure_controls<FlatBook>();N n=100000;if(argc==2)n=static_cast<N>(std::stoul(argv[1]));need(n>0&&n<=1000000,"operations range");for(U seed:{42ULL,123ULL,2027ULL}){randomized(seed,n);native_core(seed,n);}return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
