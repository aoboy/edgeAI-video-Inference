# graphify — can it save tokens here?

## What graphify is

graphify (Graphify Labs) is a **local-first tool that maps a codebase into a
knowledge graph** — files, symbols, relations — so AI coding agents can pull a
compact, relevant subgraph as context instead of grepping and re-reading whole
files. It runs on your machine; no code leaves it.

## Verdict for person-guard

| Aspect | Assessment |
|---|---|
| Is it real/usable today? | Yes — active open-source project; CLI surface still evolving, so `skills/graphify/SKILL.md` deliberately avoids hard-coded flags. Verify current usage against the project's README before first run. |
| Token-saving potential **now** | Moderate. Phase-1 repo is ~40 files and AGENTS.md already gives agents an accurate map; the biggest win would be on the Zephyr *workspace* (thousands of files), not this repo. |
| Token-saving potential **later** | High. As app/, docs/, memory/ and the Zephyr tree grow (phase 2+), graph-indexed retrieval avoids re-reading large files every session. |
| Risk | Low. It's opt-in, derived state (`.graphify/` git-ignored), no build step depends on it. |

## Recommendation

1. Use it **opt-in** via `skills/graphify/SKILL.md` once the repo crosses
   ~100 files or when sessions start re-reading docs heavily.
2. The two files that already do graphify's job at this size, for free:
   `AGENTS.md` (map + guardrails) and `memory/decisions.md` (why-things-are).
   Keep them accurate — they are the highest token-ROI files in the repo.
3. If you index the Zephyr workspace too, exclude `build/` and model blobs —
   indexing binary blobs wastes both tokens and graph space.

## Integration summary (details in the skill)

```bash
graphify init && graphify index .   # creates .graphify/ (git-ignored)
graphify index .                    # re-run after structural changes
```

Point your agent config at `.graphify/` for context retrieval; when AGENTS.md
and the graph disagree, AGENTS.md + memory/ win.
