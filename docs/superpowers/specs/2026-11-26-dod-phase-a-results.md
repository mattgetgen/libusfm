# Data-oriented design, phase A: results

Plan: [2026-11-26-dod-phase-a.md](../plans/2026-11-26-dod-phase-a.md).
Branch `perf/dod`, off `feat/simd` at `f1625cc`.

## Method

- **Builds:** clang 14, `-std=c99 -O3 -march=native`, asserts on. AVX2
  adds `-mno-avx512f`; scalar adds `-DUSFM_SIMD_NONE`.
- **Aligned builds (the standard from the A2 re-measure on):** every
  binary is also built with `-falign-functions=64 -mllvm
  -align-all-nofallthru-blocks=5` (functions on 64 B, every block not
  reached by fall-through on 32 B). Then a change that moves code does
  not also move the alignment of unrelated functions and loops. A block
  runs the normal and the aligned binaries of both versions together,
  plus a byte-identical copy of each baseline binary (six binaries,
  rotated). A layout change is kept when:
  - the aligned build is faster on most corpora and no corpus is more
    than 0.5% slower; and
  - on the normal build, no corpus is slower by more than the noise
    band. The **noise band** is the largest |Δ| in cycles of the
    identical copy against its original over the eight corpora, in the
    same block and build.

  The aligned build says whether the change itself is faster. The
  normal build says whether a user's build will see placement luck
  larger than the noise.
- **Bench:** `tests/bench.c` built against each version's `usfm.h`, in a
  /tmp copy that prints cycles, instructions and stores (millions, three
  decimals) of the fastest pass. Stores are
  `cpu_core/mem_inst_retired.all_stores/u` (raw event 0x82d0 on the
  `cpu_core` PMU); all counters are user-space only.
- **Runs:** `taskset -c 2`, `-n 27` (ALB900a `-n 9`), 9 rounds. Within a
  round the versions run interleaved per corpus, their order rotated each
  round. Each figure is the median over rounds of each round's fastest
  pass.
- **Noise:** **base2** is a byte-identical copy of the baseline binary,
  run as a third version. The baseline column pools the base and base2
  rounds (18 values); the noise line gives base2 against base alone.
  The same holds for each build in the six-binary blocks.
- **Thermals:** each block starts at or below 55 °C (`x86_pkg_temp`) and
  each round at or below 70 °C. The package still reaches 83–85 °C by the
  end of a round.
- **Corpora:** the six committed ones, plus ALB900a and 01DFM (local only).
- **Checks for each kept change:** `./build.sh test`, `test-neon`,
  `test-wasm`, `release` and `test-avx512` under Intel SDE
  (`vm.max_map_count` is 1048576) all exit 0 with no warnings; every
  corpus shows 0 fast-path and 0 UTF-8 reference differences, with the
  plan's checksums.

## A1. Token without `memset` (kept)

**Change:**
- `USFM_ScanToken` drops from 28 to 20 bytes:
  - `name_offset` is derived (`usfm__tok_name_offset`: span offset + 1,
    + 1 more when `USFM_TF_NESTED`);
  - `reserved` is gone;
  - `first_loose` (runs) and `name_length` (markers) share a union.
- `usfm__tok` (a 28 B `memset` plus defaults, then field rewrites) is
  replaced by two always-inlined constructors that write each field once:
  - `usfm__tok_run` for TEXT, ARGUMENT, ATTRIBUTES and OPTBREAK;
  - `usfm__tok_marker` for markers, where `usfm__classify` writes `row`
    and `marker` straight into the token and returns the level bits.
- Two changes the store counts showed were needed:
  - `usfm__check_utf8` takes the token's kind and span by value and
    returns the flag to set. Before, the fast path passed `&t` to this
    out-of-line function, so its text token always lived in memory.
  - `usfm__char_body_fast` scans markers into a second token `m` (handed
    to `usfm__scan_marker` and the push-back slot). The run token `t` is
    now seen only by inlined code and stays in registers.
- The constructors must be always-inline (`USFM__INLINE`, moved up the
  file). With plain `static`, clang outlined `usfm__tok_marker` and its
  register saves and restores ate most of the saving.

**First attempt, constructors only:** WEB-STRONGS instructions −0.1%,
stores −1.7%, cycles +2%. With the token's address escaping, clang had
already dropped most of the dead `memset` stores, and two 4-byte span
stores replaced one 8-byte store.

**AVX2** (M = millions):

Block start 55 °C; round starts 53–66 °C; end of block 85 °C.

| Corpus | Cycles base | a1 | Δ | Instr. base | a1 | Δ | Stores base | a1 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.956 | 18.026 | +0.39% | 83.919 | 83.039 | -1.05% | 12.075 | 11.581 | -4.09% |
| WEB-STRONGS | 143.647 | 139.281 | -3.04% | 800.716 | 774.698 | -3.25% | 121.580 | 105.470 | -13.25% |
| GRC-BYZ | 28.833 | 28.054 | -2.70% | 164.843 | 159.623 | -3.17% | 24.456 | 21.211 | -13.27% |
| HBO-WLC | 8.361 | 8.347 | -0.17% | 39.317 | 39.117 | -0.51% | 4.350 | 4.224 | -2.90% |
| ARB-VD | 12.347 | 12.321 | -0.21% | 57.090 | 56.758 | -0.58% | 6.441 | 6.241 | -3.10% |
| CMN-CUV | 20.031 | 19.818 | -1.06% | 98.794 | 97.198 | -1.62% | 14.168 | 13.173 | -7.02% |
| 01DFM | 3.885 | 3.849 | -0.93% | 19.561 | 19.306 | -1.30% | 3.015 | 2.869 | -4.84% |
| ALB900a | 139.097 | 138.738 | -0.26% | 411.445 | 411.190 | -0.06% | 5.722 | 5.561 | -2.81% |

Noise (base2, a copy of the base binary, against base), cycles: WEB +0.34%, WEB-STRONGS -0.00%, GRC-BYZ -0.01%, HBO-WLC -0.76%, ARB-VD +0.10%, CMN-CUV +0.03%, 01DFM +0.36%, ALB900a +0.13%.

AVX2 repeat block (WEB row): cycles +0.47%, instructions -1.05%, stores -4.09%. Noise in that block (base2, a copy of the base binary, against base), cycles: WEB +0.56%, WEB-STRONGS +0.02%, GRC-BYZ -0.04%, HBO-WLC -0.11%, ARB-VD +1.08%, CMN-CUV +0.00%, 01DFM +0.05%, ALB900a -0.05%.

**Scalar:**

Block start 55 °C; round starts 54–66 °C; end of block 83 °C.

