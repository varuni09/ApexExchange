#include "apex/orderbook/order_book.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <deque>
#include <iostream>
#include <latch>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <sched.h>
#include <pthread.h>

using namespace apex;
using U = std::uint64_t;
using Clock = std::chrono::steady_clock;
void require(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
struct Command {std::size_t symbol; bool cancel; Order order; U id;};
struct Outcome {
    int status{}; std::uint32_t filled{}, resting{}, cancelled{};
    std::size_t begin{}, end{};
    bool operator==(const Outcome&) const = default;
};
struct SymbolState {
    OrderBook book;
    std::vector<Trade> scratch, history;
    U commands{};
    void reserve(std::size_t n) { history.reserve(n); scratch.reserve(std::min<std::size_t>(n, 1024)); }
    Outcome apply(const Command& c) {
        ++commands;
        Outcome out; out.begin=history.size();
        if(c.cancel) out.status=book.cancel(c.id)?-1:-2;
        else {
            scratch.clear(); const auto r=book.submit(c.order,scratch);
            out.status=static_cast<int>(r.status); out.filled=r.filled; out.resting=r.resting; out.cancelled=r.cancelled;
            history.insert(history.end(),scratch.begin(),scratch.end());
        }
        out.end=history.size(); return out;
    }
};
struct Run {
    std::vector<std::unique_ptr<SymbolState>> symbols;
    std::vector<Outcome> outcomes;
    std::vector<U> worker_counts;
    U elapsed_ns{};
};
Run allocate(const std::vector<Command>& cmds,std::size_t symbols,std::size_t workers) {
    Run r; r.outcomes.resize(cmds.size()); r.worker_counts.resize(workers);
    std::vector<std::size_t> counts(symbols);
    for(const auto& c:cmds){require(c.symbol<symbols,"invalid instrument");++counts[c.symbol];}
    for(auto n:counts){auto s=std::make_unique<SymbolState>();s->reserve(n);r.symbols.push_back(std::move(s));}
    return r;
}
std::vector<int> allowed_cpus(){
    cpu_set_t set; CPU_ZERO(&set); std::vector<int> cpus;
    if(sched_getaffinity(0,sizeof(set),&set)==0) for(int i=0;i<CPU_SETSIZE;++i) if(CPU_ISSET(i,&set))cpus.push_back(i);
    return cpus;
}
Run serial(const std::vector<Command>& cmds,std::size_t symbols){
    auto r=allocate(cmds,symbols,1);
    for(std::size_t i=0;i<cmds.size();++i)r.outcomes[i]=r.symbols[cmds[i].symbol]->apply(cmds[i]);
    r.worker_counts[0]=cmds.size();return r;
}
void verify(const Run& a,const Run& b,std::size_t n){
    require(a.outcomes==b.outcomes,"per-command outcome mismatch");U total=0,workers=0;
    for(std::size_t i=0;i<a.symbols.size();++i){const auto& x=*a.symbols[i];const auto& y=*b.symbols[i];
        require(x.commands==y.commands,"per-symbol command count mismatch");total+=x.commands;
        require(x.history==y.history,"ordered per-symbol trade history mismatch");
        require(x.book.check_invariants()&&y.book.check_invariants(),"book invariant failed");
        require(x.book.snapshot()==y.book.snapshot(),"price-time ordered final snapshot mismatch");
    }
    for(auto count:a.worker_counts)workers+=count;
    require(total==n&&workers==n,"command conservation failure");
}
std::vector<Command> workload(std::size_t n,U seed,std::size_t symbols,bool hot){
    std::mt19937_64 rng(seed);std::vector<Command> cmds;cmds.reserve(n);std::vector<U> next(symbols,1);
    for(std::size_t i=0;i<n;++i){
        const auto s=hot?(rng()%10<9?0:1+rng()%(symbols-1)):rng()%symbols;
        auto& id=next[s]; const auto kind=rng()%100;
        if(kind<25){cmds.push_back({s,true,{},1+rng()%id});continue;}
        const auto side=rng()%2?Side::Buy:Side::Sell;
        const bool market=kind<45; const auto price=market?0:static_cast<std::int64_t>(100000+rng()%101);
        const auto order_id=(kind==99&&id>1)?id-1:id++;
        cmds.push_back({s,false,{order_id,side,market?OrderType::Market:OrderType::Limit,price,static_cast<std::uint32_t>(1+rng()%32)},0});
    }return cmds;
}
// One producer and one consumer per ring. Release/acquire publishes slots and
// makes slot reuse safe; no access to a book from the ingress thread.
struct alignas(64) Ring {
    std::vector<std::size_t> slots;
    alignas(64) std::atomic<U> head{0};
    alignas(64) std::atomic<U> tail{0};
    explicit Ring(std::size_t cap):slots(cap){}
    bool push(std::size_t i,U& depth) {
        const U h=head.load(std::memory_order_relaxed),t=tail.load(std::memory_order_acquire);
        if(h-t==slots.size())return false;
        slots[h%slots.size()]=i;depth=h-t+1;
        head.store(h+1,std::memory_order_release);return true;
    }
    bool pop(std::size_t& i) {
        const U t=tail.load(std::memory_order_relaxed);
        if(t==head.load(std::memory_order_acquire))return false;
        i=slots[t%slots.size()];tail.store(t+1,std::memory_order_release);return true;
    }
};
// All queues carry indexes into a preallocated experiment ledger. The ledger is
// finite per run, not a production response cache. A dispatcher owns all client
// mailboxes; healthy sinks drain once per round, the stalled sink never reads.
enum class Delivery {None, Delivered, Undeliverable};
struct Record {U due{}, attempted{}, matched{}, dispatched{}, delivered{}; bool admitted{}, closed_reject{}; Delivery delivery{}; Outcome reply{};};
struct Client {
    std::atomic<bool> closed{false}; // dispatcher publishes, ingress observes
    std::deque<std::size_t> mailbox; // dispatcher only
};
struct Result {Run run; std::vector<Record> records; std::vector<U> completion_full; U elapsed{}, disconnected{};};
U now_ns(){return static_cast<U>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());}
void pin_to(int cpu){cpu_set_t set;CPU_ZERO(&set);CPU_SET(cpu,&set);require(pthread_setaffinity_np(pthread_self(),sizeof(set),&set)==0,"CPU affinity failed");}
struct RestoreAffinity {cpu_set_t original{};bool restore{};explicit RestoreAffinity(bool on):restore(on){if(on)require(pthread_getaffinity_np(pthread_self(),sizeof(original),&original)==0,"get affinity failed");}~RestoreAffinity(){if(restore)(void)pthread_setaffinity_np(pthread_self(),sizeof(original),&original);}};
Result dispatch(const std::vector<Command>& cmds,std::size_t symbols,std::size_t workers,std::size_t ingress_cap,std::size_t completion_cap,std::size_t mailbox_cap,U rate,bool stalled,bool pin,bool prequeued=false){
    constexpr std::size_t clients=4;
    require(!prequeued||ingress_cap>=cmds.size(),"prequeued test requires sufficient ingress capacity");
    Result r{allocate(cmds,symbols,workers),std::vector<Record>(cmds.size()),std::vector<U>(workers),0,0};
    std::vector<std::unique_ptr<Ring>> in,out; for(std::size_t w=0;w<workers;++w){in.push_back(std::make_unique<Ring>(ingress_cap));out.push_back(std::make_unique<Ring>(completion_cap));}
    Client c[clients]; const auto cpus=allowed_cpus();require(!pin||cpus.size()>=workers+2,"need CPU for ingress and dispatcher");RestoreAffinity restore(pin);if(pin)pin_to(cpus[0]);
    std::atomic<bool> done{false},failed{false},pressure_seen{false};std::atomic<std::size_t> finished{0};std::atomic<int> gate{0};std::latch ready(static_cast<std::ptrdiff_t>(workers+1));
    std::vector<std::exception_ptr> errors(workers+1);std::vector<std::jthread> threads;threads.reserve(workers+1);
    auto begin=[&](std::size_t role){try{if(pin)pin_to(cpus[role+1]);}catch(...){errors[role]=std::current_exception();failed.store(true,std::memory_order_release);}ready.count_down();gate.wait(0,std::memory_order_acquire);return gate.load(std::memory_order_acquire)==1&&!failed.load(std::memory_order_acquire);};
    try{
        for(std::size_t w=0;w<workers;++w)threads.emplace_back([&,w]{
            if(!begin(w))return;
            try{
                std::size_t i=0,last=0;bool first=true;
                for(;;){
                    if(failed.load(std::memory_order_acquire))break;
                    if(!in[w]->pop(i)){if(!done.load(std::memory_order_acquire)){std::this_thread::yield();continue;}if(!in[w]->pop(i))break;}
                    require((first||i>last)&&cmds[i].symbol%workers==w,"ingress FIFO/routing mismatch");first=false;last=i;
                    r.run.outcomes[i]=r.run.symbols[cmds[i].symbol]->apply(cmds[i]);r.records[i].matched=now_ns();++r.run.worker_counts[w];
                    U depth=0; if(!out[w]->push(i,depth)){++r.completion_full[w];pressure_seen.store(true,std::memory_order_release);while(!failed.load(std::memory_order_acquire)&&!out[w]->push(i,depth))std::this_thread::yield();}
                }
            }catch(...){errors[w]=std::current_exception();failed.store(true,std::memory_order_release);}
            finished.fetch_add(1,std::memory_order_acq_rel);
        });
        threads.emplace_back([&]{
            if(!begin(workers))return;
            try{
                if(prequeued)while((!done.load(std::memory_order_acquire)||!pressure_seen.load(std::memory_order_acquire))&&!failed.load(std::memory_order_acquire))std::this_thread::yield();
                auto discard=[&](std::size_t i){require(r.records[i].delivery==Delivery::None,"duplicate disposal");r.records[i].delivery=Delivery::Undeliverable;};
                auto route=[&](std::size_t i){auto& rec=r.records[i];require(!rec.dispatched,"duplicate dispatch");rec.dispatched=now_ns();rec.reply=r.run.outcomes[i];auto& client=c[i%clients];
                    if(client.closed.load(std::memory_order_relaxed)){discard(i);return;}
                    if(client.mailbox.size()==mailbox_cap){client.closed.store(true,std::memory_order_release);++r.disconnected;for(auto j:client.mailbox)discard(j);client.mailbox.clear();discard(i);return;}
                    client.mailbox.push_back(i);
                };
                auto drain=[&]{for(std::size_t j=0;j<clients;++j){if(stalled&&j==0)continue;auto& box=c[j].mailbox;while(!box.empty()){auto i=box.front();box.pop_front();auto& rec=r.records[i];require(rec.delivery==Delivery::None,"duplicate delivery");rec.delivery=Delivery::Delivered;rec.delivered=now_ns();}}};
                auto poll=[&]{bool work=false;for(std::size_t w=0;w<workers;++w){std::size_t i;if(out[w]->pop(i)){route(i);work=true;}drain();}return work;};
                while(!failed.load(std::memory_order_acquire)){
                    if(poll())continue;
                    if(finished.load(std::memory_order_acquire)==workers){if(!poll())break;continue;}
                    std::this_thread::yield();
                }
                drain();for(auto& client:c){for(auto i:client.mailbox)discard(i);client.mailbox.clear();}
            }catch(...){errors[workers]=std::current_exception();failed.store(true,std::memory_order_release);}
        });
    }catch(...){gate.store(2,std::memory_order_release);gate.notify_all();throw;}
    ready.wait();const U start=now_ns();gate.store(1,std::memory_order_release);gate.notify_all();
    for(std::size_t i=0;i<cmds.size()&&!failed.load(std::memory_order_acquire);++i){auto& rec=r.records[i];rec.due=start+(rate?U(i)*1000000000ULL/rate:0);while(now_ns()<rec.due&&!failed.load(std::memory_order_acquire)){}rec.attempted=now_ns();
        if(c[i%clients].closed.load(std::memory_order_acquire)){rec.closed_reject=true;continue;}U depth=0;rec.admitted=in[cmds[i].symbol%workers]->push(i,depth);
    }
    done.store(true,std::memory_order_release);for(auto& t:threads)t.join();r.elapsed=now_ns()-start;
    for(auto& e:errors){if(e)std::rethrow_exception(e);}
    require(!failed.load(),"pipeline failure");return r;
}
struct Counts {U admitted{},queue_reject{},closed_reject{},delivered{},undeliverable{};};
Counts check(const std::vector<Command>& cmds,const Result& r,std::size_t symbols,bool stalled){
    Counts n;std::vector<Command> accepted;std::vector<Outcome> outcomes;
    for(std::size_t i=0;i<cmds.size();++i){const auto& t=r.records[i];require(t.attempted>=t.due,"invalid attempt time");
        if(!t.admitted){require(!t.matched&&!t.dispatched&&!t.delivered&&t.delivery==Delivery::None,"rejected command executed");if(t.closed_reject)++n.closed_reject;else ++n.queue_reject;continue;}
        ++n.admitted;require(!t.closed_reject&&t.attempted<=t.matched&&t.matched<=t.dispatched,"invalid completion timeline");require(t.reply==r.run.outcomes[i],"response correlation mismatch");accepted.push_back(cmds[i]);outcomes.push_back(t.reply);
        if(t.delivery==Delivery::Delivered){require(t.delivered>=t.dispatched&&(!stalled||i%4!=0),"incorrect delivery");++n.delivered;}
        else{require(t.delivery==Delivery::Undeliverable&&stalled&&i%4==0&&!t.delivered,"healthy reply lost");++n.undeliverable;}
    }
    require(n.admitted+n.queue_reject+n.closed_reject==cmds.size()&&n.delivered+n.undeliverable==n.admitted,"accounting mismatch");
    auto ref=serial(accepted,symbols);require(outcomes==ref.outcomes,"serial outcome mismatch");U total=0,workers=0;
    for(std::size_t s=0;s<symbols;++s){auto& a=*r.run.symbols[s];auto& b=*ref.symbols[s];total+=a.commands;require(a.commands==b.commands&&a.history==b.history&&a.book.check_invariants()&&b.book.check_invariants()&&a.book.snapshot()==b.book.snapshot(),"serial state mismatch");}
    for(auto w:r.run.worker_counts){workers+=w;}
    require(total==n.admitted&&workers==n.admitted,"worker accounting mismatch");require(r.disconnected<=1&&(!r.disconnected||stalled),"wrong disconnect");return n;
}
void directed(){
    auto cmds=workload(64,42,4,false);
    auto a=dispatch(cmds,4,2,64,2,2,0,true,false,true);auto x=check(cmds,a,4,true);require(x.admitted==64&&x.delivered==48&&x.undeliverable==16&&a.disconnected==1,"stalled client isolation");
    auto b=dispatch(cmds,4,2,64,2,2,0,false,false,true);auto y=check(cmds,b,4,false);require(y.admitted==64&&y.delivered==64&&!b.disconnected,"healthy client delivery");
    require(a.completion_full[0]+a.completion_full[1]>0&&b.completion_full[0]+b.completion_full[1]>0,"completion backpressure not exercised");
    std::cout<<"directed: 64 admitted, stalled client 16 undeliverable, 48 healthy delivered; healthy control 64 delivered; exact replay and bounded completion backpressure passed\n";
}
U pct(std::vector<U>& v){if(v.empty())return 0;std::sort(v.begin(),v.end());return v[(v.size()*99+99)/100-1];}
int main(int argc,char** argv){try{
    if(argc==2&&std::string_view(argv[1])=="selftest"){directed();return 0;}
    require(argc==10,"usage: OPS SEED WORKERS IN_CAP OUT_CAP MAILBOX RATE healthy|stalled pin|unpin");
    const auto n=std::stoull(argv[1]),seed=std::stoull(argv[2]),w=std::stoull(argv[3]),ic=std::stoull(argv[4]),oc=std::stoull(argv[5]),mc=std::stoull(argv[6]),rate=std::stoull(argv[7]);const std::string_view mode=argv[8],aff=argv[9];
    require(n>0&&n<=1000000&&w>=1&&w<=16&&ic>=2&&ic<=65536&&oc>=2&&oc<=65536&&mc>=2&&mc<=65536&&rate>=10000&&rate<=100000000&&(mode=="healthy"||mode=="stalled")&&(aff=="pin"||aff=="unpin"),"invalid args");
    const auto cmds=workload(n,seed,16,false);auto r=dispatch(cmds,16,w,ic,oc,mc,rate,mode=="stalled",aff=="pin");auto x=check(cmds,r,16,mode=="stalled");std::vector<U> latency,dispatch_delay;U full=0;for(auto& t:r.records){if(t.delivery==Delivery::Delivered)latency.push_back(t.delivered-t.due);if(t.admitted)dispatch_delay.push_back(t.dispatched-t.matched);}for(auto k:r.completion_full)full+=k;
    std::cout<<mode<<','<<seed<<','<<w<<','<<ic<<','<<oc<<','<<mc<<','<<rate<<','<<n<<','<<aff<<','<<x.admitted<<','<<x.queue_reject<<','<<x.closed_reject<<','<<x.delivered<<','<<x.undeliverable<<','<<r.disconnected<<','<<full<<','<<r.elapsed<<','<<double(x.admitted)*1e9/double(std::max<U>(1,r.elapsed))<<','<<pct(latency)<<','<<pct(dispatch_delay)<<",exact\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
