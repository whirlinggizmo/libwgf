---
name: add-binding-call
description: Carry a new or changed public C call into the JS binding: regenerate, check staleness and types, reach it in the feature test, and run the binding's checks under node and in a browser. Use after adding or changing any WGF_API function or public enum.
---

# Adding a call to the binding

The JS binding (`wgf.js` and its typed layer, `wgf-typed.js`) and `libwgf-api.json` are generated from the headers (docs/BINDINGS.md explains how each kind of call maps); they are never hand-written. A new public call requires, in order:

1. **The C call observes the hard rule** (CONVENTIONS.md, "Public API"): handles typed by kind, math values returned only, text as `const char *`, a byte span or a caller-owned array with its count. `python3 tools/check_api.py`; a setter without a getter is either given one or listed in its `GETTERS_EXEMPT` with the reason.
2. **Its header comment** is its doc in JS too, and in `libwgf-api.json`: the first comment above it, or its group's. Say what it does now and every refusal.
3. **Regenerate**: `python3 tools/gen_binding.py`. It places the call by its name and first parameter -- a method of its kind's class (`wgf_actor_*` accepting an actor first: `actor.method(...)`), a method of an actor kind's subclass of `Actor` (`Shape2d`), a component's facet (`actor.collider`), a static of its kind (`Texture.create`), an enum, or a function of its header's namespace (`Draw.text`). If it stops with a call it can't map, the C call breaks a rule the binding relies on: fix the call, or (with a reason) add it to `SKIPPED` in `tools/mapping.py` (the generator's model), which the binding's runtime (`bindings/js/src/`) must then reach by hand.
4. **Check**: `python3 tools/check_js_binding.py` -- nothing stale, the declarations under TypeScript, the calls implemented in JS checked against C, and the JS examples in a browser.
5. **Reach it**: call it in the feature test (`bindings/js/tests/feature-test/feature.js`), checking its answer where it is the same on every target; `python3 tools/check_features.py` fails naming any call never made.
6. **A new kind of value** (not a handle, number, bool, enum, text, vector, byte span, or array) requires the generator to be taught first: `Binding.params_of` and `result_of` in `tools/mapping.py`, the JS binding's (`tools/jsbinding.py`'s `Emitter.call`, and `bindings/js/src/runtime.js` for the crossing), `tools/apijson.py` if the file must express something new (raise its `format`), and docs/BINDINGS.md's "How values cross", with a line in `bindings/js/tests/types.ts`.
7. **The web host's exports** (`hosts/web/exports.json`) are regenerated with the rest; commit the generated files with the header change, in one commit. A change to `api_digest` is a new API for the bindings outside libwgf: their sessions are told. Then verify, the tier CONVENTIONS.md's "Verifying" specifies (the quick tier, `python3 tools/verify_builds.py --quick`, before a commit).