| Corpus | Cycles base | a1 | Δ | Instr. base | a1 | Δ | Stores base | a1 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 29.685 | 29.367 | -1.07% | 128.054 | 126.669 | -1.08% | 11.241 | 10.605 | -5.66% |
| WEB-STRONGS | 186.641 | 185.019 | -0.87% | 784.242 | 763.900 | -2.59% | 106.804 | 90.585 | -15.19% |
| GRC-BYZ | 42.690 | 42.551 | -0.32% | 173.987 | 169.927 | -2.33% | 21.463 | 18.199 | -15.21% |
| HBO-WLC | 25.027 | 25.063 | +0.14% | 93.458 | 93.037 | -0.45% | 4.033 | 3.857 | -4.36% |
| ARB-VD | 35.597 | 35.499 | -0.28% | 132.637 | 131.994 | -0.48% | 5.985 | 5.711 | -4.58% |
| CMN-CUV | 33.050 | 32.833 | -0.66% | 124.515 | 122.840 | -1.35% | 12.934 | 11.866 | -8.26% |
| 01DFM | 4.890 | 4.803 | -1.79% | 22.256 | 21.875 | -1.71% | 2.879 | 2.702 | -6.15% |
| ALB900a | 607.611 | 607.870 | +0.04% | 2822.669 | 2822.122 | -0.02% | 5.303 | 5.076 | -4.28% |

Noise (base2, a copy of the base binary, against base), cycles: WEB +0.12%, WEB-STRONGS -0.02%, GRC-BYZ +0.05%, HBO-WLC +0.27%, ARB-VD -0.05%, CMN-CUV -0.11%, 01DFM +0.14%, ALB900a +0.02%.

**Verdict: kept.**
- Instructions fell 3.3% on WEB-STRONGS and 1.05% on WEB (AVX2).
- Stores fell 13.3% on WEB-STRONGS and GRC-BYZ.
- On WEB, stores fell 4.1% (AVX2) and 5.7% (scalar). If the 5% stores
  criterion also applies to WEB, AVX2 WEB misses it by 0.9 points. The
  plan names corpora only for the instruction criterion, so this is
  counted as met.
- No corpus is more than 0.5% slower against the pooled baseline. AVX2
  WEB is +0.39% and +0.47% in the two blocks, but the identical base2
  binary itself drifted +0.34% and +0.56% from base. Against base alone
  WEB reads +0.56% and +0.61%: inside the noise, but over the line on a
  strict reading.
- Cycles fell 2.7–3.0% on WEB-STRONGS and GRC-BYZ (AVX2).

**Mutation checks** (each in a /tmp copy, with `./build.sh test`):
- `first_loose` not passed to the TEXT constructor (always `USFM_NIL`):
  caught (2 failed checks).
- The TEXT constructor never writes the union: caught (parser invariant
  failures).
- The derived `name_offset` ignores the nesting `+`: **not caught at
  first.** No test had a nested unknown marker (`\+zq … \+zq*`), the
  only case where the name offset changes the parse; for known markers
  the fast path just falls back to the slow path. Added
  `test_unknown_nested_char_span` (tree and diagnostics), which catches
  it (2 failed checks).

**Surprises:**
- The `memset` was not the cost: clang already removed most of its dead
  stores. The stores came from a token that had to live in memory
  because its address escaped to an out-of-line function, and from
  register saves in outlined helpers.
- Callee-saved register pushes in `usfm__scan_next` and
  `usfm__scan_marker` are still about a third of the stores left in those
  functions on WEB.

## A2. Parser tidy-up (dropped; re-measured below)

**Change** (on top of A1; parked on the local branch `perf/dod-a2-tidy`, commit `ab79689`):
- `USFM_Parser` reordered so that the per-token and per-node fields share
  line 0 with the AVX2 / scalar scanner:
  - `ast`, `scan`, `depth`, the cached top frame, `has_peeked`,
    `failed`, `check_utf8`, `last_end` and `text_*` come first;
  - then `fast`, `version*`, `chapter_open` and `peeked`;
  - then the frame stack, then the closer tables.
- `top_kind` and `top_node` cached as fields:
  - set by `usfm__open` and `usfm__close_top` (`usfm__sync_top`);
  - read by `usfm__top_kind`, `usfm__append` (the parent),
    `trim_last_text` and three others;
  - `top_node` is `USFM_NIL` before the BOOK frame, so `append` loses
    its depth branch.
- The parse zeroes only the fields before `stack` (about 120 B instead of
  5064 B). The closer tables after it are zeroed on the first
  `usfm__closer_ahead` (`closers_ready`). The lookahead unit tests call
  `usfm__sync_top` after setting `depth` by hand.
- All checks passed (test, neon, wasm, release, SDE; checksums
  unchanged).

**AVX2** (against A1; a1b is a copy of the A1 binary):

Block start 55 °C; round starts 55–69 °C; end of block 88 °C.

| Corpus | Cycles a1 | a2 | Δ | Instr. a1 | a2 | Δ | Stores a1 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.968 | 18.131 | +0.91% | 83.039 | 81.588 | -1.75% | 11.581 | 12.002 | +3.64% |
| WEB-STRONGS | 139.267 | 139.650 | +0.28% | 774.698 | 757.498 | -2.22% | 105.470 | 109.996 | +4.29% |
| GRC-BYZ | 28.044 | 28.112 | +0.24% | 159.623 | 156.127 | -2.19% | 21.211 | 22.116 | +4.27% |
| HBO-WLC | 8.372 | 8.418 | +0.54% | 39.117 | 38.475 | -1.64% | 4.224 | 4.350 | +2.98% |
| ARB-VD | 12.321 | 12.481 | +1.30% | 56.758 | 55.856 | -1.59% | 6.241 | 6.438 | +3.16% |
| CMN-CUV | 19.828 | 19.913 | +0.43% | 97.198 | 95.498 | -1.75% | 13.173 | 13.682 | +3.86% |
| 01DFM | 3.865 | 3.937 | +1.85% | 19.306 | 19.046 | -1.35% | 2.869 | 2.996 | +4.43% |
| ALB900a | 139.919 | 139.707 | -0.15% | 411.190 | 410.341 | -0.21% | 5.561 | 5.728 | +3.00% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: WEB -0.67%, WEB-STRONGS +0.19%, GRC-BYZ -0.18%, HBO-WLC +0.57%, ARB-VD -0.08%, CMN-CUV +0.14%, 01DFM +0.49%, ALB900a +0.07%.

**Scalar:**

Block start 55 °C; round starts 56–67 °C; end of block 87 °C.

