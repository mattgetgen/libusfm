# Data-oriented design, phase B: the read API and node storage

Date: 2026-11-26. Branch `perf/dod`, after phase A. The current public API is rewritten freely: PR #1 is not merged, so the change lands in PR #1's API.

## Decisions (made by the user, 2026-11-26)

1. **A node is a value.** `USFM_Ast_GetNode(ast, i)` returns a 16 B `USFM_Node` by value, with the cheap, commonly used fields filled in. Everything else comes through accessors. No pointer into node storage is ever exposed.
2. **`end` is always absolute in the API.** It is one past the last node of the subtree, so skipping is `i = n.end`. Whether storage keeps absolute `end` or a subtree size is internal, decided by measurement, and may change later (incremental re-parse).
3. **No raw column view yet.** It will be added, versioned, when the bindings are built (roadmap phase 7), once storage has settled.

## Public API

```c
typedef struct USFM_Node {      /* 16 B: returned in two registers on x86-64 and AArch64 */
    USFM_Span span;             /* offset, length */
    uint32_t  end;              /* absolute: one past the last node of this subtree */
    uint16_t  marker;
    uint8_t   kind;
    uint8_t   level_flags;
} USFM_Node;

USFM_Node   USFM_Ast_GetNode(const USFM_Ast *ast, uint32_t i);
uint32_t    USFM_Ast_GetNodeCount(const USFM_Ast *ast);

/* Single-field accessors (inline where the header allows it) */
uint8_t     USFM_NodeKind(const USFM_Ast *ast, uint32_t i);
uint16_t    USFM_NodeMarker(const USFM_Ast *ast, uint32_t i);
uint8_t     USFM_NodeFlags(const USFM_Ast *ast, uint32_t i);
USFM_Span   USFM_NodeSpan(const USFM_Ast *ast, uint32_t i);
uint32_t    USFM_NodeEnd(const USFM_Ast *ast, uint32_t i);

/* Structure */
uint32_t    USFM_Node_Parent(const USFM_Ast *ast, uint32_t i);      /* built on first use; USFM_NIL for the root */
uint32_t    USFM_Node_FirstChild(const USFM_Ast *ast, uint32_t i);  /* USFM_NIL if none */
uint32_t    USFM_Node_NextSibling(const USFM_Ast *ast, uint32_t i); /* USFM_NIL if none */
const char *USFM_Node_Text(const USFM_Ast *ast, uint32_t i, uint32_t *len);
```

- **Removed:** `USFM_Ast_GetNodes`, the `parent` field, and the static asserts on node layout.
- **Existing helpers that take a `const USFM_Node *`** (level and flag getters) keep working on the value struct.
- **Names are provisional:** naming is reviewed once, in the implementation plan.

## Storage (internal, starting point)

- `meta[n]`: `{marker u16, kind u8, flags u8}`, 4 B.
- `end[n]`: `u32`, absolute (subtree size is measured as an alternative).
- `span[n]`: `{offset, length}`, 8 B.
- `parent[n]`: not written during the parse. It is built in one pass on the first `USFM_Node_Parent` call (measured at 1.1 ns per node) and freed with the AST.
- `trim_last_text` no longer reads `parent`: it remembers the depth of the last append instead.
- Every parser access goes through internal macros, so the storage can change in one place.

## Iterators and tables

- `USFM_VerseIter` today chases `parent` up from every item. It becomes a forward walk with its own small ancestor stack (measured at 1.35 ns per node for the equivalent query), so it doesn't force the parent column.
- Verse and chapter entries stay public structs for now. Idea #9 (derive `end_node`) is left for later, behind getters.
- The CLI (`main.c`) moves to the new API, as the first real consumer.

## Proving it

- **The differential tests stay:** a fast path against the reference, and UTF-8 against the always-per-run reference.
- **The corpus checksum becomes a checksum over `GetNode` values plus parents,** in node order. A one-time cross-check shows that at the switch-over commit it equals a checksum computed the old way (via `GetNodes`).
- **Unit tests** for `Parent`/`FirstChild`/`NextSibling`/`Text` on every tree shape the existing tests build.
- **Fuzzing:** a 10-minute run.
- **Mutation checks:** a parent column off by one, a `NextSibling` that walks past the parent, and the iterator stack at its depth limit.

## Measuring

- **Parse:** at most +2% cycles on every corpus, AVX2 and scalar.
- **Reads:** re-run `/tmp/dod/consumer.c`, ported to the public API, against the phase A HEAD. Walk, text extraction and kind/marker filters must be at least 1.3× faster on WEB-STRONGS and WEB.
- **Memory:** report node bytes per corpus, which drop about 20% without `parent`.
- **A failed bar is reported to the user** with the numbers before anything is reverted, because the API decisions above stand regardless of the storage result.

## Not in this phase

- The raw column view (bindings).
- The mutable document (a separate type later).
- Changes to the verse table layout.
- The stage-1 bitmap (phase C).
