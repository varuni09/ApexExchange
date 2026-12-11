#include "../ouch_gateway_lab/flat_book.hpp"
#include "business_reply.hpp"
#include "journal.hpp"
#include "mold_feed.hpp"
#include <iostream>
#include <locale>
#include <map>
#include <sstream>
using namespace apex;
using namespace apex::ouch_lab;
using V=std::vector<std::uint8_t>;
#ifdef APEX_FLAT_BOOK
using SessionBook=apex::ouch_lab::FlatBook;
#else
using SessionBook=apex::OrderBook;
#endif
namespace {
void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
class ReadFile {
    int fd_;
public:
    explicit ReadFile(const std::string& p):fd_(::open(p.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK)){require(fd_>=0,"open failed");}
    ~ReadFile(){::close(fd_);}
    ReadFile(const ReadFile&)=delete;ReadFile& operator=(const ReadFile&)=delete;
    U size()const{struct stat st{};require(::fstat(fd_,&st)==0&&S_ISREG(st.st_mode)&&st.st_size>=0,"not regular file");return static_cast<U>(st.st_size);}
    void lock(){require(::flock(fd_,LOCK_SH|LOCK_NB)==0,"journal live or exclusively locked");}
    V read(std::size_t n){V b(n);std::size_t i=0;while(i<n){auto r=::read(fd_,b.data()+i,n-i);if(r<0&&errno==EINTR)continue;require(r>0,"truncated committed record");i+=static_cast<std::size_t>(r);}return b;}
};
std::string hex(const V& b){constexpr char digits[]="0123456789abcdef";std::string s;s.reserve(b.size()*2);for(auto x:b){s+=digits[x>>4];s+=digits[x&15];}return s;}
struct Reader {
    ReadFile log;U count{},end{},pos{};
    explicit Reader(const std::string& path):log(path){log.lock();ReadFile m(path+".commit");require(m.size()==24,"watermark size");auto b=m.read(24);require(be(b,0,4)==0x41574331u&&be(b,20,4)==persistent_lab::crc(b.data(),20),"watermark invalid");count=be(b,4,8);end=be(b,12,8);require((count==0)==(end==0)&&end<=log.size()&&count<=end/60,"missing committed prefix");}
    V record(unsigned kind,U seq){require(end-pos>=21,"missing committed record");auto h=log.read(17);auto n=be(h,13,4);require(be(h,0,4)==0x41505833u&&h[4]==kind&&be(h,5,8)==seq,"record identity");require((kind==1&&n>=15&&n<=61)||(kind==2&&n>=2&&n<=8194),"record size");require(n+21<=end-pos,"record exceeds committed boundary");auto tail=log.read(static_cast<std::size_t>(n)+4);h.insert(h.end(),tail.begin(),tail.end()-4);require(be(tail,n,4)==persistent_lab::crc(h.data(),h.size()),"record CRC");pos+=n+21;tail.resize(n);return tail;}
};
char side(const Order& o){return o.side==Side::Buy?'B':'S';}
std::string order_fields(const Order& o){return std::to_string(o.id)+" "+side(o)+" "+std::to_string(o.price)+" "+std::to_string(o.quantity);}
U fingerprint(std::vector<Order> orders){std::stable_sort(orders.begin(),orders.end(),[](const Order& a,const Order& b){if(a.side!=b.side)return a.side==Side::Buy;return a.side==Side::Buy?a.price>b.price:a.price<b.price;});U h=14695981039346656037ULL;for(const auto& o:orders)for(unsigned char c:order_fields(o)+"\n"){h^=c;h*=1099511628211ULL;}return h;}
void export_log(const std::string& path,bool mold){
    persistent_lab::MoldFeed feed;
    Reader r(path);SessionBook book{256};Gateway<SessionBook> gateway{book,std::vector<Limits>(8),256};std::array<U,8> next{};next.fill(1);
    if(!mold)std::cout<<"APEX-EVENTS 1\n";
    for(U seq=1;seq<=r.count;++seq){
        auto in=r.record(1,seq),out=r.record(2,seq);auto owner=be(in,0,4);require(owner>=1&&owner<=8,"owner");V request(in.begin()+4,in.end());auto before=book.snapshot();auto reply=persistent_lab::business_reply(gateway,static_cast<N>(owner),request,next[owner-1]++);require(reply==out,"exact reply mismatch");require(gateway.check(),"gateway invariants");auto after=book.snapshot();
        if(mold){for(auto& packet:feed.build(seq,before,after,gateway.trades())){V len;persistent_lab::wire_put(len,packet.size(),2);std::cout.write(reinterpret_cast<const char*>(len.data()),static_cast<std::streamsize>(len.size()));std::cout.write(reinterpret_cast<const char*>(packet.data()),static_cast<std::streamsize>(packet.size()));}continue;}
        std::cout<<"R "<<seq<<' '<<owner<<' '<<hex(reply)<<'\n';
        unsigned index=0;for(const auto& t:gateway.trades()){
            ++index;std::cout<<"T "<<seq<<' '<<index<<' '<<t.buy_order_id<<' '<<t.sell_order_id<<' '<<t.price<<' '<<t.quantity<<'\n';
            for(auto id:{t.buy_order_id,t.sell_order_id})std::cout<<"D "<<seq<<' '<<index<<' '<<(id>>32)<<' '<<id<<' '<<(id==t.buy_order_id?'B':'S')<<' '<<t.price<<' '<<t.quantity<<'\n';
        }
        std::map<U,Order> old,newer;for(const auto& o:before)old.emplace(o.id,o);for(const auto& o:after)newer.emplace(o.id,o);
        for(const auto& o:before){auto it=newer.find(o.id);if(it==newer.end())std::cout<<"M "<<seq<<" X "<<order_fields(o)<<'\n';else{const auto& n=it->second;require(n.side==o.side&&n.price==o.price&&n.quantity<=o.quantity,"unexpected in-place priority change");if(n.quantity!=o.quantity)std::cout<<"M "<<seq<<" Q "<<order_fields(n)<<'\n';}}
        for(const auto& o:after)if(!old.contains(o.id))std::cout<<"M "<<seq<<" A "<<order_fields(o)<<'\n';
        std::cout<<"B "<<seq<<' '<<after.size()<<' '<<fingerprint(after)<<'\n';
    }
    require(r.pos==r.end,"watermark not at exact pair boundary");if(!mold)std::cout<<"END "<<r.count<<'\n';require(bool(std::cout),"output failed");
}
}
int main(int argc,char** argv){try{std::cout.imbue(std::locale::classic());if(argc!=2&&(argc!=3||std::string(argv[2])!="--mold"))throw std::invalid_argument("usage: apex_export_committed JOURNAL [--mold]");export_log(argv[1],argc==3);return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
