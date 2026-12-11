#include "../ouch_gateway_lab/flat_book.hpp"
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
using namespace apex;
struct Event {char op;std::uint64_t id,next;char side;std::int64_t px;std::uint32_t qty;};
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
std::vector<Event> load(const char* path){std::ifstream in(path);require(bool(in),"open trace");std::vector<Event> v;Event e{};while(in>>e.op>>e.id>>e.next>>e.side>>e.px>>e.qty){require(e.side=='B'||e.side=='S',"side");v.push_back(e);}require(in.eof()&&!v.empty(),"trace read");return v;}
template<class B> void run(const std::vector<Event>& events,std::size_t cap,std::size_t interval,const std::string& mode,const char* output){
 B buy(cap),sell(cap);std::vector<Trade> trades;trades.reserve(1);std::ofstream out;out.open(output);require(bool(out),"output");
 auto checkpoint=[&](std::size_t i){require(buy.check_invariants()&&sell.check_invariants(),"invariants");out<<"@ "<<i<<'\n';for(auto* b:{&buy,&sell})for(const auto& o:b->snapshot())out<<o.id<<' '<<(o.side==Side::Buy?'B':'S')<<' '<<o.price<<' '<<o.quantity<<'\n';require(bool(out),"checkpoint write");};
 auto add=[&](B& b,const Event& e,std::uint64_t id){auto r=b.submit(Order{id,e.side=='B'?Side::Buy:Side::Sell,OrderType::Limit,e.px,e.qty},trades);require(r.status==SubmitStatus::Accepted&&r.resting==e.qty&&r.filled==0&&trades.empty(),"passive insert");};
 const auto begin=std::chrono::steady_clock::now();std::size_t i=0;
 for(const auto& e:events){auto& b=e.side=='B'?buy:sell;switch(e.op){case 'A':add(b,e,e.id);break;case 'U':require(b.cancel(e.id),"replace old");add(b,e,e.next);break;case 'D':require(b.cancel(e.id),"delete");break;case 'R':require(b.reduce_quantity(e.id,e.qty),"reduce");break;default:throw std::runtime_error("operation");}++i;if(mode=="verify"){out<<"! "<<e.op<<' '<<e.id<<' '<<e.next<<' '<<e.side<<' '<<e.px<<' '<<e.qty<<'\n';if(i%interval==0||i==events.size())checkpoint(i);}}
 const auto end=std::chrono::steady_clock::now();
 if(mode=="bench") {checkpoint(i);}
 const double seconds=std::chrono::duration<double>(end-begin).count();std::cout<<std::setprecision(12)<<i<<','<<seconds<<','<<i/seconds<<'\n';
}
int main(int argc,char** argv){try{require(argc==7,"usage: bench native|flat trace capacity interval verify|bench output");auto v=load(argv[2]);auto cap=std::stoull(argv[3]),interval=std::stoull(argv[4]);std::string mode=argv[5];require(cap&&cap<=5000000&&interval&&(mode=="verify"||mode=="bench"),"arguments");std::string backend=argv[1];if(backend=="native")run<OrderBook>(v,cap,interval,mode,argv[6]);else if(backend=="flat")run<ouch_lab::FlatBook>(v,cap,interval,mode,argv[6]);else throw std::runtime_error("backend");return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
