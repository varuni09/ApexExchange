#pragma once
#include "journal.hpp" // CRC and endian helpers; legacy format remains separate.
#include <limits>
#include <algorithm>
#include <cstdlib>
#include <signal.h>
#include <string>
namespace persistent_lab {
// Two records per global sequence: durable input, then durable exact output.
// A complete input without its output is an irrevocable intent, replayed on startup.
class CommittedJournal {
    int fd_=-1;
    std::uint64_t count_=0, committed_=0;
    off_t committed_end_=0;
    std::filesystem::path marker_, dir_;
    using Marker=std::array<std::uint8_t,24>;
    static constexpr std::uint32_t marker_magic_=0x41574331u;
    static void crash_point(const char* name,std::uint64_t seq){
        const char* v=std::getenv(name);if(v&&std::to_string(seq)==v)::kill(::getpid(),SIGKILL);
    }
    static void sync_file(int fd){int r;do{r=::fsync(fd);}while(r<0&&errno==EINTR);require(r==0,"watermark fsync failed");}
    void sync_dir(){int d=::open(dir_.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);require(d>=0,"watermark directory open failed");try{sync_file(d);}catch(...){::close(d);throw;}::close(d);}
    void publish(std::uint64_t seq,off_t end){
        require(end>=0&&seq>=committed_&&end>=committed_end_,"watermark regression");
        Marker b{};store(b.data(),marker_magic_,4);store(b.data()+4,seq,8);store(b.data()+12,static_cast<std::uint64_t>(end),8);store(b.data()+20,crc(b.data(),20),4);
        std::string tmp=marker_.string()+".tmp.XXXXXX";
        int f=::mkstemp(tmp.data());require(f>=0,"watermark temporary open failed");
        try{
            std::size_t n=0;while(n<b.size()){auto w=::write(f,b.data()+n,b.size()-n);if(w<0&&errno==EINTR)continue;require(w>0,"watermark write failed");n+=static_cast<std::size_t>(w);}
            sync_file(f);int rc=::close(f);f=-1;require(rc==0,"watermark close failed");
            crash_point("APEX_TEST_CRASH_BEFORE_WATERMARK_RENAME",seq);
            require(::rename(tmp.c_str(),marker_.c_str())==0,"watermark rename failed");
            crash_point("APEX_TEST_CRASH_AFTER_WATERMARK_RENAME",seq);
            sync_dir();
        }catch(...){if(f>=0)::close(f);::unlink(tmp.c_str());throw;}
        committed_=seq;committed_end_=end;
    }
    void load_marker(){
        int f=::open(marker_.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);require(f>=0,"commit watermark missing or inaccessible");
        Marker b{};
        try{
            struct stat st{};require(::fstat(f,&st)==0&&S_ISREG(st.st_mode)&&st.st_size==static_cast<off_t>(b.size()),"invalid watermark size/type");
            std::size_t n=0;while(n<b.size()){auto r=::read(f,b.data()+n,b.size()-n);if(r<0&&errno==EINTR)continue;require(r>0,"watermark read failed");n+=static_cast<std::size_t>(r);}
            require(load(b.data(),4)==marker_magic_&&load(b.data()+20,4)==crc(b.data(),20),"watermark CRC or format mismatch");
            committed_=load(b.data()+4,8);auto end=load(b.data()+12,8);require(end<=static_cast<std::uint64_t>(std::numeric_limits<off_t>::max()),"watermark offset overflow");committed_end_=static_cast<off_t>(end);
            require((committed_==0)==(committed_end_==0),"watermark inconsistent");
        }catch(...){::close(f);throw;}::close(f);
    }
    off_t position(){auto p=::lseek(fd_,0,SEEK_CUR);require(p>=0,"sequencer seek failed");return p;}