| Corpus | Cycles a1 | a2 | Δ | Instr. a1 | a2 | Δ | Stores a1 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 29.462 | 29.095 | -1.25% | 126.669 | 125.161 | -1.19% | 10.605 | 11.028 | +3.99% |
| WEB-STRONGS | 185.047 | 184.764 | -0.15% | 763.900 | 739.799 | -3.15% | 90.585 | 95.750 | +5.70% |
| GRC-BYZ | 42.622 | 42.298 | -0.76% | 169.927 | 165.031 | -2.88% | 18.199 | 19.235 | +5.69% |
| HBO-WLC | 25.069 | 24.812 | -1.03% | 93.037 | 92.373 | -0.71% | 3.857 | 3.984 | +3.29% |
| ARB-VD | 35.636 | 35.256 | -1.07% | 131.994 | 131.063 | -0.71% | 5.711 | 5.909 | +3.47% |
| CMN-CUV | 32.822 | 32.583 | -0.73% | 122.840 | 120.830 | -1.64% | 11.866 | 12.396 | +4.47% |
| 01DFM | 4.801 | 4.787 | -0.30% | 21.875 | 21.602 | -1.25% | 2.702 | 2.831 | +4.77% |
| ALB900a | 609.941 | 609.011 | -0.15% | 2822.122 | 2821.242 | -0.03% | 5.076 | 5.244 | +3.31% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: WEB -0.15%, WEB-STRONGS +0.14%, GRC-BYZ -0.30%, HBO-WLC +0.15%, ARB-VD -0.10%, CMN-CUV -0.14%, 01DFM +0.25%, ALB900a -0.07%.

**Micro-bench:** 10,000 single-verse inputs. Each is one line
(`\v N w w \w w\w* w w.`, 33–48 B, 414 KB in all), parsed and freed
one after another; fastest of 27 passes, 9 rotated rounds. The program
is a /tmp variant of `tests/bench.c` and is not in the repository: it
needs no corpus and only exists to measure per-parse fixed costs.

AVX2:

Block start 51 °C; round starts 50–51 °C; end of block 84 °C.

| Corpus | Cycles a1 | a2 | Δ | Instr. a1 | a2 | Δ | Stores a1 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| micro | 7.914 | 7.042 | -11.02% | 33.593 | 33.073 | -1.55% | 5.329 | 5.529 | +3.75% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: micro -0.29%.

Scalar:

Block start 49 °C; round starts 48–59 °C; end of block 83 °C.

| Corpus | Cycles a1 | a2 | Δ | Instr. a1 | a2 | Δ | Stores a1 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| micro | 8.503 | 7.357 | -13.48% | 32.429 | 31.789 | -1.97% | 4.740 | 4.940 | +4.22% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: micro -0.04%.

**Verdict: dropped.**
- The criterion is met twice over:
  - instructions fall 1.6–2.2% on every normal corpus;
  - micro-bench cycles fall 11.0% (AVX2) and 13.5% (scalar).
- But the AVX2 bench is more than 0.5% slower on WEB (+0.91%), ARB-VD
  (+1.30%) and 01DFM (+1.85%), with the a1 copy within ±0.7%.
- Scalar is faster on every corpus.

**What the AVX2 slowdown is:** code placement, not the change.
- Splitting A2 into its parts (quick blocks, 9 rounds, cycles against
  A1) gives AVX2 slowdowns of up to 2% for every combination. That
  includes "reorder + lazy closers, no cache", which runs the same
  instructions as A1 to within 0.1%.
- Rebuilt with `-falign-functions=64 -mllvm
  -align-all-nofallthru-blocks=5`, so that code moves don't shift
  function and block alignment, the full A2 is faster than A1 on all
  four corpora tried (WEB −2.39%).

| Variant | WEB | ARB-VD | 01DFM | WEB-STRONGS |
| --- | ---: | ---: | ---: | ---: |
| A2 as measured | +0.62% | -0.23% | +1.55% | +0.39% |
| cache + lazy closers, old field order | +1.94% | -0.04% | +0.44% | +0.02% |
| A2 caching top_kind only | +1.83% | +0.50% | +0.98% | +0.86% |
| reorder + lazy closers, no cache | +0.82% | +0.31% | +0.67% | +0.85% |
| a1 copy (noise) | -0.01% | +0.18% | -0.03% | +0.02% |
| A2, aligned build, against aligned a1 | -2.39% | -0.37% | -0.89% | -0.19% |
| no cache, aligned build, against aligned a1 | -0.09% | +1.14% | -0.63% | +0.23% |

**Surprises:**
- Stores go up 3–6%. Caching the top frame adds two stores per push
  and per pop. The old 5 KB `memset` was a few wide stores (`rep stos`
  or 32 B vector stores), so dropping it barely shows in the store count,
  though it does in the micro-bench cycles.
- The investigation said the closer tables are never used on the 8
  corpora. They are only zeroed, so the lazy zeroing is pure gain there.

A2 should be retried after A3 and A4, or with aligned functions, since
its instruction and fixed-cost savings are real.

## A3. Marker names as inline 64-bit keys (dropped, then re-admitted below)

**Change** (on top of A1; parked on the local branch `perf/dod-a3-keys`,
commit `a2bef3e`; the tables are regenerated by `./build.sh codegen`, not
edited by hand):
- **Codegen emits:**
  - `USFM_MarkerKeys[186]`: the first 8 name bytes as a little-endian
    value, zero-padded, built by the same `usfm__name_key` the parser
    uses;
  - an 8 B `USFM_MarkerRow` (`name_length`, `role`, `level`, `props`,
    `marker`, `tail` = 9th name byte);
  - the slot table.
- **Codegen rejects** names over 9 bytes. No name strings remain in
  `usfm.h`; the tests decode names from the keys. Neither the CLI nor the
  diagnostics needed a name table.
- **Lookup:**
  - `usfm__name_key` is one 8-byte load and a mask from a 10-entry
    table. Within 8 bytes of the input end it is a byte loop, which is
    also the big-endian path. A variable-length `memcpy` there made the
    lookup save six registers per call.
  - The key is hashed with a power-of-two multiply-shift
    (`((key + length) * seed64) >> (64 − 11)`, 2048 slots, up from 1149)
    to a slot holding the row index.
  - One key compare, a length compare, and the tail byte for 9-byte
    names.
- **Steps that didn't reach the target:**
  - Key compare only, with the old byte-gathering hash: −0.45%
    instructions on WEB.
  - Key-based hash with the old 32-bit modular reduction: −1.0%.

**Lookup instructions** (Intel SDE `-mix` on a build with the lookup kept
out of line, WEB, exact counts): 44.2 → 28.6 instructions per call
(−35%). The lookup is 5.7% → 3.7% of instructions. The investigation's
8–11% share came from `perf` sampling with skid; the exact count is
5.7%.

**AVX2:**

Block start 55 °C; round starts 55–70 °C; end of block 87 °C.

