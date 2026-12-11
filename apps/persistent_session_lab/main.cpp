#include "../ouch_gateway_lab/flat_book.hpp"
#include "../ouch_gateway_lab/gateway.hpp"
#include "journal.hpp"
#include "business_reply.hpp"
#ifdef APEX_COMMITTED
#include "committed_journal.hpp"
#elif defined(APEX_SEQUENCED)
#include "sequenced_journal.hpp"
#endif
#ifdef APEX_FENCED
#include "fencing.hpp"
#endif
#include <arpa/inet.h>
#include <bit>
#include <poll.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#ifdef APEX_SOUP
#include "soup.hpp"
#include "mold_feed.hpp"
#include "ouch_output.hpp"
#include <chrono>
#include <deque>
#endif
#include <iostream>
#include <optional>
#include <string>
using namespace apex;
using namespace apex::ouch_lab;
using V=std::vector<std::uint8_t>;
#ifdef APEX_FLAT_BOOK
using SessionBook=apex::ouch_lab::FlatBook;
#else
using SessionBook=apex::OrderBook;
#endif
namespace {
volatile std::sig_atomic_t stop=0;
void on_signal(int){stop=1;}
constexpr std::size_t max_frame=8192,max_out=65536,max_clients=32,accounts=8;
void put(V& v,U n,unsigned bytes){for(unsigned i=bytes;i>0;--i)v.push_back(static_cast<std::uint8_t>(n>>((i-1)*8)));}
V frame(const V& body){if(body.empty()||body.size()>max_frame)throw std::logic_error("frame size");V v;v.reserve(body.size()+2);put(v,body.size(),2);v.insert(v.end(),body.begin(),body.end());return v;}
#ifdef APEX_REPLICA
volatile std::sig_atomic_t promote_requested=0;
void on_promote(int){promote_requested=1;}
class ReplicaLink {
    int fd_=-1;
    static void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
    void transfer(std::uint8_t* p,std::size_t len,bool writing){
        while(len){auto n=writing?::send(fd_,p,len,MSG_NOSIGNAL) : ::recv(fd_,p,len,0);
            if(n<0&&errno==EINTR)continue;
            check(n>0,"replica transport failed");p+=n;len-=static_cast<std::size_t>(n);}
    }
public:
    ~ReplicaLink(){if(fd_>=0)::close(fd_);}
    V exchange(const V& body){auto out=frame(body);transfer(out.data(),out.size(),true);V h(2);transfer(h.data(),h.size(),false);auto n=be(h,0,2);check(n>0&&n<=max_frame,"replica invalid frame");V reply(n);transfer(reply.data(),reply.size(),false);return reply;}
    void connect_to(unsigned port,U count,U fingerprint){
        fd_=::socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);check(fd_>=0,"replica socket");
        timeval tv{2,0};int one=1;
        check(::setsockopt(fd_,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv)==0&&::setsockopt(fd_,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv)==0&&::setsockopt(fd_,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one)==0,"replica socket options");
        sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(static_cast<std::uint16_t>(port));a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        check(::connect(fd_,reinterpret_cast<sockaddr*>(&a),sizeof a)==0,"replica connect failed");
        V hello{'S'};put(hello,count,8);put(hello,fingerprint,8);check(exchange(hello)==hello,"replica prefix mismatch");
    }
    void replicate(U seq,N owner,const V& request,const V& reply){V b{'P'};put(b,seq,8);put(b,owner,4);b.insert(b.end(),request.begin(),request.end());V expected{'Q'};put(expected,seq,8);expected.insert(expected.end(),reply.begin(),reply.end());check(exchange(b)==expected,"replica exact output mismatch");}
};
#endif
struct Session {U next=1;int fd=-1;V last_request,last_reply;
#ifdef APEX_SOUP
    std::deque<V> history;
#endif
};
struct Client {int fd;N owner=0;V in,out;std::size_t sent=0;
#ifdef APEX_SOUP
    bool soup=false,closing=false;unsigned output_mode=0;
    std::chrono::steady_clock::time_point last_rx=std::chrono::steady_clock::now(),last_tx=last_rx;
#endif
    explicit Client(int f):fd(f){in.reserve(max_frame+2);}};
