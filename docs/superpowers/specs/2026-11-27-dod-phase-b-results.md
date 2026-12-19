# Data-oriented design, phase B: results

Plan: [2026-11-27-dod-phase-b-read-api.md](../plans/2026-11-27-dod-phase-b-read-api.md).
Design: [2026-11-26-dod-phase-b-read-api-design.md](2026-11-26-dod-phase-b-read-api-design.md).
Branch `perf/dod`, after phase A (`2d95539`). Local only, not pushed.

| Commit | What |
| --- | --- |
| `cfc9d43` | Task 1: every node access goes through internal macros over a *node view* |
| `4c79c15` | Task 2: `trim_last_text` no longer reads `parent` |
| `0e00b48` | Task 3: the public API; nodes as values; parent built on demand |
| `66995f6` | Trim uses one last-close mark instead of a per-append count |
| `a78ec61` | Task 4: node columns (meta, end, span); parent on demand |

## Summary

- **Parse:** columns are faster than the array of structs on every
  corpus, in both builds. Cycles fall 0.6–5.4% (AVX2) and 0–3.5%
  (scalar); stores fall about 4.5% everywhere. Against the phase A
  head, the whole of phase B is 0.3–3.7% faster in cycles. **Bar met**
  (at most +2%).
- **Reads:** filters over one field (kind, marker, notes) are 3× faster
  on WEB-STRONGS and about 2× on GRC-BYZ; text is 1.45×; the ancestor
  query 1.5–1.6×. On the small corpora (under about 250k nodes, which
  fit in cache either way) the gains are 1.1–1.35×, and the full walk
  is **9% slower**. **Bar partly missed:** walk misses 1.3× on both
  WEB-STRONGS (1.20×) and WEB (0.91×); on WEB, text (1.09×) and the
  filters (1.16×) miss too.
- **Memory:** 24 → 16 bytes per node (−33%), plus 4 bytes per node for
  the parent column when a caller asks for parents.
- **Subtree size instead of absolute end:** no gain on the parse, and
  the ancestor query is 9–13% slower. Absolute `end` stays.

## The API as built

```c
typedef struct USFM_Node {      /* 16 B, by value */
    USFM_Span   span;
    uint32_t    end;            /* absolute: one past the subtree */
    USFM_Marker marker;
    uint8_t     kind;           /* 0 for an index out of range */
    uint8_t     level_flags;
} USFM_Node;

uint32_t    USFM_Ast_GetNodeCount(const USFM_Ast *ast);
USFM_Node   USFM_Ast_GetNode(const USFM_Ast *ast, uint32_t i);
uint8_t     USFM_Ast_GetNodeKind(const USFM_Ast *ast, uint32_t i);
USFM_Marker USFM_Ast_GetNodeMarker(const USFM_Ast *ast, uint32_t i);
uint8_t     USFM_Ast_GetNodeLevelFlags(const USFM_Ast *ast, uint32_t i);
USFM_Span   USFM_Ast_GetNodeSpan(const USFM_Ast *ast, uint32_t i);
uint32_t    USFM_Ast_GetNodeEnd(const USFM_Ast *ast, uint32_t i);
uint32_t    USFM_Node_GetParent(const USFM_Ast *ast, uint32_t i);
uint32_t    USFM_Node_GetFirstChild(const USFM_Ast *ast, uint32_t i);
uint32_t    USFM_Node_GetNextSibling(const USFM_Ast *ast, uint32_t i);
const char *USFM_Node_GetText(const USFM_Ast *ast, uint32_t i, uint32_t *length);
```

- **Names** follow the existing `USFM_Object_GetThing` pattern rather
  than the design's provisional `USFM_NodeKind`. The flags getter is
  `GetNodeLevelFlags`, because the byte holds both the level and the
  flags (the existing `USFM_Node_GetLevel` / `GetFlags` split it).
- **Parent column:** built in one O(n) pass on the first
  `USFM_Node_GetParent` or `GetNextSibling` call, without a stack (the
  parent of `i` is the nearest of `i-1`, its parent, … whose `end` is
  past `i`). If that allocation fails, the call falls back to a
  backward scan and still answers correctly. The new parse flag
  `USFM_PARSE_BUILD_PARENTS` builds it during the parse instead, and
  fails the parse with NOMEM if it can't.
