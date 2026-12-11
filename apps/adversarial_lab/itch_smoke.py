import contextlib,io,pathlib,random,sys,tempfile
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'real_itch_bench'))
from normalize import normalize
seeds=[p.read_bytes() for p in pathlib.Path(sys.argv[1]).iterdir() if p.is_file()];n=int(sys.argv[2]);rng=random.Random(42);accepted=rejected=0
with tempfile.TemporaryDirectory() as t:
    root=pathlib.Path(t);source=root/'input.itch'
    for i in range(n):
        b=bytearray(seeds[i%len(seeds)] if i<len(seeds) else rng.choice(seeds))
        if i>=len(seeds):
            for _ in range(rng.randint(1,4)):
                if b and rng.randrange(2):b[rng.randrange(len(b))]=rng.randrange(256)
                else:b.insert(rng.randrange(len(b)+1),rng.randrange(256))
        source.write_bytes(b)
        try:
            with contextlib.redirect_stdout(io.StringIO()):normalize(source,'APEX',root,8)
            accepted+=1
        except ValueError:rejected+=1
print(f'PASS deterministic ITCH mutation smoke: {n} inputs, {accepted} accepted, {rejected} rejected; NOT coverage-guided')
