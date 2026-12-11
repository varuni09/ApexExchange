#include "apex/orderbook/order_book.hpp"
#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace apex;
using I=std::int64_t; using U=std::uint64_t; using N=std::uint32_t;
constexpr std::size_t accounts=8, symbols=8;
constexpr I mark(std::size_t s){return 100000+static_cast<I>(s)*1000;}
constexpr I collar(std::size_t s){return mark(s)+100;}
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Cmd{std::size_t account{},symbol{}; U id{}; bool cancel{},buy{}; I price{}; N qty{};};
struct Limits{I position=80, gross=14000000, open=8000000, turnover=1000000000, orders=64;};
struct Cell{I pos{},buy{},sell{};bool operator==(const Cell&)const=default;};
struct Account{std::array<Cell,symbols> cell{};I open{},reserved_turn{},executed{},orders{};bool operator==(const Account&)const=default;};
using Ledger=std::array<Account,accounts>;
struct Rest{std::size_t a{},s{};bool buy{};I px{},qty{};bool operator==(const Rest&)const=default;};
struct Result{int code{};int status{};N filled{},resting{},cancelled{};bool removed{};std::vector<Trade> trades;bool operator==(const Result&)const=default;};
enum Code{Admit,Invalid,Unknown,Position,Gross,Open,Turnover,Capacity};
I gross(const Account& a){I v=0;for(std::size_t s=0;s<symbols;++s){const auto& c=a.cell[s];v+=std::max(std::abs(c.pos+c.buy),std::abs(c.pos-c.sell))*mark(s);}return v;}
I turn_cost(const Rest& o,I qty){return (o.buy?o.px:collar(o.s))*qty;}
void reserve(Account& a,const Rest& o){auto& c=a.cell[o.s];(o.buy?c.buy:c.sell)+=o.qty;a.open+=o.px*o.qty;a.reserved_turn+=turn_cost(o,o.qty);++a.orders;}
void validate(const Account& a,const Limits& l){for(const auto& c:a.cell){check(c.buy>=0&&c.sell>=0,"negative reservation");check(c.pos+c.buy<=l.position&&c.pos-c.sell>=-l.position,"position bound");}check(gross(a)<=l.gross,"gross bound");check(a.open>=0&&a.open<=l.open&&a.orders>=0&&a.orders<=l.orders,"open bound");check(a.executed>=0&&a.reserved_turn>=0&&a.executed+a.reserved_turn<=l.turnover,"turnover bound");}
class Coordinator{
    Limits limits_; Ledger ledger_{};std::map<U,Rest> active_;
public:
    explicit Coordinator(Limits l):limits_(l){}
    Code admit(const Cmd& c,U ingress_id){
        if(c.account>=accounts||c.symbol>=symbols||!c.id)return Invalid;
        if(c.cancel){auto it=active_.find(c.id);if(it==active_.end()||it->second.a!=c.account||it->second.s!=c.symbol)return Unknown;return Admit;}
        // New order IDs are assigned by ingress, never reused. A caller cannot choose an existing ID.
        if(c.id!=ingress_id||c.qty==0||c.qty>32||c.price<mark(c.symbol)-100||c.price>collar(c.symbol))return Invalid;
        Rest o{c.account,c.symbol,c.buy,c.price,c.qty};auto candidate=ledger_[c.account];reserve(candidate,o);const auto& cell=candidate.cell[c.symbol];
        if(cell.pos+cell.buy>limits_.position||cell.pos-cell.sell< -limits_.position)return Position;
        if(gross(candidate)>limits_.gross)return Gross;
        if(candidate.open>limits_.open)return Open;
        if(candidate.executed+candidate.reserved_turn>limits_.turnover)return Turnover;
        if(candidate.orders>limits_.orders)return Capacity;
        check(active_.emplace(c.id,o).second,"duplicate ingress identity");ledger_[c.account]=candidate;return Admit;
    }
    void release(U id,I q,I execution=0){auto it=active_.find(id);check(it!=active_.end()&&q>0&&q<=it->second.qty,"ledger release mismatch");auto& o=it->second;auto& a=ledger_[o.a];auto& c=a.cell[o.s];
        (o.buy?c.buy:c.sell)-=q;a.open-=o.px*q;a.reserved_turn-=turn_cost(o,q);o.qty-=q;
        if(execution){check(execution>=mark(o.s)-100&&execution<=collar(o.s)&&(o.buy?execution<=o.px:execution>=o.px),"execution outside limits");c.pos+=o.buy?q:-q;a.executed+=execution*q;}
        if(!o.qty){--a.orders;active_.erase(it);}validate(a,limits_);
    }
    void settle(const Cmd& c,const Result& r){if(r.code!=Admit)return;if(c.cancel){if(r.removed){auto it=active_.find(c.id);check(it!=active_.end(),"cancel ledger missing");release(c.id,it->second.qty);}return;}
        I fills=0;for(const auto& t:r.trades){check(t.quantity>0&& (c.buy?t.buy_order_id:t.sell_order_id)==c.id,"aggressor mismatch");auto b=active_.find(t.buy_order_id),s=active_.find(t.sell_order_id);check(b!=active_.end()&&s!=active_.end()&&b->second.buy&&!s->second.buy&&b->second.s==c.symbol&&s->second.s==c.symbol,"trade identity mismatch");release(t.buy_order_id,t.quantity,t.price);release(t.sell_order_id,t.quantity,t.price);fills+=t.quantity;}
        check(fills==r.filled&&I(r.filled)+r.resting+r.cancelled==c.qty,"submit quantity mismatch");if(r.cancelled)release(c.id,r.cancelled);auto it=active_.find(c.id);check((it==active_.end()?0:it->second.qty)==r.resting,"resting quantity mismatch");
    }
    const auto& ledger()const{return ledger_;}const auto& active()const{return active_;}
    void audit(const std::vector<std::unique_ptr<OrderBook>>& books,const std::vector<Cmd>& cmds,const Ledger& executed)const{
        Ledger expected=executed;std::map<U,Rest> open;
        for(std::size_t s=0;s<symbols;++s){check(books[s]->check_invariants(),"native book invariant");for(const auto& o:books[s]->snapshot()){check(o.id>0&&o.id<=cmds.size(),"snapshot unknown identity");const auto& c=cmds[o.id-1];check(!c.cancel&&c.id==o.id&&c.symbol==s&&c.price==o.price&&c.buy==(o.side==Side::Buy)&&o.quantity>0,"snapshot identity mismatch");Rest rest{c.account,s,c.buy,o.price,o.quantity};check(open.emplace(o.id,rest).second,"duplicate snapshot identity");reserve(expected[c.account],rest);}}
        check(open==active_,"snapshot vs active ledger mismatch");check(expected==ledger_,"independent snapshot/trade ledger mismatch");for(const auto& a:ledger_)validate(a,limits_);
        for(std::size_t s=0;s<symbols;++s){I net=0;for(const auto& a:ledger_)net+=a.cell[s].pos;check(net==0,"position conservation");}
    }
};
struct Run{std::vector<Result> results;Ledger ledger{};std::vector<std::vector<Order>> snapshots;U epochs{},ns{};};
// Fixed epoch boundaries are part of the admission contract. Risk is reserved in ingress order;
// no same-epoch fill/cancel credit. Workers run independent books, then settlement is ordered.
Run run(const std::vector<Cmd>& cmds,std::size_t workers,std::size_t batch,Limits limits={}){
    check(workers>=1&&workers<=symbols&&batch>0,"invalid run configuration");Coordinator risk(limits);Ledger independent{};Run r;r.results.resize(cmds.size());std::vector<std::unique_ptr<OrderBook>> books;for(std::size_t s=0;s<symbols;++s)books.push_back(std::make_unique<OrderBook>());
    std::vector<std::vector<std::size_t>> tasks(workers);std::vector<std::exception_ptr> errors(workers);bool stop=false;std::barrier gate(static_cast<std::ptrdiff_t>(workers+1));std::vector<std::jthread> threads;threads.reserve(workers);
    auto apply=[&](std::size_t w){for(auto i:tasks[w]){const auto& c=cmds[i];auto& out=r.results[i];auto& book=*books[c.symbol];if(c.cancel)out.removed=book.cancel(c.id);else{const auto a=book.submit(Order{c.id,c.buy?Side::Buy:Side::Sell,OrderType::Limit,c.price,c.qty},out.trades);out.status=static_cast<int>(a.status);out.filled=a.filled;out.resting=a.resting;out.cancelled=a.cancelled;}}};
    // Serial oracle uses the identical epoch admission contract but no worker threads.
    // On launch failure, reduce the barrier participant count before releasing existing workers.
    if(workers>1){try{for(std::size_t w=0;w<workers;++w)threads.emplace_back([&,w]{for(;;){gate.arrive_and_wait();if(stop)break;try{apply(w);}catch(...){errors[w]=std::current_exception();}gate.arrive_and_wait();}});}catch(...){stop=true;for(std::size_t k=threads.size();k<workers;++k)gate.arrive_and_drop();gate.arrive_and_wait();throw;}}
    auto shutdown=[&]{if(workers>1){stop=true;gate.arrive_and_wait();for(auto& t:threads)t.join();}};
    const auto start=std::chrono::steady_clock::now();
    try{for(std::size_t begin=0;begin<cmds.size();begin+=batch){const auto end=std::min(cmds.size(),begin+batch);for(auto& t:tasks)t.clear();++r.epochs;
        for(auto i=begin;i<end;++i){const auto& c=cmds[i];auto& o=r.results[i];o.code=risk.admit(c,i+1);if(o.code==Admit)tasks[c.symbol%workers].push_back(i);}
        if(workers==1)apply(0);else{gate.arrive_and_wait();gate.arrive_and_wait();for(auto& e:errors)if(e)std::rethrow_exception(e);}
        for(auto i=begin;i<end;++i){const auto& c=cmds[i];const auto& o=r.results[i];risk.settle(c,o);for(const auto& t:o.trades){check(t.buy_order_id>0&&t.buy_order_id<=i+1&&t.sell_order_id>0&&t.sell_order_id<=i+1,"future trade identity");const auto& b=cmds[t.buy_order_id-1];const auto& s=cmds[t.sell_order_id-1];check(b.buy&&!s.buy&&b.symbol==c.symbol&&s.symbol==c.symbol,"independent trade oracle mismatch");auto& ba=independent[b.account];auto& sa=independent[s.account];ba.cell[c.symbol].pos+=t.quantity;sa.cell[c.symbol].pos-=t.quantity;ba.executed+=t.price*t.quantity;sa.executed+=t.price*t.quantity;}}
        risk.audit(books,cmds,independent);
    }}catch(...){shutdown();throw;}
    r.ns=static_cast<U>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count());shutdown();r.ledger=risk.ledger();for(const auto& b:books)r.snapshots.push_back(b->snapshot());return r;
}
void equal(const Run& a,const Run& b){check(a.results==b.results&&a.ledger==b.ledger&&a.snapshots==b.snapshots&&a.epochs==b.epochs,"parallel/serial outcome mismatch");}
Cmd order(std::size_t a,std::size_t s,U id,bool buy,N qty,I delta=0){return {a,s,id,false,buy,mark(s)+delta,qty};}
Cmd cancel(std::size_t a,std::size_t s,U id){return {a,s,id,true,false,0,0};}
void selftest(){
    Limits l;l.gross=5000000;l.open=10000000;std::vector<Cmd> c{order(0,0,1,true,30),order(0,1,2,true,30),cancel(1,0,1),cancel(0,0,1),order(0,1,5,true,30),order(0,1,6,true,30),order(1,1,7,false,20),order(0,1,8,true,30)};
    const auto r=run(c,2,2,l);equal(r,run(c,1,2,l));check(r.results[0].code==Admit&&r.results[1].code==Gross&&r.results[2].code==Unknown&&r.results[3].removed,"cross-shard reservation / ownership");check(r.results[4].code==Admit&&r.results[5].code==Gross&&r.results[6].filled==20&&r.results[7].code==Gross,"credit barrier / execution exposure");check(r.ledger[0].cell[1].pos==20&&r.ledger[1].cell[1].pos==-20,"position accounting");
    std::vector<Cmd> d{order(0,0,1,true,30),cancel(0,0,1),order(0,1,3,true,30),order(0,1,4,true,30)};auto v=run(d,2,3,l);check(v.results[2].code==Gross&&v.results[3].code==Admit,"no same epoch cancel credit");
    Limits p;p.position=20;p.gross=100000000;auto q=run({order(0,0,1,true,21),order(0,0,2,false,21),order(0,0,3,true,1,101)},2,2,p);check(q.results[0].code==Position&&q.results[1].code==Position&&q.results[2].code==Invalid,"position/collar boundaries");
    Limits t;t.turnover=150000;auto u=run({order(0,0,1,false,2),order(0,0,2,false,1),order(1,0,3,true,1)},2,1,t);check(u.results[0].code==Turnover&&u.results[1].code==Admit&&u.results[2].filled==1&&u.ledger[0].executed==100000,"sell worst-case turnover and actual execution");
    Limits o;o.open=150000;auto k=run({order(0,0,1,true,2),order(0,0,2,true,1)},2,2,o);check(k.results[0].code==Open&&k.results[1].code==Admit,"open cap");Limits cap;cap.orders=1;auto j=run({order(0,0,1,true,1),order(0,1,2,true,1)},2,2,cap);check(j.results[1].code==Capacity,"global order capacity");
    std::cout<<"directed: shared limits, ownership, epoch credit, position, turnover, open and capacity passed\n";
}
std::vector<Cmd> generate(std::size_t n,U seed,bool roundtrip){std::mt19937_64 rng(seed);std::vector<Cmd> c;c.reserve(n);if(roundtrip){while(c.size()<n){auto a=rng()%accounts,b=(a+1+rng()%(accounts-1))%accounts,s=rng()%symbols;auto qty=static_cast<N>(1+rng()%4);for(std::size_t j=0;j<4&&c.size()<n;++j){const bool buy=j==0||j==3;const auto owner=(j==0||j==2)?a:b;c.push_back(order(owner,s,c.size()+1,buy,qty));}}return c;}for(std::size_t i=0;i<n;++i){auto a=rng()%accounts,s=rng()%symbols;const auto k=rng()%100;if(i&&k<30){const auto j=i-1-rng()%std::min<std::size_t>(i,120);const auto& old=c[j];c.push_back(cancel(k<25?old.account:a,old.symbol,old.id));}else c.push_back(order(a,s,i+1,rng()%2,static_cast<N>(1+rng()%32),static_cast<I>(rng()%201)-100));}return c;}
int main(int argc,char** argv){try{if(argc==2&&std::string(argv[1])=="selftest"){selftest();return 0;}check(argc==6,"usage: apex_multi_risk OPS SEED WORKERS EPOCH pressure|roundtrip");auto n=std::stoull(argv[1]),seed=std::stoull(argv[2]),w=std::stoull(argv[3]),b=std::stoull(argv[4]);check(n>0&&n<=1000000&&b<=4096,"invalid workload bounds");std::string mode=argv[5];check(mode=="pressure"||mode=="roundtrip","invalid mode");Limits limits;if(mode=="roundtrip")limits.turnover=1000000000000LL;auto cmds=generate(n,seed,mode=="roundtrip");auto r=run(cmds,w,b,limits);equal(r,run(cmds,1,b,limits));std::array<U,8> count{};U trades=0,removed=0;for(const auto& o:r.results){++count.at(o.code);trades+=o.trades.size();removed+=o.removed;}std::cout<<mode<<','<<seed<<','<<w<<','<<b<<','<<n<<','<<r.epochs;for(auto x:count)std::cout<<','<<x;std::cout<<','<<removed<<','<<trades<<','<<r.ns<<",exact\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