- **Removed:** `USFM_Ast_GetNodes`, the stored `parent`, and the
  layout asserts (only the 16 B size is asserted).
- **`USFM_VerseIter`** no longer climbs `parent`: it keeps its own stack
  of open containers, so it never builds the parent column. The struct
  grows from 24 to 280 bytes (`stack[USFM_STACK_DEPTH]`). It is a
  caller-stack value, so this costs no allocation. A comparison of the
  old and new iterators over every verse of the corpora, with 16 flag
  sets, found 0 differences in 31,438,340 items.
- **Consumers ported:** the CLI (`main.c`), `dump.h`, the corpus test,
  the fuzzer and every unit test.

## Deviations from the plan

- **Task 1 is not byte-identical.** Indexing `ast->nodes` directly in
  each macro cost about 1% more instructions and up to 2.4% cycles:
  after a `uint8_t` store the compiler must reload `ast->nodes`,
  because a byte store may alias anything. The fix is a *node view*, a
  local copy of the storage pointers taken once per function. With it,
  cycles were within noise of phase A.
- **Trim uses a last-close mark, not "the depth of the last append".**
  The depth rule is not exact after a trim removes a node. The first
  replacement, a per-frame count of trailing texts, cost +2.1%
  instructions and +3.7% stores. The kept rule: a node belongs to the
  top frame if and only if no close happened after it was appended. So
  the parser records the node count at each close (`closed_at`) and
  trim compares against it: one store per close, none per append.
- **The read bench compares against Task 3's head,** where the same API
  sits on the array-of-structs storage, as the plan says. (The design
  said phase A's head, but that has no `GetNode`, so the same consumer
  cannot run on it.)

## Checksums

The corpus checksum now hashes `USFM_Node_GetParent`, then the
`USFM_Ast_GetNode` fields, in node order: the same values in the same
order as the old hash over `GetNodes`. So the plan's values are
unchanged, at every commit and on all four paths (scalar, SSSE3, AVX2,
NEON):

| WEB | WEB-STRONGS | GRC-BYZ | HBO-WLC | ARB-VD | CMN-CUV |
| --- | --- | --- | --- | --- | --- |
| `36b590d2a81e528b` | `53a3a8b91eea5749` | `97a54f039cae4738` | `a42faf844d23fe27` | `ce24d8c69445f7e2` | `549da8be55a53a1b` |

## Method

As in phase A (clang 14, `-O3 -march=native`, asserts on; AVX2 with
`-mno-avx512f`, scalar with `-DUSFM_SIMD_NONE`; normal and aligned
builds; `taskset -c 2`; 9 rotated rounds; median of each round's
fastest pass; a byte-identical copy of each baseline for noise; 55 °C
before a block, 70 °C before a round). Two additions:

- **A load gate.** Another session was running a CPU stress test on the
  same machine during this work. Each round now first waits until the
  CPUs other than 2 and its sibling 3 are below 0.6 busy cores (an idle
  desktop is about 0.3), and logs that load during the round. The raw
  per-round results are kept, so rounds with load can be compared with
  quiet ones.
- **Measured effect of that load: none worth reporting.** One parse
  round of 54 ran with 0.83 foreign cores; dropping it moves no median
  by more than 0.3 points. An earlier AVX2 block whose last round
  overlapped the stress test agrees with the gated block within noise
  (WEB −4.18% vs −4.19%).

## Parse

Cycles, instructions and stores in millions; Δ is columns against the
array of structs (Task 3 + the trim mark, `66995f6`). The noise band is
the largest |Δ| of the identical copy in the same block.

### AVX2 (noise band 0.75% normal, 0.99% aligned)