| Corpus | Cycles a1 | a3 | Δ | Instr. a1 | a3 | Δ | Stores a1 | a3 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 18.001 | 17.697 | -1.69% | 83.039 | 81.507 | -1.84% | 11.581 | 11.497 | -0.73% |
| WEB-STRONGS | 139.408 | 137.883 | -1.09% | 774.698 | 766.350 | -1.08% | 105.470 | 104.708 | -0.72% |
| GRC-BYZ | 28.041 | 27.717 | -1.15% | 159.623 | 157.975 | -1.03% | 21.211 | 21.059 | -0.72% |
| HBO-WLC | 8.348 | 8.227 | -1.45% | 39.117 | 38.833 | -0.73% | 4.224 | 4.199 | -0.59% |
| ARB-VD | 12.316 | 12.083 | -1.89% | 56.758 | 56.281 | -0.84% | 6.241 | 6.201 | -0.64% |
| CMN-CUV | 19.805 | 19.362 | -2.23% | 97.198 | 94.904 | -2.36% | 13.173 | 13.074 | -0.75% |
| 01DFM | 3.869 | 3.774 | -2.44% | 19.306 | 18.908 | -2.06% | 2.869 | 2.843 | -0.91% |
| ALB900a | 140.590 | 140.496 | -0.07% | 411.190 | 410.833 | -0.09% | 5.561 | 5.529 | -0.58% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: WEB -0.18%, WEB-STRONGS +0.07%, GRC-BYZ +0.34%, HBO-WLC +0.71%, ARB-VD +0.09%, CMN-CUV +0.08%, 01DFM -0.15%, ALB900a -0.01%.

**Scalar:**

Block start 55 °C; round starts 55–67 °C; end of block 87 °C.

| Corpus | Cycles a1 | a3 | Δ | Instr. a1 | a3 | Δ | Stores a1 | a3 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 29.395 | 28.946 | -1.53% | 126.669 | 125.136 | -1.21% | 10.605 | 10.521 | -0.79% |
| WEB-STRONGS | 185.237 | 182.320 | -1.57% | 763.900 | 755.552 | -1.09% | 90.585 | 89.823 | -0.84% |
| GRC-BYZ | 42.465 | 41.654 | -1.91% | 169.927 | 168.279 | -0.97% | 18.199 | 18.047 | -0.84% |
| HBO-WLC | 25.044 | 24.899 | -0.58% | 93.037 | 92.753 | -0.31% | 3.857 | 3.832 | -0.65% |
| ARB-VD | 35.540 | 35.262 | -0.78% | 131.994 | 131.518 | -0.36% | 5.711 | 5.671 | -0.70% |
| CMN-CUV | 32.874 | 32.288 | -1.78% | 122.840 | 120.546 | -1.87% | 11.866 | 11.767 | -0.83% |
| 01DFM | 4.797 | 4.653 | -3.00% | 21.875 | 21.477 | -1.82% | 2.702 | 2.677 | -0.93% |
| ALB900a | 609.904 | 609.629 | -0.05% | 2822.122 | 2821.765 | -0.01% | 5.076 | 5.044 | -0.63% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: WEB +0.37%, WEB-STRONGS +0.21%, GRC-BYZ -0.09%, HBO-WLC -0.01%, ARB-VD +0.06%, CMN-CUV -0.20%, 01DFM +0.00%, ALB900a +0.09%.

**Verdict: dropped**, because one criterion was missed.
- The lookup criterion (≥ 30%) is met at −35%.
- Total instructions on WEB fall 1.84% (AVX2) and 1.21% (scalar),
  short of the required 2%.
- Cycles fall 1.1–3.0% on every normal corpus on both builds, and no
  corpus is slower.

**Mutation checks** (on the parked change; all caught):
- A key compare one byte short (`mask[length − 1]`): an ASan SEGV.
- The 9-byte tail ignored: 1 failed check (`xtSeeAlsX` found).
- The byte-loop path (near the input end) dropping the last byte:
  failed checks and an ASan overflow.

**Surprises:**
- The pointer chase cost about 8 instructions per lookup. The hash input
  (four conditional byte loads) and the 32-bit modular reduction cost
  more. Most of the gain came from hashing the key itself.
- The 2% WEB target assumed an 8–11% lookup share. At the measured 5.7%,
  a 35% cut can give at most about 2%.

## A4. Right-size the node array (dropped, parked)

**Change** (on top of A1; parked on the local branch `perf/dod-a4-nodes`,
commit `0e92895`):
- **The count.** Every whole-input UTF-8 pass also counts backslashes,
  exactly, even on invalid input:
  - AVX-512, AVX2, SSSE3, NEON and wasm keep per-lane byte counters
    (`sub(lanes, cmpeq(in, '\\'))`), summed every 255 chunks;
  - the scalar build uses a SWAR compare on its four 8-byte words, with
    one popcount per 32 bytes.
- **The estimate.** The pass now runs before the node allocation. The
  array reserves `3 × backslashes + 16` nodes (capped as before). With
  UTF-8 checking off or the test reference hook, it falls back to
  `input/6 + 16`.
- **The shrink.** `usfm__shrink_nodes` calls `alc->resize` down to the
  node count when less than half the array is used. A failed resize
  keeps the larger block.
- **Tests:** the corpus test (every build), the fuzz target and a new
  unit test check the count against a byte loop. The unit test covers
  more than 255 chunks, an all-backslash input and an invalid input.

**Calibration** (nodes per backslash, whole corpus / lowest book /
highest book):

| Corpus | Total | Lowest | Highest |
| --- | ---: | ---: | ---: |
| WEB | 2.12 | 1.35 | 2.76 |
| WEB-STRONGS | 1.98 | 1.35 | 2.76 |
| GRC-BYZ | 1.99 | 1.71 | 2.07 |
| HBO-WLC | 2.88 | 2.74 | 2.92 |
| ARB-VD | 2.67 | 2.32 | 2.77 |
| CMN-CUV | 1.81 | 1.60 | 2.39 |
| 01DFM | 1.66 | 1.23 | 2.27 |
| ALB900a | 3.00 | 3.00 | 3.07 |

So k = 3. The +16 covers ALB900a's books above 3.0.

**Reservation** (initial reserved / used nodes, and after the shrink):

| Corpus | A1 reserved/used | A1 worst book | A4 reserved/used | A4 worst book | A4 after shrink, worst book | Grows A1 → A4 | Shrinks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 5.02 | 11.71 | 1.42 | 2.26 | 1.91 | 0 → 0 | 1 |
| WEB-STRONGS | 1.16 | 11.71 | 1.51 | 2.26 | 1.82 | 0 → 0 | 1 |
| GRC-BYZ | 1.39 | 21.93 | 1.51 | 1.97 | 1.97 | 0 → 0 | 0 |
| HBO-WLC | 12.80 | 17.43 | 1.05 | 1.30 | 1.30 | 0 → 0 | 0 |
| ARB-VD | 12.34 | 16.88 | 1.13 | 1.52 | 1.52 | 0 → 0 | 0 |
| CMN-CUV | 2.70 | 4.69 | 1.66 | 1.88 | 1.88 | 0 → 0 | 0 |
| 01DFM | 1.79 | 11.56 | 1.82 | 2.48 | 1.99 | 41 → 0 | 12 |
| ALB900a | 343.46 | 465.53 | 1.01 | 1.33 | 1.33 | 0 → 0 | 0 |

**AVX2 bench** (against A1):

Block start 55 °C; round starts 55–67 °C; end of block 84 °C.

