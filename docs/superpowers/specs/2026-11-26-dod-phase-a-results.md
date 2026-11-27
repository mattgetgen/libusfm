# Data-oriented design, phase A: results

Plan: [2026-11-26-dod-phase-a.md](../plans/2026-11-26-dod-phase-a.md).
Branch `perf/dod`, off `feat/simd` at `f1625cc`.

## Method

- **Builds:** clang 14, `-std=c99 -O3 -march=native`, asserts on. AVX2
  adds `-mno-avx512f`; scalar adds `-DUSFM_SIMD_NONE`.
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

## A2. Parser tidy-up (dropped)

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

## A3. Marker names as inline 64-bit keys (dropped, parked)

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
