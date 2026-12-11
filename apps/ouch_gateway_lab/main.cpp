#include "gateway.hpp"
#include <iostream>
#include <random>
#include <string_view>
using namespace apex;
using namespace apex::ouch_lab;
using V=std::vector<std::uint8_t>;
void need(bool v,const char* msg){if(!v)throw std::runtime_error(msg);}
void put(V& v,std::size_t off,U x,std::size_t len){for(std::size_t i=0;i<len;++i){v[off+len-1-i]=static_cast<std::uint8_t>(x&255);x>>=8;}}
V enter(N ref,bool buy,N q,U px,bool ioc=false){V v(47,' ');v[0]='O';put(v,1,ref,4);v[5]=buy?'B':'S';put(v,6,q,4);v[10]='A';v[11]='P';v[12]='E';v[13]='X';put(v,18,px,8);v[26]=ioc?'3':'0';v[27]='Y';v[28]='P';v[29]='N';v[30]='N';put(v,45,0,2);return v;}
V cancel(N ref){V v(11,0);v[0]='X';put(v,1,ref,4);return v;}
void directed(){
    // Independent literal byte fixture: ref 1, buy 5, price 1000000 ticks, Day.
    const V golden={'O',0,0,0,1,'B',0,0,0,5,'A','P','E','X',' ',' ',' ',' ',0,0,0,0,0,15,66,64,'0','Y','P','N','N',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',' ',0,0};
    Request r;need(golden==enter(1,true,5,1000000)&&decode(golden,r)&&r.ref==1&&r.qty==5&&r.px==1000000,"golden O");
    const V x={'X',0,0,0,1,0,0,0,0};need(decode(x,r)&&r.ref==1,"golden X");
    for(std::size_t n=0;n<golden.size();++n)need(!decode(Bytes(golden.data(),n),r),"truncated entry");
    auto bad=golden;bad[45]=1;need(!decode(bad,r),"unsupported appendage");bad=golden;bad.push_back(0);need(!decode(bad,r),"trailing byte");bad=golden;bad[5]='T';need(!decode(bad,r),"unsupported side");bad=golden;put(bad,18,~U{0},8);need(!decode(bad,r),"price overflow");bad=x;bad[8]=1;need(!decode(bad,r),"partial cancel unsupported");
    OrderBook b(64);Limits l;l.max_qty=10;l.min_price=900;l.max_price_ticks=1100;l.max_order_notional=10000;l.max_open_notional=12000;l.max_open_orders=2;Gateway g(b,{l,l,l},64);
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
    OrderBook small(4);Gateway limited(small,{l,l},1);need(limited.handle(1,enter(1,true,1,1000)).code==Code::Accepted,"cap setup");need(limited.handle(2,enter(1,false,1,1000)).code==Code::Capacity&&limited.check(),"cap no mutate");
    std::cout<<"directed codec, FIFO, IOC, duplicate, risk, owner isolation, capacity and disable tests passed\n";
}
void randomized(U seed,N n){
    OrderBook a(4096),b(4096);Limits l;l.max_qty=20;l.min_price=900;l.max_price_ticks=1100;l.max_order_notional=20000;l.max_open_notional=100000;l.max_open_orders=32;
    Gateway g(a,std::vector<Limits>(8,l),4096), replay(b,std::vector<Limits>(8,l),4096);std::mt19937_64 rng(seed);std::array<N,8> seq{};U accepted=0,rejected=0,trades=0;
    for(N i=0;i<n;++i){N owner=static_cast<N>(rng()%8)+1;auto& ref=seq[owner-1];auto kind=rng()%100;V v;
        if(kind<20&&ref){N target=1+static_cast<N>(rng()%ref);std::vector<N> live;for(const auto& o:a.snapshot())if((o.id>>32)==owner)live.push_back(static_cast<N>(o.id));if(!live.empty()&&rng()%4!=0)target=live[rng()%live.size()];v=cancel(target);}else if(kind<30&&ref)v=enter(ref,true,1,1000);else{++ref;const bool buy=rng()%2;const N qty=1+static_cast<N>(rng()%30);const U px=850+rng()%301;const bool ioc=rng()%3==0;v=enter(ref,buy,qty,px,ioc);}
        if(kind>=95)v.resize(rng()%v.size());
        auto x=g.handle(owner,v),y=replay.handle(owner,v);need(x==y&&g.trades()==replay.trades(),"determinism");trades+=g.trades().size();if(x.code==Code::Accepted||x.code==Code::Cancelled)++accepted;else ++rejected;
        if(i%128==0||i+1==n){need(g.check()&&replay.check()&&a.snapshot()==b.snapshot(),"random ledger or replay");for(N j=1;j<=8;++j)need(g.account(j).high==replay.account(j).high&&g.account(j).reserved==replay.account(j).reserved&&g.account(j).open==replay.account(j).open,"account replay");}
    }
    std::cout<<"seed="<<seed<<" commands="<<n<<" accepted_or_cancelled="<<accepted<<" other_outcomes="<<rejected<<" trades="<<trades<<" replay=identical\n";
}
int main(int argc,char** argv){try{directed();N n=100000;if(argc==2)n=static_cast<N>(std::stoul(argv[1]));need(n>0&&n<=1000000,"operations range");for(U seed:{42ULL,123ULL,2027ULL})randomized(seed,n);return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
