#include "../cache_book_bench/dense_book.hpp"
#include "probe.hpp"
#include "differential/random_operations.hpp"
#include <iostream>
#include <new>
#include <random>
#include <string>
#include <string_view>
#include <sys/resource.h>
using namespace apex;
using apex::testing::Operation;
using U=std::uint64_t;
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

// Direct calls to replacement allocation functions calibrate the counter without
// relying on a new-expression that an optimizing compiler may elide.
void calibrate(){
    audit::Scope guard;
    void* p=::operator new(17); void* q=::operator new[](31);
    void* r=::operator new(64,std::align_val_t{64});
    ::operator delete(p); ::operator delete[](q); ::operator delete(r,std::align_val_t{64});
    auto c=guard.finish(); require(c.calls==3&&c.bytes==112&&c.frees==3,"allocation probe calibration failed");
}
void zero(audit::Counts c){require(c.calls==0&&c.bytes==0&&c.frees==0,"dense hot path allocated or freed storage");}
// Same hash as the experimental Index, deliberately targeting the last bucket.
U hash_id(U x){x^=x>>30; x*=0xbf58476d1ce4e5b9ULL; x^=x>>27; x*=0x94d049bb133111ebULL; return x^(x>>31);}
void churn(){
    constexpr std::size_t cap=64;
    experiment::DenseBook<true> b(low,65,cap);
    OrderBook ref;
    std::vector<Trade> a,c; a.reserve(cap); c.reserve(cap);
    std::vector<U> ids; ids.reserve(cap*2);
    for(U i=1;ids.size()<cap*2;++i) if((hash_id(i)&127)==127) ids.push_back(i);
    auto submit=[&](Order o){a.clear(); c.clear(); audit::Scope g; auto x=b.submit(o,a); zero(g.finish()); auto y=ref.submit(o,c); require(same(x,y)&&a==c,"churn submit mismatch");};
    auto cancel=[&](U id){audit::Scope g; bool x=b.cancel(id); zero(g.finish()); require(x==ref.cancel(id),"churn cancel mismatch");};
    for(std::size_t i=0;i<cap;++i) submit({ids[i],Side::Sell,OrderType::Limit,low+64,1});
    for(unsigned k=0;k<1000;++k){
        const auto old=(k%2)*cap, next=((k+1)%2)*cap;
        for(std::size_t i=0;i<cap;++i){cancel(ids[old+i]); submit({ids[next+i],Side::Sell,OrderType::Limit,low+64,1});}
        require(b.check_invariants()&&b.snapshot()==ref.snapshot(),"collision cluster invariant mismatch");
    }
    submit({1000000000,Side::Buy,OrderType::Market,0,64});
    require(b.snapshot().empty()&&b.check_invariants(),"collision sweep left orders");
    std::cout<<"collision churn: 128000 cancel/reinsert commands, zero observed C++ allocations\n";
}
void boundaries(){
    for(std::size_t w:{1U,63U,64U,65U,4095U,4096U,4097U,65537U,1048576U}){
        experiment::DenseBook<true> b(low,w,4); std::vector<Trade> t; t.reserve(4);
        const auto hi=low+static_cast<std::int64_t>(w)-1;
        audit::Scope g;
        b.submit({1,Side::Sell,OrderType::Limit,hi,2},t);
        b.submit({2,Side::Sell,OrderType::Limit,low,1},t);
        b.submit({3,Side::Buy,OrderType::Market,0,3},t);
        zero(g.finish());
        require(t.size()==2&&t[0].price==low&&t[1].price==hi&&b.snapshot().empty()&&b.check_invariants(),"ask boundary mismatch");
        t.clear(); audit::Scope h;
        b.submit({4,Side::Buy,OrderType::Limit,low,1},t);
        b.submit({5,Side::Buy,OrderType::Limit,hi,2},t);
        b.submit({6,Side::Sell,OrderType::Market,0,3},t);
        zero(h.finish());
        require(t.size()==2&&t[0].price==hi&&t[1].price==low&&b.snapshot().empty()&&b.check_invariants(),"bid boundary mismatch");
    }
    std::cout<<"bitmap boundaries: nine widths through 1048576 ticks, both sides passed\n";
}
void capacity(){
    constexpr std::uint32_t cap=4096;
    experiment::DenseBook<true> b(low,65,cap); std::vector<Trade> t; t.reserve(cap);
    audit::Scope g;
    for(U i=1;i<=cap;++i) b.submit({i,Side::Sell,OrderType::Limit,low+64,1},t);
    zero(g.finish());
    auto state=b.snapshot(); require(state.size()==cap,"pool not full");
    // Exceptions are outside the allocation-free contract; prove no state mutation.
    bool rejected=false; try{b.submit({cap+1,Side::Buy,OrderType::Limit,low+64,1},t);}catch(const std::length_error&){rejected=true;}
    require(rejected&&b.snapshot()==state&&t.empty(),"full pool limit changed state");
    rejected=false; try{b.submit({cap+2,Side::Sell,OrderType::Limit,low+65,1},t);}catch(const std::out_of_range&){rejected=true;}
    require(rejected&&b.snapshot()==state&&t.empty(),"out-of-band limit changed state");
    audit::Scope h; auto result=b.submit({cap+3,Side::Buy,OrderType::Market,0,cap},t); zero(h.finish());
    require(result.filled==cap&&t.size()==cap&&b.snapshot().empty()&&b.check_invariants(),"full-pool sweep mismatch");
    for(U i=0;i<cap;++i) require(t[i].sell_order_id==i+1&&t[i].quantity==1,"sweep FIFO mismatch");
    t.clear(); audit::Scope j;
    for(U i=1;i<=cap;++i) b.submit({i,Side::Buy,OrderType::Limit,low,1},t);
    for(U i=1;i<=cap;++i) require(b.cancel(i),"pool recycle cancel failed");
    zero(j.finish()); require(b.snapshot().empty()&&b.check_invariants(),"pool recycle invariant mismatch");
    std::cout<<"capacity: full-pool rejection, maximum sweep, FIFO and slot reuse passed\n";
}
template<class B> void run(B& book,const std::vector<Operation>& ops,std::string_view mode,std::string_view pattern,U seed,U width,bool preinit){
    std::vector<Trade> trades; trades.reserve(ops.size()+1);
    if(preinit){trades.resize(ops.size()+1);trades.clear();}
    rusage before{},after{};require(getrusage(RUSAGE_SELF,&before)==0,"getrusage failed");
    U count=0,filled=0,accepted=0,cancels=0;
    audit::Scope g;
    for(const auto& op:ops){
        trades.clear();
        if(op.kind==Operation::Kind::Cancel) cancels+=book.cancel(op.cancel_id);
        else {auto r=book.submit(op.order,trades);filled+=r.filled;accepted+=r.status==SubmitStatus::Accepted;}
        count+=trades.size();
    }
    auto c=g.finish(); require(getrusage(RUSAGE_SELF,&after)==0,"getrusage failed");
    if(mode=="scan"||mode=="bitmap") zero(c);
    require(book.check_invariants(),"audit invariant mismatch");
    std::cout<<mode<<','<<pattern<<','<<seed<<','<<width<<','<<ops.size()<<','<<preinit<<','<<c.calls<<','<<c.bytes<<','<<c.frees<<','<<after.ru_minflt-before.ru_minflt<<','<<after.ru_majflt-before.ru_majflt<<','<<after.ru_maxrss<<','<<count<<','<<filled<<','<<accepted<<','<<cancels<<','<<book.snapshot().size()<<'\n';
}
int main(int argc,char** argv){try{
    calibrate();
    if(argc==2&&std::string_view(argv[1])=="selftest"){boundaries();capacity();churn();std::cout<<"directed allocation and capacity tests passed\n";return 0;}
    require(argc==7,"usage: apex_allocation_audit map|final|scan|bitmap OPS SEED narrow|wide|deep WIDTH 0|1");
    const std::string_view mode=argv[1],pattern=argv[4],init=argv[6];
    const U n=std::stoull(argv[2]),seed=std::stoull(argv[3]),width=std::stoull(argv[5]);
    require(n>0&&n<=1000000&&width>=4001&&width<=262144&&(pattern=="narrow"||pattern=="wide"||pattern=="deep")&&(init=="0"||init=="1"),"bad arguments");
    const auto ops=workload(n,seed,pattern,width); const auto cap=n+1; bool preinit=init=="1";
    if(mode=="map"){OrderBook b(cap);run(b,ops,mode,pattern,seed,width,preinit);}
    else if(mode=="final"){FreeListTouchedOrderBook b(cap);run(b,ops,mode,pattern,seed,width,preinit);}
    else if(mode=="scan"){experiment::DenseBook<false> b(low,width,cap);run(b,ops,mode,pattern,seed,width,preinit);}
    else if(mode=="bitmap"){experiment::DenseBook<true> b(low,width,cap);run(b,ops,mode,pattern,seed,width,preinit);}
    else throw std::invalid_argument("unknown mode");
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
