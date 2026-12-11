#include "../ouch_gateway_lab/gateway.hpp"
#include "journal.hpp"
#ifdef APEX_COMMITTED
#include "committed_journal.hpp"
#elif defined(APEX_SEQUENCED)
#include "sequenced_journal.hpp"
#endif
#include <arpa/inet.h>
#include <poll.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
using namespace apex;
using namespace apex::ouch_lab;
using V=std::vector<std::uint8_t>;
namespace {
volatile std::sig_atomic_t stop=0;
void on_signal(int){stop=1;}
constexpr std::size_t max_frame=8192,max_out=65536,max_clients=32,accounts=8;
void put(V& v,U n,unsigned bytes){for(unsigned i=bytes;i>0;--i)v.push_back(static_cast<std::uint8_t>(n>>((i-1)*8)));}
V frame(const V& body){if(body.empty()||body.size()>max_frame)throw std::logic_error("frame size");V v;v.reserve(body.size()+2);put(v,body.size(),2);v.insert(v.end(),body.begin(),body.end());return v;}
struct Session {U next=1;int fd=-1;V last_request,last_reply;};
struct Client {int fd;N owner=0;V in,out;std::size_t sent=0;explicit Client(int f):fd(f){in.reserve(max_frame+2);}};
class Server {
    OrderBook book_{256}; Gateway<> gateway_{book_,std::vector<Limits>(accounts),256};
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
    std::array<Session,accounts> sessions_{};std::vector<Client> clients_;int listener_=-1;
    bool enqueue(Client& c,const V& v){if(c.out.size()-c.sent+v.size()>max_out)return false;if(c.sent){c.out.erase(c.out.begin(),c.out.begin()+static_cast<std::ptrdiff_t>(c.sent));c.sent=0;}c.out.insert(c.out.end(),v.begin(),v.end());return true;}
    bool error(Client& c,unsigned code,U expected=0){V b{'E',static_cast<std::uint8_t>(code)};put(b,expected,8);return enqueue(c,frame(b));}
    bool handle(Client& c,const V& b){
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
        auto& s=sessions_[c.owner-1];const U seq=be(b,1,8);
        if(s.next>1&&seq==s.next-1){if(b!=s.last_request)return error(c,5,s.next);return enqueue(c,s.last_reply);}
        if(seq!=s.next||s.next==std::numeric_limits<U>::max())return error(c,6,s.next);
        const auto flags=b[9];if((flags&~7u)||(flags&3u)==3)return error(c,4,s.next);
        // Reserve output capacity before applying; if slow consumer, disconnect without consuming sequence.
        if(c.out.size()-c.sent+max_frame+2>max_out)return false;
        #if defined(APEX_SEQUENCED) || defined(APEX_COMMITTED)
        V reply=journal_.execute(c.owner,b,[this](N owner,const V& request){return apply(owner,request);},[this](U seq){if(crash_input_at_&&seq==crash_input_at_)::kill(::getpid(),SIGKILL);});
#else
        V reply=apply(c.owner,b);
        journal_.append(c.owner,b,reply);
#endif
        if(crash_at_&&journal_.count()==crash_at_)::kill(::getpid(),SIGKILL);
        return enqueue(c,reply);
    }
    V apply(N owner,const V& b){
        auto& s=sessions_.at(owner-1);
        if(b.size()<11||b.size()>57||b[0]!='C'||be(b,1,8)!=s.next||s.next==std::numeric_limits<U>::max())throw std::runtime_error("invalid journal sequence");
        const U seq=s.next;const auto flags=b[9];if((flags&~7u)||(flags&3u)==3)throw std::runtime_error("invalid journal flags");
        Policy p{static_cast<ExecutionMode>(flags&3u),bool(flags&4u)};
        const auto r=gateway_.handle(owner,Bytes(b.data()+10,b.size()-10),p);
        const auto& trades=gateway_.trades();V reply{'R'};put(reply,seq,8);put(reply,static_cast<unsigned>(r.code),2);put(reply,r.id,8);put(reply,r.filled,4);put(reply,r.resting,4);put(reply,r.cancelled,4);put(reply,trades.size(),2);
        for(const auto& t:trades){put(reply,t.buy_order_id,8);put(reply,t.sell_order_id,8);put(reply,static_cast<U>(t.price),8);put(reply,t.quantity,4);}
        s.last_request=b;s.last_reply=frame(reply);++s.next;
        return s.last_reply;
    }
    bool readable(Client& c){std::uint8_t buf[4096];const auto n=::recv(c.fd,buf,sizeof buf,0);if(n==0)return false;if(n<0)return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;
        c.in.insert(c.in.end(),buf,buf+n);std::size_t off=0;while(c.in.size()-off>=2){const auto len=be(c.in,off,2);if(!len||len>max_frame)return false;if(c.in.size()-off<len+2)break;V b(c.in.begin()+static_cast<std::ptrdiff_t>(off+2),c.in.begin()+static_cast<std::ptrdiff_t>(off+2+len));if(!handle(c,b))return false;off+=len+2;}
        c.in.erase(c.in.begin(),c.in.begin()+static_cast<std::ptrdiff_t>(off));return c.in.size()<=max_frame+2;
    }
    bool writable(Client& c){if(c.sent==c.out.size())return true;auto n=::send(c.fd,c.out.data()+c.sent,c.out.size()-c.sent,MSG_NOSIGNAL);if(n<0)return errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR;if(!n)return false;c.sent+=static_cast<std::size_t>(n);if(c.sent==c.out.size()){c.out.clear();c.sent=0;}return true;}
    void close_client(std::size_t i){auto& c=clients_[i];if(c.owner)sessions_[c.owner-1].fd=-1;::close(c.fd);clients_.erase(clients_.begin()+static_cast<std::ptrdiff_t>(i));}
public:
    Server(const std::string& path,U crash_at):journal_(path),crash_at_(crash_at){
        #if defined(APEX_SEQUENCED) || defined(APEX_COMMITTED)
        if(const char* value=std::getenv("APEX_TEST_CRASH_AFTER_INPUT"))crash_input_at_=std::stoull(value);
#endif
        journal_.recover([this](N owner,const V& b){return apply(owner,b);});
        if(!gateway_.check())throw std::runtime_error("recovered invariants failed");
        std::cout<<"RECOVERED "<<journal_.count()<<std::endl;
    }
    ~Server(){for(auto& c:clients_)::close(c.fd);if(listener_>=0)::close(listener_);}
    void run(unsigned port){listener_=::socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);if(listener_<0)throw std::runtime_error("socket");sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(static_cast<std::uint16_t>(port));addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(::bind(listener_,reinterpret_cast<sockaddr*>(&addr),sizeof addr)||::listen(listener_,32))throw std::runtime_error("bind/listen");socklen_t sz=sizeof addr;if(::getsockname(listener_,reinterpret_cast<sockaddr*>(&addr),&sz))throw std::runtime_error("getsockname");std::cout<<"PORT "<<ntohs(addr.sin_port)<<std::endl;
        while(!stop){std::vector<pollfd> fds{{listener_,POLLIN,0}};for(auto& c:clients_)fds.push_back({c.fd,static_cast<short>(POLLIN|(c.sent<c.out.size()?POLLOUT:0)),0});const int n=::poll(fds.data(),fds.size(),100);if(n<0){if(errno==EINTR)continue;throw std::runtime_error("poll");}
            for(std::size_t i=clients_.size();i>0;--i){auto ev=fds[i].revents;auto& c=clients_[i-1];if((ev&(POLLERR|POLLNVAL))||((ev&(POLLIN|POLLHUP))&&!readable(c))||((ev&POLLOUT)&&!writable(c)))close_client(i-1);}
            if(fds[0].revents&POLLIN){for(unsigned j=0;j<max_clients;++j){int fd=::accept4(listener_,nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC);if(fd<0){if(errno==EINTR)continue;break;}if(clients_.size()==max_clients)::close(fd);else {int one=1;::setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one);clients_.emplace_back(fd);}}}
        }if(!gateway_.check())throw std::logic_error("final invariants");std::cout<<"FINAL invariants=ok\n";
    }
};
}
int main(int argc,char** argv){try{if(argc!=3&&argc!=4)throw std::invalid_argument("usage: apex_persistent_session_lab PORT JOURNAL [CRASH_AFTER_SYNC_RECORD]");std::size_t n=0;auto port=std::stoul(argv[1],&n);if(n!=std::string(argv[1]).size()||port>65535)throw std::invalid_argument("port");std::signal(SIGTERM,on_signal);std::signal(SIGINT,on_signal);Server s(argv[2],argc==4?std::stoull(argv[3]):0);s.run(static_cast<unsigned>(port));return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