| Corpus | Cycles | Δ normal | Δ aligned | Instr. Δ | Stores Δ |
| --- | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.98 → 17.23 | −4.19% | −2.58% | −3.43% | −4.23% |
| WEB-STRONGS | 139.40 → 136.50 | −2.08% | −2.02% | −1.32% | −4.90% |
| GRC-BYZ | 27.96 → 27.73 | −0.81% | −1.95% | −1.28% | −4.90% |
| HBO-WLC | 8.44 → 8.11 | −3.87% | −2.45% | −2.69% | −4.02% |
| ARB-VD | 12.49 → 11.94 | −4.47% | −2.13% | −2.78% | −4.08% |
| CMN-CUV | 19.81 → 19.15 | −3.33% | −2.33% | −2.60% | −4.17% |
| 01DFM | 3.90 → 3.69 | −5.39% | −2.36% | −3.97% | −4.28% |
| ALB900a | 139.46 → 138.68 | −0.57% | −0.51% | −0.34% | −4.03% |

### Scalar (noise band 0.96% normal, 1.25% aligned)

| Corpus | Cycles | Δ normal | Δ aligned | Instr. Δ | Stores Δ |
| --- | ---: | ---: | ---: | ---: | ---: |
| WEB | 28.69 → 28.65 | −0.14% | −2.73% | −2.26% | −4.57% |
| WEB-STRONGS | 183.42 → 182.08 | −0.73% | −3.46% | −4.10% | −4.21% |
| GRC-BYZ | 41.99 → 41.98 | −0.02% | −2.37% | −3.72% | −4.20% |
| HBO-WLC | 24.72 → 24.74 | +0.05% | −0.81% | −1.11% | −4.38% |
| ARB-VD | 35.14 → 35.16 | +0.07% | −1.13% | −1.17% | −4.43% |
| CMN-CUV | 32.13 → 31.69 | −1.38% | −2.53% | −2.74% | −4.31% |
| 01DFM | 4.68 → 4.51 | −3.54% | −2.19% | −3.45% | −4.52% |
| ALB900a | 606.20 → 606.11 | −0.02% | −0.20% | −0.05% | −4.39% |

### All of phase B against phase A's head (`2d95539`)

| Corpus | AVX2 normal | AVX2 aligned | Scalar normal | Scalar aligned |
| --- | ---: | ---: | ---: | ---: |
| WEB | −2.94% | −1.03% | −1.33% | −2.00% |
| WEB-STRONGS | −1.41% | −1.39% | −3.66% | −2.66% |
| GRC-BYZ | −0.43% | −1.08% | −2.63% | −1.93% |
| HBO-WLC | −2.31% | −1.62% | −0.27% | −0.86% |
| ARB-VD | −3.02% | −1.63% | −0.79% | −1.05% |
| CMN-CUV | −2.60% | −1.50% | −3.01% | −2.18% |
| 01DFM | −3.66% | −1.24% | −4.83% | −0.87% |
| ALB900a | −0.94% | −0.91% | +0.06% | −0.15% |

The parse no longer writes `parent` (one store per node), and each
close writes `end` into a 4 B column instead of the middle of a 24 B
record.

## Reads

`rbench.c` (a scratch program) parses each corpus once, builds the
parent column (so the numbers are warm), then times six consumer
loops over the public API, 9 passes each, best pass per round, median
of 9 rounds. Each loop's result is checked to be identical across
versions.

- **walk:** `GetNode` on every node, summing every field.
- **text:** `GetNodeKind` on every node; `GetText` on each TEXT.
- **kind / marker:** count VERSE nodes / `\w` nodes.
- **notes:** count NOTE nodes, skipping each note's subtree.
- **ancestor:** for each TEXT, climb `GetParent` to the nearest PARA.

Speed-up of columns over the array of structs, AVX2 build. Reading
uses no SIMD; the scalar build's table is within 0.15× of this one
everywhere (WEB-STRONGS ancestor 1.50× there, the largest gap).
The identical-copy noise is within ±1% except GRC-BYZ (up to 8% on the
sub-2-Mcycle loops).

