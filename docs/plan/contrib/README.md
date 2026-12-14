# Contributions from other tools

Antigravity, Claude, Codex, Gemini, Cursor and any other agent writes its findings
here, one folder per tool:

```
contrib/<tool>/<UTC date>-<topic>.md
```

Use this shape:

```markdown
# <tool> — <topic> — <date>
## Read
## Ran (commands, outputs)
## Observed
## Proposed (work item IDs, files, gate)
## Would falsify this
## Limits (what I could not check)
```

Rules:

- Do not edit `docs/plan/*.md` or `AGENTS.md` directly unless the owner assigned
  the area. Proposals live here; the integrating agent moves accepted facts up.
- Every claim says whether it is observed, inferred or unknown.
- Device evidence follows `08-agent-protocol.md` §4–5.
- No credentials, keys or owner data.

The owner or the integrating agent reviews these files and updates the truth
snapshot, the phase gates and the regression matrix.
