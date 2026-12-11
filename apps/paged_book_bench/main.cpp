#include "paged_book.hpp"
#include "../allocation_audit/probe.hpp"
#include <chrono>
#include <iostream>
#include <random>
#include <string>
#include <string_view>
#include <sys/resource.h>
using namespace apex;
using namespace apex::experiment;
using U=std::uint64_t;
using Clock=std::chrono::steady_clock;
constexpr std::int64_t low=1'000'000;
void require(bool ok,const char* msg){if(!ok) throw std::runtime_error(msg);}
struct Command { Order order{}; U cancel{}; };
std::size_t budget(std::size_t w,std::string_view pattern){return pattern=="sparse"?16:(w+63)/64;}
std::vector<Command> workload(U n,U seed,std::size_t w,std::string_view pattern){
    std::mt19937_64 rng(seed); std::vector<Command> v; v.reserve(n);
    const U pages=(w+63)/64;
    for(U i=1;i<=n;++i){
        const auto r=rng()%100;
        if(r<25&&i>1){v.push_back({{},1+rng()%(i-1)});continue;}
        const Side side=rng()%2?Side::Buy:Side::Sell;
        const auto qty=static_cast<std::uint32_t>(1+rng()%32);
        if(r<35){v.push_back({{i,side,OrderType::Market,0,qty},0});continue;}
        U t=rng()%w;
        if(pattern=="sparse"){const U cluster=rng()%16; t=std::min<U>(w-1,((cluster*(pages-1))/15)*64+rng()%64);}
        v.push_back({{i,side,OrderType::Limit,low+static_cast<std::int64_t>(t),qty},0});
    }
    return v;
}
bool same(const SubmitSummary& a,const SubmitSummary& b){return a.status==b.status&&a.filled==b.filled&&a.resting==b.resting&&a.cancelled==b.cancelled;}
void verify(const std::vector<Command>& v,std::size_t w,std::size_t p){
    OrderBook ref(v.size()+1); DenseBook<true> dense(low,w,v.size()+1); PagedBook paged(low,w,v.size()+1,p);
    std::vector<Trade> a,b,c; a.reserve(v.size());b.reserve(v.size());c.reserve(v.size());
    for(std::size_t i=0;i<v.size();++i){const auto& x=v[i];
        if(x.cancel){const bool r=ref.cancel(x.cancel);require(dense.cancel(x.cancel)==r&&paged.cancel(x.cancel)==r,"cancel mismatch");}
        else{a.clear();b.clear();c.clear();const auto r=ref.submit(x.order,a),d=dense.submit(x.order,b),q=paged.submit(x.order,c);require(same(r,d)&&same(r,q)&&a==b&&a==c,"execution mismatch");}
        if(i<16||i%4096==0||i+1==v.size()) require(paged.check_invariants()&&dense.check_invariants()&&ref.check_invariants()&&paged.snapshot()==ref.snapshot()&&dense.snapshot()==ref.snapshot(),"state mismatch");
    }
}
void directed(){
    // Capacity rejection must precede any matching, and slots must recycle on both sides.
    PagedBook b(low,1'048'576,8,1);std::vector<Trade> t;t.reserve(8);
    b.submit({1,Side::Sell,OrderType::Limit,low+64,2},t);
    b.submit({2,Side::Sell,OrderType::Limit,low+65,2},t);
    auto state=b.snapshot();bool rejected=false;
    try{b.submit({3,Side::Sell,OrderType::Limit,low+128,1},t);}catch(const std::length_error&){rejected=true;}
    require(rejected&&b.snapshot()==state&&t.empty()&&b.check_invariants(),"page exhaustion mutated state");
    audit::Scope g;
    require(b.cancel(1),"cancel failed");
    auto r=b.submit({4,Side::Buy,OrderType::Market,0,2},t);
    require(r.filled==2&&t.size()==1&&t[0].sell_order_id==2,"sweep failed");t.clear();
    for(U i=0;i<20000;++i){const Side s=i%2?Side::Buy:Side::Sell;const auto px=low+static_cast<std::int64_t>((i*4099)%1'048'576);b.submit({10+i,s,OrderType::Limit,px,1},t);require(b.cancel(10+i),"recycle failed");}
    auto counts=g.finish();require(!counts.calls&&!counts.frees&&!counts.bytes,"page recycling allocated");
    require(b.snapshot().empty()&&b.check_invariants(),"recycle invariant failed");
    for(std::size_t w:{1U,63U,64U,65U,4097U,65537U}){
        PagedBook q(low,w,4,(w+63)/64); t.clear(); const auto hi=low+static_cast<std::int64_t>(w)-1;
        q.submit({1,Side::Buy,OrderType::Limit,low,1},t);q.submit({2,Side::Buy,OrderType::Limit,hi,2},t);q.submit({3,Side::Sell,OrderType::Market,0,3},t);
        require(t.size()==2&&t.front().price==hi&&q.snapshot().empty()&&q.check_invariants(),"partial page or price priority failed");
    }
    std::cout<<"page exhaustion, 40000 recycle operations, zero observed C++ allocations, partial-page boundaries passed\n";
}
template<class B> void measure(B& b,const std::vector<Command>& v,U seed,std::size_t w,std::size_t pages,std::string_view pattern,std::string_view mode){
    std::vector<Trade> t;t.reserve(v.size()); std::vector<U> ns(v.size()); U trades=0,filled=0,accepted=0,cancels=0;
    const auto bytes=b.storage_bytes();audit::Scope g; const auto start=Clock::now();
    for(std::size_t i=0;i<v.size();++i){const auto& x=v[i];t.clear();const auto a=Clock::now();if(x.cancel)cancels+=b.cancel(x.cancel);else{auto r=b.submit(x.order,t);filled+=r.filled;accepted+=r.status==SubmitStatus::Accepted;}ns[i]=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-a).count();trades+=t.size();}
    const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count(); const auto counts=g.finish();require(!counts.calls&&!counts.frees&&!counts.bytes,"measured hot path allocated");
    rusage usage{};require(getrusage(RUSAGE_SELF,&usage)==0,"getrusage failed");require(b.check_invariants(),"measured invariant failed");const auto resting=b.snapshot().size();std::sort(ns.begin(),ns.end());
    std::cout<<mode<<','<<pattern<<','<<seed<<','<<w<<','<<pages<<','<<v.size()<<','<<elapsed<<','<<double(v.size())*1e9/double(elapsed)<<','<<bytes<<','<<usage.ru_maxrss<<','<<counts.calls<<','<<counts.frees<<','<<trades<<','<<filled<<','<<accepted<<','<<cancels<<','<<resting;
    for(U p:{5000ULL,9900ULL,9990ULL,9999ULL}) { std::cout<<','<<ns[(p*ns.size()+9999)/10000-1]; } std::cout<<','<<ns.back()<<'\n';
}
int main(int argc,char** argv){try{
    if(argc==2&&std::string_view(argv[1])=="selftest"){directed();return 0;}
    require(argc==6,"usage: apex_paged_book verify|bitmap|paged OPS SEED sparse|uniform WIDTH");const std::string_view mode=argv[1],pattern=argv[4];const U n=std::stoull(argv[2]),seed=std::stoull(argv[3]),w=std::stoull(argv[5]);require(n>0&&n<=1000000&&w>=1024&&w<=1048576&&(pattern=="sparse"||pattern=="uniform"),"bad arguments");const auto p=budget(w,pattern);const auto v=workload(n,seed,w,pattern);
    if(mode=="verify"){verify(v,w,p);std::cout<<"verified "<<n<<" commands\n";}
    else if(mode=="bitmap"){DenseBook<true> b(low,w,n+1);measure(b,v,seed,w,(w+63)/64,pattern,mode);}
    else if(mode=="paged"){PagedBook b(low,w,n+1,p);measure(b,v,seed,w,p,pattern,mode);}
    else { throw std::invalid_argument("unknown mode"); } return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
