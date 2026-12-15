# Agent instructions

Read [docs/CONVENTIONS.md](docs/CONVENTIONS.md) before changing code, layout, build files, or docs, and follow it; [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) is how libwgf works now, and [docs/ROADMAP.md](docs/ROADMAP.md) what is left. Every rule lives in a developer doc, once; this file only links to them and adds what an agent needs.

## Rules that are easy to break

Each is CONVENTIONS.md's; the words here only find it.

- The layer table, and that dependencies point down ("Layers and dependencies").
- An optional part reached through its hook, never by name ("Layers and dependencies").
- The hard rule: what a public call may accept and return; handles typed by kind; math values returned, never accepted ("Public API").
- A resource's public create is a shell over a private function, which libwgf's own code calls; inside libwgf, `wgf_core_priv_resource_release`, never `wgf_resource_release` ("Public API").
- No backend identifier in a public header ("Public API", "Other rules").
- `dist/`, the staged SDK, never `build/`, for anything built against the library; `dist/` contains the SDK alone ("Build").
- Third-party source in `deps/`, never fetched ("Dependencies").
- Tools in Python, standard library only; nothing in shell; no regular expressions over C source ("Tooling").
- Which doc is true, and what moves to HISTORY.md ("Docs").
- How prose reads, in docs, comments, and commit messages: passive voice (what is done, not who does it), the precise Latinate verb ("accepts", "requires", "returns", not "takes", "needs", "gives"), the verb negated, not a noun ("doesn't require anything", not "requires nothing"), and no ellipsis (each sentence with its verb: "its clips play in step", not "its clips in step") ("Writing").
- The quick tier before every commit (a commit of docs alone, `tools/check_docs.py`), plus the steps a change to the bindings, web host, or a platform touches ("Verifying").

## Agent practice

- Before a feature, look at how helix-raylib and helix-legacy did it (`../helix/engines/raylib`, `../helix-legacy`; read-only), and carry what is right. The goal is helix-raylib's feature set as a floor (docs/ROADMAP.md).
- Before every commit: review the diff against docs/CONVENTIONS.md and run the quick tier, `python3 tools/verify_builds.py --quick` (a commit of docs alone: `python3 tools/check_docs.py`). Report each skip as a skip.
- After every push, watch its CI run to the end; `--push` runs CI's checks here first, for a change likely to fail them (CONVENTIONS.md, "Verifying").
- Commit small; push each verified commit to `main`, check that CI passes, and fix a CI failure before new work.
- The skills in `.claude/skills/` are the steps for repeated work: adding a component, a binding call, or an example.
