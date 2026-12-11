import { useState } from 'react';
import { Callout, SectionTitle } from '../components/ui';

const REPO = 'https://github.com/varuni09/ApexExchange/blob/main/';

const LEVELS = [
  { id: 'mem', name: 'Applied in memory', desc: 'The matching engine has processed the command. Nothing is on disk.' },
  { id: 'buf', name: 'write() to the journal file', desc: 'The record is in the OS page cache. The file system owns it now.' },
  { id: 'sync', name: 'fdatasync() returned', desc: 'The OS has asked the storage device to make the record durable.' },
  { id: 'ack', name: 'Acknowledged to the client', desc: 'In group-commit and pipeline modes the ack is sent only after the sync that covers the command.' },
] as const;

const FAILURES = [
  { id: 'proc', name: 'Process killed (kill -9)', survives: { mem: false, buf: true, sync: true, ack: true }, tested: 'Tested: 15 SIGKILL rounds under load (group commit), 10 rounds on the journal pipeline, and 10 of 10 rounds against the real server process. Every acknowledged command was found in the recovered journal with identical bytes.' },
  { id: 'os', name: 'OS crash or power loss', survives: { mem: false, buf: false, sync: true, ack: true }, tested: 'Not tested. WSL2 cannot simulate it, and kill -9 keeps the page cache, so the tests above do not show that fdatasync happened before an ack. This column is what the OS contract says, not something this project demonstrated.' },
  { id: 'torn', name: 'Torn or corrupted journal tail', survives: { mem: false, buf: true, sync: true, ack: true }, tested: 'Tested: a CRC protects every record. A torn tail is detected and ignored; a corrupted length in the middle is refused rather than silently dropping later records (see the finding below). 4,000 random damage patterns are covered by a property test.' },
] as const;

export default function Reliability() {
  const [f, setF] = useState<(typeof FAILURES)[number]['id']>('proc');
  const cur = FAILURES.find((x) => x.id === f)!;
  return (
    <div className="mx-auto max-w-6xl px-4 pt-8">
      <SectionTitle kicker="Reliability" title="What can be lost, and what was actually tested" sub="Durability claims are only as good as the failures that were injected. Pick a failure to see which stage of a command's life survives it, and whether this project tested that." />

      <section className="panel">
        <h2 className="h2">Choose a failure</h2>
        <div className="mb-5 flex flex-wrap gap-2" role="tablist">
          {FAILURES.map((x) => <button key={x.id} role="tab" aria-selected={f === x.id} className={`btn ${f === x.id ? '!border-accent !bg-[#223149]' : ''}`} onClick={() => setF(x.id)}>{x.name}</button>)}
        </div>
        <div className="grid gap-3 md:grid-cols-4">
          {LEVELS.map((l, i) => {
            const ok = cur.survives[l.id];
            return (
              <div key={l.id} className={`rounded-xl border p-3 transition ${ok ? 'border-buy/40 bg-buy/5' : 'border-sell/40 bg-sell/5'}`}>
                <div className="mb-1 flex items-center justify-between text-[11px] uppercase tracking-wider text-dim"><span>Stage {i + 1}</span><span className={`font-semibold ${ok ? 'text-buy' : 'text-sell'}`}>{ok ? 'survives' : 'lost'}</span></div>
                <div className="text-[13px] font-semibold">{l.name}</div>
                <div className="mt-1 text-[12px] leading-relaxed text-dim">{l.desc}</div>
              </div>
            );
          })}
        </div>
        <div className="mt-4"><Callout title="Evidence level" tone={f === 'os' ? 'warn' : 'info'}>{cur.tested}</Callout></div>
      </section>

      <div className="mt-5 grid gap-5 md:grid-cols-2">
        <section className="panel">
          <h2 className="h2">A bug the tests found</h2>
          <p className="text-[13px] leading-relaxed text-dim">The first journal format reported a corrupted <i>length field</i> as a truncated tail, and reopening the journal then deleted every record after it. The fix (journal format v2) puts a CRC over the record header, classifies that damage as corrupt-in-the-middle, and makes <code className="num">open()</code> refuse the file and leave it unchanged. Records grew by 4 bytes, which is why the throughput experiments were re-run on the new format.</p>
          <p className="mt-2 text-[12px] text-dim">Details and the full test matrix: <a className="text-accent hover:underline" href={`${REPO}docs/reliability.md`} target="_blank" rel="noreferrer">docs/reliability.md</a></p>
        </section>
        <section className="panel">
          <h2 className="h2">Market-data feed over UDP</h2>
          <p className="text-[13px] leading-relaxed text-dim">Sequence numbers, a gap detector, heartbeats that expose a lost tail, and retransmit requests served from a bounded history. On loopback with 10% drop, 5% duplication and 10% reordering applied on the data, heartbeat, request and retransmit paths, a subscriber ended with all 3,000 messages and payload bytes matching their sequence numbers. Retransmit requests are capped at 10,000 messages so a request cannot amplify into unbounded work, and ranges that overflow 64 bits are rejected.</p>
          <ul className="mt-3 list-disc space-y-1 pl-5 text-[12px] leading-relaxed text-dim"><li>Loss is injected before the kernel, not in a real network.</li><li>No multicast, no multi-subscriber test.</li><li>If a gap is older than the bounded history, the publisher reports it incomplete; a snapshot resync is not implemented.</li></ul>
        </section>
      </div>
    </div>
  );
}
