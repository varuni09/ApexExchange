#include "dense_book.hpp"
#include "differential/random_operations.hpp"
#include <chrono>
#include <iostream>
#include <random>
#include <string>
#include <string_view>
#include <sys/resource.h>
using namespace apex;
using apex::testing::Operation;
using U=std::uint64_t;
using Clock=std::chrono::steady_clock;
constexpr std::int64_t low=998000;
void require(bool ok,const char* msg){if(!ok) throw std::runtime_error(msg);}
std::vector<Operation> workload(U n,U seed,std::string_view pattern,std::size_t width){
    testing::RandomOperations gen(seed); std::mt19937_64 rng(seed); std::vector<Operation> ops; ops.reserve(n);
    for(U i=0;i<n;++i){
        if(pattern=="deep") {
            // 256 resting sells, cancel middle/oldest, then sweep. Repeat with new IDs.
            const U j=i%260, base=i-j+1;
            if(j<256) ops.push_back({Operation::Kind::Submit,{i+1,Side::Sell,OrderType::Limit,low+static_cast<std::int64_t>(j%4)*(static_cast<std::int64_t>(width)-1)/3,2},0});
            else if(j<259) ops.push_back({Operation::Kind::Cancel,{},base+(j==256?0:j==257?128:255)});
            else ops.push_back({Operation::Kind::Submit,{i+1,Side::Buy,OrderType::Market,0,1000},0});
        } else {
            auto op=gen.next();
            if(op.kind==Operation::Kind::Submit&&op.order.type==OrderType::Limit&&op.order.price>0&&pattern=="wide")
                op.order.price=low+static_cast<std::int64_t>(rng()%width);
            ops.push_back(op);
        }
    }
    return ops;
}
bool same(const SubmitSummary& a,const SubmitSummary& b){return a.status==b.status&&a.filled==b.filled&&a.resting==b.resting&&a.cancelled==b.cancelled;}
template<class B> void verify(B& candidate,const std::vector<Operation>& ops) {
    OrderBook reference; std::vector<Trade> a,b; a.reserve(ops.size()); b.reserve(ops.size());
    for(std::size_t i=0;i<ops.size();++i){
        const auto& op=ops[i];
        if(op.kind==Operation::Kind::Cancel) require(candidate.cancel(op.cancel_id)==reference.cancel(op.cancel_id),"cancel mismatch");
        else { a.clear(); b.clear(); const auto x=candidate.submit(op.order,a); const auto y=reference.submit(op.order,b); require(same(x,y)&&a==b,"submit or trade mismatch"); }
        if(i<32||i%2048==0||i+1==ops.size()) require(candidate.check_invariants()&&reference.check_invariants()&&candidate.snapshot()==reference.snapshot(),"snapshot/invariant mismatch");
    }
}
void directed(){
    // Bitmap word boundaries and both sides, FIFO, partial fills, active ID reuse.
    std::vector<Operation> ops;
    auto add=[&](Order o){ops.push_back({Operation::Kind::Submit,o,0});};
    auto cancel=[&](U i){ops.push_back({Operation::Kind::Cancel,{},i});};
    for(U i=0;i<6;++i) add({i+1,Side::Sell,OrderType::Limit,low+std::array<std::int64_t,6>{0,63,64,4095,4096,8191}[i],3});
    add({7,Side::Sell,OrderType::Limit,low+64,5}); cancel(2);
    add({8,Side::Buy,OrderType::Market,0,5}); add({9,Side::Buy,OrderType::Market,0,100});
    for(U i=0;i<6;++i) add({i+1,Side::Buy,OrderType::Limit,low+std::array<std::int64_t,6>{0,63,64,4095,4096,8191}[i],3});
    add({7,Side::Buy,OrderType::Limit,low+4096,5}); add({7,Side::Sell,OrderType::Market,0,1}); cancel(3);
    add({10,Side::Sell,OrderType::Market,0,7}); add({11,Side::Sell,OrderType::Market,0,100});
    add({0,Side::Buy,OrderType::Limit,low,1}); add({12,Side::Buy,OrderType::Market,10,1}); cancel(999);
    experiment::DenseBook<true> b(low,8192,32); experiment::DenseBook<false> s(low,8192,32); verify(b,ops); verify(s,ops);
    experiment::DenseBook<true> bounded(low,64,1); std::vector<Trade> t;
    bounded.submit({1,Side::Buy,OrderType::Limit,low,1},t); auto snap=bounded.snapshot();
    bool failed=false; try{bounded.submit({2,Side::Buy,OrderType::Limit,low,1},t);}catch(const std::length_error&){failed=true;}
    require(failed&&snap==bounded.snapshot(),"capacity failure mutated state");
    failed=false; try{bounded.submit({3,Side::Sell,OrderType::Limit,low+64,1},t);}catch(const std::out_of_range&){failed=true;}
    require(failed&&snap==bounded.snapshot(),"price failure mutated state");
    require(bounded.cancel(1)&&bounded.check_invariants(),"pool recycle failed");
    bounded.submit({2,Side::Sell,OrderType::Limit,low+63,1},t); require(bounded.check_invariants(),"pool reuse failed");
}
template<class B> void measure(B& book,const std::vector<Operation>& ops,U seed,std::string_view pattern,std::size_t width,std::string_view mode,std::size_t storage){
    std::vector<Trade> trades; trades.reserve(ops.size()); std::vector<U> ns(ops.size()); U count=0,filled=0,accepted=0,cancels=0;
    const auto start=Clock::now();
    for(std::size_t i=0;i<ops.size();++i){
        const auto& op=ops[i]; trades.clear(); const auto a=Clock::now();
        if(op.kind==Operation::Kind::Cancel) cancels+=book.cancel(op.cancel_id);
        else {const auto r=book.submit(op.order,trades); filled+=r.filled; accepted+=r.status==SubmitStatus::Accepted;}
        const auto b=Clock::now(); ns[i]=std::chrono::duration_cast<std::chrono::nanoseconds>(b-a).count(); count+=trades.size();
    }
    const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    rusage usage{}; require(getrusage(RUSAGE_SELF,&usage)==0,"getrusage failed");
    require(book.check_invariants(),"timed run invariant mismatch"); const auto resting=book.snapshot().size();
    std::sort(ns.begin(),ns.end());
    std::cout<<mode<<','<<pattern<<','<<seed<<','<<width<<','<<ops.size()<<','<<elapsed<<','<<double(ops.size())*1e9/double(elapsed)<<','<<count<<','<<filled<<','<<accepted<<','<<cancels<<','<<resting<<','<<storage<<','<<usage.ru_maxrss;
    for(U p:{5000ULL,9500ULL,9900ULL,9990ULL,9999ULL}) std::cout<<','<<ns[(p*ns.size()+9999)/10000-1];
    std::cout<<','<<ns.back()<<'\n';
}
int main(int argc,char** argv){
    try{
        if(argc==2&&std::string_view(argv[1])=="selftest"){directed();std::cout<<"directed tests passed\n";return 0;}
        require(argc==6,"usage: apex_cache_book verify|map|final|scan|bitmap OPS SEED narrow|wide|deep WIDTH");
        const std::string_view mode=argv[1],pattern=argv[4]; const U n=std::stoull(argv[2]),seed=std::stoull(argv[3]),width=std::stoull(argv[5]);
        require(n>0&&n<=1000000&&width>=4001&&width<=262144&&(pattern=="narrow"||pattern=="wide"||pattern=="deep"),"bad workload arguments");
        const auto ops=workload(n,seed,pattern,width); const auto cap=n+1;
        if(mode=="verify") { experiment::DenseBook<false> a(low,width,cap); verify(a,ops); experiment::DenseBook<true> b(low,width,cap); verify(b,ops); std::cout<<"verified "<<n<<" commands for both dense backends\n"; }
        else if(mode=="map"){OrderBook b(cap);measure(b,ops,seed,pattern,width,mode,0);}
        else if(mode=="final"){FreeListTouchedOrderBook b(cap);measure(b,ops,seed,pattern,width,mode,0);}
        else if(mode=="scan"){experiment::DenseBook<false> b(low,width,cap);measure(b,ops,seed,pattern,width,mode,b.storage_bytes());}
        else if(mode=="bitmap"){experiment::DenseBook<true> b(low,width,cap);measure(b,ops,seed,pattern,width,mode,b.storage_bytes());}
        else throw std::invalid_argument("unknown mode");
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
