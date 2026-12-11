#!/usr/bin/env python3
"""Bounded abstract SPSC model: stale monotonic observations + microstep interleavings.
Not a C++ weak-memory model checker; litmus tests handle publication/reuse separately."""
from functools import lru_cache
for cap in (1,2,3):
    N=5
    @lru_cache(None)
    def visit(h,t,ph,ct,pp,cp,slots):
        assert 0<=t<=h<=N and h-t<=cap
        if h==t==N:return
        # Each actor's acquire observation is monotonic, may be stale. A successful
        # observation enables non-atomic slot access ordered by the modeled edge.
        if pp==0 and h<N:
            for seen in range(ph,t+1):
                if h-seen<cap:visit(h,t,seen,ct,1,cp,slots)
        elif pp==1:
            assert slots[h%cap]==-1
            a=list(slots);a[h%cap]=h;visit(h,t,ph,ct,2,cp,tuple(a))
        elif pp==2:visit(h+1,t,ph,ct,0,cp,slots)
        if cp==0 and t<N:
            for seen in range(ct,h+1):
                if seen>t:visit(h,t,ph,seen,pp,1,slots)
        elif cp==1:
            assert slots[t%cap]==t
            a=list(slots);a[t%cap]=-1;visit(h,t,ph,ct,pp,2,tuple(a))
        elif cp==2:visit(h,t+1,ph,ct,pp,0,slots)
    visit(0,0,0,0,0,0,(-1,)*cap)
    print(f'PASS bounded abstract model capacity={cap} states={visit.cache_info().currsize}')
