# Phase B (read API and node storage) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** implement `docs/superpowers/specs/2026-11-26-dod-phase-b-read-api-design.md`:
- a value-returning node API;
- column storage behind internal macros;
- a parent column built on demand.

The tree must stay identical node for node.

**Architecture:** the work goes in three steps, each verified before the next:
1. Route every node access through accessors and macros, with no change in behaviour.
2. Change the public API to `GetNode` and the accessors, and move every consumer over.
3. Switch the storage to columns.

**Tech stack:** C99, the unity test build, corpus tests on every SIMD path, libFuzzer.

**Branch:** `perf/dod`, after phase A finishes. Never push.

**Measurement standard (from phase A):**
- normal and aligned (`-falign-functions=64`) builds;
- a byte-identical baseline copy in every block for noise;
- CPU 2, 9 rotated rounds, median;
- thermal waits: at or below 55 °C before a block, 70 °C before a round.

**Checksums** (until Task 3 redefines them):

| Corpus | Checksum |
| --- | --- |
| WEB | 36b590d2a81e528b |
| WEB-STRONGS | 53a3a8b91eea5749 |
| GRC-BYZ | 97a54f039cae4738 |
| HBO-WLC | a42faf844d23fe27 |
| ARB-VD | ce24d8c69445f7e2 |
| CMN-CUV | 549da8be55a53a1b |

---

### Task 1: Internal node macros, with an identical binary

**Files:** `usfm.h`

- [ ] **Step 1:** Add internal access macros or always-inline functions for every node field the parser touches: `USFM__N_KIND(ast, i)`, `_MARKER`, `_FLAGS`, `_SPAN_OFF`, `_SPAN_LEN`, `_END`, `_PARENT`, and their setters. Route every `nodes[x].field` in the parser, `close_top`, trim, the verse and chapter code and the iterators through them.
- [ ] **Step 2:** Confirm the AVX2 and scalar bench binaries are byte-identical to before with `-DNDEBUG` (`objdump -d`). With asserts on, only line numbers may differ.
- [ ] **Step 3:** Run `./build.sh test`. Expected: passes, checksums unchanged.
- [ ] **Step 4:** Commit: `refactor: route node field access through internal macros`.

### Task 2: Make `trim_last_text` independent of `parent`

**Files:** `usfm.h`

- [ ] **Step 1:** Replace the one parse-time read of `parent` in `trim_last_text` with "the last appended node is a direct child of the current top frame". For example, record the depth at the last append.
- [ ] **Step 2:** Mutation check: an off-by-one in the recorded depth must fail the tests.
- [ ] **Step 3:** Run `./build.sh test`, then commit: `refactor: trim no longer reads the parent field`.

### Task 3: The new public read API, with consumers moved over

**Files:** `usfm.h`, `main.c`, `tests/*`

- [ ] **Step 1: Naming.** Fix the names once and use them everywhere. Proposed, following the existing `USFM_Ast_*` / `USFM_Node_*` style:
  - `USFM_Ast_GetNode(ast, i)`, which returns `USFM_Node` by value;
  - `USFM_Ast_GetNodeCount(ast)`;
  - `USFM_Node_GetParent`, `USFM_Node_GetFirstChild`, `USFM_Node_GetNextSibling` and `USFM_Node_GetText`, each taking `(ast, i, …)`;
  - single-field accessors `USFM_Ast_GetNodeKind`, `…Marker`, `…Flags`, `…Span` and `…End`, taking `(ast, i)`.

  Put the final list in the commit body.
- [ ] **Step 2: The new `USFM_Node`.** It is 16 B: `{USFM_Span span; uint32_t end; uint16_t marker; uint8_t kind; uint8_t level_flags;}`. `end` is absolute. Static-assert 16 B.
  - `USFM_Node_GetLevel`, `GetFlags` and `HasFlags` keep taking a `const USFM_Node *` to the value.
  - Remove `USFM_Ast_GetNodes`.
- [ ] **Step 3: The parent column.** `USFM_Node_GetParent` builds it on first use: one pass over `end`, with an explicit stack (no recursion), bounded by the node count. The AST is const to callers, so the lazily built column lives in a mutable member. The user decided (2026-11-27) on both:
  - **built on first use by default,** documented as not thread-safe on that first call;
  - **a parse flag, `USFM_PARSE_BUILD_PARENTS`,** that builds it at the end of the parse, so a tree shared between threads never mutates.

  Test both paths and give the same answers. The column is freed in `USFM_Ast_Free`.
- [ ] **Step 4: `USFM_VerseIter`.** Replace the parent chase with a forward walk that keeps an ancestor stack, at most `USFM_STACK_DEPTH` deep. Its output must be identical: run every `test_iter` case and a whole-corpus comparison against the old iterator, kept temporarily in tests, then removed.
- [ ] **Step 5: Consumers.** Port `main.c` (all views, references and bench), `tests/check.h`, `dump.h`, `corpus_test.c`, `fuzz_ast.c` and every unit test to the new API.
  - The corpus checksum becomes a hash over the `GetNode` values plus `GetParent` in node order.
  - In this commit only, compute the old checksum alongside and assert they agree, which shows the tree is unchanged. Then record the new checksum values in this plan and in build.sh's expectations.
- [ ] **Step 6:** Run `./build.sh test`, `test-neon`, `test-wasm` and `release`; the CLI tests must pass unchanged.
- [ ] **Step 7:** Commit: `api: nodes as values with accessors; parent built on demand`.

### Task 4: Column storage

**Files:** `usfm.h`

- [ ] **Step 1:** Change storage behind the Task 1 macros:
  - `meta[n]` `{marker u16, kind u8, flags u8}`, `end[n]` `u32` and `span[n]`, as separate arrays in one allocation or several;
  - no `parent` written during the parse;
  - growth and the size estimate keep the current behaviour per column.
- [ ] **Step 2:** Run every test mode, including SDE when `vm.max_map_count` is low. Checksums must equal the Task 3 values.
- [ ] **Step 3: Mutation checks:**
  - a `meta`/`end` index mismatch after growth;
  - a span length not updated on close;
  - the parent column off by one.
- [ ] **Step 4: Measure the parse** with the phase A standard against Task 3's HEAD. Bar: at most +2% cycles on every corpus, AVX2 and scalar, in the normal build, and no worse in the aligned build.
- [ ] **Step 5: Measure reads.** Port `/tmp/dod/consumer.c` (if it's gone, rewrite it) to the public API: walk, text extraction, kind filter, marker filter, notes, ancestor. Run it against Task 3's HEAD (AoS storage behind the same API). Bar: at least 1.3× on walk, text and filter (warm) on WEB-STRONGS and WEB. Also report node bytes per corpus.
- [ ] **Step 6: Measure the alternatives.** Try storing a subtree size instead of absolute `end`, and keep whichever is faster overall.
- [ ] **Step 7:** Fuzz for 10 minutes.
- [ ] **Step 8:** Commit: `perf: node columns (meta, end, span); parent on demand`. If either bar fails, do not revert: report the numbers to the user, since the API decisions stand on their own.

### Task 5: Record

- [ ] Write `docs/superpowers/specs/2026-11-27-dod-phase-b-results.md` with:
  - the API as built;
  - the checksum change;
  - the parse and read tables for both builds;
  - node bytes;
  - mutation checks and fuzz stats.

  Commit it.
