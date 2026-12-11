#!/usr/bin/env python3
"""Open-loop scheduled loopback TCP bursts through the committed server, not NIC timestamps."""
import argparse, csv, json, math, os, pathlib, select, socket, subprocess, sys, threading, time
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]/'persistent_session_lab'))
from test_session import ack, login, frame, cmd, enter, recv, result

def quantiles(values):
    if not values: return {}
    s=sorted(values)
    return {k:s[max(0,math.ceil(q*len(s))-1)]/1000 for k,q in [('p50',.5),('p99',.99),('p99.9',.999),('p99.99',.9999),('max',1)]}

def run(a):
    out=pathlib.Path(a.out);out.mkdir(parents=True,exist_ok=False)
    journal=out/'journal'; n=a.commands; burst=a.burst
    if not (0<n<=1000000 and n%2==0 and 0<burst<=64 and burst%2==0 and a.rate>0): raise ValueError('even commands/burst required, burst <=64')
    # Each pair is a resting sell followed by a self-crossing IOC buy; zero net position.
    frames=[frame(cmd(i+1,enter(i+1,i%2==1,1,1000,i%2==1))) for i in range(n)]
    start=time.perf_counter_ns();scheduled=[0]*n;sent=[0]*n;received=[0]*n;errors=[]
    env={k:v for k,v in os.environ.items() if not k.startswith('APEX_')}
    launch=['taskset','-c',str(a.server_cpu),a.binary,'0',str(journal)]
    with (out/'server.log').open('w') as log:
        p=subprocess.Popen(launch,stdout=subprocess.PIPE,stderr=log,text=True,env=env)
        try:
            if not select.select([p.stdout],[],[],15)[0]: raise RuntimeError('startup timeout')
            assert p.stdout.readline().strip()=='RECOVERED 0'
            line=p.stdout.readline().strip(); assert line.startswith('PORT '),line
            with socket.create_connection(('127.0.0.1',int(line.split()[1])),timeout=30) as s:
                s.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,1)
                ack(login(s,1),1)
                start=time.perf_counter_ns()+50_000_000
                for i in range(n):scheduled[i]=start+(i//burst)*burst*1_000_000_000//a.rate
                def receive():
                    try:
                        for i in range(n):
                            reply=recv(s); t=time.perf_counter_ns()
                            if i%2==0:result(reply,i+1,resting=1,trades=[])
                            else:result(reply,i+1,filled=1,trades=[((1<<32)|(i+1),(1<<32)|i,1000,1)])
                            received[i]=t
                    except Exception as e:
                        errors.append('receiver: '+repr(e))
                        try:s.shutdown(socket.SHUT_RDWR)
                        except OSError:pass
                t=threading.Thread(target=receive);t.start()
                try:
                    for i in range(0,n,burst):
                        remaining=scheduled[i]-time.perf_counter_ns()
                        if remaining>0:time.sleep(remaining/1e9)
                        batch=frames[i:i+burst]; stamp=time.perf_counter_ns()
                        for j in range(i,min(i+burst,n)):sent[j]=stamp
                        s.sendall(b''.join(batch))
                except Exception as e:
                    errors.append('sender: '+repr(e))
                    try:s.shutdown(socket.SHUT_RDWR)
                    except OSError:pass
                t.join(timeout=120)
                if t.is_alive():
                    errors.append('receiver deadline');s.shutdown(socket.SHUT_RDWR);t.join()
            p.terminate();tail,_=p.communicate(timeout=15);log.write(tail)
            if p.returncode or 'FINAL invariants=ok' not in tail:errors.append('server final invariant/exit missing')
        finally:
            if p.poll() is None:p.kill();p.wait()
    with (out/'latency.csv').open('w',newline='') as f:
        w=csv.writer(f);w.writerow(['sequence','scheduled_ns_relative','send_start_ns_relative','reply_ns_relative','status'])
        for i in range(n):w.writerow([i+1,scheduled[i]-start,sent[i]-start if sent[i] else '',received[i]-start if received[i] else '', 'verified_reply' if received[i] else 'unverified'])
    complete=sum(bool(x) for x in received)
    summary={'measurement':'application-level loopback scheduled request-to-verified-reply arrival; single committed native server, no replica; synthetic self-cross pairs', 'rate_commands_per_s':a.rate,'burst_commands':burst,'attempted_schedule':n,'send_started':sum(bool(x) for x in sent),'verified_replies':complete,'unverified':n-complete,'errors':errors,'scheduled_latency_us':quantiles([received[i]-scheduled[i] for i in range(n) if received[i]]),'send_to_reply_us':quantiles([received[i]-sent[i] for i in range(n) if received[i]]),'producer_lag_us':quantiles([sent[i]-scheduled[i] for i in range(n) if sent[i]]),'p99.99_tail_samples_approx':complete/10000,'complete_run':complete==n and not errors}
    (out/'summary.json').write_text(json.dumps(summary,indent=2)+'\n'); print(json.dumps(summary))
    if not summary['complete_run']:return 1
    return 0
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('out');p.add_argument('--commands',type=int,default=20000);p.add_argument('--rate',type=int,required=True);p.add_argument('--burst',type=int,default=16);p.add_argument('--server-cpu',type=int,required=True);sys.exit(run(p.parse_args()))