| Corpus | Cycles a1 | a4 | Δ | Instr. a1 | a4 | Δ | Stores a1 | a4 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.993 | 18.634 | +3.56% | 83.039 | 84.202 | +1.40% | 11.581 | 11.545 | -0.31% |
| WEB-STRONGS | 139.421 | 140.532 | +0.80% | 774.698 | 778.972 | +0.55% | 105.470 | 105.430 | -0.04% |
| GRC-BYZ | 27.963 | 28.199 | +0.84% | 159.623 | 160.513 | +0.56% | 21.211 | 21.202 | -0.04% |
| HBO-WLC | 8.350 | 8.470 | +1.44% | 39.117 | 40.128 | +2.58% | 4.224 | 4.202 | -0.52% |
| ARB-VD | 12.351 | 12.553 | +1.64% | 56.758 | 58.195 | +2.53% | 6.241 | 6.212 | -0.46% |
| CMN-CUV | 19.812 | 20.095 | +1.43% | 97.198 | 97.878 | +0.70% | 13.173 | 13.139 | -0.26% |
| 01DFM | 3.856 | 3.907 | +1.32% | 19.306 | 19.346 | +0.21% | 2.869 | 2.852 | -0.59% |
| ALB900a | 143.341 | 151.785 | +5.89% | 411.190 | 469.924 | +14.28% | 5.561 | 5.526 | -0.63% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: WEB +0.04%, WEB-STRONGS +0.02%, GRC-BYZ -0.10%, HBO-WLC +0.28%, ARB-VD -0.06%, CMN-CUV +0.01%, 01DFM -0.23%, ALB900a +0.10%.

**Scalar bench:**

Block start 55 °C; round starts 55–66 °C; end of block 83 °C.

| Corpus | Cycles a1 | a4 | Δ | Instr. a1 | a4 | Δ | Stores a1 | a4 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 29.447 | 30.369 | +3.13% | 126.669 | 131.638 | +3.92% | 10.605 | 10.609 | +0.04% |
| WEB-STRONGS | 185.238 | 186.517 | +0.69% | 763.900 | 781.353 | +2.28% | 90.585 | 90.584 | -0.00% |
| GRC-BYZ | 42.529 | 42.259 | -0.63% | 169.927 | 174.082 | +2.45% | 18.199 | 18.199 | +0.00% |
| HBO-WLC | 25.027 | 25.005 | -0.09% | 93.037 | 97.776 | +5.09% | 3.857 | 3.860 | +0.08% |
| ARB-VD | 35.566 | 35.611 | +0.13% | 131.994 | 138.643 | +5.04% | 5.711 | 5.714 | +0.05% |
| CMN-CUV | 32.816 | 32.877 | +0.19% | 122.840 | 126.181 | +2.72% | 11.866 | 11.864 | -0.02% |
| 01DFM | 4.798 | 4.831 | +0.69% | 21.875 | 22.240 | +1.67% | 2.702 | 2.700 | -0.07% |
| ALB900a | 610.206 | 646.641 | +5.97% | 2822.122 | 3056.034 | +8.29% | 5.076 | 5.074 | -0.04% |

Noise (a1b, a copy of the a1 binary, against a1), cycles: WEB -0.06%, WEB-STRONGS -0.12%, GRC-BYZ +0.02%, HBO-WLC +0.04%, ARB-VD -0.02%, CMN-CUV +0.07%, 01DFM +0.00%, ALB900a -0.08%.

**Variants** (AVX2, quick block of 7 rounds, against A1). The shrink
costs nothing; the count is the cost. Even at three vector operations
per 32 B chunk (compare, `psadbw`, add), WEB stays about 2% slower: the
ASCII fast path of the pass was about 1 cycle per chunk, and the count
roughly doubles it.

| Variant | WEB cycles | WEB instr. | HBO-WLC cycles | HBO-WLC instr. | WEB-STRONGS cycles | WEB-STRONGS instr. | ALB900a cycles | ALB900a instr. |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| A4 as measured | +2.25% | +1.40% | +1.08% | +2.58% | +0.82% | +0.55% | +5.63% | +14.28% |
| A4 without the shrink | +1.83% | +1.63% | +1.67% | +2.88% | +0.54% | +0.58% | +5.55% | +14.32% |
| A4, AVX2 count via psadbw per chunk | +2.18% | +0.85% | +2.46% | +1.58% | +0.64% | +0.34% | +1.94% | +6.12% |

**Cold one-shot** (a fresh `usfm -b 1` process per book, CLI release
build, wall-clock ns of the one parse summed per corpus, median of 9
rounds alternating the order; round starts 48–51 °C):

| Corpus | A1 ms | A4 ms | Δ |
| --- | ---: | ---: | ---: |
| WEB | 14.684 | 13.563 | −7.64% |
| WEB-STRONGS | 66.213 | 67.942 | +2.61% |
| GRC-BYZ | 20.521 | 20.498 | −0.11% |
| HBO-WLC | 6.225 | 5.945 | −4.50% |
| ARB-VD | 9.690 | 8.886 | −8.30% |
| CMN-CUV | 15.799 | 15.500 | −1.89% |
| 01DFM | 3.614 | 3.311 | −8.38% |
| ALB900a | 36.917 | 38.870 | +5.29% |

**Verdict: dropped.**
- Met:
  - reserved/used after the parse is at most 1.99 on every corpus, and
    at most 1.82 overall per corpus;
  - there are no grows on WEB-STRONGS, and 01DFM drops from 41 grows
    to 0.
- Missed:
  - bench cycles are not within noise: AVX2 +0.8% to +3.6% on the normal
    corpora and +5.9% on ALB900a; scalar WEB +3.1%, ALB900a +6.0%;
  - cold one-shot parses are slower on WEB-STRONGS (+2.6%) and ALB900a
    (+5.3%).

**Mutation checks** (on the parked change; all caught):
- A shrink that loses the last node: ASan heap overflow.
- An estimate of 0: `test_parse_alloc` fails, because the zero-size
  allocation is treated as out of memory.
- AVX2 lane counters flushed every 256 chunks instead of 255: the
  all-backslash test fails (2 checks).

**Surprises:**
- The count is not free. In the ASCII fast path of the AVX2 pass, a
  compare plus accumulate per 32 B is measurable (≈ 1.5–2% of WEB cycles).
- Over-reserving costs little natively. Untouched pages of a large
  `malloc` are never faulted in, so the old `input/6` estimate wasted
  address space, not resident memory. The cold one-shot differences come
  from `mremap`/split costs and from 01DFM's grows, not from page faults
  on unused capacity. The real cost of over-reserving is on wasm32,
  where linear memory is committed and never shrinks. That was not
  measured here.
- **For phase C:** a stage-1 structural bitmap classifies every
  backslash anyway. A popcount of its backslash mask would give the
  count for free and make A4 worth retrying there.

## A3 re-admitted (kept, `727fbd0`)

A3 was re-admitted by decision, as the same change parked on
`perf/dod-a3-keys`, on top of A1. It had missed only the 2% WEB
instruction bar, and that bar assumed an 8–11% lookup share. The share
came from `perf` sampling with skid; the exact SDE count is 5.7%, so a
35% cut can give at most about 2%.

