# Data-oriented design, phase A: internal wins (no API change)

Branch `perf/dod`, off `feat/simd` at f1625cc. Background: the investigation in `~/repos/libusfm-data-layout.html` (outside the repo).

**Phases:**
- **Phase A (this plan):** the four internal ideas that don't change the API.
- **Phase B:** the read API and the node layout. It is designed with the user first.
- **Phase C:** the stage-1 bitmap experiment.

**Procedure for every experiment:**
1. Implement the change.
2. Run `./build.sh test`, `test-neon`, `test-wasm` and `release`. Every corpus must show 0 fast-path and 0 UTF-8 reference differences, with unchanged checksums:

   | Corpus | Checksum |
   | --- | --- |
   | WEB | 36b590d2a81e528b |
   | WEB-STRONGS | 53a3a8b91eea5749 |
   | GRC-BYZ | 97a54f039cae4738 |
   | HBO-WLC | a42faf844d23fe27 |
   | ARB-VD | ce24d8c69445f7e2 |
   | CMN-CUV | 549da8be55a53a1b |

3. Measure cycles, instructions and stores against the previous commit:
   - clang 14, `-O3`, asserts on;
   - the AVX2 build (`-march=native -mno-avx512f`) and the scalar build (`-DUSFM_SIMD_NONE`);
   - CPU 2, `-n 27`, median of 9 interleaved rounds;
   - all six corpora plus ALB900a and 01DFM (local only).
4. Thermal checks: wait until `x86_pkg_temp` is at or below 55 °C before each block and at or below 70 °C before each round, and record the temperatures.
5. Keep the change if it meets its criterion and no corpus is more than 0.5% slower in cycles on either build. Otherwise revert it.
6. Record the result in `docs/superpowers/specs/2026-11-26-dod-phase-a-results.md`.

## A1. Token without `memset` (idea #4)
- **Change:**
  - per-kind token constructors that write each field exactly once;
  - derive `name_offset` from `span.offset + 1 + nested`;
  - drop `reserved`;
  - overlay `first_loose` (text only) with `name_length` (markers only).
  - The target is a 20 B `USFM_ScanToken`.
- **Keep if:** instructions fall at least 1% on WEB-STRONGS and WEB, and stores (`cpu_core/mem_inst_retired.all_stores/u`) fall at least 5%.

## A2. Parser tidy-up (idea #6)
- **Change:**
  - reorder `USFM_Parser` so the per-token and per-node fields share cache line 0, and move `peeked`, `version*` and `chapter_open` after them;
  - cache `top_kind` and `top_node`, updated by open and close;
  - move `closers[2]` out of the zeroed struct and initialise them on the first `usfm__closer_ahead`.
- **Keep if:** instructions fall at least 1% on the bench, or cycles fall at least 10% on a micro-bench of 10,000 single-verse inputs. Add that micro-bench under `tests/`, or in /tmp if it doesn't belong in the repo; say which.

## A3. Marker names as inline 64-bit keys (idea #5)
- **Change:** codegen emits `uint64_t` keys (the first 8 name bytes, zero-padded, plus a tail byte for 9-byte names) in a parallel array, and an 8 B info row. The lookup becomes hash → slot → one masked compare, with no pointer chase. Keep a name table for diagnostics and the CLI if they need one. Handle 8-byte loads near the end of the input the way the scanner already does.
- **Keep if:** the marker-lookup share of instructions falls at least 30%, and total instructions fall at least 2% on WEB.

## A4. Right-size the node array (idea #2)
- **Change:**
  - reserve nodes from a marker estimate, about k × count of `\` + 16, with k calibrated per corpus. Count during the existing whole-input UTF-8 pass. Builds or flags that skip that pass fall back to today's input/6 estimate, or a cheap count.
  - Then shrink with `alc->resize` when less than half the capacity is used.
- **Keep if:**
  - reserved/used is at most 2× on every corpus;
  - there is at most one grow per book on WEB-STRONGS;
  - bench cycles are within noise;
  - cold one-shot parses are not slower (measure a fresh process per book, or `usfm -b 1`).
