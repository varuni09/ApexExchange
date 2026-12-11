#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"
#include <algorithm>
#include <atomic>
#include <barrier>
#include <thread>
#include <pthread.h>
#include <sched.h>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
using Ns = std::chrono::nanoseconds;
using U = std::uint64_t;
using apex::testing::Operation;
U number(std::string_view s) {
    U v{}; auto r = std::from_chars(s.data(), s.data()+s.size(), v);
    if (r.ec != std::errc{} || r.ptr != s.data()+s.size()) throw std::runtime_error("invalid integer");
    return v;
}
// Fixed schedule, independent of matching results. Burst: 128 arrivals at 4x
// average rate, followed by an idle interval. All offsets are integer ns.
U offset(U i, U rate, bool burst) {
    if (!burst) return i * 1'000'000'000ULL / rate;
    return ((i / 128) * 512 + i % 128) * 1'000'000'000ULL / (4 * rate);
}
U ns(Clock::duration d) { return static_cast<U>(std::chrono::duration_cast<Ns>(d).count()); }
struct Series {
    std::vector<U> values;
    explicit Series(std::size_t n) : values(n, 0) {}
    void emit(std::ostream& summary, std::ostream& hist, const char* name) {
        std::array<U,65> buckets{};
        for (U v : values) ++buckets[std::bit_width(v)];
        for (std::size_t i=0; i<buckets.size(); ++i) {
            if (!buckets[i]) continue;
            const U lo = i == 0 ? 0 : U{1} << (i-1);
            const U hi = i == 0 ? 0 : i == 64 ? ~U{0} : (U{1} << i)-1;
            hist << name << ',' << lo << ',' << hi << ',' << buckets[i] << '\n';
        }
        std::sort(values.begin(), values.end());
        // Nearest-rank percentile; integer arithmetic, no interpolation.
        for (U p : {5000ULL,9500ULL,9900ULL,9990ULL,9999ULL}) {
            const U rank = (p*values.size()+9999)/10000;
            summary << ',' << values.at(rank-1);
        }
        summary << ',' << values.back();
    }
};
template<class Book>
void apply(Book& book, const Operation& op, bool reuse, std::vector<apex::Trade>& buffer, U& trades) {
    if (op.kind == Operation::Kind::Cancel) { static_cast<void>(book.cancel(op.cancel_id)); }
    else if (reuse) { buffer.clear(); static_cast<void>(book.submit(op.order,buffer)); trades += buffer.size(); }
    else { trades += book.submit(op.order).trades.size(); }
}

