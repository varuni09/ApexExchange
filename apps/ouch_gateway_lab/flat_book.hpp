#pragma once
#include "../cache_book_bench/dense_book.hpp"

namespace apex::ouch_lab {
// Sparse flat price levels: full positive int64 price range, fixed node and ID pools.
// Single writer. Sorted levels shift on insert/erase; node indices remain stable.
class FlatBook {
    using Ix=experiment::Ix;
    static constexpr Ix nil=experiment::nil;
    struct Level { std::int64_t price; Ix head{nil},tail{nil}; };
    struct Node { Order order{}; Ix prev{nil},next{nil}; };
    std::array<std::vector<Level>,2> levels_;
    std::vector<Node> nodes_;
    std::vector<Ix> free_;
    experiment::Index index_;
    static std::size_t capacity(std::size_t cap){if(!cap||cap>5'000'000)throw std::invalid_argument("flat capacity");return cap;}
    static unsigned side(Side s){return s==Side::Buy?0U:1U;}
    static bool ahead(unsigned s,std::int64_t a,std::int64_t b){return s==0?a>b:a<b;}
    auto locate(unsigned s,std::int64_t p){auto& v=levels_[s];return std::lower_bound(v.begin(),v.end(),p,[s](const Level& l,std::int64_t x){return ahead(s,l.price,x);});}
    void rest(const Order& o){
        auto s=side(o.side);auto& v=levels_[s];auto l=locate(s,o.price);
        if(l==v.end()||l->price!=o.price)l=v.insert(l,Level{o.price});
        const auto i=free_.back();free_.pop_back();nodes_[i]={o,l->tail,nil};
        if(l->tail==nil)l->head=i;else nodes_[l->tail].next=i;
        l->tail=i;index_.insert(o.id,i);
    }
    void remove(Ix i){
        const auto& n=nodes_[i];auto s=side(n.order.side);auto& v=levels_[s];auto l=locate(s,n.order.price);
        if(l==v.end()||l->price!=n.order.price)throw std::logic_error("missing level");
        if(n.prev==nil)l->head=n.next;else nodes_[n.prev].next=n.next;
        if(n.next==nil)l->tail=n.prev;else nodes_[n.next].prev=n.prev;
        if(l->head==nil)v.erase(l);
        index_.erase(n.order.id);nodes_[i]={};free_.push_back(i);
    }
public:
    explicit FlatBook(std::size_t cap):nodes_(capacity(cap)),index_(cap){for(auto& v:levels_)v.reserve(cap);free_.reserve(cap);for(std::size_t i=cap;i>0;--i)free_.push_back(static_cast<Ix>(i-1));}
    // Callback returns false to stop. Only opposite crossing levels are visited, in FIFO order.
    template<class F> void visit_crossing(Side incoming,std::int64_t price,F&& f)const{
        const auto s=1-side(incoming);
        for(const auto& l:levels_[s]){if(incoming==Side::Buy?l.price>price:l.price<price)break;
            for(auto i=l.head;i!=nil;i=nodes_[i].next)if(!f(nodes_[i].order))return;
        }
    }
    SubmitSummary submit(const Order& o,std::vector<Trade>& trades){
        SubmitSummary r{};
        if(!is_valid(o)||(o.side!=Side::Buy&&o.side!=Side::Sell)){r.status=SubmitStatus::RejectedInvalid;return r;}
        if(index_.find(o.id)!=nil){r.status=SubmitStatus::RejectedDuplicateId;return r;}
        const bool market=o.type==OrderType::Market,buy=o.side==Side::Buy;
        if(!market&&free_.empty())throw std::length_error("flat capacity exhausted");
        auto remaining=o.quantity;auto& opp=levels_[buy?1:0];
        while(remaining&&!opp.empty()){
            const auto price=opp.front().price;if(!market&&(buy?price>o.price:price<o.price))break;
            const auto i=opp.front().head;auto& maker=nodes_[i].order;const auto q=std::min(remaining,maker.quantity);
            trades.push_back({buy?o.id:maker.id,buy?maker.id:o.id,price,q,o.side});remaining-=q;maker.quantity-=q;
            if(!maker.quantity)remove(i);
        }
        r.filled=o.quantity-remaining;
        if(market)r.cancelled=remaining;else if(remaining){auto resting=o;resting.quantity=remaining;rest(resting);r.resting=remaining;}
        return r;
    }
    bool cancel(std::uint64_t id){const auto i=index_.find(id);if(i==nil)return false;remove(i);return true;}
    bool reduce_quantity(std::uint64_t id,std::uint32_t qty){const auto i=index_.find(id);if(i==nil||qty>nodes_[i].order.quantity)return false;if(!qty)remove(i);else nodes_[i].order.quantity=qty;return true;}
    std::vector<Order> snapshot()const{std::vector<Order> out;out.reserve(index_.size());for(const auto& v:levels_)for(const auto& l:v)for(auto i=l.head;i!=nil;i=nodes_[i].next)out.push_back(nodes_[i].order);return out;}
    bool check_invariants()const{
        std::vector<unsigned char> seen(nodes_.size());std::size_t count=0;
        for(unsigned s=0;s<2;++s){const auto& v=levels_[s];for(std::size_t j=0;j<v.size();++j){const auto& l=v[j];if(l.head==nil||(j&&!ahead(s,v[j-1].price,l.price)))return false;Ix prev=nil;
            for(auto i=l.head;i!=nil;i=nodes_[i].next){if(i>=nodes_.size()||seen[i]++)return false;const auto& n=nodes_[i];if(n.prev!=prev||side(n.order.side)!=s||n.order.price!=l.price||!n.order.quantity||index_.find(n.order.id)!=i)return false;prev=i;++count;}if(l.tail!=prev)return false;}}
        for(auto i:free_)if(i>=seen.size()||seen[i]++)return false;
        return count==index_.size()&&count+free_.size()==nodes_.size()&&(levels_[0].empty()||levels_[1].empty()||levels_[0].front().price<levels_[1].front().price);
    }
};
}
