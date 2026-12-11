#pragma once
#include "journal.hpp" // CRC and endian helpers; legacy format remains separate.
#include <limits>
#include <algorithm>
namespace persistent_lab {
// Two records per global sequence: durable input, then durable exact output.
// A complete input without its output is an irrevocable intent, replayed on startup.
class SequencedJournal {
    int fd_=-1;
    std::uint64_t count_=0;
    static constexpr std::uint32_t magic_=0x41505832u;
    static constexpr std::size_t header_=17, max_payload_=8194;
    struct Record { std::uint8_t kind=0; std::uint64_t seq=0; Bytes payload; };
    static void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
    void sync(){int r;do{r=::fdatasync(fd_);}while(r<0&&errno==EINTR);require(r==0,"sequencer sync failed");}
    std::size_t read_some(std::uint8_t* p,std::size_t size){std::size_t n=0;while(n<size){auto r=::read(fd_,p+n,size-n);if(r<0&&errno==EINTR)continue;require(r>=0,"sequencer read failed");if(!r)break;n+=static_cast<std::size_t>(r);}return n;}
    void truncate(off_t pos){require(::ftruncate(fd_,pos)==0,"sequencer truncate failed");require(::lseek(fd_,pos,SEEK_SET)==pos,"sequencer seek failed");sync();}
    bool read_record(Record& r){
        const auto pos=::lseek(fd_,0,SEEK_CUR);require(pos>=0,"sequencer seek failed");
        std::array<std::uint8_t,header_> h{};const auto n=read_some(h.data(),h.size());if(!n)return false;
        if(n<h.size()){truncate(pos);return false;}
        require(load(h.data(),4)==magic_,"sequencer format mismatch");
        r.kind=h[4];r.seq=load(h.data()+5,8);const auto len=load(h.data()+13,4);
        require((r.kind==1&&len>=15&&len<=61)||(r.kind==2&&len>=2&&len<=max_payload_),"sequencer invalid record header");
        Bytes b(h.begin(),h.end());b.resize(header_+static_cast<std::size_t>(len)+4);
        if(read_some(b.data()+header_,static_cast<std::size_t>(len)+4)!=len+4){truncate(pos);return false;}
        require(load(b.data()+header_+len,4)==crc(b.data(),header_+len),"sequencer CRC mismatch");
        r.payload.assign(b.begin()+header_,b.end()-4);return true;
    }
    void write_record(std::uint8_t kind,std::uint64_t seq,const Bytes& payload){
        require((kind==1&&payload.size()>=15&&payload.size()<=61)||(kind==2&&payload.size()>=2&&payload.size()<=max_payload_),"sequencer record size");
        Bytes b(header_+payload.size()+4);store(b.data(),magic_,4);b[4]=kind;store(b.data()+5,seq,8);store(b.data()+13,payload.size(),4);
        std::copy(payload.begin(),payload.end(),b.begin()+header_);store(b.data()+b.size()-4,crc(b.data(),b.size()-4),4);
        std::size_t n=0;while(n<b.size()){auto w=::write(fd_,b.data()+n,b.size()-n);if(w<0&&errno==EINTR)continue;require(w>0,"sequencer write failed");n+=static_cast<std::size_t>(w);}sync();
    }
    template<class Apply> static Bytes apply_input(const Record& r,Apply& apply){
        const auto owner=load(r.payload.data(),4);require(owner>=1&&owner<=8,"sequencer owner invalid");
        return apply(static_cast<std::uint32_t>(owner),Bytes(r.payload.begin()+4,r.payload.end()));
    }
public:
    explicit SequencedJournal(const std::filesystem::path& path){
        fd_=::open(path.c_str(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);require(fd_>=0,"sequencer open failed");
        try{struct stat st{};require(::fstat(fd_,&st)==0&&S_ISREG(st.st_mode),"sequencer requires regular file");require(::flock(fd_,LOCK_EX|LOCK_NB)==0,"sequencer already locked");auto dir=path.parent_path();if(dir.empty())dir=".";int d=::open(dir.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);require(d>=0,"directory open failed");int rc;do{rc=::fsync(d);}while(rc<0&&errno==EINTR);::close(d);require(rc==0,"directory sync failed");
            // Refuse even a partial legacy record rather than reinterpret/truncate it.
            if(st.st_size>0){std::array<std::uint8_t,4> m{};const auto n=read_some(m.data(),m.size());std::array<std::uint8_t,4> expected{};store(expected.data(),magic_,4);require(std::equal(m.begin(),m.begin()+n,expected.begin()),"sequencer incompatible journal");require(::lseek(fd_,0,SEEK_SET)==0,"sequencer seek failed");}
        }catch(...){::close(fd_);throw;}
    }
    SequencedJournal(const SequencedJournal&)=delete;SequencedJournal& operator=(const SequencedJournal&)=delete;
    ~SequencedJournal(){if(fd_>=0)::close(fd_);}
    std::uint64_t count()const{return count_;}
    template<class Apply>void recover(Apply apply){
        Record input,output;
        while(read_record(input)){
            require(input.kind==1&&count_!=std::numeric_limits<std::uint64_t>::max()&&input.seq==count_+1,"sequencer input order invalid");
            // An input visible on recovery becomes durable before execution.
            sync();auto reply=apply_input(input,apply);
            if(read_record(output)){require(output.kind==2&&output.seq==input.seq&&output.payload==reply,"sequencer exact reply mismatch");}
            else {write_record(2,input.seq,reply);}
            ++count_;
        }
        sync();
    }
    template<class Apply,class AfterInput>Bytes execute(std::uint32_t owner,const Bytes& request,Apply apply,AfterInput after_input){
        require(owner>=1&&owner<=8&&request.size()>=11&&request.size()<=57&&count_!=std::numeric_limits<std::uint64_t>::max(),"sequencer invalid input");
        Bytes input(4);store(input.data(),owner,4);input.insert(input.end(),request.begin(),request.end());
        const auto seq=count_+1;write_record(1,seq,input);after_input(seq);
        auto reply=apply(owner,request);write_record(2,seq,reply);++count_;return reply;
    }
};
}
