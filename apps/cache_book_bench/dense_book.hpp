#pragma once
#include "apex/orderbook/order_book.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace apex::experiment {
// Experimental bounded tick-domain backend, not a replacement for OrderBook.
using Ix = std::uint32_t;
inline constexpr Ix nil = std::numeric_limits<Ix>::max();
class Bitmap {
    std::vector<std::vector<std::uint64_t>> words_;
public:
    explicit Bitmap(std::size_t n) {
        do { n=(n+63)/64; words_.emplace_back(n,0); } while(n>1);
    }
    void set(std::size_t i, bool value) {
        for(auto& layer:words_) {
            auto& w=layer[i/64]; const bool before=w!=0;
            const auto mask=std::uint64_t{1}<<(i%64);
            if(value) w|=mask; else w&=~mask;
            if(before==(w!=0)) break;
            i/=64;
        }
    }
    Ix best(bool high) const {
        if(!words_.back()[0]) return nil;
        std::size_t i=0;
        for(auto l=words_.rbegin();l!=words_.rend();++l) {
            const auto w=(*l)[i];
            i=i*64+static_cast<std::size_t>(high?63-std::countl_zero(w):std::countr_zero(w));
        }
        return static_cast<Ix>(i);
    }
    bool occupied(std::size_t i) const { return (words_[0][i/64]>>(i%64))&1U; }
    bool valid() const {
        for(std::size_t l=1;l<words_.size();++l)
            for(std::size_t i=0;i<words_[l-1].size();++i)
                if(bool((words_[l][i/64]>>(i%64))&1U)!=(words_[l-1][i]!=0)) return false;
        return true;
    }
    std::size_t bytes() const { std::size_t n=words_.capacity()*sizeof(words_[0]); for(const auto& w:words_) n+=w.capacity()*sizeof(w[0]); return n; }
};
// Fixed-size open-address index. Erasure reinserts the following cluster; no tombstone accumulation.
class Index {
    struct Entry { std::uint64_t key{}; Ix slot{nil}; };
    std::vector<Entry> entries_;
    std::size_t mask_, count_=0;
    static std::uint64_t hash(std::uint64_t x) { x^=x>>30; x*=0xbf58476d1ce4e5b9ULL; x^=x>>27; x*=0x94d049bb133111ebULL; return x^(x>>31); }
    std::size_t locate(std::uint64_t key) const {
        std::size_t i=hash(key)&mask_;
        while(entries_[i].key && entries_[i].key!=key) i=(i+1)&mask_;
        return i;
    }
public:
    explicit Index(std::size_t cap):entries_(std::bit_ceil(std::max<std::size_t>(2,cap*2))),mask_(entries_.size()-1) {}
    Ix find(std::uint64_t key) const { if(!key) return nil; const auto& e=entries_[locate(key)]; return e.key?e.slot:nil; }
    void insert(std::uint64_t key,Ix slot) { auto& e=entries_[locate(key)]; if(e.key) throw std::logic_error("duplicate index insert"); e={key,slot}; ++count_; }
    void erase(std::uint64_t key) {
        auto i=locate(key); if(!entries_[i].key) throw std::logic_error("missing index erase");
        entries_[i]={}; --count_;
        for(i=(i+1)&mask_;entries_[i].key;i=(i+1)&mask_) {
            const auto e=entries_[i]; entries_[i]={}; --count_; insert(e.key,e.slot);
        }
    }
    std::size_t size() const { return count_; }
    std::size_t bytes() const { return entries_.capacity()*sizeof(Entry); }
};
template<bool UseBitmap> class DenseBook {
    struct Level { Ix head{nil},tail{nil}; };
    struct Node { Order order{}; Ix prev{nil},next{nil}; };
    std::int64_t low_;
    std::size_t width_;
    std::array<std::vector<Level>,2> levels_;
    std::array<Bitmap,2> bits_;
    std::vector<Node> nodes_;
    std::vector<Ix> free_;
    Index index_;
    std::array<Ix,2> best_{nil,nil};
    static std::size_t domain(std::int64_t low,std::size_t width,std::size_t cap) {
        if(low<=0||!width||width>1'048'576||!cap||cap>5'000'000||low>std::numeric_limits<std::int64_t>::max()-static_cast<std::int64_t>(width)) throw std::invalid_argument("invalid experimental domain");
        return width;
    }
    static unsigned side(Side s) { return s==Side::Buy?0U:1U; }
    Ix tick(std::int64_t p) const { return static_cast<Ix>(p-low_); }
    Ix discover(unsigned s) const {
        if constexpr(UseBitmap) return bits_[s].best(s==0);
        if(s==0) { for(std::size_t i=width_;i>0;--i) if(levels_[s][i-1].head!=nil) return static_cast<Ix>(i-1); }
        else { for(std::size_t i=0;i<width_;++i) if(levels_[s][i].head!=nil) return static_cast<Ix>(i); }
        return nil;
    }
    void mark(unsigned s,Ix t,bool occupied) {
        if constexpr(UseBitmap) bits_[s].set(t,occupied);
        if(occupied) { if(best_[s]==nil||(s==0?t>best_[s]:t<best_[s])) best_[s]=t; }
        else if(best_[s]==t) best_[s]=discover(s);
    }
    Ix best(unsigned s) const { return best_[s]; }
    void rest(const Order& o) {
        if(free_.empty()) throw std::logic_error("experimental order capacity exceeded");
        const auto i=free_.back(); free_.pop_back(); const auto s=side(o.side); const auto t=tick(o.price); auto& l=levels_[s][t];
        nodes_[i]={o,l.tail,nil};
        if(l.tail!=nil) nodes_[l.tail].next=i; else { l.head=i; mark(s,t,true); }
        l.tail=i; index_.insert(o.id,i);
    }
    void remove(Ix i) {
        const auto& n=nodes_[i]; const auto s=side(n.order.side); const auto t=tick(n.order.price); auto& l=levels_[s][t];
        if(n.prev!=nil) nodes_[n.prev].next=n.next; else l.head=n.next;
        if(n.next!=nil) nodes_[n.next].prev=n.prev; else l.tail=n.prev;
        if(l.head==nil) mark(s,t,false);
        index_.erase(n.order.id); nodes_[i]={}; free_.push_back(i);
    }
public:
    DenseBook(std::int64_t low,std::size_t width,std::size_t cap):low_(low),width_(domain(low,width,cap)),levels_{std::vector<Level>(width),std::vector<Level>(width)},bits_{Bitmap(width),Bitmap(width)},nodes_(cap),index_(cap) {
        free_.reserve(cap); for(std::size_t i=cap;i>0;--i) free_.push_back(static_cast<Ix>(i-1));
    }
    SubmitSummary submit(const Order& o,std::vector<Trade>& trades) {
        SubmitSummary r;
        if(!is_valid(o)) { r.status=SubmitStatus::RejectedInvalid; return r; }
        if(o.side!=Side::Buy&&o.side!=Side::Sell) throw std::invalid_argument("unsupported side");
        if(index_.find(o.id)!=nil) { r.status=SubmitStatus::RejectedDuplicateId; return r; }
        const bool market=o.type==OrderType::Market;
        if(!market&&(o.price<low_||o.price-low_>=static_cast<std::int64_t>(width_))) throw std::out_of_range("price outside experimental tick band");
        // Conservative fail-before-mutation contract: no new limit at full capacity,
        // even if it might entirely fill. Benchmark capacity >= total submissions.
        if(!market&&free_.empty()) throw std::length_error("experimental capacity exhausted");
        Order incoming=o; const bool buy=o.side==Side::Buy; const unsigned opp=buy?1:0;
        while(incoming.quantity) {
            const auto t=best(opp); if(t==nil) break;
            const auto price=low_+t;
            if(!market&&(buy?price>o.price:price<o.price)) break;
            auto& l=levels_[opp][t];
            while(incoming.quantity&&l.head!=nil) {
                const auto i=l.head; auto& resting=nodes_[i].order;
                const auto q=std::min(incoming.quantity,resting.quantity);
                trades.push_back({buy?o.id:resting.id,buy?resting.id:o.id,price,q,o.side});
                incoming.quantity-=q; resting.quantity-=q;
                if(!resting.quantity) remove(i);
            }
        }
        r.filled=o.quantity-incoming.quantity;
        if(market) r.cancelled=incoming.quantity;
        else if(incoming.quantity) { rest(incoming); r.resting=incoming.quantity; }
        return r;
    }
    bool cancel(std::uint64_t id) { const auto i=index_.find(id); if(i==nil) return false; remove(i); return true; }
    std::vector<Order> snapshot() const {
        std::vector<Order> out; out.reserve(index_.size());
        for(unsigned s=0;s<2;++s) for(std::size_t j=0;j<width_;++j) {
            const auto t=s==0?width_-1-j:j;
            for(auto i=levels_[s][t].head;i!=nil;i=nodes_[i].next) out.push_back(nodes_[i].order);
        }
        return out;
    }
    bool check_invariants() const {
        std::vector<unsigned char> seen(nodes_.size(),0); std::size_t count=0;
        for(unsigned s=0;s<2;++s) {
            if constexpr(UseBitmap) if(!bits_[s].valid()) return false;
            for(std::size_t t=0;t<width_;++t) {
                const auto& l=levels_[s][t]; Ix prev=nil;
                if constexpr(UseBitmap) if(bits_[s].occupied(t)!=(l.head!=nil)) return false;
                for(auto i=l.head;i!=nil;i=nodes_[i].next) {
                    if(i>=nodes_.size()||seen[i]++) return false;
                    const auto& n=nodes_[i]; const auto& o=n.order;
                    if(n.prev!=prev||side(o.side)!=s||o.price!=low_+static_cast<std::int64_t>(t)||!o.quantity||!o.id||index_.find(o.id)!=i) return false;
                    prev=i; ++count;
                }
                if(l.tail!=prev) return false;
            }
        }
        for(auto i:free_) if(i>=seen.size()||seen[i]++) return false;
        const auto b=best(0),a=best(1);
        if(b!=discover(0)||a!=discover(1)) return false;
        return count==index_.size()&&count+free_.size()==nodes_.size()&&(b==nil||a==nil||b<a);
    }
    std::size_t storage_bytes() const { return sizeof(*this)+nodes_.capacity()*sizeof(Node)+free_.capacity()*sizeof(Ix)+index_.bytes()+levels_[0].capacity()*sizeof(Level)+levels_[1].capacity()*sizeof(Level)+bits_[0].bytes()+bits_[1].bytes(); }
};
}