| Corpus | Nodes | walk | text | kind | marker | notes | ancestor |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 188,102 | 0.91× | 1.09× | 1.16× | 1.18× | 1.15× | 1.12× |
| WEB-STRONGS | 2,861,048 | 1.20× | 1.45× | 3.04× | 3.07× | 3.02× | 1.63× |
| GRC-BYZ | 576,925 | 1.01× | 1.46× | 2.11× | 2.04× | 2.13× | 1.41× |
| HBO-WLC | 72,855 | 0.92× | 1.10× | 1.20× | 1.19× | 1.35× | 1.28× |
| ARB-VD | 105,749 | 0.92× | 1.11× | 1.16× | 1.16× | 1.35× | 1.24× |
| CMN-CUV | 246,564 | 0.92× | 1.08× | 1.15× | 1.15× | 1.22× | 1.15× |
| 01DFM | 42,292 | 0.92× | 1.12× | 1.12× | 1.13× | 1.31× | 1.33× |
| ALB900a | 97,137 | 0.91× | 1.00× | 1.21× | 1.18× | 1.36× | 1.27× |

**Why the bar is missed where it is.** The big wins come when the
nodes don't fit in cache: a filter then reads 4 bytes per node instead
of 24. WEB's nodes are 4.5 MB as records and 3 MB as columns, so both
fit in the last-level cache and the loop is bound by instructions, not
memory. The full walk reads every field, so columns save no bytes; it
reads three streams instead of one, and on cached data that costs
about 9%. (The large corpus still gains 1.20× on the walk, from
dropping the 4 B `parent` that no reader asked for.)

## Subtree size instead of absolute `end` (not kept)

Storage held `size = end − i`; the API still returns absolute `end`.

- **Parse:** within noise in both builds (instructions +0.1%, stores
  equal).
- **Reads:** text is mixed (0.95–1.09×); kind and walk are equal;
  marker and notes 0.90–1.00×; the ancestor query is slower on every
  corpus, 0.86–0.91× in the AVX2 build and 0.87–0.99× in scalar (every
  `end` read in the parent-column walk adds `i` back).

Absolute `end` stays. Incremental re-parse (which motivated the size
form) can revisit this.

## Node bytes

| Corpus | Nodes | Records (24 B), MB | Columns (16 B), MB | Parent column (4 B), MB |
| --- | ---: | ---: | ---: | ---: |
| WEB | 188,102 | 4.51 | 3.01 | 0.75 |
| WEB-STRONGS | 2,861,048 | 68.67 | 45.78 | 11.44 |
| GRC-BYZ | 576,925 | 13.85 | 9.23 | 2.31 |
| HBO-WLC | 72,855 | 1.75 | 1.17 | 0.29 |
| ARB-VD | 105,749 | 2.54 | 1.69 | 0.42 |
| CMN-CUV | 246,564 | 5.92 | 3.95 | 0.99 |
| 01DFM | 42,292 | 1.02 | 0.68 | 0.17 |
| ALB900a | 97,137 | 2.33 | 1.55 | 0.39 |

−33% per node (the design expected about 20%). The parent column is
only allocated for callers that ask for parents or siblings.

## Checks

- **Every task:** `./build.sh test` (four paths, every checksum,
  differential and CLI golden tests), `test-neon`, `test-wasm` and
  `release` exit 0 with no warnings.
- **`test-avx512` was not run.** Intel SDE fails to start while
  `vm.max_map_count` is 2147483642 (it reads at most 9 digits); it needs
  `sudo sysctl vm.max_map_count=1048576` first.
- **New tests:** node structure (`GetParent`, `GetFirstChild`,
  `GetNextSibling`, `GetText` and every getter, checked against
  `GetNode` on every tree the tests build), the NULL and out-of-range
  rules, a trim chain (`\p a \nd* \esbe\esbe\p b`), a parent column
  that can't be allocated (both the lazy fallback and
  `USFM_PARSE_BUILD_PARENTS`), and a verse iterator 62 containers deep.
- **Mutation checks (each made the tests fail):**
  - trim count: no decrement, no reset on close, a flag instead of a
    count, counting any kind, off by one;
  - trim mark: no mark on close, compare off by one, close off by one,
    no kind check;
  - columns: growth copies `meta` from `end`, growth copies `end` one
    short, close doesn't update the span length, parent column off by
    one, the parent fallback off by one;
  - iterator: a stack limited to 32.
- **Fuzzing:** `fuzz_ast` (ASan + UBSan, AVX2) on the Task 4 tree,
  600 s with the dictionary and seeds: 631,879 runs (1,051/s), coverage
  3,474 → 3,522 edges, 2,675 new units, no crash, leak or sanitizer
  report.
