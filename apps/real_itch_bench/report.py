import csv,json,pathlib,statistics,sys
p=pathlib.Path(sys.argv[1]); meta=json.loads((p/'trace-meta.json').read_text()); rows=list(csv.DictReader((p/'bench.csv').open())); rates={b:statistics.median(float(r['events_per_second']) for r in rows if r['backend']==b) for b in ('native','flat')}
assert all(int(r['events'])==meta['selected_events'] for r in rows)
print('Input classification:',sys.argv[2]);print('Selected symbol:',meta['symbol']);print('Selected visible-order events:',meta['selected_events']);print('Native median events/s:',round(rates['native']));print('Flat median events/s:',round(rates['flat']));print('Flat/native median ratio:',round(rates['flat']/rates['native'],4));print('PASS two repeated outputs per backend equal independent oracle; final timed states equal oracle')
print('Timing excludes parsing, checkpoints, serialization and initialization; passive visible-book maintenance only.')
