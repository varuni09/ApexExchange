#include "probe.hpp"
#include <cstdlib>
#include <new>
namespace {
thread_local bool enabled=false;
thread_local audit::Counts counts{};
void* allocate(std::size_t n, std::size_t alignment=0) {
    if(enabled){ ++counts.calls; counts.bytes+=n; }
    for(;;){
        void* p=nullptr;
        if(alignment){ if(posix_memalign(&p,alignment,n?n:1)!=0) p=nullptr; }
        else p=std::malloc(n?n:1);
        if(p) return p;
        auto h=std::get_new_handler(); if(!h) throw std::bad_alloc(); h();
    }
}
void release(void* p) noexcept { if(p&&enabled) ++counts.frees; std::free(p); }
}
void audit::start() noexcept { counts={}; enabled=true; }
audit::Counts audit::stop() noexcept { enabled=false; return counts; }
void* operator new(std::size_t n){return allocate(n);}
void* operator new[](std::size_t n){return allocate(n);}
void* operator new(std::size_t n,std::align_val_t a){return allocate(n,static_cast<std::size_t>(a));}
void* operator new[](std::size_t n,std::align_val_t a){return allocate(n,static_cast<std::size_t>(a));}
void* operator new(std::size_t n,const std::nothrow_t&) noexcept {try{return allocate(n);}catch(...){return nullptr;}}
void* operator new[](std::size_t n,const std::nothrow_t&) noexcept {try{return allocate(n);}catch(...){return nullptr;}}
void* operator new(std::size_t n,std::align_val_t a,const std::nothrow_t&) noexcept {try{return allocate(n,static_cast<std::size_t>(a));}catch(...){return nullptr;}}
void* operator new[](std::size_t n,std::align_val_t a,const std::nothrow_t&) noexcept {try{return allocate(n,static_cast<std::size_t>(a));}catch(...){return nullptr;}}
void operator delete(void* p) noexcept {release(p);}
void operator delete[](void* p) noexcept {release(p);}
void operator delete(void* p,std::size_t) noexcept {release(p);}
void operator delete[](void* p,std::size_t) noexcept {release(p);}
void operator delete(void* p,std::align_val_t) noexcept {release(p);}
void operator delete[](void* p,std::align_val_t) noexcept {release(p);}
void operator delete(void* p,std::size_t,std::align_val_t) noexcept {release(p);}
void operator delete[](void* p,std::size_t,std::align_val_t) noexcept {release(p);}
void operator delete(void* p,const std::nothrow_t&) noexcept {release(p);}
void operator delete[](void* p,const std::nothrow_t&) noexcept {release(p);}
void operator delete(void* p,std::align_val_t,const std::nothrow_t&) noexcept {release(p);}
void operator delete[](void* p,std::align_val_t,const std::nothrow_t&) noexcept {release(p);}
