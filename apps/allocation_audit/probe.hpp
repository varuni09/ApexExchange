#pragma once
#include <cstdint>
namespace audit {
struct Counts { std::uint64_t calls{}, bytes{}, frees{}; };
void start() noexcept;
Counts stop() noexcept;
class Scope {
    bool active_=true;
public:
    Scope() noexcept { start(); }
    Scope(const Scope&)=delete;
    ~Scope(){ if(active_) stop(); }
    Counts finish() noexcept { active_=false; return stop(); }
};
}