class Server {
#ifdef APEX_FENCED
    ProcessFence fence_;
#endif
    SessionBook book_{256}; Gateway<SessionBook> gateway_{book_,std::vector<Limits>(accounts),256};
    #ifdef APEX_COMMITTED
    persistent_lab::CommittedJournal journal_;
    U crash_input_at_=0;
#elif defined(APEX_SEQUENCED)
    persistent_lab::SequencedJournal journal_;
    U crash_input_at_=0;
#else
    persistent_lab::Journal journal_;
#endif
    U crash_at_;
#ifdef APEX_SOUP
    persistent_lab::MoldFeed feed_;persistent_lab::MoldSocket feed_socket_;std::vector<V> feed_packets_;U feed_command_=0;persistent_lab::OuchOutput output_;
#endif
#ifdef APEX_REPLICA
    enum class Role {Primary,Standby,Promoted};
    Role role_=Role::Standby;ReplicaLink replica_;int replica_client_=-1;
    static void replica_crash(const char* key,U seq){const char* v=std::getenv(key);if(v&&std::to_string(seq)==v)::kill(::getpid(),SIGKILL);}
#endif
    std::array<Session,accounts> sessions_{};std::vector<Client> clients_;int listener_=-1;
#ifdef APEX_SNAPSHOT
    U snapshot_every_=0;
    // Version 1 state schema. Fixed-width network-order integers, no raw struct bytes.
    static V limits_bytes(const Limits& l){V b;for(U v:std::array<U,11>{l.max_qty,l.min_price,l.max_price_ticks,l.max_order_notional,l.max_open_notional,l.max_open_orders,l.max_long_qty,l.max_short_qty,l.max_buy_open_notional,l.max_sell_open_notional,l.max_execution_notional})put(b,v,8);return b;}
    V snapshot_state()const{
        auto cp=gateway_.checkpoint();V b;put(b,1,4);put(b,accounts,4);put(b,256,4);
        for(const auto& a:cp.accounts){auto l=limits_bytes(a.limits);b.insert(b.end(),l.begin(),l.end());for(U v:std::array<U,12>{a.high,a.open,a.reserved,a.disabled?U{1}:U{0},std::bit_cast<U>(a.position),a.buy_qty,a.sell_qty,a.buy_reserved,a.sell_reserved,a.turnover_reserved,a.bought_notional,a.sold_notional})put(b,v,8);}
        put(b,cp.orders.size(),4);for(const auto& [id,o]:cp.orders){put(b,id,8);put(b,o.owner,4);put(b,o.px,8);put(b,o.qty,4);put(b,o.buy?1:0,1);put(b,o.chain_filled,4);}
        for(const auto& sess:sessions_){put(b,sess.next,8);put(b,sess.last_request.size(),4);b.insert(b.end(),sess.last_request.begin(),sess.last_request.end());put(b,sess.last_reply.size(),4);b.insert(b.end(),sess.last_reply.begin(),sess.last_reply.end());}return b;
    }
    void restore_state(U committed,const V& b){
        std::size_t pos=0;auto get=[&](unsigned n){if(n>b.size()-pos)throw std::runtime_error("snapshot state truncated");auto v=be(b,pos,n);pos+=n;return v;};
        auto blob=[&](std::size_t n){if(n>b.size()-pos)throw std::runtime_error("snapshot blob truncated");V v(b.begin()+static_cast<std::ptrdiff_t>(pos),b.begin()+static_cast<std::ptrdiff_t>(pos+n));pos+=n;return v;};
        auto narrow=[&](){auto v=get(8);if(v>std::numeric_limits<N>::max())throw std::runtime_error("snapshot integer overflow");return static_cast<N>(v);};
        if(get(4)!=1||get(4)!=accounts||get(4)!=256)throw std::runtime_error("snapshot state schema/configuration");
        Gateway<SessionBook>::Checkpoint cp;
        for(N i=1;i<=accounts;++i){Account a{};a.limits=gateway_.account(i).limits;auto l=limits_bytes(a.limits);if(blob(l.size())!=l)throw std::runtime_error("snapshot risk configuration mismatch");a.high=narrow();a.open=narrow();a.reserved=get(8);auto disabled=get(8);if(disabled>1)throw std::runtime_error("snapshot disable flag");a.disabled=disabled!=0;a.position=std::bit_cast<std::int64_t>(get(8));a.buy_qty=get(8);a.sell_qty=get(8);a.buy_reserved=get(8);a.sell_reserved=get(8);a.turnover_reserved=get(8);a.bought_notional=get(8);a.sold_notional=get(8);cp.accounts.push_back(a);}
        auto size=get(4);if(size>256)throw std::runtime_error("snapshot order capacity");for(U i=0;i<size;++i){U id=get(8);Resting o{};o.owner=static_cast<N>(get(4));o.px=get(8);o.qty=static_cast<N>(get(4));auto buy=get(1);if(buy>1)throw std::runtime_error("snapshot side");o.buy=buy!=0;o.chain_filled=static_cast<N>(get(4));cp.orders.emplace_back(id,o);}
        U session_total=0;
        for(auto& sess:sessions_){sess.next=get(8);auto n=get(4);if(n>57)throw std::runtime_error("snapshot request size");sess.last_request=blob(static_cast<std::size_t>(n));n=get(4);if(n>max_frame+2)throw std::runtime_error("snapshot reply size");sess.last_reply=blob(static_cast<std::size_t>(n));if(!sess.next||sess.next-1>committed-session_total)throw std::runtime_error("snapshot session sequence mismatch");session_total+=sess.next-1;if(sess.next==1){if(!sess.last_request.empty()||!sess.last_reply.empty())throw std::runtime_error("snapshot initial session cache");}else{const auto& r=sess.last_reply;const auto& q=sess.last_request;if(q.size()<11||q[0]!='C'||be(q,1,8)!=sess.next-1||r.size()<35||be(r,0,2)!=r.size()-2||r[2]!='R'||be(r,3,8)!=sess.next-1)throw std::runtime_error("snapshot session cache mismatch");}}
        if(pos!=b.size()||session_total!=committed)throw std::runtime_error("snapshot state length/sequence mismatch");
        gateway_.restore_checkpoint(cp);
    }
    void checkpoint(){journal_.save_snapshot(snapshot_state());}
#endif
    bool enqueue(Client& c,const V& v){if(c.out.size()-c.sent+v.size()>max_out)return false;if(c.sent){c.out.erase(c.out.begin(),c.out.begin()+static_cast<std::ptrdiff_t>(c.sent));c.sent=0;}c.out.insert(c.out.end(),v.begin(),v.end());return true;}
    bool error(Client& c,unsigned code,U expected=0){V b{'E',static_cast<std::uint8_t>(code)};put(b,expected,8);return enqueue(c,frame(b));}
#ifdef APEX_REPLICA
    bool standby_handle(Client& c,const V& b){
#ifdef APEX_FENCED
        if(!fence_.replication_allowed())return false;
#endif
        if(b[0]=='S'&&b.size()==17&&replica_client_==-1&&be(b,1,8)==journal_.count()&&be(b,9,8)==journal_.committed_fingerprint()){
            replica_client_=c.fd;return enqueue(c,frame(b));
        }
        if(c.fd!=replica_client_||b[0]!='P'||b.size()<24||b.size()>70||journal_.count()==std::numeric_limits<U>::max()||be(b,1,8)!=journal_.count()+1)return false;
        auto owner=be(b,9,4);if(!owner||owner>accounts)return false;
        V request(b.begin()+13,b.end());auto& sess=sessions_[owner-1];
        if(request[0]!='C'||be(request,1,8)!=sess.next||sess.next==std::numeric_limits<U>::max()||(request[9]&~7u)||(request[9]&3u)==3)return false;
        if(c.out.size()-c.sent+max_frame+3>max_out)return false;
        V reply=journal_.execute(static_cast<N>(owner),request,[this](N a,const V& r){return apply(a,r);},[](U){});
        replica_crash("APEX_TEST_CRASH_STANDBY_BEFORE_REPLY",journal_.count());
        V out{'Q'};put(out,journal_.count(),8);out.insert(out.end(),reply.begin(),reply.end());return enqueue(c,frame(out));
    }
#endif
#ifdef APEX_SOUP
    bool soup_reject(Client& c,char reason){c.closing=true;return enqueue(c,frame(V{'J',static_cast<std::uint8_t>(reason)}));}
    bool soup_login(Client& c,const V& b){
        namespace soup=persistent_lab::soup;
        c.soup=true;char reason='A';auto login=soup::parse_login(b,reason);if(!login)return soup_reject(c,reason);
        if(login->mode){
            if(login->owner&&sessions_[login->owner-1].fd!=-1)return soup_reject(c,'A');
            const auto& stream=output_.stream(login->owner);U next=login->next?login->next:stream.next;
            if(next<stream.first()||next>stream.next)return soup_reject(c,'S');
            std::size_t bytes=33;for(U i=next;i<stream.next;++i)bytes+=stream.at(i).size()+3;
            if(bytes>max_out)return soup_reject(c,'S');
            c.output_mode=login->mode;c.owner=login->owner;if(c.owner)sessions_[c.owner-1].fd=c.fd;
            if(!enqueue(c,frame(soup::accepted(next,c.owner?soup::ouch_session:soup::drop_session))))return false;
            for(U i=next;i<stream.next;++i)if(!enqueue(c,frame(soup::raw_data(stream.at(i)))))return false;
            return true;
        }
        auto& s=sessions_[login->owner-1];if(s.fd!=-1)return soup_reject(c,'A');
        U next=login->next?login->next:(s.next>1?s.next-1:1);
        U first=s.next-s.history.size();if(next<first||next>s.next)return soup_reject(c,'S');
        // Entire replay must fit the bounded output buffer before taking ownership.
        std::size_t bytes=33;for(U i=next;i<s.next;++i)bytes+=s.history.at(i-first).size()+1;
        if(bytes>max_out)return soup_reject(c,'S');
        c.owner=login->owner;s.fd=c.fd;
        if(!enqueue(c,frame(soup::accepted(next))))return false;
        for(U i=next;i<s.next;++i)if(!enqueue(c,frame(soup::data(s.history.at(i-first)))))return false;
        return true;
    }
#endif
    bool handle(Client& c,const V& b){
#ifdef APEX_REPLICA
        if(role_==Role::Standby)return standby_handle(c,b);
#endif
#ifdef APEX_SOUP
        if(c.closing)return true;
        if(!c.owner&&b[0]=='L'&&b.size()==47&&!c.soup)return soup_login(c,b);
        if(c.soup){
            if(!c.owner&&c.output_mode!=2)return false;
            if(b[0]=='O'&&b.size()==1){c.closing=true;return true;}
            if(b[0]=='R'&&b.size()==1)return true;
            if(c.output_mode==2)return false;
            if(b[0]!='U'||b.size()<2||b.size()>48)return false;
            auto& s=sessions_[c.owner-1];if(s.next==std::numeric_limits<U>::max())return false;
            // Soup U is unsequenced. Assign the next internal command sequence exactly once on receipt.
            V request{'C'};put(request,s.next,8);request.push_back(0);request.insert(request.end(),b.begin()+1,b.end());
            return process_command(c,request);
        }
#endif
        if(b[0]=='L'){
            if(c.owner||b.size()!=13)return false;
            const auto owner=be(b,1,4);const auto token=be(b,5,8);
            // Fixed public test credentials; loopback lab only. Not authentication for production.
            if(!owner||owner>accounts||token!=0x4150455800000000ULL+owner)return error(c,1);
            auto& s=sessions_[owner-1];if(s.fd!=-1)return error(c,2,s.next);
            c.owner=static_cast<N>(owner);s.fd=c.fd;V a{'A'};put(a,s.next,8);return enqueue(c,frame(a));
        }
        if(!c.owner)return error(c,3);
        if(b[0]=='H'&&b.size()==1)return enqueue(c,frame(V{'H'}));
        if(b[0]!='C'||b.size()<11||b.size()>57)return error(c,4);
        return process_command(c,b);
    }
    bool process_command(Client& c,const V& b){
        auto& s=sessions_[c.owner-1];const U seq=be(b,1,8);
        if(s.next>1&&seq==s.next-1){if(b!=s.last_request)return error(c,5,s.next);return enqueue(c,s.last_reply);}
        if(seq!=s.next||s.next==std::numeric_limits<U>::max())return error(c,6,s.next);
        const auto flags=b[9];if((flags&~7u)||(flags&3u)==3)return error(c,4,s.next);
        // Reserve output capacity before applying; if slow consumer, disconnect without consuming sequence.
        if(c.out.size()-c.sent+max_frame+3>max_out)return false;
        #if defined(APEX_SEQUENCED) || defined(APEX_COMMITTED)
        V reply=journal_.execute(c.owner,b,[this](N owner,const V& request){return apply(owner,request);},[this](U seq){if(crash_input_at_&&seq==crash_input_at_)::kill(::getpid(),SIGKILL);});
#else
        V reply=apply(c.owner,b);
        journal_.append(c.owner,b,reply);
#endif
#ifdef APEX_REPLICA
        if(role_==Role::Primary){
#ifdef APEX_FENCED
            if(const char* v=std::getenv("APEX_TEST_STOP_BEFORE_REPLICA");v&&std::to_string(journal_.count())==v)::raise(SIGSTOP);
#endif
            replica_crash("APEX_TEST_CRASH_BEFORE_REPLICA",journal_.count());replica_.replicate(journal_.count(),c.owner,b,reply);replica_crash("APEX_TEST_CRASH_AFTER_REPLICA",journal_.count());
#ifdef APEX_FENCED
            if(const char* v=std::getenv("APEX_TEST_STOP_AFTER_REPLICA");v&&std::to_string(journal_.count())==v)::raise(SIGSTOP);
#endif
        }
#endif
#ifdef APEX_SOUP
        if(feed_socket_.enabled())feed_socket_.publish(feed_packets_);
        // Never publish on standby apply/recovery; only the committed active path reaches here.
        for(const auto& report:output_.batch())for(auto& target:clients_){
            if(target.closing||!target.output_mode||(target.output_mode==1&&target.owner!=report.owner))continue;
            V bytes;if(target.output_mode==2)put(bytes,report.owner,4);bytes.insert(bytes.end(),report.bytes.begin(),report.bytes.end());
            if(!enqueue(target,frame(persistent_lab::soup::raw_data(bytes))))target.closing=true;
        }
#endif
        if(crash_at_&&journal_.count()==crash_at_)::kill(::getpid(),SIGKILL);
#ifdef APEX_SNAPSHOT
        if(snapshot_every_&&journal_.count()%snapshot_every_==0)checkpoint();
#endif
#ifdef APEX_SOUP
        if(c.output_mode==1)return !c.closing;
        if(c.soup)return enqueue(c,frame(persistent_lab::soup::data(reply)));
#endif
        return enqueue(c,reply);
    }
    V apply(N owner,const V& b){
        auto& s=sessions_.at(owner-1);
#ifdef APEX_SOUP
        std::vector<Order> before;std::optional<bool> replace_buy;
        if(feed_socket_.enabled()||(b.size()>10&&b[10]=='U'))before=book_.snapshot();
        if(b.size()>=15&&b[10]=='U'){const U old=(U{owner}<<32)|be(b,11,4);for(const auto& order:before)if(order.id==old){replace_buy=order.side==Side::Buy;break;}}
#endif
        s.last_reply=persistent_lab::business_reply(gateway_,owner,b,s.next);
#ifdef APEX_SOUP
        if(feed_socket_.enabled())feed_packets_=feed_.build(++feed_command_,before,book_.snapshot(),gateway_.trades());
        output_.build(owner,b,s.last_reply,replace_buy,gateway_.trades());
#endif
        s.last_request=b;++s.next;
#ifdef APEX_SOUP
        s.history.push_back(s.last_reply);if(s.history.size()>64)s.history.pop_front();
#endif
        return s.last_reply;
    }
    bool readable(Client& c){std::uint8_t buf[4096];const auto n=::recv(c.fd,buf,sizeof buf,0);if(n==0)return false;if(n<0)return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;
#ifdef APEX_SOUP
        c.last_rx=std::chrono::steady_clock::now();
#endif
        c.in.insert(c.in.end(),buf,buf+n);std::size_t off=0;while(c.in.size()-off>=2){const auto len=be(c.in,off,2);if(!len||len>max_frame)return false;if(c.in.size()-off<len+2)break;V b(c.in.begin()+static_cast<std::ptrdiff_t>(off+2),c.in.begin()+static_cast<std::ptrdiff_t>(off+2+len));if(!handle(c,b))return false;off+=len+2;}
        c.in.erase(c.in.begin(),c.in.begin()+static_cast<std::ptrdiff_t>(off));return c.in.size()<=max_frame+2;
    }
    bool writable(Client& c){if(c.sent==c.out.size())return true;auto n=::send(c.fd,c.out.data()+c.sent,c.out.size()-c.sent,MSG_NOSIGNAL);if(n<0)return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;if(!n)return false;
#ifdef APEX_SOUP
        c.last_tx=std::chrono::steady_clock::now();
#endif
        c.sent+=static_cast<std::size_t>(n);if(c.sent==c.out.size()){c.out.clear();c.sent=0;}return true;}
    void close_client(std::size_t i){auto& c=clients_[i];
#ifdef APEX_REPLICA
        if(replica_client_==c.fd)replica_client_=-1;
#endif
        if(c.owner){sessions_[c.owner-1].fd=-1;}::close(c.fd);clients_.erase(clients_.begin()+static_cast<std::ptrdiff_t>(i));}
public:
    Server(const std::string& path,U crash_at):journal_(path),crash_at_(crash_at){
        #if defined(APEX_SEQUENCED) || defined(APEX_COMMITTED)
        if(const char* value=std::getenv("APEX_TEST_CRASH_AFTER_INPUT"))crash_input_at_=std::stoull(value);
#endif
#ifdef APEX_SNAPSHOT
        if(const char* value=std::getenv("APEX_SNAPSHOT_EVERY"))snapshot_every_=std::stoull(value);
        if(!std::getenv("APEX_FULL_REPLAY")){auto n=journal_.restore_snapshot([this](U seq,const V& b){restore_state(seq,b);});std::cerr<<"SNAPSHOT restored="<<n<<'\n';}
#endif
#ifdef APEX_SOUP
        if(const char* port=std::getenv("APEX_MOLD_PORT")){std::size_t n=0;auto value=std::stoul(port,&n);if(n!=std::string(port).size()||!value||value>65535)throw std::runtime_error("invalid Mold UDP port");feed_socket_.configure(static_cast<unsigned>(value));}
#endif
        journal_.recover([this](N owner,const V& b){return apply(owner,b);});
        if(!gateway_.check())throw std::runtime_error("recovered invariants failed");
#ifdef APEX_REPLICA
        const char* role=std::getenv("APEX_REPLICA_ROLE");
        if(!role)throw std::runtime_error("explicit replica role required");
        if(std::string(role)=="primary"){
            role_=Role::Primary;const char* port=std::getenv("APEX_REPLICA_PORT");if(!port)throw std::runtime_error("replica port required");std::size_t n=0;auto value=std::stoul(port,&n);if(n!=std::string(port).size()||!value||value>65535)throw std::runtime_error("invalid replica port");replica_.connect_to(static_cast<unsigned>(value),journal_.count(),journal_.committed_fingerprint());
        }else if(std::string(role)!="standby")throw std::runtime_error("invalid replica role");
#endif
        std::cout<<"RECOVERED "<<journal_.count()<<std::endl;
    }
    ~Server(){for(auto& c:clients_)::close(c.fd);if(listener_>=0)::close(listener_);}
    void run(unsigned port){listener_=::socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);if(listener_<0)throw std::runtime_error("socket");sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(static_cast<std::uint16_t>(port));addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(::bind(listener_,reinterpret_cast<sockaddr*>(&addr),sizeof addr)||::listen(listener_,32))throw std::runtime_error("bind/listen");socklen_t sz=sizeof addr;if(::getsockname(listener_,reinterpret_cast<sockaddr*>(&addr),&sz))throw std::runtime_error("getsockname");std::cout<<"PORT "<<ntohs(addr.sin_port)<<std::endl;
        while(!stop){
#ifdef APEX_REPLICA
            if(promote_requested&&role_==Role::Standby){
                promote_requested=0;
#ifdef APEX_FENCED
                if(fence_.promote()){
#endif
                while(!clients_.empty()){close_client(clients_.size()-1);}
                role_=Role::Promoted;std::cout<<"PROMOTED "<<journal_.count()<<std::endl;
#ifdef APEX_FENCED
                }else std::cout<<"PROMOTION_REFUSED"<<std::endl;
#endif
            }
#ifdef APEX_FENCED
            fence_.heartbeat();
#endif
#endif
#ifdef APEX_SOUP
            if(feed_socket_.enabled()&&role_!=Role::Standby)feed_socket_.service(feed_);
#endif
            std::vector<pollfd> fds{{listener_,POLLIN,0}};for(auto& c:clients_)fds.push_back({c.fd,static_cast<short>(POLLIN|(c.sent<c.out.size()?POLLOUT:0)),0});const int n=::poll(fds.data(),fds.size(),100);if(n<0){if(errno==EINTR)continue;throw std::runtime_error("poll");}
            for(std::size_t i=clients_.size();i>0;--i){auto ev=fds[i].revents;auto& c=clients_[i-1];if((ev&(POLLERR|POLLNVAL))||((ev&(POLLIN|POLLHUP))&&!readable(c))||((ev&POLLOUT)&&!writable(c))){close_client(i-1);continue;}
#ifdef APEX_SOUP
                if(c.soup){auto now=std::chrono::steady_clock::now();if((c.closing&&c.out.empty())||now-c.last_rx>std::chrono::seconds(15)){close_client(i-1);continue;}
                    if((c.owner||c.output_mode==2)&&!c.closing&&c.out.empty()&&now-c.last_tx>=std::chrono::seconds(1)&&!enqueue(c,frame(V{'H'}))){close_client(i-1);continue;}}
#endif
            }
            if(fds[0].revents&POLLIN){for(unsigned j=0;j<max_clients;++j){int fd=::accept4(listener_,nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC);if(fd<0){if(errno==EINTR)continue;break;}if(clients_.size()==max_clients)::close(fd);else {int one=1;::setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one);clients_.emplace_back(fd);}}}
        }if(!gateway_.check())throw std::logic_error("final invariants");
#ifdef APEX_SNAPSHOT
        checkpoint();
#endif
#ifdef APEX_SOUP
        if(feed_socket_.enabled())std::cerr<<"MOLD send failures="<<feed_socket_.failures()<<'\n';
#endif
        std::cout<<"FINAL invariants=ok\n";
    }
};
}
int main(int argc,char** argv){try{if(argc!=3&&argc!=4)throw std::invalid_argument("usage: apex_persistent_session_lab PORT JOURNAL [CRASH_AFTER_SYNC_RECORD]");std::size_t n=0;auto port=std::stoul(argv[1],&n);if(n!=std::string(argv[1]).size()||port>65535)throw std::invalid_argument("port");
#ifdef APEX_REPLICA
std::signal(SIGUSR1,on_promote);
#endif
std::signal(SIGTERM,on_signal);std::signal(SIGINT,on_signal);Server s(argv[2],argc==4?std::stoull(argv[3]):0);s.run(static_cast<unsigned>(port));return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