    // Hash the raw prefix without changing the append cursor. Non-cryptographic binding.
    std::uint64_t prefix_hash(off_t end){
        std::array<std::uint8_t,65536> b{};std::uint64_t hash=14695981039346656037ULL;
        for(off_t pos=0;pos<end;){const auto len=static_cast<std::size_t>(std::min<off_t>(end-pos,static_cast<off_t>(b.size())));auto n=::pread(fd_,b.data(),len,pos);if(n<0&&errno==EINTR)continue;require(n>0,"snapshot prefix read failed");for(ssize_t i=0;i<n;++i){hash^=b[static_cast<std::size_t>(i)];hash*=1099511628211ULL;}pos+=n;}return hash;
    }
    std::filesystem::path snapshot_path()const{return marker_.string()+".snapshot";}
    static constexpr std::uint32_t magic_=0x41505833u;
    static constexpr std::size_t header_=17, max_payload_=8194;
    struct Record { std::uint8_t kind=0; std::uint64_t seq=0; Bytes payload; };
    static void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
    void sync(){int r;do{r=::fdatasync(fd_);}while(r<0&&errno==EINTR);require(r==0,"sequencer sync failed");}
    std::size_t read_some(std::uint8_t* p,std::size_t size){std::size_t n=0;while(n<size){auto r=::read(fd_,p+n,size-n);if(r<0&&errno==EINTR)continue;require(r>=0,"sequencer read failed");if(!r)break;n+=static_cast<std::size_t>(r);}return n;}
    void truncate(off_t pos){require(pos>=committed_end_,"incomplete committed journal prefix");require(::ftruncate(fd_,pos)==0,"sequencer truncate failed");require(::lseek(fd_,pos,SEEK_SET)==pos,"sequencer seek failed");sync();}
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
        const auto len=payload.size();
        // Bound the payload explicitly before computing offsets. A fixed buffer
        // also avoids optimizer-dependent vector destination-size inference.
        if(len>max_payload_ || !((kind==1&&len>=15&&len<=61)||(kind==2&&len>=2)))
            throw std::runtime_error("sequencer record size");
        std::array<std::uint8_t,header_+max_payload_+4> record{};
        const auto crc_offset=header_+len;
        const auto size=crc_offset+4;
        store(record.data(),magic_,4);record[4]=kind;
        store(record.data()+5,seq,8);store(record.data()+13,len,4);
        for(std::size_t i=0;i<len;++i)record[header_+i]=payload[i];
        store(record.data()+crc_offset,crc(record.data(),crc_offset),4);
        std::size_t n=0;while(n<size){auto w=::write(fd_,record.data()+n,size-n);if(w<0&&errno==EINTR)continue;require(w>0,"sequencer write failed");n+=static_cast<std::size_t>(w);}sync();
    }
    template<class Apply> static Bytes apply_input(const Record& r,Apply& apply){
        const auto owner=load(r.payload.data(),4);require(owner>=1&&owner<=8,"sequencer owner invalid");
        return apply(static_cast<std::uint32_t>(owner),Bytes(r.payload.begin()+4,r.payload.end()));
    }
public:
    explicit CommittedJournal(const std::filesystem::path& path){
        marker_=path.string()+".commit";dir_=path.parent_path();if(dir_.empty())dir_=".";
        fd_=::open(path.c_str(),O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        bool fresh=false;
        if(fd_<0&&errno==ENOENT){struct stat marker_stat{};require(::lstat(marker_.c_str(),&marker_stat)<0&&errno==ENOENT,"journal missing but watermark exists or is inaccessible");fd_=::open(path.c_str(),O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);fresh=true;}
        require(fd_>=0,"sequencer open failed");
        try{struct stat st{};require(::fstat(fd_,&st)==0&&S_ISREG(st.st_mode),"sequencer requires regular file");require(::flock(fd_,LOCK_EX|LOCK_NB)==0,"sequencer already locked");if(fresh){sync();sync_dir();publish(0,0);}else load_marker();
            require(st.st_size>=committed_end_,"acknowledged journal prefix missing");
            // Refuse even a partial legacy record rather than reinterpret/truncate it.
            if(st.st_size>0){std::array<std::uint8_t,4> m{};const auto n=read_some(m.data(),m.size());std::array<std::uint8_t,4> expected{};store(expected.data(),magic_,4);require(std::equal(m.begin(),m.begin()+n,expected.begin()),"sequencer incompatible journal");require(::lseek(fd_,0,SEEK_SET)==0,"sequencer seek failed");}
        }catch(...){::close(fd_);throw;}
    }
    CommittedJournal(const CommittedJournal&)=delete;CommittedJournal& operator=(const CommittedJournal&)=delete;
    ~CommittedJournal(){if(fd_>=0)::close(fd_);}
    std::uint64_t count()const{return count_;}
    std::uint64_t committed_fingerprint(){require(count_==committed_,"not committed");return prefix_hash(committed_end_);}
    // Snapshot format is distinct from APX3 journal records; no log deletion.
    template<class Restore>std::uint64_t restore_snapshot(Restore restore){
        auto path=snapshot_path();int f=::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if(f<0&&errno==ENOENT)return 0;
        require(f>=0,"snapshot open failed");Bytes b;
        try{struct stat st{};require(::fstat(f,&st)==0&&S_ISREG(st.st_mode)&&st.st_size>=32&&st.st_size<=131072,"snapshot size/type");b.resize(static_cast<std::size_t>(st.st_size));std::size_t n=0;while(n<b.size()){auto r=::read(f,b.data()+n,b.size()-n);if(r<0&&errno==EINTR)continue;require(r>0,"snapshot read failed");n+=static_cast<std::size_t>(r);}}catch(...){::close(f);throw;}::close(f);
        require(load(b.data(),4)==0x41505331u&&load(b.data()+b.size()-4,4)==crc(b.data(),b.size()-4),"snapshot format/CRC");
        auto seq=load(b.data()+4,8),offset=load(b.data()+12,8);require(seq>0&&seq<=committed_&&offset>0&&offset<=static_cast<std::uint64_t>(committed_end_),"snapshot ahead of commit");
        auto end=static_cast<off_t>(offset);require((seq==committed_)==(end==committed_end_),"snapshot boundary mismatch");
        require(prefix_hash(end)==load(b.data()+20,8),"snapshot journal prefix mismatch");
        restore(seq,Bytes(b.begin()+28,b.end()-4));require(::lseek(fd_,end,SEEK_SET)==end,"snapshot seek failed");count_=seq;return seq;
    }
    void save_snapshot(const Bytes& payload){
        if(!count_)return;
        require(count_==committed_&&position()==committed_end_&&payload.size()<=131040,"snapshot not at committed boundary/too large");
        Bytes b(28);store(b.data(),0x41505331u,4);store(b.data()+4,count_,8);store(b.data()+12,static_cast<std::uint64_t>(committed_end_),8);store(b.data()+20,prefix_hash(committed_end_),8);b.insert(b.end(),payload.begin(),payload.end());auto checksum=crc(b.data(),b.size());auto n=b.size();b.resize(n+4);store(b.data()+n,checksum,4);
        auto path=snapshot_path();std::string tmp=path.string()+".tmp.XXXXXX";int f=::mkstemp(tmp.data());require(f>=0,"snapshot temporary open failed");
        try{std::size_t pos=0;while(pos<b.size()){auto w=::write(f,b.data()+pos,b.size()-pos);if(w<0&&errno==EINTR)continue;require(w>0,"snapshot write failed");pos+=static_cast<std::size_t>(w);}sync_file(f);int rc=::close(f);f=-1;require(rc==0,"snapshot close failed");crash_point("APEX_TEST_CRASH_BEFORE_SNAPSHOT_RENAME",count_);require(::rename(tmp.c_str(),path.c_str())==0,"snapshot rename failed");crash_point("APEX_TEST_CRASH_AFTER_SNAPSHOT_RENAME",count_);sync_dir();}catch(...){if(f>=0)::close(f);::unlink(tmp.c_str());throw;}
    }
    template<class Apply>void recover(Apply apply){
        Record input,output;
        const auto required_count=committed_;const auto required_end=committed_end_;
        while(read_record(input)){
            require(input.kind==1&&count_!=std::numeric_limits<std::uint64_t>::max()&&input.seq==count_+1,"sequencer input order invalid");
            sync();auto reply=apply_input(input,apply);
            if(read_record(output)){require(output.kind==2&&output.seq==input.seq&&output.payload==reply,"sequencer exact reply mismatch");}
            else {require(input.seq>required_count,"committed output missing");write_record(2,input.seq,reply);}
            ++count_;
            const auto end=position();
            if(count_<required_count)require(end<required_end,"watermark boundary mismatch");
            if(count_==required_count)require(end==required_end,"watermark boundary mismatch");
            if(count_>required_count)require(end>required_end,"watermark boundary mismatch");
        }
        require(count_>=required_count,"committed sequence missing");
        sync();if(count_>required_count)publish(count_,position());
    }
    template<class Apply,class AfterInput>Bytes execute(std::uint32_t owner,const Bytes& request,Apply apply,AfterInput after_input){
        require(owner>=1&&owner<=8&&request.size()>=11&&request.size()<=57&&count_!=std::numeric_limits<std::uint64_t>::max(),"sequencer invalid input");
        Bytes input(4);store(input.data(),owner,4);input.insert(input.end(),request.begin(),request.end());
        const auto seq=count_+1;write_record(1,seq,input);after_input(seq);
        auto reply=apply(owner,request);write_record(2,seq,reply);crash_point("APEX_TEST_CRASH_BEFORE_WATERMARK",seq);publish(seq,position());++count_;return reply;
    }
};
}
