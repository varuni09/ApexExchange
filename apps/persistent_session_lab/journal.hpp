#pragma once
#include <array>
#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fcntl.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
namespace persistent_lab {
using Bytes=std::vector<std::uint8_t>;
inline std::uint32_t crc(const std::uint8_t* p,std::size_t n){std::uint32_t c=~0u;for(std::size_t i=0;i<n;++i){c^=p[i];for(int j=0;j<8;++j)c=(c>>1)^((0u-(c&1u))&0xedb88320u);}return ~c;}
inline void store(std::uint8_t* p,std::uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[n-1-i]=static_cast<std::uint8_t>(v>>(8*i));}
inline std::uint64_t load(const std::uint8_t* p,unsigned n){std::uint64_t v=0;for(unsigned i=0;i<n;++i)v=(v<<8)|p[i];return v;}
class Journal {
    int fd_=-1;std::uint64_t count_=0; static constexpr std::size_t size_=82;
    using Record=std::array<std::uint8_t,size_>;
    static void require(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
    void sync(){int r;do{r=::fdatasync(fd_);}while(r<0&&errno==EINTR);require(r==0,"journal sync failed");}
public:
    explicit Journal(const std::filesystem::path& path){
        fd_=::open(path.c_str(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);require(fd_>=0,"journal open failed");
        try{struct stat st{};require(::fstat(fd_,&st)==0&&S_ISREG(st.st_mode),"journal must be regular file");require(::flock(fd_,LOCK_EX|LOCK_NB)==0,"journal already locked");
            if(st.st_size>0){std::array<std::uint8_t,4> m{},expected{};store(expected.data(),0x41505831u,4);ssize_t n;do{n=::pread(fd_,m.data(),m.size(),0);}while(n<0&&errno==EINTR);require(n>0&&std::equal(m.begin(),m.begin()+n,expected.begin()),"journal incompatible format");}
            auto dir=path.parent_path();if(dir.empty())dir=".";int d=::open(dir.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);require(d>=0,"directory open failed");int r;do{r=::fsync(d);}while(r<0&&errno==EINTR);::close(d);require(r==0,"directory sync failed");
        }catch(...){::close(fd_);throw;}
    }
    Journal(const Journal&)=delete;Journal& operator=(const Journal&)=delete;
    ~Journal(){if(fd_>=0)::close(fd_);}
    std::uint64_t count()const{return count_;}
    template<class Apply>void recover(Apply apply){
        for(;;){Record b{};std::size_t n=0;while(n<b.size()){auto r=::read(fd_,b.data()+n,b.size()-n);if(r<0&&errno==EINTR)continue;require(r>=0,"journal read failed");if(r==0)break;n+=static_cast<std::size_t>(r);}
            if(n==0)break;
            if(n<b.size()){require(::ftruncate(fd_,static_cast<off_t>(count_*size_))==0,"truncate incomplete tail failed");break;}
            require(load(b.data(),4)==0x41505831u&&load(b.data()+4,8)==count_+1&&load(b.data()+78,4)==crc(b.data(),78),"journal corruption or incompatible version");
            auto owner=load(b.data()+12,4);auto len=b[16];require(owner>=1&&owner<=8&&len>=11&&len<=57,"journal invalid request");
            Bytes request(b.begin()+17,b.begin()+17+len);auto reply=apply(static_cast<std::uint32_t>(owner),request);require(load(b.data()+74,4)==crc(reply.data(),reply.size()),"journal replay reply mismatch");++count_;
        }
        require(::lseek(fd_,0,SEEK_END)>=0,"journal seek failed");sync();
    }
    void append(std::uint32_t owner,const Bytes& request,const Bytes& reply){
        require(request.size()>=11&&request.size()<=57,"invalid journal request size");Record b{};store(b.data(),0x41505831u,4);store(b.data()+4,count_+1,8);store(b.data()+12,owner,4);b[16]=static_cast<std::uint8_t>(request.size());for(std::size_t i=0;i<request.size();++i)b[17+i]=request[i];store(b.data()+74,crc(reply.data(),reply.size()),4);store(b.data()+78,crc(b.data(),78),4);
        std::size_t n=0;while(n<b.size()){auto r=::write(fd_,b.data()+n,b.size()-n);if(r<0&&errno==EINTR)continue;require(r>0,"journal write failed");n+=static_cast<std::size_t>(r);}sync();++count_;
    }
};
}
