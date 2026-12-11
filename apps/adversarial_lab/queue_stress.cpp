#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>
using U=std::uint64_t;
#include "ring_under_test.hpp"
int main(){for(std::size_t cap:{1,2,64}){Ring r(cap);constexpr std::size_t n=100000;std::thread p([&]{for(std::size_t i=0;i<n;++i){U d;while(!r.push(i,d))std::this_thread::yield();}});for(std::size_t i=0;i<n;++i){std::size_t x;while(!r.pop(x))std::this_thread::yield();if(x!=i)std::abort();}p.join();std::cout<<"PASS exact Ring cap="<<cap<<" FIFO="<<n<<'\n';}}
