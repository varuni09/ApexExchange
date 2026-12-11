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
Run parallel(const std::vector<Command>& cmds,std::size_t symbols,std::size_t workers,bool pin) {
    auto r=allocate(cmds,symbols,workers);
    // Offline partitioning: each ingress index appears exactly once, in original order.
    // No mutable book is ever shared across workers.
    std::vector<std::vector<std::size_t>> jobs(workers);
    for(std::size_t i=0;i<cmds.size();++i) jobs[cmds[i].symbol%workers].push_back(i);
    const auto cpus=allowed_cpus(); require(!pin||cpus.size()>=workers,"not enough allowed CPUs for pinning");
    std::latch ready(static_cast<std::ptrdiff_t>(workers));
    std::atomic<int> gate{0}; std::vector<std::exception_ptr> errors(workers);
    std::vector<std::jthread> threads; threads.reserve(workers);
    try {
        for(std::size_t w=0;w<workers;++w) threads.emplace_back([&,w]{
            if(pin){cpu_set_t set;CPU_ZERO(&set);CPU_SET(cpus[w],&set);if(pthread_setaffinity_np(pthread_self(),sizeof(set),&set)!=0) errors[w]=std::make_exception_ptr(std::runtime_error("worker affinity failed"));}
            ready.count_down(); gate.wait(0,std::memory_order_acquire);
            if(gate.load(std::memory_order_acquire)!=1||errors[w])return;
            try {
                for(auto i:jobs[w]){const auto& c=cmds[i];r.outcomes[i]=r.symbols[c.symbol]->apply(c);}
                r.worker_counts[w]=jobs[w].size();
            }catch(...){errors[w]=std::current_exception();}
        });
    }catch(...){gate.store(2,std::memory_order_release);gate.notify_all();throw;}
    ready.wait();const auto t0=Clock::now();gate.store(1,std::memory_order_release);gate.notify_all();
    for(auto& t:threads)t.join();
    r.elapsed_ns=static_cast<U>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-t0).count());
    for(auto& e:errors)if(e)std::rethrow_exception(e);
    return r;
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
void directed(){
    const auto limit=OrderType::Limit,market=OrderType::Market;
    const auto buy=Side::Buy,sell=Side::Sell;
    const std::vector<Command> c{{0,false,{1,sell,limit,100,5},0},{1,false,{1,buy,limit,100,7},0},
      {0,false,{2,sell,limit,100,6},0},{0,false,{3,buy,market,0,7},0},
      {1,true,{},2},{0,true,{},2},{1,false,{2,sell,market,0,3},0},{1,true,{},1},
      {2,false,{1,buy,limit,99,4},0},{2,false,{1,buy,limit,99,4},0}};
    auto ref=serial(c,4);
    require(ref.outcomes[1].filled==0&&ref.outcomes[1].resting==7,"cross-instrument match");
    require(ref.symbols[0]->history.size()==2&&ref.symbols[0]->history[0].sell_order_id==1&&ref.symbols[0]->history[1].sell_order_id==2,"FIFO sweep");
    require(ref.outcomes[4].status==-2&&ref.outcomes[5].status==-1,"cancel isolation");
    require(ref.outcomes[6].filled==3&&ref.outcomes[7].status==-1,"partial fill/cancel");
    require(ref.outcomes[9].status!=static_cast<int>(SubmitStatus::Accepted),"duplicate ID accepted");
    for(std::size_t w:{1,2,4})verify(parallel(c,4,w,false),ref,c.size());
    std::cout<<"directed symbol isolation, FIFO, duplicate, cancel and exact replay passed\n";
}
int main(int argc,char** argv){try{
    if(argc==2&&std::string_view(argv[1])=="selftest"){directed();return 0;}
    require(argc==7,"usage: apex_sharded_book OPS SEED SYMBOLS WORKERS balanced|hot pin|unpin");
    const auto n=std::stoull(argv[1]),seed=std::stoull(argv[2]),symbols=std::stoull(argv[3]),workers=std::stoull(argv[4]);
    const std::string_view pattern=argv[5],affinity=argv[6];
    require(n>0&&n<=1000000&&symbols>=2&&symbols<=64&&workers>0&&workers<=symbols&&(pattern=="balanced"||pattern=="hot")&&(affinity=="pin"||affinity=="unpin"),"invalid args");
    const auto cmds=workload(n,seed,symbols,pattern=="hot");auto ref=serial(cmds,symbols);
    auto result=parallel(cmds,symbols,workers,affinity=="pin");verify(result,ref,n);
    U trades=0,filled=0,resting=0;for(const auto& s:result.symbols){trades+=s->history.size();resting+=s->book.snapshot().size();}for(const auto& r:result.outcomes)filled+=r.filled;
    const auto max_work=*std::max_element(result.worker_counts.begin(),result.worker_counts.end());
    std::cout<<pattern<<','<<seed<<','<<symbols<<','<<workers<<','<<n<<','<<affinity<<','<<result.elapsed_ns<<','<<double(n)*1e9/double(std::max<U>(1,result.elapsed_ns))<<','<<trades<<','<<filled<<','<<resting<<','<<max_work<<",exact\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}}
