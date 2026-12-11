#!/usr/bin/env bash
# Prints a compact snapshot of project state. Paste the WHOLE output into a new chat so the assistant
# knows exactly where you are. Run from anywhere: scripts/status.sh
cd "$(dirname "$0")/.." || exit 1
echo "### ApexExchange state snapshot: $(date -Iseconds)"
echo
echo "## git (uncommitted files, then last 8 commits)"
git status --short | head -15
git log --oneline | head -8
echo
echo "## CI (last 3 runs)"
gh run list --limit 3 2>/dev/null || echo "(gh not available)"
echo
echo "## tests registered"
ctest --test-dir build -N 2>/dev/null | tail -1
echo
echo "## roadmap"
grep '^|' ROADMAP.md 2>/dev/null | cut -c1-170
echo
echo "## last progress entries"
tail -6 PROGRESS.md 2>/dev/null | cut -c1-260
echo
echo "## checklist (docs/NEXT.md): unticked items"
grep -E '^- \[ \]' docs/NEXT.md 2>/dev/null | head -40
echo "## ticked: $(grep -c -E '^- \[x\]' docs/NEXT.md 2>/dev/null) / total: $(grep -c -E '^- \[[ x]\]' docs/NEXT.md 2>/dev/null)"
echo
echo "## reliability rows not fully tested"
grep -E '^\| [0-9]+[a-z]? \|' docs/reliability.md 2>/dev/null | grep -E 'Untested|Partial' | cut -c1-150
echo
echo "## experiments"
ls docs/experiments 2>/dev/null | grep -v raw | tr '\n' ' '
echo