**Confirming block** against A1 (CPU 2, 9 rotated rounds, median),
cycles:

| Corpus | AVX2 | Scalar |
| --- | ---: | ---: |
| WEB | -2.09% | -2.00% |
| WEB-STRONGS | -1.38% | -1.55% |
| GRC-BYZ | -1.27% | -1.94% |
| HBO-WLC | -0.93% | -0.46% |
| ARB-VD | -1.85% | -0.33% |
| CMN-CUV | -2.25% | -1.69% |

- Instructions on WEB: −1.84% (AVX2), −1.21% (scalar).
- Aligned AVX2 build: WEB −1.71%, CMN-CUV −2.51%.
- No corpus was slower on any build by more than +0.04%.
- Lookup: 44.2 → 28.6 instructions per call (−35%, SDE `-mix`, WEB).
- All checks passed, with the plan's checksums.

## A2 re-measured on A1 + A3 (dropped again, parked)

**Change:** the A2 patch above, ported onto `727fbd0`. Its added and
removed lines match `ab79689` exactly. It is parked on the local branch
`perf/dod-a2-tidy-v2` (`cb763d5`). Every change of `depth` still goes
through `usfm__open` or `usfm__close_top`, both of which update the
cached top. All checks passed (test, neon, wasm, release, SDE; 0
differences; checksums unchanged).

**Method:** the aligned-build method above. One block per ISA, six
binaries:
- B3 and B3c: A3 (`727fbd0`) and its byte-identical copy;
- N2: A2;
- B3al, B3alc and N2al: the same three, aligned.

**AVX2, normal build:**

Block start 53 °C; round starts 52–68 °C; end of block 89 °C.

| Corpus | Cycles a3 | a2 | Δ | Instr. a3 | a2 | Δ | Stores a3 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.550 | 17.762 | +1.21% | 81.507 | 80.056 | -1.78% | 11.497 | 11.918 | +3.66% |
| WEB-STRONGS | 137.660 | 138.507 | +0.62% | 766.350 | 749.149 | -2.24% | 104.708 | 109.234 | +4.32% |
| GRC-BYZ | 27.773 | 27.757 | -0.06% | 157.975 | 154.478 | -2.21% | 21.059 | 21.964 | +4.30% |
| HBO-WLC | 8.247 | 8.448 | +2.44% | 38.833 | 38.191 | -1.65% | 4.199 | 4.325 | +3.00% |
| ARB-VD | 12.137 | 12.306 | +1.39% | 56.281 | 55.379 | -1.60% | 6.201 | 6.398 | +3.18% |
| CMN-CUV | 19.387 | 19.505 | +0.61% | 94.904 | 93.204 | -1.79% | 13.074 | 13.583 | +3.89% |
| 01DFM | 3.781 | 3.788 | +0.19% | 18.907 | 18.648 | -1.37% | 2.843 | 2.971 | +4.50% |
| ALB900a | 140.570 | 140.659 | +0.06% | 410.832 | 409.984 | -0.21% | 5.529 | 5.696 | +3.02% |

Noise (a copy of the a3 binary, against a3), cycles: WEB +0.27%, WEB-STRONGS +0.01%, GRC-BYZ +0.28%, HBO-WLC +0.16%, ARB-VD +0.40%, CMN-CUV +0.04%, 01DFM -0.58%, ALB900a +0.22%. Band: ±0.58%.

**AVX2, aligned build** (same block):

| Corpus | Cycles a3 | a2 | Δ | Instr. a3 | a2 | Δ | Stores a3 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.328 | 17.149 | -1.04% | 81.593 | 80.142 | -1.78% | 11.497 | 11.918 | +3.66% |
| WEB-STRONGS | 137.348 | 136.676 | -0.49% | 766.438 | 749.916 | -2.16% | 104.708 | 109.234 | +4.32% |
| GRC-BYZ | 27.674 | 27.480 | -0.70% | 157.989 | 154.631 | -2.13% | 21.059 | 21.964 | +4.30% |
| HBO-WLC | 8.244 | 8.131 | -1.36% | 38.858 | 38.216 | -1.65% | 4.199 | 4.325 | +3.00% |
| ARB-VD | 12.091 | 11.919 | -1.42% | 56.321 | 55.419 | -1.60% | 6.201 | 6.398 | +3.18% |
| CMN-CUV | 19.108 | 18.781 | -1.71% | 95.004 | 93.304 | -1.79% | 13.074 | 13.583 | +3.89% |
| 01DFM | 3.712 | 3.665 | -1.25% | 18.933 | 18.674 | -1.37% | 2.843 | 2.971 | +4.50% |
| ALB900a | 140.392 | 140.167 | -0.16% | 410.864 | 410.016 | -0.21% | 5.529 | 5.696 | +3.02% |

Noise (a copy of the aligned a3 binary, against it), cycles: WEB -0.05%, WEB-STRONGS +0.05%, GRC-BYZ -0.30%, HBO-WLC -0.21%, ARB-VD +1.64%, CMN-CUV +0.23%, 01DFM +0.16%, ALB900a -0.62%. Band: ±1.64%.

**Scalar, normal build:**

Block start 55 °C; round starts 55–66 °C; end of block 65 °C.

| Corpus | Cycles a3 | a2 | Δ | Instr. a3 | a2 | Δ | Stores a3 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 28.868 | 28.466 | -1.39% | 125.136 | 123.629 | -1.20% | 10.521 | 10.944 | +4.02% |
| WEB-STRONGS | 182.291 | 179.080 | -1.76% | 755.552 | 731.451 | -3.19% | 89.823 | 94.988 | +5.75% |
| GRC-BYZ | 41.744 | 41.073 | -1.61% | 168.279 | 163.383 | -2.91% | 18.047 | 19.083 | +5.74% |
| HBO-WLC | 25.003 | 24.619 | -1.54% | 92.753 | 92.089 | -0.72% | 3.832 | 3.959 | +3.31% |
| ARB-VD | 35.395 | 34.973 | -1.19% | 131.518 | 130.586 | -0.71% | 5.671 | 5.869 | +3.49% |
| CMN-CUV | 32.282 | 31.919 | -1.12% | 120.546 | 118.536 | -1.67% | 11.767 | 12.297 | +4.50% |
| 01DFM | 4.657 | 4.612 | -0.97% | 21.477 | 21.203 | -1.28% | 2.677 | 2.805 | +4.78% |
| ALB900a | 606.784 | 605.854 | -0.15% | 2821.765 | 2820.885 | -0.03% | 5.044 | 5.212 | +3.33% |

Noise (a copy of the a3 binary, against a3), cycles: WEB -0.27%, WEB-STRONGS +0.01%, GRC-BYZ +0.13%, HBO-WLC -0.18%, ARB-VD -0.12%, CMN-CUV +0.02%, 01DFM +0.13%, ALB900a -0.02%. Band: ±0.27%.

