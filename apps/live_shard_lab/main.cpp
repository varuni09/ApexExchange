#include "apex/orderbook/order_book.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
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
struct Timing {U due{},attempt{},start{},finish{};bool admitted{};};
struct LiveResult { Run run; std::vector<Timing> times; std::vector<U> rejected, peaks; U producer_ns{}; };
U now_ns(){return static_cast<U>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());}
void pin_to(int cpu){cpu_set_t set;CPU_ZERO(&set);CPU_SET(cpu,&set);require(pthread_setaffinity_np(pthread_self(),sizeof(set),&set)==0,"CPU affinity failed");}
struct RestoreAffinity {
    cpu_set_t original{};bool restore{};
    explicit RestoreAffinity(bool on):restore(on){if(on)require(pthread_getaffinity_np(pthread_self(),sizeof(original),&original)==0,"get affinity failed");}
    ~RestoreAffinity(){if(restore)(void)pthread_setaffinity_np(pthread_self(),sizeof(original),&original);}
};
LiveResult live(const std::vector<Command>& cmds,std::size_t symbols,std::size_t workers,std::size_t cap,U rate,bool pin,bool hold=false,bool lossless=false){
    require(!hold||!lossless,"incompatible test modes");
    LiveResult r{allocate(cmds,symbols,workers),std::vector<Timing>(cmds.size()),std::vector<U>(workers),std::vector<U>(workers),0};
    std::vector<std::unique_ptr<Ring>> rings;for(std::size_t w=0;w<workers;++w)rings.push_back(std::make_unique<Ring>(cap));
    const auto cpus=allowed_cpus();require(!pin||cpus.size()>=workers+1,"pinning requires one additional logical CPU for ingress");
    RestoreAffinity restore(pin);if(pin)pin_to(cpus[0]);
    std::latch ready(static_cast<std::ptrdiff_t>(workers));std::atomic<int> gate{0};
    std::atomic<bool> done{false},failed{false};std::vector<std::exception_ptr> errors(workers);
    std::vector<std::jthread> threads;threads.reserve(workers);
    try{for(std::size_t w=0;w<workers;++w)threads.emplace_back([&,w]{
        try{if(pin)pin_to(cpus[w+1]);}catch(...){errors[w]=std::current_exception();failed.store(true,std::memory_order_release);}
        ready.count_down();gate.wait(0,std::memory_order_acquire);if(gate.load(std::memory_order_acquire)!=1||failed.load(std::memory_order_acquire))return;
        try{
            if(hold)done.wait(false,std::memory_order_acquire);
            auto& q=*rings[w];std::size_t i=0;U last=0;bool first=true;
            auto apply=[&]{require(first||i>last,"non-FIFO ingress index");first=false;last=i;
                const auto& c=cmds[i];require(c.symbol%workers==w,"routing mismatch");
                auto& tm=r.times[i];tm.start=now_ns();r.run.outcomes[i]=r.run.symbols[c.symbol]->apply(c);tm.finish=now_ns();++r.run.worker_counts[w];};
            for(;;){if(failed.load(std::memory_order_acquire))break;
                if(q.pop(i)){apply();continue;}
                if(done.load(std::memory_order_acquire)){if(!q.pop(i))break;apply();continue;}
                std::this_thread::yield();
            }
        }catch(...){errors[w]=std::current_exception();failed.store(true,std::memory_order_release);}
    });}catch(...){gate.store(2,std::memory_order_release);gate.notify_all();throw;}
    ready.wait();const U t0=now_ns();gate.store(1,std::memory_order_release);gate.notify_all();
    for(std::size_t i=0;i<cmds.size()&&!failed.load(std::memory_order_acquire);++i){
        auto& tm=r.times[i];const auto w=cmds[i].symbol%workers;
        tm.due=t0+(rate?U(i)*1000000000ULL/rate:0);
        while(now_ns()<tm.due&&!failed.load(std::memory_order_acquire)){}
        U depth=0;tm.attempt=now_ns();bool ok=rings[w]->push(i,depth);
        while(lossless&&!ok&&!failed.load(std::memory_order_acquire)){std::this_thread::yield();tm.attempt=now_ns();ok=rings[w]->push(i,depth);}
        tm.admitted=ok;if(ok)r.peaks[w]=std::max(r.peaks[w],depth);else ++r.rejected[w];
    }
    r.producer_ns=now_ns()-t0;done.store(true,std::memory_order_release);done.notify_all();
    for(auto& t:threads)t.join();
    r.run.elapsed_ns=now_ns()-t0;
    for(auto& e:errors)if(e)std::rethrow_exception(e);
    require(!failed.load(),"worker failure");return r;
}
// Verify against a serial replay of exactly the accepted ingress subsequence.
// Rejected commands are never sent to a book; original indexes correlate replies.
U check_live(const std::vector<Command>& cmds,const LiveResult& r,std::size_t symbols,std::size_t cap){
    std::vector<Command> accepted;accepted.reserve(cmds.size());std::vector<Outcome> actual;
    U rejected=0;std::vector<U> expected(r.rejected.size());
    for(std::size_t i=0;i<cmds.size();++i){const auto& t=r.times[i];if(t.admitted){
        require(t.due<=t.attempt&&t.attempt<=t.start&&t.start<=t.finish,"invalid timestamps");accepted.push_back(cmds[i]);actual.push_back(r.run.outcomes[i]);
    }else{require(!t.start&&!t.finish,"rejected command processed");++rejected;++expected[cmds[i].symbol%expected.size()];}}
    require(expected==r.rejected,"rejection mismatch");for(U p:r.peaks)require(p<=cap,"queue overflow");
    require(rejected+accepted.size()==cmds.size(),"accounting mismatch");auto ref=serial(accepted,symbols);
    require(actual==ref.outcomes,"correlated outcome mismatch");U total=0;
    for(std::size_t s=0;s<symbols;++s){auto& a=*r.run.symbols[s];auto& b=*ref.symbols[s];total+=a.commands;
        require(a.commands==b.commands&&a.history==b.history,"symbol history mismatch");require(a.book.check_invariants()&&b.book.check_invariants()&&a.book.snapshot()==b.book.snapshot(),"symbol state mismatch");}
    U workers=0;for(U n:r.run.worker_counts)workers+=n;require(workers==total&&total==accepted.size(),"completion mismatch");return total;
}
void directed_live(){
    Ring q(4);U depth=0;std::size_t i=0;for(std::size_t j=0;j<4;++j)require(q.push(j,depth)&&depth==j+1,"queue fill");require(!q.push(4,depth),"queue overfill");for(std::size_t j=0;j<4;++j)require(q.pop(i)&&i==j,"queue FIFO");require(!q.pop(i),"queue empty");
    const std::vector<Command> cmds{{0,false,{1,Side::Sell,OrderType::Limit,100,5},0},{1,false,{1,Side::Buy,OrderType::Limit,100,7},0},{0,false,{2,Side::Sell,OrderType::Limit,100,6},0},{0,false,{3,Side::Buy,OrderType::Market,0,7},0},{1,true,{},1},{0,true,{},2}};
    auto a=live(cmds,2,2,2,0,false,false,true);require(check_live(cmds,a,2,2)==cmds.size(),"lossless directed test");require(a.run.symbols[0]->history.size()==2&&a.run.symbols[0]->history[0].sell_order_id==1&&a.run.symbols[0]->history[1].sell_order_id==2&&a.run.outcomes[1].filled==0,"FIFO or isolation failed");
    auto b=live(cmds,2,1,4,0,false,true);require(check_live(cmds,b,2,4)==4&&b.rejected[0]==2,"deterministic overload test");
    std::cout<<"directed queue FIFO, isolation, exact correlated replies and deterministic 4 admitted / 2 rejected passed\n";
}
U pct(std::vector<U>& xs,unsigned basis){if(xs.empty())return 0;std::sort(xs.begin(),xs.end());return xs[(xs.size()*basis+9999)/10000-1];}
int main(int argc,char** argv){try{
    if(argc==2&&std::string_view(argv[1])=="selftest"){directed_live();return 0;}
    require(argc==9,"usage: apex_live_shard OPS SEED SYMBOLS WORKERS CAP RATE balanced|hot pin|unpin");
    const auto n=std::stoull(argv[1]),seed=std::stoull(argv[2]),symbols=std::stoull(argv[3]),workers=std::stoull(argv[4]),cap=std::stoull(argv[5]),rate=std::stoull(argv[6]);
    const std::string_view pattern=argv[7],affinity=argv[8];
    require(n>0&&n<=1000000&&symbols>=2&&symbols<=64&&workers>0&&workers<=symbols&&cap>=2&&cap<=65536&&rate>=10000&&rate<=100000000&&(pattern=="balanced"||pattern=="hot")&&(affinity=="pin"||affinity=="unpin"),"invalid args");
    const auto cmds=workload(n,seed,symbols,pattern=="hot");auto r=live(cmds,symbols,workers,cap,rate,affinity=="pin");const U accepted=check_live(cmds,r,symbols,cap);
    std::vector<U> response,queue,service,lag;U trades=0;for(auto& s:r.run.symbols)trades+=s->history.size();
    for(auto& t:r.times){lag.push_back(t.attempt-t.due);if(t.admitted){response.push_back(t.finish-t.due);queue.push_back(t.start-t.attempt);service.push_back(t.finish-t.start);}}
    const U p50=pct(response,5000),p99=pct(response,9900),p999=pct(response,9990),p9999=pct(response,9999),qp99=pct(queue,9900),sp99=pct(service,9900),lp99=pct(lag,9900);
    std::cout<<pattern<<','<<seed<<','<<symbols<<','<<workers<<','<<cap<<','<<rate<<','<<n<<','<<affinity<<','<<accepted<<','<<n-accepted<<','<<r.producer_ns<<','<<r.run.elapsed_ns<<','<<double(accepted)*1e9/double(std::max<U>(1,r.run.elapsed_ns))<<','<<p50<<','<<p99<<','<<p999<<','<<p9999<<','<<qp99<<','<<sp99<<','<<lp99<<','<<*std::max_element(r.peaks.begin(),r.peaks.end())<<','<<*std::max_element(r.run.worker_counts.begin(),r.run.worker_counts.end())<<','<<trades<<",exact\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
