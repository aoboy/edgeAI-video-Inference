---
name: pg-graphify
description: Optionally index this repo with graphify so agents spend fewer tokens on context; when it helps, when it does not, and the exact commands to run/refresh.
---

# graphify for person-guard

graphify is a local-first tool that maps a repository into a knowledge graph
symbols/files/relations — so an agent can pull a compact subgraph instead of
reading whole files. Assessment: docs/graphify.md (verdict: useful for repos
this size and growing; skip while the tree is small or on CI).

## Steps (opt-in, never required)

1. Install per the graphify project's current instructions (docs/graphify.md
   lists the exact URL to check — the CLI surface has been changing, so this
   skill deliberately does not hard-code flags).
2. Index the repo (typical shape, adjust to the installed CLI):
   ```bash
   graphify init     # creates .graphify/ (add to .gitignore — done already)
   graphify index .  # maps app/, tools/, docs/, skills/, memory/
   ```
3. Refresh after structural changes (new files, moved functions):
   `graphify index .` — cheap, local, no network.
4. In your agent config, point context retrieval at `.graphify/` so sessions
   load subgraphs instead of raw file dumps.

## Ground rules

- `.graphify/` is derived state: never commit it (already in .gitignore).
- The graph is a map, not the truth: AGENTS.md + memory/ remain the source of
  record when they disagree with the graph.
- If indexing fails, work without it; no build step may depend on graphify.
