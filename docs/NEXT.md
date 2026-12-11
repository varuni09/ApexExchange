# Path to v1.0 (the finish line)

Tick items with `[x]`, commit, and run `scripts/status.sh`. Paste its output at the start of any new chat so the
assistant knows exactly where you are. State recorded 2026-12-10 at commit 6edaf9f: 181 tests, CI green.

## A. Quick checks (30 minutes)
- [x] README and ROADMAP status lines match reality
- [x] CI green on the latest commit
- [ ] README states the test count (181, from `ctest --test-dir build -N | tail -1`)
- [ ] README makes no claim that pipeline mode is faster than group-commit (experiment 011 shows the ratio is unstable). Check with: `grep -n -i "faster\|speedup\|pipeline" README.md`

## B. Evidence quality
- [x] Reruns of experiments 008/009 (5 reps), withdrawn correction recorded
- [x] Experiment 011 (interleaved), pre-registration lapse recorded

## C. Reliability (finish 7b); rows refer to docs/reliability.md
- [x] Rows 10, 10b, 12b-d, 23, 24, 25
- [ ] Row 22: server-level test, queue full -> Reject(reason 3), command neither applied nor journaled
- [ ] Row 20: real write failure (`setrlimit(RLIMIT_FSIZE)` + ignore SIGXFSZ): pipeline stops, acks stop
- [ ] Row 15: kill the process during a snapshot write; recovery uses the old snapshot or a full replay
- [ ] Row 9: what the subscriber does after the publisher reports "incomplete"
- [ ] Row 26: turn the burst check into an assertion in a test, or leave it documented as a benchmark check
- [ ] Re-read rows 10 and 12; set their Status words to what the tests now prove

## D. Phase 9 (optional, see ROADMAP)
- [ ] `perf stat` and a native run via an Ubuntu live USB (no install needed); CPU-bound experiments only (002, 003, 006, 007)
- [ ] Optional: a 2-minute terminal recording of `scripts/demo.sh` (asciinema), instead of a full video

## E. Interview readiness (the part that gets you hired)
- [ ] Interview pack: tell the assistant "pack" (about 20 questions from your own code and experiments, with answers)
- [ ] Explain aloud, no notes, 3 minutes each: `match_against`; why integer prices; SPSC queue memory ordering; journal v2 record format; `fdatasync` vs page cache; replay book vs matching engine
- [ ] 4 resume bullets, each with a number from a clean experiment
- [ ] Keep the daily DSA / competitive-programming practice going

## F. Release
- [ ] `git tag v1.0 && git push --tags` once section A is ticked (C can continue as v1.1)
