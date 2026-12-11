#pragma once
#include "../cache_book_bench/dense_book.hpp"
namespace apex::experiment {
class PagedBook {
    struct Level { Ix head{nil},tail{nil}; };
    struct Node { Order order{}; Ix prev{nil},next{nil}; };
    std::int64_t low_;
    std::size_t width_;
    static constexpr std::size_t page_size=64;
    struct Page { std::array<Level,page_size> levels{}; std::size_t live=0; };
    std::size_t page_cap_;
    std::array<std::vector<Ix>,2> directory_, free_pages_;
    std::array<std::vector<Page>,2> pages_;
    static std::size_t page_count(std::size_t width) { return (width+page_size-1)/page_size; }
    static std::size_t page_capacity(std::size_t width,std::size_t cap) {
        if(!cap||cap>page_count(width)) throw std::invalid_argument("invalid page budget");
        return cap;
    }
    Level& level(unsigned s,Ix t) { return pages_[s][directory_[s][t/page_size]].levels[t%page_size]; }
    const Level& level(unsigned s,Ix t) const { return pages_[s][directory_[s][t/page_size]].levels[t%page_size]; }
    void ensure_page(unsigned s,Ix t) {
        auto& slot=directory_[s][t/page_size];
        if(slot==nil) { if(free_pages_[s].empty()) throw std::logic_error("page budget precheck failed"); slot=free_pages_[s].back(); free_pages_[s].pop_back(); }
    }
    void release_level(unsigned s,Ix t) {
        auto& slot=directory_[s][t/page_size]; auto& page=pages_[s][slot];
        if(--page.live==0) { free_pages_[s].push_back(slot); slot=nil; }
    }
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
    Ix discover(unsigned s) const { return bits_[s].best(s==0); }
    void mark(unsigned s,Ix t,bool occupied) {
        bits_[s].set(t,occupied);
        if(occupied) { if(best_[s]==nil||(s==0?t>best_[s]:t<best_[s])) best_[s]=t; }
        else if(best_[s]==t) best_[s]=discover(s);
    }
    Ix best(unsigned s) const { return best_[s]; }
    void rest(const Order& o) {
        if(free_.empty()) throw std::logic_error("experimental order capacity exceeded");
        const auto i=free_.back(); free_.pop_back(); const auto s=side(o.side); const auto t=tick(o.price); ensure_page(s,t); auto& l=level(s,t);
        nodes_[i]={o,l.tail,nil};
        if(l.tail!=nil) nodes_[l.tail].next=i; else { l.head=i; ++pages_[s][directory_[s][t/page_size]].live; mark(s,t,true); }
        l.tail=i; index_.insert(o.id,i);
    }
    void remove(Ix i) {
        const auto& n=nodes_[i]; const auto s=side(n.order.side); const auto t=tick(n.order.price); auto& l=level(s,t);
        if(n.prev!=nil) nodes_[n.prev].next=n.next; else l.head=n.next;
        if(n.next!=nil) nodes_[n.next].prev=n.prev; else l.tail=n.prev;
        if(l.head==nil) { mark(s,t,false); release_level(s,t); }
        index_.erase(n.order.id); nodes_[i]={}; free_.push_back(i);
    }
public:
    PagedBook(std::int64_t low,std::size_t width,std::size_t cap,std::size_t pages_per_side):low_(low),width_(domain(low,width,cap)),page_cap_(page_capacity(width,pages_per_side)),directory_{std::vector<Ix>(page_count(width),nil),std::vector<Ix>(page_count(width),nil)},pages_{std::vector<Page>(page_cap_),std::vector<Page>(page_cap_)},bits_{Bitmap(width),Bitmap(width)},nodes_(cap),index_(cap) {
        for(unsigned s=0;s<2;++s) { free_pages_[s].reserve(page_cap_); for(std::size_t i=page_cap_;i>0;--i) free_pages_[s].push_back(static_cast<Ix>(i-1)); }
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
        if(!market&&directory_[side(o.side)][tick(o.price)/page_size]==nil&&free_pages_[side(o.side)].empty()) throw std::length_error("experimental page budget exhausted");
        Order incoming=o; const bool buy=o.side==Side::Buy; const unsigned opp=buy?1:0;
        while(incoming.quantity) {
            const auto t=best(opp); if(t==nil) break;
            const auto price=low_+t;
            if(!market&&(buy?price>o.price:price<o.price)) break;
            auto& l=level(opp,t);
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
            if(directory_[s][t/page_size]==nil) continue;
            for(auto i=level(s,static_cast<Ix>(t)).head;i!=nil;i=nodes_[i].next) out.push_back(nodes_[i].order);
        }
        return out;
    }
    bool check_invariants() const {
        std::vector<unsigned char> seen(nodes_.size(),0); std::size_t count=0;
        for(unsigned s=0;s<2;++s) {
            if(!bits_[s].valid()) return false;
            std::vector<unsigned char> page_seen(page_cap_,0);
            for(std::size_t d=0;d<directory_[s].size();++d) {
                auto slot=directory_[s][d]; if(slot==nil) continue;
                if(slot>=page_cap_||page_seen[slot]++) return false;
                std::size_t live=0;
                for(std::size_t j=0;j<page_size;++j) {
                    const auto& l=pages_[s][slot].levels[j];
                    if(l.head!=nil) { if(d*page_size+j>=width_) return false; ++live; }
                    else if(l.tail!=nil) return false;
                }
                if(!live||live!=pages_[s][slot].live) return false;
            }
            for(auto slot:free_pages_[s]) { if(slot>=page_cap_||page_seen[slot]++||pages_[s][slot].live) return false; }
            for(auto used:page_seen) if(used!=1) return false;
            for(std::size_t t=0;t<width_;++t) {
                if(directory_[s][t/page_size]==nil) { if(bits_[s].occupied(t)) return false; continue; }
                const auto& l=level(s,static_cast<Ix>(t)); Ix prev=nil;
                if(bits_[s].occupied(t)!=(l.head!=nil)) return false;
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
    std::size_t storage_bytes() const { return sizeof(*this)+nodes_.capacity()*sizeof(Node)+free_.capacity()*sizeof(Ix)+index_.bytes()+(directory_[0].capacity()+directory_[1].capacity()+free_pages_[0].capacity()+free_pages_[1].capacity())*sizeof(Ix)+(pages_[0].capacity()+pages_[1].capacity())*sizeof(Page)+bits_[0].bytes()+bits_[1].bytes(); }
};
}
