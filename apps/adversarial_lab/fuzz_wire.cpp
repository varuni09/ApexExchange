#include "../persistent_session_lab/frame_decode.hpp"
#include "../persistent_session_lab/soup.hpp"
#include "../ouch_gateway_lab/gateway.hpp"
#include <algorithm>
#include <cstdlib>
#include <span>
using V=std::vector<std::uint8_t>;
using Frames=std::vector<V>;
using namespace apex::ouch_lab;
void check(bool b){if(!b)std::abort();}
void decoders(const V& b){
    Request r{}; if(decode(b,r)){
        check(r.ref!=0 && (r.type=='O'||r.type=='U'||r.type=='X'));
        if(r.type!='X')check(r.qty>0&&r.qty<1000000&&r.px>0&&r.px<=max_price);
        if(r.type=='U')check(r.replacement_ref!=0);
    }
    char reason=0;auto l=persistent_lab::soup::parse_login(b,reason);
    if(l){check(l->mode<=2);check(l->mode==2?l->owner==0:l->owner>=1&&l->owner<=8);}
}
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,std::size_t size){
    if(size>65536)return 0;
    V all(data,data+size);decoders(all);
    V a=all,b; Frames x,y,z;
    bool ok1=persistent_lab::consume_frames(a,[&](const V& v){x.push_back(v);decoders(v);return true;});
    bool ok2=true;for(std::size_t i=0;i<size&&ok2;){auto n=std::min<std::size_t>(1+data[i]%97,size-i);b.insert(b.end(),data+i,data+i+n);i+=n;ok2=persistent_lab::consume_frames(b,[&](const V& v){y.push_back(v);return true;});}
    std::size_t pos=0;bool expected=true;
    while(size-pos>=2){auto n=static_cast<std::size_t>(data[pos])*256+data[pos+1];if(n==0||n>8192){expected=false;break;}if(size-pos-2<n)break;z.emplace_back(data+pos+2,data+pos+2+n);pos+=n+2;}
    check(ok1==expected&&ok2==expected&&x==z&&y==z);if(expected)check(a==b&&a==V(data+pos,data+size));
    return 0;
}
