#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"
#include <algorithm>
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
struct Outcome { U trades{}; std::vector<apex::Order> snapshot; };
template<class Book>
void apply(Book& book, const Operation& op, bool reuse, std::vector<apex::Trade>& buffer, U& trades) {
    if (op.kind == Operation::Kind::Cancel) { static_cast<void>(book.cancel(op.cancel_id)); }
    else if (reuse) { buffer.clear(); static_cast<void>(book.submit(op.order,buffer)); trades += buffer.size(); }
    else { trades += book.submit(op.order).trades.size(); }
}
Outcome expected(const std::vector<Operation>& ops) {
    apex::OrderBook book; std::vector<apex::Trade> buffer; U trades=0;
    for (const auto& op : ops) apply(book,op,false,buffer,trades);
    if (!book.check_invariants()) throw std::runtime_error("baseline invariant failure");
    return {trades,book.snapshot()};
}
template<class Book>
void run(const std::vector<Operation>& ops, const Outcome& ref, U rate, bool burst, bool optimized,
         U seed, U stall_ns, const std::string& path) {
    Book book(optimized ? 100000 : 0); std::vector<apex::Trade> buffer;
    Series service(ops.size()), waiting(ops.size()), response(ops.size());
    U trades=0;
    const auto start=Clock::now();
    auto end=start;
    for (std::size_t i=0;i<ops.size();++i) {
        const auto due=start+Ns(offset(i,rate,burst));
        while (Clock::now()<due) {} // deliberate spin: no sleep quantization
        if (stall_ns && i==ops.size()/2) {
            const auto resume=Clock::now()+Ns(stall_ns);
            while (Clock::now()<resume) {}
        }
        const auto begin=Clock::now();
        apply(book,ops[i],optimized,buffer,trades);
        end=Clock::now();
        service.values[i]=ns(end-begin);
        waiting.values[i]=ns(begin-due);
        response.values[i]=ns(end-due);
    }
    const U elapsed=ns(end-start);
    if (!book.check_invariants() || trades!=ref.trades || book.snapshot()!=ref.snapshot)
        throw std::runtime_error("state/trade-count mismatch");
    std::ofstream hist(path);
    if (!hist) throw std::runtime_error("cannot open histogram");
    hist << "metric,lower_ns,upper_ns,count\n";
    std::cout << (optimized?"final":"baseline") << ',' << (burst?"burst":"steady") << ',' << seed
              << ',' << rate << ',' << ops.size() << ',' << elapsed << ','
              << (static_cast<double>(ops.size())*1e9/static_cast<double>(std::max<U>(elapsed,1))) << ','
              << trades << ',' << stall_ns;
    service.emit(std::cout,hist,"service"); waiting.emit(std::cout,hist,"waiting"); response.emit(std::cout,hist,"response");
    hist.flush(); if (!hist) throw std::runtime_error("histogram write failed");
    std::cout << '\n';
}
}
int main(int argc,char** argv) {
    try {
        if (argc!=7 && argc!=8) throw std::runtime_error("usage: apex_open_loop OPS RATE SEED baseline|final steady|burst HIST.csv [STALL_NS]");
        const U n=number(argv[1]), rate=number(argv[2]), seed=number(argv[3]);
        const std::string_view mode=argv[4], pattern=argv[5];
        const U stall=argc==8?number(argv[7]):0;
        if (!n || n>5'000'000 || rate<1000 || rate>100'000'000 || stall>1'000'000'000 ||
            (mode!="baseline" && mode!="final") || (pattern!="steady" && pattern!="burst"))
            throw std::runtime_error("invalid arguments");
        apex::testing::RandomOperations gen(seed); std::vector<Operation> ops; ops.reserve(n);
        for (U i=0;i<n;++i) ops.push_back(gen.next());
        const auto ref=expected(ops);
        if (mode=="final") run<apex::FreeListTouchedOrderBook>(ops,ref,rate,pattern=="burst",true,seed,stall,argv[6]);
        else run<apex::OrderBook>(ops,ref,rate,pattern=="burst",false,seed,stall,argv[6]);
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