**Scalar, aligned build** (same block):

| Corpus | Cycles a3 | a2 | Δ | Instr. a3 | a2 | Δ | Stores a3 | a2 | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 28.629 | 28.364 | -0.93% | 125.225 | 123.720 | -1.20% | 10.521 | 10.944 | +4.02% |
| WEB-STRONGS | 183.052 | 182.255 | -0.44% | 756.998 | 733.578 | -3.09% | 89.823 | 94.988 | +5.75% |
| GRC-BYZ | 41.911 | 41.637 | -0.65% | 168.570 | 163.811 | -2.82% | 18.047 | 19.083 | +5.74% |
| HBO-WLC | 24.745 | 24.605 | -0.57% | 92.778 | 92.114 | -0.72% | 3.832 | 3.959 | +3.31% |
| ARB-VD | 35.144 | 34.986 | -0.45% | 131.557 | 130.625 | -0.71% | 5.671 | 5.869 | +3.49% |
| CMN-CUV | 32.288 | 31.837 | -1.40% | 120.681 | 118.707 | -1.64% | 11.767 | 12.297 | +4.50% |
| 01DFM | 4.604 | 4.576 | -0.61% | 21.501 | 21.229 | -1.27% | 2.677 | 2.805 | +4.78% |
| ALB900a | 606.061 | 605.641 | -0.07% | 2821.797 | 2820.918 | -0.03% | 5.044 | 5.212 | +3.33% |

Noise (a copy of the aligned a3 binary, against it), cycles: WEB +0.18%, WEB-STRONGS -0.08%, GRC-BYZ -0.00%, HBO-WLC +0.19%, ARB-VD -0.06%, CMN-CUV -0.01%, 01DFM +0.20%, ALB900a -0.09%. Band: ±0.20%.

**Micro-bench** (10,000 single-verse inputs, as above; cycles, fastest
of 27 passes, median of 9 rotated rounds):

| Build | a3 | a2 | Δ | Instr. Δ | Stores Δ | Noise (copy) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| AVX2 | 7.966 | 6.856 | -13.94% | -1.56% | +3.77% | +0.21% |
| AVX2 aligned | 7.776 | 6.844 | -11.99% | -1.56% | +3.77% | -0.03% |
| Scalar | 8.476 | 7.382 | -12.90% | -1.99% | +4.24% | +0.27% |
| Scalar aligned | 8.182 | 6.793 | -16.98% | -1.95% | +4.24% | +0.35% |

AVX2 micro block: start 55 °C, round starts 51–56 °C, end 85 °C. Scalar:
start 51 °C, round starts 51–59 °C, end 87 °C.

**Verdict: dropped again** (parked on `perf/dod-a2-tidy-v2`).
- Aligned build: met. Cycles are lower on all 8 corpora, AVX2 (−0.16%
  to −1.71%) and scalar (−0.07% to −1.40%).
- Normal build: **missed on AVX2**. WEB +1.21%, WEB-STRONGS +0.62%,
  HBO-WLC +2.44%, ARB-VD +1.39% and CMN-CUV +0.61% are all outside the
  ±0.58% band. Normal scalar is faster on every corpus.
- The micro-bench falls 12–17% on every build, and instructions fall
  1.6–2.2% (AVX2) on every normal corpus. Both are as before A3.
- The normal AVX2 slowdown repeats the first measurement (WEB +0.91%,
  ARB-VD +1.30% then; +1.21%, +1.39% now). The aligned build shows that
  the change itself is faster, so on the normal AVX2 build A2 still
  moves something hot onto a worse alignment. A retry should find that
  alignment (for example, `perf annotate` of `usfm__parse_opts_impl` and
  the scan loop in both binaries) and pin it, rather than re-measure the
  same patch.
- Mutation checks were not run, since the change was not kept.

## Phase A summary

**Kept:**
- A1 (`499b68a`);
- A3, re-admitted (`727fbd0`).

**Parked on local branches** (not merged, not pushed):
- A2 on `perf/dod-a2-tidy` (`ab79689`, on A1) and
  `perf/dod-a2-tidy-v2` (`cb763d5`, on A1 + A3);
- the original A3 on `perf/dod-a3-keys` (`a2bef3e`);
- A4 on `perf/dod-a4-nodes` (`0e92895`).

**Cumulative, `f1625cc` → HEAD (A1 + A3)**, in a fresh block after the
fuzz run, with the aligned-build method. The base columns pool `f1625cc`
and its byte-identical copy.

AVX2, normal build:

Block start 46 °C; round starts 46–57 °C; end of block 89 °C.

| Corpus | Cycles f1625cc | HEAD | Δ | Instr. f1625cc | HEAD | Δ | Stores f1625cc | HEAD | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 17.991 | 17.584 | -2.26% | 83.919 | 81.507 | -2.87% | 12.075 | 11.497 | -4.79% |
| WEB-STRONGS | 143.719 | 137.695 | -4.19% | 800.716 | 766.350 | -4.29% | 121.580 | 104.708 | -13.88% |
| GRC-BYZ | 28.858 | 27.748 | -3.85% | 164.843 | 157.975 | -4.17% | 24.456 | 21.059 | -13.89% |
| HBO-WLC | 8.375 | 8.252 | -1.47% | 39.317 | 38.833 | -1.23% | 4.350 | 4.199 | -3.47% |
| ARB-VD | 12.323 | 12.139 | -1.50% | 57.086 | 56.281 | -1.41% | 6.440 | 6.201 | -3.71% |
| CMN-CUV | 20.072 | 19.408 | -3.31% | 98.794 | 94.904 | -3.94% | 14.168 | 13.074 | -7.72% |
| 01DFM | 3.877 | 3.781 | -2.49% | 19.561 | 18.908 | -3.34% | 3.015 | 2.843 | -5.70% |
| ALB900a | 142.009 | 141.985 | -0.02% | 411.445 | 410.833 | -0.15% | 5.722 | 5.529 | -3.37% |

Noise (a copy of the f1625cc binary, against it), cycles: WEB +0.46%, WEB-STRONGS -0.01%, GRC-BYZ -0.01%, HBO-WLC +0.44%, ARB-VD +0.23%, CMN-CUV -0.08%, 01DFM -0.08%, ALB900a +0.39%.

AVX2, aligned build (same block):