// Benchmark-only SPSC ring. Each cursor has a single writer. The release
// publication of head makes the payload visible to the acquiring consumer;
// release of tail prevents the producer from overwriting an unread slot.
class Ring {
    std::vector<U> slots_;
    U mask_;
    alignas(64) std::atomic<U> head_{0};
    alignas(64) std::atomic<U> tail_{0};
public:
    explicit Ring(U cap):slots_(cap),mask_(cap-1) {}
    bool push(U index) {
        const U h=head_.load(std::memory_order_relaxed);
        if (h-tail_.load(std::memory_order_acquire)==slots_.size()) return false;
        slots_[h&mask_]=index;
        head_.store(h+1,std::memory_order_release);
        return true;
    }
    bool pop(U& index) {
        const U t=tail_.load(std::memory_order_relaxed);
        if (t==head_.load(std::memory_order_acquire)) return false;
        index=slots_[t&mask_];
        tail_.store(t+1,std::memory_order_release);
        return true;
    }
};
void ring_test() {
    Ring r(2); U v=0;
    if (r.pop(v)||!r.push(3)||!r.push(4)||r.push(5)||!r.pop(v)||v!=3||
        !r.push(5)||!r.pop(v)||v!=4||!r.pop(v)||v!=5||r.pop(v))
        throw std::runtime_error("ring full/empty/FIFO self-test failed");
}
bool pin(U cpu) {
    if (cpu>=CPU_SETSIZE) return false;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(static_cast<int>(cpu),&set);
    return pthread_setaffinity_np(pthread_self(),sizeof(set),&set)==0;
}
struct Observation { U service{},queue{},response{},arrival_late{}; };
template<class Book>
void queue_run(const std::vector<Operation>& ops, U seed, U rate, bool burst,
               bool optimized, U cap, U producer_cpu, U consumer_cpu, U stall_ns,
               const std::string& path) {
    Ring ring(cap); Book book(optimized?100000:0); std::vector<apex::Trade> buffer;
    std::vector<U> attempted_at(ops.size());
    std::vector<unsigned char> admitted(ops.size(),0);
    std::vector<Observation> observations(ops.size());
    std::vector<U> consumed; consumed.reserve(ops.size());
    std::atomic<bool> done{false}; std::barrier gate(2);
    Clock::time_point start, finish;
    bool consumer_pinned=false;
    U trades=0;
    if (!pin(producer_cpu)) throw std::runtime_error("producer affinity failed");
    std::thread consumer([&] {
        consumer_pinned=pin(consumer_cpu);
        gate.arrive_and_wait(); gate.arrive_and_wait();
        auto take=[&](U i) {
            if (stall_ns && consumed.size()==0) {
                const auto resume=Clock::now()+Ns(stall_ns);
                while (Clock::now()<resume) {}
            }
            const auto begin=Clock::now();
            apply(book,ops[i],optimized,buffer,trades);
            finish=Clock::now();
            const U begin_at=ns(begin-start), end_at=ns(finish-start);
            observations[i]={ns(finish-begin),begin_at-attempted_at[i],
                end_at-offset(i,rate,burst),attempted_at[i]-offset(i,rate,burst)};
            consumed.push_back(i);
        };
        for (;;) {
            U i=0;
            if (ring.pop(i)) { take(i); continue; }
            if (done.load(std::memory_order_acquire)) {
                // Reload head after synchronizing with producer completion.
                if (!ring.pop(i)) break;
                take(i);
            }
        }
    });
    gate.arrive_and_wait();
    start=Clock::now()+std::chrono::milliseconds(2);
    gate.arrive_and_wait();
    U count=0;
    for (U i=0;i<ops.size();++i) {
        const auto due=start+Ns(offset(i,rate,burst));
        while (Clock::now()<due) {}
        attempted_at[i]=ns(Clock::now()-start);
        if (ring.push(i)) { admitted[i]=1; ++count; }
    }
    const auto producer_finish=Clock::now();
    done.store(true,std::memory_order_release);
    consumer.join();
    if (!consumer_pinned) throw std::runtime_error("consumer affinity failed");
    if (!count||count!=consumed.size()) throw std::runtime_error("accounting mismatch");
    // Reconstruct the exact admitted command stream, including cancels whose
    // corresponding new order may have been dropped. No full-stream equality
    // across modes is claimed when admission differs.
    apex::OrderBook ref; std::vector<apex::Trade> scratch; U ref_trades=0, cursor=0;
    Series service(count),queue(count),response(count),arrival_late(ops.size());
    for (U i=0;i<ops.size();++i) {
        arrival_late.values[i]=attempted_at[i]-offset(i,rate,burst);
        if (!admitted[i]) continue;
        if (consumed.at(cursor)!=i) throw std::runtime_error("FIFO mismatch");
        apply(ref,ops[i],false,scratch,ref_trades);
        const auto& o=observations[i];
        if (o.response!=o.service+o.queue+o.arrival_late) throw std::runtime_error("timing accounting mismatch");
        service.values[cursor]=o.service; queue.values[cursor]=o.queue; response.values[cursor]=o.response;
        ++cursor;
    }
    if (!book.check_invariants()||!ref.check_invariants()||trades!=ref_trades||book.snapshot()!=ref.snapshot())
        throw std::runtime_error("admitted stream state/trade-count mismatch");
    const U elapsed=ns(std::max(producer_finish,finish)-start);
    std::ofstream hist(path); if (!hist) throw std::runtime_error("cannot open histogram");
    hist << "metric,lower_ns,upper_ns,count\n";
    std::cout << (optimized?"final":"baseline") << ',' << (burst?"burst":"steady") << ',' << seed
              << ',' << rate << ',' << cap << ',' << producer_cpu << ',' << consumer_cpu << ',' << ops.size()
              << ',' << count << ',' << ops.size()-count << ',' << elapsed << ','
              << (static_cast<double>(count)*1e9/static_cast<double>(std::max<U>(elapsed,1))) << ',' << trades << ',' << stall_ns;
    service.emit(std::cout,hist,"service"); queue.emit(std::cout,hist,"queue");
    response.emit(std::cout,hist,"response"); arrival_late.emit(std::cout,hist,"arrival_late");
    hist.flush(); if (!hist) throw std::runtime_error("histogram write failed");
    std::cout << '\n';
}
}
int main(int argc,char** argv) {
    try {
        ring_test();
        if (argc!=10 && argc!=11) throw std::runtime_error("usage: apex_queue_load OPS RATE SEED baseline|final steady|burst CAP PRODUCER_CPU CONSUMER_CPU HIST.csv [STALL_NS]");
        const U n=number(argv[1]), rate=number(argv[2]), seed=number(argv[3]), cap=number(argv[6]);
        const U producer=number(argv[7]), consumer=number(argv[8]), stall=argc==11?number(argv[10]):0;
        const std::string_view mode=argv[4],pattern=argv[5];
        if (!n||n>5'000'000||rate<1000||rate>100'000'000||cap<2||cap>1'048'576||!std::has_single_bit(cap)||
            producer==consumer||stall>1'000'000'000||(mode!="baseline"&&mode!="final")||(pattern!="steady"&&pattern!="burst"))
            throw std::runtime_error("invalid arguments");
        apex::testing::RandomOperations gen(seed); std::vector<Operation> ops; ops.reserve(n);
        for (U i=0;i<n;++i) ops.push_back(gen.next());
        if (mode=="final") queue_run<apex::FreeListTouchedOrderBook>(ops,seed,rate,pattern=="burst",true,cap,producer,consumer,stall,argv[9]);
        else queue_run<apex::OrderBook>(ops,seed,rate,pattern=="burst",false,cap,producer,consumer,stall,argv[9]);
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