| Corpus | Cycles f1625cc | HEAD | Δ | Instr. f1625cc | HEAD | Δ | Stores f1625cc | HEAD | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 18.172 | 17.296 | -4.82% | 83.994 | 81.593 | -2.86% | 12.075 | 11.497 | -4.79% |
| WEB-STRONGS | 142.966 | 137.400 | -3.89% | 802.148 | 766.438 | -4.45% | 121.580 | 104.708 | -13.88% |
| GRC-BYZ | 28.752 | 27.696 | -3.67% | 165.134 | 157.989 | -4.33% | 24.456 | 21.059 | -13.89% |
| HBO-WLC | 8.371 | 8.154 | -2.59% | 39.342 | 38.858 | -1.23% | 4.350 | 4.199 | -3.47% |
| ARB-VD | 12.433 | 12.095 | -2.71% | 57.123 | 56.321 | -1.40% | 6.440 | 6.201 | -3.71% |
| CMN-CUV | 20.154 | 19.160 | -4.93% | 98.930 | 95.004 | -3.97% | 14.168 | 13.074 | -7.72% |
| 01DFM | 3.909 | 3.718 | -4.87% | 19.584 | 18.933 | -3.32% | 3.015 | 2.843 | -5.70% |
| ALB900a | 141.498 | 141.181 | -0.22% | 411.478 | 410.865 | -0.15% | 5.722 | 5.529 | -3.37% |

Noise (a copy of the aligned f1625cc binary, against it), cycles: WEB +0.68%, WEB-STRONGS -0.13%, GRC-BYZ +0.18%, HBO-WLC +1.51%, ARB-VD +0.14%, CMN-CUV -0.13%, 01DFM +0.38%, ALB900a +0.61%.

Scalar, normal build:

Block start 55 °C; round starts 55–67 °C; end of block 85 °C.

| Corpus | Cycles f1625cc | HEAD | Δ | Instr. f1625cc | HEAD | Δ | Stores f1625cc | HEAD | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 29.672 | 28.904 | -2.59% | 128.054 | 125.136 | -2.28% | 11.241 | 10.521 | -6.41% |
| WEB-STRONGS | 186.677 | 182.305 | -2.34% | 784.242 | 755.552 | -3.66% | 106.804 | 89.823 | -15.90% |
| GRC-BYZ | 42.672 | 41.683 | -2.32% | 173.987 | 168.279 | -3.28% | 21.463 | 18.047 | -15.92% |
| HBO-WLC | 25.001 | 24.970 | -0.12% | 93.458 | 92.753 | -0.75% | 4.033 | 3.832 | -4.98% |
| ARB-VD | 35.577 | 35.364 | -0.60% | 132.637 | 131.518 | -0.84% | 5.985 | 5.671 | -5.25% |
| CMN-CUV | 33.085 | 32.319 | -2.32% | 124.515 | 120.546 | -3.19% | 12.934 | 11.767 | -9.02% |
| 01DFM | 4.896 | 4.653 | -4.97% | 22.256 | 21.477 | -3.50% | 2.879 | 2.677 | -7.02% |
| ALB900a | 608.356 | 608.566 | +0.03% | 2822.669 | 2821.765 | -0.03% | 5.303 | 5.044 | -4.88% |

Noise (a copy of the f1625cc binary, against it), cycles: WEB -0.42%, WEB-STRONGS -0.05%, GRC-BYZ -0.06%, HBO-WLC -0.02%, ARB-VD +0.03%, CMN-CUV -0.02%, 01DFM -0.02%, ALB900a -0.07%.

Scalar, aligned build (same block):

| Corpus | Cycles f1625cc | HEAD | Δ | Instr. f1625cc | HEAD | Δ | Stores f1625cc | HEAD | Δ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| WEB | 28.659 | 28.634 | -0.09% | 128.129 | 125.225 | -2.27% | 11.241 | 10.521 | -6.41% |
| WEB-STRONGS | 184.903 | 183.085 | -0.98% | 785.675 | 756.998 | -3.65% | 106.804 | 89.823 | -15.90% |
| GRC-BYZ | 42.315 | 41.847 | -1.10% | 174.278 | 168.570 | -3.28% | 21.463 | 18.047 | -15.92% |
| HBO-WLC | 24.672 | 24.771 | +0.40% | 93.483 | 92.778 | -0.75% | 4.033 | 3.832 | -4.98% |
| ARB-VD | 35.099 | 35.135 | +0.10% | 132.675 | 131.557 | -0.84% | 5.985 | 5.671 | -5.25% |
| CMN-CUV | 32.234 | 32.273 | +0.12% | 124.650 | 120.681 | -3.18% | 12.934 | 11.767 | -9.02% |
| 01DFM | 4.722 | 4.587 | -2.86% | 22.279 | 21.502 | -3.49% | 2.879 | 2.677 | -7.02% |
| ALB900a | 607.371 | 607.731 | +0.06% | 2822.701 | 2821.797 | -0.03% | 5.303 | 5.044 | -4.88% |

Noise (a copy of the aligned f1625cc binary, against it), cycles: WEB -0.21%, WEB-STRONGS -0.02%, GRC-BYZ +0.02%, HBO-WLC +0.09%, ARB-VD +0.07%, CMN-CUV +0.10%, 01DFM -0.30%, ALB900a +0.03%.

In short: on AVX2, cycles fall 1.5–4.2% (normal) and 2.6–4.9%
(aligned) on every normal corpus. On scalar they fall 0.1–5.0% on the
normal build. On the aligned scalar build, WEB-STRONGS, GRC-BYZ and
01DFM fall 1.0–2.9%; WEB, HBO-WLC (+0.40%), ARB-VD and CMN-CUV are
flat. Instructions fall 0.7–4.5% on every normal corpus, and stores
3.4–15.9% on every corpus and build. ALB900a is flat in cycles
throughout.

**Fuzz** (after the last kept change, A3, on HEAD `a616fe4`):
- `./build.sh fuzz` (clang, ASan + UBSan, AVX2), copied and run as
  `setarch -R taskset -c 0-3 … -fork=4 -dict=tests/fuzz/usfm.dict
  -max_total_time=600` with a scratch corpus seeded from
  `tests/fuzz/seeds`.
- 616 s and 678,911 executions: coverage 11,834, features 21,630, a
  corpus of 1,628 inputs. No OOMs, timeouts or crashes.
- The earlier run, after A1: 615 s, 616,018 executions, coverage 11,810.

**SDE:** `vm.max_map_count` is 1048576, so `./build.sh test-avx512` ran
under SDE (`-spr`) for every change and passed with the plan's
checksums.

**For phases B and C:**
- **What costs:** the parse's cost is register pressure and the stores
  it causes, more than the data layout. A1's gain came from letting a
  token stay in registers, not from its byte count.
- **Measuring:** use the aligned-build method (see Method). A2 is faster
  on both aligned builds and the normal scalar build, but slower on the
  normal AVX2 build, twice. Without the aligned build, that slowdown
  could not be told apart from a real one.
- **Phase C:** the stage-1 bitmap should export the backslash count, so
  that A4's right-sized node array costs nothing. A4 was dropped only
  because counting in the UTF-8 pass costs 1–2% of cycles.
- **A2:** retry it only with the normal AVX2 placement understood (which
  hot loop or function changes alignment) and pinned.
- **A3:** its lookup is now 29 instructions, of which 9 are the hash.
  The next step would be fusing the name-length scan in
  `usfm__scan_marker` with the key load (one 8-byte load, a
  classify-and-tzcnt for the length).
