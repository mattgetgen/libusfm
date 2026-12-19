/* usmf - alpha - USFM Parser
   by Matthew Getgen

   SECURITY

   FEATURE OVERVIEW

   COMPILING & LINKING

   API

   EXAMPLE USAGE

   VERSION HISTORY

   TODO

   LICENSE
     MIT License

     Copyright (c) 2026 Matthew Getgen

     Permission is hereby granted, free of charge, to any person obtaining a copy
     of this software and associated documentation files (the “Software”), to deal
     in the Software without restriction, including without limitation the rights
     to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
     copies of the Software, and to permit persons to whom the Software is
     furnished to do so, subject to the following conditions:

     The above copyright notice and this permission notice shall be included in all
     copies or substantial portions of the Software.

     THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
     IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
     FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
     AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
     LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
     OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
     SOFTWARE.
 */

#ifndef USFM_H
#define USFM_H

#define USFM_VERSION_MAJOR 0
#define USFM_VERSION_MINOR 1
#define USFM_VERSION_PATCH 1
#define USFM_VERSION "0.1.1-dev"

#include <stdint.h>
#include <stddef.h>
#ifndef USFM_ASSERT
#include <assert.h>
#define USFM_ASSERT(x) assert(x)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------
 * Overview
 *
 * Single-header USFM parser. C99, compiles as C++.
 * In exactly one translation unit:
 *     #define USFM_IMPLEMENTATION
 *     #include "usfm.h"
 *
 *     USFM_Err err;
 *     USFM_Ast *ast = USFM_Ast_Parse(src, len, NULL, &err);
 *     if (!ast) { ... err.code, err.msg, err.pos ... }
 *     ...
 *     USFM_Ast_Free(ast);
 *
 * Ground rules (NASA Power of 10 + TigerStyle):
 *   - All allocation goes through a pluggable allocator (USFM_Alc).
 *   - No recursion. The parser drives an explicit stack of
 *     USFM_STACK_DEPTH open containers.
 *   - Every loop is bounded by the input length or a constant.
 *   - Trees use u32 indices, not pointers. Sizes are u32.
 *   - Zero-copy: all text is a (offset, length) span into the input.
 *   - Malformed USFM is not an error: it produces diagnostics. (The one
 *     exception is input in an unsupported encoding; see Encoding.)
 *
 * Encoding
 *   Input is UTF-8; a leading EF BB BF is skipped. Invalid UTF-8 gives
 *   USFM_DIAGNOSTIC_INVALID_UTF8 (one per text, argument or attribute
 *   run, at its first bad sequence) plus USFM_TF_INVALID_UTF8 on the
 *   node, and parsing continues, so legacy 8-bit encodings (for example
 *   converted with TECkit) still parse. USFM_PARSE_NO_UTF8_CHECK turns
 *   validation off. Input starting with a UTF-16 or UTF-32 byte-order
 *   mark returns NULL with USFM_ERR_UNSUPPORTED_ENCODING, even with
 *   validation off. UTF-16 or UTF-32 without a byte-order mark is not
 *   detected. SIMD builds (see SIMD) validate the whole input in one
 *   pass and re-check runs only if it is invalid; the results are the
 *   same on every build.
 *
 * Failure semantics
 *   NULL                          -> failed, nothing to free; err.code
 *                                    says why (bad argument, no memory,
 *                                    input too large, unsupported
 *                                    encoding, ...)
 *   non-NULL, err.code == OK      -> complete
 *   non-NULL, err.code == NOMEM   -> tree complete, some diagnostics
 *                                    were dropped
 *
 * Ownership and lifetimes (for C callers and FFI bindings alike)
 *   - The input is BORROWED: by default the AST points into the caller's
 *     buffer, which must stay valid and unchanged until USFM_Ast_Free.
 *     With USFM_PARSE_COPY_INPUT the AST owns a copy and the caller's
 *     buffer may be freed as soon as USFM_Ast_ParseOpts returns.
 *   - The AST owns everything it hands out. Every pointer returned by a
 *     USFM_Ast_* getter (chapters, verses, diagnostics, input, book
 *     code) or by USFM_Node_GetText is valid until USFM_Ast_Free and
 *     must not be freed by the caller. Nodes are returned by value.
 *     Iterators hold the AST pointer and must not be used after
 *     USFM_Ast_Free either.
 *   - Array getters may return NULL when their count is 0; always read
 *     the count before indexing.
 *   - Strings from USFM_Err.msg and USFM_DiagnosticCode_GetMessage are
 *     static and never freed.
 *
 * NULL rules
 *   - A NULL ast is accepted by every USFM_Ast_* getter, by the
 *     USFM_Node_* functions that take an ast, by FindChapter and
 *     FindVerse, and by every iterator Init: they report "nothing"
 *     (count 0, a node of kind 0, NULL, USFM_NIL, "" or an iterator
 *     that yields nothing).
 *     USFM_Ast_Free(NULL) is a no-op.
 *   - The `count` out-parameters of the getters, the `out` parameter of
 *     FindChapter / FindVerse, `err` and `config` may be NULL.
 *   - Iterator pointers (`it`) and the output pointer of every *_Next
 *     must be non-NULL. The entry passed to VerseIter_Init /
 *     ChapterVerseIter_Init may be NULL (nothing is yielded).
 *   - USFM_Node_GetLevel / GetFlags / HasFlags take a non-NULL node.
 *   - The `length` out-parameter of USFM_Node_GetText may be NULL.
 *   - `input` may be NULL only when input_length is 0.
 * ------------------------------------------------------------------- */

/* ---------------------------------------------------------------------
 * Compile-time configuration
 * ------------------------------------------------------------------- */
#ifndef USFM_STACK_DEPTH
#define USFM_STACK_DEPTH 64u            /* max open containers */
#endif
#ifndef USFM_INPUT_MAX
#define USFM_INPUT_MAX 0x7FFFFFFFu      /* 2 GiB - 1 */
#endif
/* Define USFM_ASSERT before including to replace assert(); otherwise
 * <assert.h> is included and assert() is used.
 *
 * Define USFM_NO_LIBC to drop the default allocator: malloc, realloc and
 * free are no longer referenced, and a NULL allocator fails with
 * USFM_ERR_NO_ALLOCATOR. It does NOT remove every libc dependency: the
 * implementation still calls memcpy, memcmp and memset (<string.h>),
 * and assert() unless USFM_ASSERT is defined. A freestanding build must
 * provide those three functions and define USFM_ASSERT. */
/* SIMD: the scanner finds text and attribute boundaries 64 bytes at a
 * time. The instruction set is chosen at compile time from the
 * compiler's target macros: AVX-512BW (-mavx512bw), AVX2 (-mavx2), SSE2
 * (always on x86-64), NEON (ARM64), wasm simd128 (-msimd128); anything
 * else uses byte loops. There is no runtime CPU detection, so build with
 * the flags for the machines you target (e.g. -march=native). Define
 * USFM_SIMD_NONE to force the byte loops. Every path produces identical
 * results, and none reads past the end of the input.
 *
 * UTF-8 validation uses a Keiser-Lemire validator on the same targets:
 * AVX-512BW (64 bytes per step), AVX2 (32), SSSE3 (16), NEON and wasm
 * simd128 (16). USFM_Ast_ParseOpts validates the whole input once; only if
 * it is invalid are the runs checked one by one, so diagnostics and
 * flags are identical everywhere. SSE2 without SSSE3 and scalar builds
 * (USFM_SIMD_NONE, targets with no SIMD) validate per run. A plain
 * x86-64 build gets SSE2 for the scanner but no SIMD UTF-8 validation;
 * enable SSSE3 (-mssse3, -march=x86-64-v2, -march=native) for it. MSVC
 * has no SSSE3-only switch: MSVC x64 builds validate per run unless built
 * with /arch:AVX2 (AVX2 validator) or /arch:AVX512 (AVX-512BW validator). */

#define USFM_NIL 0xFFFFFFFFu            /* "no node" index */

#ifndef USFM_API
#  if defined(USFM_SHARED) && defined(_WIN32)
#    ifdef USFM_BUILD
#      define USFM_API __declspec(dllexport)
#    else
#      define USFM_API __declspec(dllimport)
#    endif
#  elif defined(USFM_SHARED) && defined(__GNUC__)
#    define USFM_API __attribute__((visibility("default")))
#  else
#    define USFM_API
#  endif
#endif

/* ---------------------------------------------------------------------
 * Basic types
 * ------------------------------------------------------------------- */
typedef struct USFM_Span {
    uint32_t offset;                    /* byte offset into input */
    uint32_t length;                    /* byte length */
} USFM_Span;

/* Enum types are never used for storage: every struct field, parameter
 * and return value that holds an enum value is a fixed-width integer
 * (uint8_t, uint16_t or uint32_t), so the ABI does not depend on how a
 * compiler sizes enums (for example -fshort-enums). */
enum USFM_Status {
    USFM_OK = 0,
    USFM_ERR_CAPACITY,                  /* reserved: caller's output buffer
                                           too small (no v0.1 function
                                           returns it) */
    USFM_ERR_DEPTH,                     /* reserved */
    USFM_ERR_INPUT_TOO_LARGE,
    USFM_ERR_INVALID_ARG,
    USFM_ERR_NOMEM,                     /* allocator returned NULL */
    USFM_ERR_NO_ALLOCATOR,              /* NULL allocator + USFM_NO_LIBC */
    USFM_ERR_UNSUPPORTED_ENCODING       /* input starts with a UTF-16 or
                                           UTF-32 byte-order mark */
};

/* Filled by every function that can fail (pass NULL to ignore). */
typedef struct USFM_Err {
    const char *msg;                    /* static string, never NULL */
    uint32_t    code;                   /* enum USFM_Status */
    uint32_t    pos;                    /* byte offset reached in input */
} USFM_Err;

enum USFM_Version {
    USFM_VERSION_AUTO = 0,              /* read \usfm, else assume 3.1 */
    USFM_VERSION_1,
    USFM_VERSION_2,
    USFM_VERSION_3_0,
    USFM_VERSION_3_1
};

/* Marker ids. Values are part of the ABI: never renumber or reuse one;
 * append new markers before USFM_M_CUSTOM_BASE. Numbered markers share
 * a base id and carry the number as a level: \q2 -> (USFM_M_Q, 2). */
typedef uint16_t USFM_Marker;
enum {
    USFM_M_NONE = 0,                    /* not a marker */
    USFM_M_UNKNOWN = 1,                 /* name available via span */

    /* Identification */
    USFM_M_ID = 2, USFM_M_USFM = 3,

    /* Chapters and verses */
    USFM_M_C = 4, USFM_M_CA = 5, USFM_M_CP = 6,
    USFM_M_V = 7, USFM_M_VA = 8, USFM_M_VP = 9,

    /* Paragraphs */
    USFM_M_B = 10, USFM_M_CD = 11, USFM_M_CL = 12, USFM_M_CLS = 13,
    USFM_M_D = 14, USFM_M_H = 15, USFM_M_IB = 16, USFM_M_IDE = 17,
    USFM_M_IE = 18, USFM_M_IEX = 19, USFM_M_ILI = 20, USFM_M_IM = 21,
    USFM_M_IMI = 22, USFM_M_IMQ = 23, USFM_M_IMT = 24, USFM_M_IMTE = 25,
    USFM_M_IO = 26, USFM_M_IOT = 27, USFM_M_IP = 28, USFM_M_IPC = 29,
    USFM_M_IPI = 30, USFM_M_IPQ = 31, USFM_M_IPR = 32, USFM_M_IQ = 33,
    USFM_M_IS = 34, USFM_M_LF = 35, USFM_M_LH = 36, USFM_M_LI = 37,
    USFM_M_LIM = 38, USFM_M_LIT = 39, USFM_M_M = 40, USFM_M_MI = 41,
    USFM_M_MR = 42, USFM_M_MS = 43, USFM_M_MT = 44, USFM_M_MTE = 45,
    USFM_M_NB = 46, USFM_M_P = 47, USFM_M_PB = 48, USFM_M_PC = 49,
    USFM_M_PI = 50, USFM_M_PM = 51, USFM_M_PMC = 52, USFM_M_PMO = 53,
    USFM_M_PMR = 54, USFM_M_PO = 55, USFM_M_PR = 56, USFM_M_Q = 57,
    USFM_M_QA = 58, USFM_M_QC = 59, USFM_M_QD = 60, USFM_M_QM = 61,
    USFM_M_QR = 62, USFM_M_R = 63, USFM_M_REM = 64, USFM_M_S = 65,
    USFM_M_SD = 66, USFM_M_SP = 67, USFM_M_SR = 68, USFM_M_STS = 69,
    USFM_M_TOC = 70, USFM_M_TOCA = 71, USFM_M_TR = 72,

    /* Character styles */
    USFM_M_ADD = 73, USFM_M_BD = 74, USFM_M_BDIT = 75, USFM_M_BK = 76,
    USFM_M_DC = 77, USFM_M_EM = 78, USFM_M_FM = 79, USFM_M_FV = 80,
    USFM_M_IOR = 81, USFM_M_IQT = 82, USFM_M_IT = 83, USFM_M_JMP = 84,
    USFM_M_K = 85, USFM_M_LIK = 86, USFM_M_LITL = 87, USFM_M_LIV = 88,
    USFM_M_ND = 89, USFM_M_NO = 90, USFM_M_ORD = 91, USFM_M_PN = 92,
    USFM_M_PNG = 93, USFM_M_QAC = 94, USFM_M_QS = 95, USFM_M_QT = 96,
    USFM_M_RB = 97, USFM_M_REF = 98, USFM_M_RQ = 99, USFM_M_SC = 100,
    USFM_M_SIG = 101, USFM_M_SLS = 102, USFM_M_SUP = 103, USFM_M_TL = 104,
    USFM_M_W = 105, USFM_M_WA = 106, USFM_M_WG = 107, USFM_M_WH = 108,
    USFM_M_WJ = 109,

    /* Notes */
    USFM_M_EF = 110, USFM_M_EFE = 111, USFM_M_EX = 112, USFM_M_F = 113,
    USFM_M_FE = 114, USFM_M_X = 115,

    /* Note content */
    USFM_M_FK = 116, USFM_M_FL = 117, USFM_M_FP = 118, USFM_M_FQ = 119,
    USFM_M_FQA = 120, USFM_M_FR = 121, USFM_M_FT = 122, USFM_M_FW = 123,
    USFM_M_XK = 124, USFM_M_XNT = 125, USFM_M_XO = 126, USFM_M_XOP = 127,
    USFM_M_XOT = 128, USFM_M_XQ = 129, USFM_M_XT = 130, USFM_M_XTA = 131,

    /* Table cells */
    USFM_M_TC = 132, USFM_M_TCC = 133, USFM_M_TCR = 134, USFM_M_TH = 135,
    USFM_M_THC = 136, USFM_M_THR = 137,

    /* Milestones */
    USFM_M_TS = 138,

    /* Figures, peripherals, sidebars, categories */
    USFM_M_CAT = 139, USFM_M_ESB = 140, USFM_M_ESBE = 141, USFM_M_FIG = 142,
    USFM_M_PERIPH = 143,

    /* Deprecated (still found in older files) */
    USFM_M_ADDPN = 144, USFM_M_FDC = 145, USFM_M_FS = 146, USFM_M_PH = 147,
    USFM_M_PHI = 148, USFM_M_PRO = 149, USFM_M_XDC = 150,

    /* Obsolete (removed before 2.1) */
    USFM_M_CONC = 151, USFM_M_COV = 152, USFM_M_GLO = 153, USFM_M_IDX = 154,
    USFM_M_INTRO = 155, USFM_M_MAPS = 156, USFM_M_PREF = 157, USFM_M_PS = 158,
    USFM_M_PSI = 159, USFM_M_PUB = 160, USFM_M_PUBINFO = 161,
    USFM_M_SPINE = 162, USFM_M_WR = 163,

    /* Stylesheet-only (defined in usfm.sty, not the spec) */
    USFM_M_EFM = 164, USFM_M_NDX = 165, USFM_M_XTSEE = 166,
    USFM_M_XTSEEALSO = 167,

    /* Tool-specific */
    USFM_M_ERQ = 168, USFM_M_ERQE = 169, USFM_M_MSE = 170,
    USFM_M_RESTORE = 171, USFM_M_SE = 172,

    /* Drafts (3.1.2 / 3.2 development, not yet released) */
    USFM_M_ILIT = 173, USFM_M_LIST = 174, USFM_M_PL = 175, USFM_M_T = 176,
    USFM_M_TA = 177, USFM_M_TABLE = 178, USFM_M_VID = 179, USFM_M_WL = 180,

    USFM_M_CUSTOM_BASE = 0x8000         /* + stylesheet style index */
};

enum USFM_MarkerClass {
    USFM_CLASS_NONE = 0,
    USFM_CLASS_PARAGRAPH, USFM_CLASS_CHARACTER, USFM_CLASS_NOTE,
    USFM_CLASS_MILESTONE, USFM_CLASS_HEADER, USFM_CLASS_TABLE
};

typedef struct USFM_Stylesheet USFM_Stylesheet;    /* opaque; later milestone */

typedef struct USFM_Config {
    uint8_t version;                    /* enum USFM_Version */
    uint8_t reserved[3];
    const USFM_Stylesheet *custom;      /* ignored in v0.1 */
} USFM_Config;

/* ---------------------------------------------------------------------
 * Diagnostics: problems found in the input. Parsing always continues.
 * ------------------------------------------------------------------- */
enum USFM_DiagnosticSeverity {
    USFM_SEVERITY_NONE = 0,
    USFM_SEVERITY_ERROR,                /* input is invalid USFM */
    USFM_SEVERITY_WARNING,              /* valid but suspicious */
    USFM_SEVERITY_INFO
};

enum USFM_DiagnosticCode {
    USFM_DIAGNOSTIC_NONE = 0,
    USFM_DIAGNOSTIC_UNKNOWN_MARKER = 1,
    USFM_DIAGNOSTIC_UNCLOSED_MARKER = 2,     /* \w without \w* */
    USFM_DIAGNOSTIC_UNEXPECTED_CLOSE = 3,    /* \w* with no open \w */
    USFM_DIAGNOSTIC_INVALID_NESTING = 4,     /* e.g. a cell outside a row */
    USFM_DIAGNOSTIC_INVALID_NUMBER = 5,      /* \v abc, \c 0, \v 5-3 */
    USFM_DIAGNOSTIC_DUPLICATE_NUMBER = 6,
    USFM_DIAGNOSTIC_VERSE_BEFORE_CHAPTER = 7,
    USFM_DIAGNOSTIC_INVALID_BOOK_CODE = 8,   /* \id gen */
    USFM_DIAGNOSTIC_MISSING_CALLER = 9,      /* \f with no caller */
    USFM_DIAGNOSTIC_UNTERMINATED_QUOTE = 10,
    USFM_DIAGNOSTIC_UNKNOWN_ATTRIBUTE = 11,
    USFM_DIAGNOSTIC_MISSING_ATTRIBUTE = 12,
    USFM_DIAGNOSTIC_INVALID_ESCAPE = 13,
    USFM_DIAGNOSTIC_MILESTONE_MISMATCH = 14,
    USFM_DIAGNOSTIC_UNSUPPORTED_VERSION = 15,
    USFM_DIAGNOSTIC_DUPLICATE_STYLE = 16,
    USFM_DIAGNOSTIC_IMPLIED_PARAGRAPH = 17,  /* \v with no paragraph open */
    USFM_DIAGNOSTIC_TOO_DEEP = 18,           /* > USFM_STACK_DEPTH open */
    USFM_DIAGNOSTIC_INVALID_UTF8 = 19,       /* a text, argument or attribute
                                                run is not valid UTF-8 */
    USFM_DIAGNOSTIC_CODE_COUNT = 20
};

/* Diagnostics are kept in emission (parse) order, not sorted by offset;
 * sort by span.offset if needed. INVALID_UTF8 is emitted when its run is
 * scanned, so it can precede diagnostics for the owning marker (e.g.
 * `\c 1\xE9`: INVALID_UTF8 at 4 comes before INVALID_NUMBER at 3). Its
 * marker is the innermost open container at that moment: text that opens
 * an implied paragraph reports the enclosing container (NONE at book
 * level). */
typedef struct USFM_Diagnostic {
    USFM_Span   span;                   /* bytes at fault; length 0 for
                                           "missing" at offset */
    uint16_t    code;                   /* enum USFM_DiagnosticCode */
    USFM_Marker marker;                 /* context marker, or NONE */
} USFM_Diagnostic;

USFM_API uint8_t     USFM_DiagnosticCode_GetSeverity(uint16_t code);
USFM_API const char *USFM_DiagnosticCode_GetMessage(uint16_t code);

/* ---------------------------------------------------------------------
 * Allocator (modeled on yyjson_alc)
 *
 * Every size the library requests is a multiple of 8, and every
 * returned pointer must be 8-byte aligned. Frees are SIZED: dealloc and
 * resize get the exact size last requested. resize returning NULL must
 * leave the old block valid. The library never passes NULL to dealloc.
 * ------------------------------------------------------------------- */
typedef struct USFM_Alc {
    void *(*alloc)(void *ctx, size_t size);
    void *(*resize)(void *ctx, void *ptr, size_t old_size, size_t new_size);
    void  (*dealloc)(void *ctx, void *ptr, size_t size);
    void *ctx;
} USFM_Alc;

/* Releases a block the library allocated and handed out. Pass the
 * logical size; the library applies its rounding. NULL ptr: no-op.
 * alc NULL = the default allocator.
 * No v0.1 function hands out such a block (the AST is released with
 * USFM_Ast_Free), so callers have no use for this yet; it is kept for
 * later APIs that return caller-owned buffers. */
USFM_API void USFM_Alc_Free(const USFM_Alc *alc, void *ptr, size_t size);

/* ---------------------------------------------------------------------
 * Tokens (internal in v0.1; the type is public because it shares its
 * level_flags packing with USFM_Node)
 * ------------------------------------------------------------------- */
enum USFM_TokenKind {
    USFM_TOK_TEXT = 1,
    USFM_TOK_WHITESPACE,                /* reserved for the CST */
    USFM_TOK_NEWLINE,                   /* reserved for the CST */
    USFM_TOK_MARKER,                    /* \p  \v  \w  \+w  \qt-s */
    USFM_TOK_MARKER_END,                /* \w*  \+w*  \* */
    USFM_TOK_ARGUMENT,                  /* "1-2a" after \v, "GEN" after
                                           \id, "+" caller after \f */
    USFM_TOK_ATTRIBUTES,                /* "|lemma="x" ..." */
    USFM_TOK_OPTBREAK                   /* "//" */
};

/* level_flags: low 4 bits = number (\q2 -> 2), high 4 bits = flags.
 * The flag groups below share bits, so test a flag only after checking
 * node->kind (0x80 is USFM_TF_SELF_CLOSED on a MILESTONE but
 * USFM_TF_INVALID_UTF8 on TEXT, ARGUMENT and ATTRIBUTES).
 * Marker flags: */
enum {
    USFM_TF_NESTED = 0x10,              /* \+w */
    USFM_TF_MILESTONE_START = 0x20,     /* \qt-s */
    USFM_TF_MILESTONE_END = 0x40,       /* \qt-e */
    USFM_TF_SELF_CLOSED = 0x80          /* milestone ended with \* */
};
/* Text flags (TEXT tokens and TEXT nodes; USFM_TF_INVALID_UTF8 also on
 * ARGUMENT and ATTRIBUTES tokens and nodes): */
enum {
    USFM_TF_HAS_ESCAPE = 0x10,          /* contains \\ \/ \| \~ \" */
    USFM_TF_HAS_NBSP = 0x20,            /* contains ~ */
    USFM_TF_HAS_LOOSE_WS = 0x40,        /* contains CR, LF or TAB */
    USFM_TEXT_FLAGS_COOK = 0x70,
    USFM_TF_INVALID_UTF8 = 0x80         /* bytes are not valid UTF-8 (only
                                           set when validation is on) */
};
/* Node flags (PARA nodes only): */
enum {
    USFM_NF_IMPLIED = 0x10,             /* inserted by the parser */
    USFM_NF_HEADING = 0x20              /* \s \ms \mt \r ... */
};

#define USFM_LEVEL(level_flags) ((uint8_t)((level_flags) & 0x0Fu))
#define USFM_FLAGS(level_flags) ((uint8_t)((level_flags) & 0xF0u))

typedef struct USFM_Token {
    USFM_Span   span;                   /* bytes in the input */
    USFM_Marker marker;                 /* USFM_M_NONE for non-markers */
    uint8_t     kind;                   /* enum USFM_TokenKind */
    uint8_t     level_flags;
} USFM_Token;

/* ---------------------------------------------------------------------
 * AST (semantic, USX/USJ-shaped)
 *
 * Nodes are numbered in preorder, 0 .. USFM_Ast_GetNodeCount - 1;
 * node 0 is the BOOK root. A node's descendants are the contiguous
 * range (i, end), where end is absolute. So:
 *     first child  = i + 1            (if i + 1 < node.end)
 *     next sibling = child.end        (if < parent.end)
 *     skip subtree = i = node.end
 * USFM_Node_GetFirstChild and USFM_Node_GetNextSibling do this for you.
 *
 * Paragraph markers are containers that close implicitly at the next
 * paragraph-level marker. Chapters and verses are milestones (as in
 * USX 3); each has its number as an ARGUMENT child. An ARGUMENT is
 * always a node's first child; ATTRIBUTES appear where they were
 * written (last child of a char span, after the ARGUMENT of \periph).
 * ------------------------------------------------------------------- */
/* A node, by value: USFM_Ast_GetNode returns a copy (16 bytes, two
 * registers on x86-64 and AArch64), never a pointer into the tree. The
 * parent is not in it: see USFM_Node_GetParent. */
typedef struct USFM_Node {
    USFM_Span   span;                   /* source bytes covered */
    uint32_t    end;                    /* absolute: one past the last
                                           node of this subtree */
    USFM_Marker marker;
    uint8_t     kind;                   /* enum USFM_AstKind; 0 for an
                                           index out of range */
    uint8_t     level_flags;            /* see the flag enums above */
} USFM_Node;

USFM_API uint8_t USFM_Node_GetLevel(const USFM_Node *node);
USFM_API uint8_t USFM_Node_GetFlags(const USFM_Node *node);
USFM_API int     USFM_Node_HasFlags(const USFM_Node *node, uint32_t flags);

enum USFM_AstKind {
    USFM_AST_BOOK = 1, USFM_AST_HEADER,     /* \id, \h, \toc ... */
    USFM_AST_CHAPTER, USFM_AST_VERSE,       /* milestones */
    USFM_AST_PARA, USFM_AST_CHAR, USFM_AST_NOTE,
    USFM_AST_MILESTONE, USFM_AST_FIGURE,
    USFM_AST_TABLE, USFM_AST_ROW, USFM_AST_CELL,
    USFM_AST_SIDEBAR, USFM_AST_PERIPHERAL,
    USFM_AST_TEXT, USFM_AST_OPTBREAK,
    USFM_AST_ARGUMENT,                      /* \v 3-5a, \f +, \id GEN */
    USFM_AST_ATTRIBUTES                     /* |lemma="grace", raw */
};

typedef struct USFM_Ast USFM_Ast;       /* opaque */

enum {
    USFM_PARSE_DEFAULT = 0x00,
    USFM_PARSE_COPY_INPUT = 0x01,       /* handle owns a copy of input */
    USFM_PARSE_NO_UTF8_CHECK = 0x02,    /* skip UTF-8 validation: no
                                           INVALID_UTF8 diagnostics or
                                           USFM_TF_INVALID_UTF8 flags */
    USFM_PARSE_BUILD_PARENTS = 0x04     /* build the parent column during
                                           the parse (see
                                           USFM_Node_GetParent) */
};

typedef struct USFM_VerseRef {
    uint16_t chapter;
    uint16_t verse_first;               /* \v 3-5a -> 3 */
    uint16_t verse_last;                /*         -> 5 */
    uint8_t  segment_first;             /* 'a' -> 1, none -> 0 */
    uint8_t  segment_last;
} USFM_VerseRef;

typedef struct USFM_VerseEntry {
    USFM_VerseRef ref;
    uint32_t node;                      /* the VERSE node */
    uint32_t end_node;                  /* next VERSE/CHAPTER, or end */
} USFM_VerseEntry;

/* One per \c in document order. A chapter's verses are
 * verses[first_verse .. first_verse + verse_count). Verses with no open
 * chapter (before the first \c, or after \id or \periph until the next
 * \c) belong to no chapter: their ref.chapter is 0.
 * Chapter number 0 means the \c had a missing or invalid number
 * (diagnosed as INVALID_NUMBER); such entries are kept and
 * USFM_Ast_FindChapter(ast, 0, ...) finds the first of them. */
typedef struct USFM_ChapterEntry {
    uint16_t number;                    /* \c 3 -> 3; 0 if invalid */
    uint16_t reserved;
    uint32_t node;                      /* the CHAPTER node */
    uint32_t end_node;                  /* next CHAPTER, or end */
    uint32_t first_verse;
    uint32_t verse_count;
} USFM_ChapterEntry;

USFM_API USFM_Ast *USFM_Ast_Parse(const char *input, uint32_t input_length,
                                  const USFM_Config *config, USFM_Err *err);
USFM_API USFM_Ast *USFM_Ast_ParseOpts(const char *input, uint32_t input_length,
                                      const USFM_Config *config, uint32_t flags,
                                      const USFM_Alc *alc, USFM_Err *err);
USFM_API void      USFM_Ast_Free(USFM_Ast *ast);             /* NULL: no-op */

USFM_API const char *USFM_Ast_GetInput(const USFM_Ast *ast, uint32_t *length);
USFM_API const USFM_Diagnostic *USFM_Ast_GetDiagnostics(const USFM_Ast *ast,
                                                        uint32_t *count);
USFM_API uint32_t USFM_Ast_GetDroppedDiagnosticCount(const USFM_Ast *ast);
USFM_API const USFM_ChapterEntry *USFM_Ast_GetChapters(const USFM_Ast *ast,
                                                       uint32_t *count);
USFM_API const USFM_VerseEntry *USFM_Ast_GetVerses(const USFM_Ast *ast,
                                                   uint32_t *count);
/* Highest chapter number present (not the number of chapters). */
USFM_API uint32_t    USFM_Ast_GetMaxChapterNumber(const USFM_Ast *ast);
/* "GEN"; NUL-terminated, never NULL ("" if there is no \id). */
USFM_API const char *USFM_Ast_GetBookCode(const USFM_Ast *ast);
/* Resolved enum USFM_Version: never AUTO after parsing. */
USFM_API uint8_t     USFM_Ast_GetVersion(const USFM_Ast *ast);

/* ---------------------------------------------------------------------
 * Reading nodes. i is a node index, 0 .. USFM_Ast_GetNodeCount - 1.
 * For an index out of range (or a NULL ast) GetNode returns a node of
 * kind 0, the single-field getters return 0 (an empty span), the
 * structure functions return USFM_NIL and GetText returns NULL.
 * ------------------------------------------------------------------- */
USFM_API uint32_t    USFM_Ast_GetNodeCount(const USFM_Ast *ast);
USFM_API USFM_Node   USFM_Ast_GetNode(const USFM_Ast *ast, uint32_t i);

/* One field of node i, without copying the rest. LevelFlags is the raw
 * level_flags byte: split it with USFM_LEVEL / USFM_FLAGS. */
USFM_API uint8_t     USFM_Ast_GetNodeKind(const USFM_Ast *ast, uint32_t i);
USFM_API USFM_Marker USFM_Ast_GetNodeMarker(const USFM_Ast *ast, uint32_t i);
USFM_API uint8_t     USFM_Ast_GetNodeLevelFlags(const USFM_Ast *ast, uint32_t i);
USFM_API USFM_Span   USFM_Ast_GetNodeSpan(const USFM_Ast *ast, uint32_t i);
USFM_API uint32_t    USFM_Ast_GetNodeEnd(const USFM_Ast *ast, uint32_t i);

/* The parent of node i (USFM_NIL for the root). Nodes don't store their
 * parent: the first call builds a parent column for the whole tree in
 * one pass (about 1 ns per node) and keeps it until USFM_Ast_Free. That
 * first call writes to the AST, so it is not thread-safe; to share a
 * tree between threads, parse with USFM_PARSE_BUILD_PARENTS, which
 * builds the column during the parse. If the column can't be allocated,
 * each call scans back from i instead (slower, same answer). */
USFM_API uint32_t    USFM_Node_GetParent(const USFM_Ast *ast, uint32_t i);
/* i + 1 if node i has children, else USFM_NIL. */
USFM_API uint32_t    USFM_Node_GetFirstChild(const USFM_Ast *ast, uint32_t i);
/* The next node with the same parent, or USFM_NIL. Uses the parent
 * column (built on the first call, as for USFM_Node_GetParent). */
USFM_API uint32_t    USFM_Node_GetNextSibling(const USFM_Ast *ast, uint32_t i);
/* The raw source bytes node i covers (its span), escapes not cooked.
 * Not NUL-terminated. NULL (and *length 0) when out of range. */
USFM_API const char *USFM_Node_GetText(const USFM_Ast *ast, uint32_t i, uint32_t *length);

/* Return the node index, or USFM_NIL when absent (*out untouched). A
 * repeated chapter number finds the first occurrence; chapter 0 finds
 * a \c with a missing or invalid number. FindVerse finds the entry
 * whose range contains `verse` (\v 3-5 contains 4); chapterless verses
 * are not reachable through it. */
USFM_API uint32_t USFM_Ast_FindChapter(const USFM_Ast *ast, uint16_t chapter,
                                       USFM_ChapterEntry *out);
USFM_API uint32_t USFM_Ast_FindVerse(const USFM_Ast *ast, uint16_t chapter,
                                     uint16_t verse, USFM_VerseEntry *out);

/* ---------------------------------------------------------------------
 * Iterators (no callbacks, no allocation)
 * ------------------------------------------------------------------- */
enum {
    USFM_VI_INCLUDE_NOTES = 0x01,       /* descend into NOTE subtrees */
    USFM_VI_INCLUDE_HEADINGS = 0x02,    /* descend into heading paras */
    USFM_VI_REPORT_BREAKS = 0x04,       /* yield USFM_VITEM_PARA_BREAK */
    USFM_VI_REPORT_NOTES = 0x08         /* yield USFM_VITEM_NOTE */
};

enum USFM_VerseItemKind {
    USFM_VITEM_TEXT = 1,                /* text: raw TEXT span */
    USFM_VITEM_PARA_BREAK,              /* node: the new PARA */
    USFM_VITEM_NOTE,                    /* node: the NOTE */
    USFM_VITEM_OPTBREAK                 /* "//" */
};

typedef struct USFM_VerseItem {
    uint8_t   kind;                     /* enum USFM_VerseItemKind */
    uint8_t   in_note;                  /* 1 if inside a NOTE subtree */
    uint16_t  reserved;
    uint32_t  node;                     /* node yielded */
    uint32_t  para;                     /* enclosing PARA, or USFM_NIL */
    uint32_t  style;                    /* innermost CHAR, or USFM_NIL */
    USFM_Span text;                     /* raw span (TEXT, OPTBREAK) */
} USFM_VerseItem;

typedef struct USFM_VerseIter {
    const USFM_Ast *ast;
    uint32_t        position;           /* private */
    uint32_t        end;                /* private */
    uint32_t        flags;
    uint32_t        depth;              /* private */
    uint32_t        stack[USFM_STACK_DEPTH]; /* private: the open
                                           containers, outermost first */
} USFM_VerseIter;

/* Yields the verse's content in reading order, crossing paragraphs.
 * Defaults: TEXT only; skips notes and heading paragraphs. */
USFM_API void USFM_VerseIter_Init(USFM_VerseIter *it, const USFM_Ast *ast,
                                  const USFM_VerseEntry *entry, uint32_t flags);
USFM_API int  USFM_VerseIter_Next(USFM_VerseIter *it, USFM_VerseItem *item);

typedef struct USFM_ChapterIter {
    const USFM_Ast *ast;
    uint32_t        position;           /* private */
    uint32_t        end;                /* private */
} USFM_ChapterIter;

USFM_API void USFM_ChapterIter_Init(USFM_ChapterIter *it, const USFM_Ast *ast);
USFM_API int  USFM_ChapterIter_Next(USFM_ChapterIter *it,
                                    USFM_ChapterEntry *chapter);

typedef struct USFM_ChapterVerseIter {
    const USFM_Ast *ast;
    uint32_t        position;           /* private */
    uint32_t        end;                /* private */
} USFM_ChapterVerseIter;

USFM_API void USFM_ChapterVerseIter_Init(USFM_ChapterVerseIter *it,
                                         const USFM_Ast *ast,
                                         const USFM_ChapterEntry *chapter);
USFM_API int  USFM_ChapterVerseIter_Next(USFM_ChapterVerseIter *it,
                                         USFM_VerseEntry *verse);

/* ---------------------------------------------------------------------
 * ABI guarantees. C99 has no _Static_assert; a negative array size
 * fails the build instead.
 * ------------------------------------------------------------------- */
#define USFM_STATIC_ASSERT(name, cond) \
    typedef char usfm_static_assert_##name[(cond) ? 1 : -1]
USFM_STATIC_ASSERT(span_size,       sizeof(USFM_Span) == 8);
USFM_STATIC_ASSERT(token_size,      sizeof(USFM_Token) == 12);
USFM_STATIC_ASSERT(node_size,       sizeof(USFM_Node) == 16);
USFM_STATIC_ASSERT(diagnostic_size, sizeof(USFM_Diagnostic) == 12);
USFM_STATIC_ASSERT(chapter_size,    sizeof(USFM_ChapterEntry) == 20);
USFM_STATIC_ASSERT(verse_size,      sizeof(USFM_VerseEntry) == 16);
USFM_STATIC_ASSERT(verse_ref_size,  sizeof(USFM_VerseRef) == 8);
USFM_STATIC_ASSERT(verse_item_size, sizeof(USFM_VerseItem) == 24);
USFM_STATIC_ASSERT(chapter_offsets, offsetof(USFM_ChapterEntry, node) == 4 &&
                                    offsetof(USFM_ChapterEntry, first_verse) == 12);
USFM_STATIC_ASSERT(verse_offsets,   offsetof(USFM_VerseEntry, node) == 8 &&
                                    offsetof(USFM_VerseEntry, end_node) == 12);
USFM_STATIC_ASSERT(verse_ref_offsets, offsetof(USFM_VerseRef, verse_last) == 4 &&
                                      offsetof(USFM_VerseRef, segment_last) == 7);
USFM_STATIC_ASSERT(verse_item_offsets, offsetof(USFM_VerseItem, node) == 4 &&
                                       offsetof(USFM_VerseItem, style) == 12 &&
                                       offsetof(USFM_VerseItem, text) == 16);
/* Structs holding pointers: the same rules on 32-bit (wasm32) and 64-bit
 * targets, written in terms of the pointer size P. Function pointers are
 * assumed to be the size of void *. */
#define USFM__P sizeof(void *)
USFM_STATIC_ASSERT(err_layout,      sizeof(USFM_Err) == USFM__P + 8 &&
                                    offsetof(USFM_Err, code) == USFM__P &&
                                    offsetof(USFM_Err, pos) == USFM__P + 4);
USFM_STATIC_ASSERT(config_layout,   sizeof(USFM_Config) == 2 * USFM__P &&
                                    offsetof(USFM_Config, reserved) == 1 &&
                                    offsetof(USFM_Config, custom) == USFM__P);
USFM_STATIC_ASSERT(alc_layout,      sizeof(USFM_Alc) == 4 * USFM__P &&
                                    offsetof(USFM_Alc, resize) == USFM__P &&
                                    offsetof(USFM_Alc, dealloc) == 2 * USFM__P &&
                                    offsetof(USFM_Alc, ctx) == 3 * USFM__P);
/* ast, then four u32s and the stack, padded to a multiple of P. */
USFM_STATIC_ASSERT(verse_iter_layout,
                   sizeof(USFM_VerseIter) ==
                       (USFM__P + 16 + 4 * USFM_STACK_DEPTH + USFM__P - 1) / USFM__P * USFM__P &&
                   offsetof(USFM_VerseIter, position) == USFM__P &&
                   offsetof(USFM_VerseIter, end) == USFM__P + 4 &&
                   offsetof(USFM_VerseIter, flags) == USFM__P + 8 &&
                   offsetof(USFM_VerseIter, stack) == USFM__P + 16);
USFM_STATIC_ASSERT(chapter_iter_layout,
                   sizeof(USFM_ChapterIter) == USFM__P + 8 &&
                   offsetof(USFM_ChapterIter, position) == USFM__P &&
                   offsetof(USFM_ChapterIter, end) == USFM__P + 4);
USFM_STATIC_ASSERT(chapter_verse_iter_layout,
                   sizeof(USFM_ChapterVerseIter) == USFM__P + 8 &&
                   offsetof(USFM_ChapterVerseIter, position) == USFM__P &&
                   offsetof(USFM_ChapterVerseIter, end) == USFM__P + 4);
#undef USFM__P

#ifdef __cplusplus
}
#endif
#endif /* USFM_H */

#ifdef USFM_IMPLEMENTATION
#ifndef USFM_IMPLEMENTATION_INCLUDED
#define USFM_IMPLEMENTATION_INCLUDED
/* ---------------------------------------------------------------------
 * Internal: NOT public API.
 *
 * This first part is compiled even under USFM_CODEGEN_BOOTSTRAP,
 * because codegen/codegen.c needs it to generate the tables below.
 * ------------------------------------------------------------------- */
#include <string.h>
#ifndef USFM_NO_LIBC
#include <stdlib.h>
#endif

/* What a marker does to the tree. Decided per row of the marker table,
 * not per marker id: \k is CHAR but \k1 is PARA. */
enum USFM_Role {
    USFM_ROLE_PARA = 1,                 /* \p \q \s: paragraph container */
    USFM_ROLE_HEADER,                   /* \ide \h \toc \usfm \sts */
    USFM_ROLE_ID,                       /* \id */
    USFM_ROLE_CHAPTER,                  /* \c */
    USFM_ROLE_VERSE,                    /* \v */
    USFM_ROLE_CHAR,                     /* \nd \w \add, closed by \X* */
    USFM_ROLE_NOTE,                     /* \f \x \fe \ef \ex \efe */
    USFM_ROLE_NOTE_PART,                /* \fr \ft \xo: closed implicitly */
    USFM_ROLE_ROW,                      /* \tr */
    USFM_ROLE_CELL,                     /* \tc# \th# ... */
    USFM_ROLE_MILESTONE,                /* \ts; also any -s/-e marker */
    USFM_ROLE_SIDEBAR,                  /* \esb */
    USFM_ROLE_SIDEBAR_END,              /* \esbe */
    USFM_ROLE_PERIPH,                   /* \periph */
    USFM_ROLE_FIGURE                    /* \fig */
};

/* Marker properties (USFM_MarkerRow.props). */
enum {
    USFM_MP_ARG_WORD = 0x01,            /* next word is an ARGUMENT */
    USFM_MP_ARG_LINE = 0x02,            /* rest of line up to | is one */
    USFM_MP_HEADING = 0x04              /* heading paragraph */
};

/* One generated row per marker key, 8 bytes. The name itself is
 * USFM_MarkerKeys[row] (its first 8 bytes as a little-endian value,
 * zero-padded) plus `tail` (its 9th byte); keys are at most 9 bytes. */
typedef struct USFM_MarkerRow {
    uint8_t     name_length;
    uint8_t     role;                   /* enum USFM_Role */
    uint8_t     level;                  /* fixed level of a full-name
                                           key such as k1, else 0 */
    uint8_t     props;                  /* USFM_MP_* */
    USFM_Marker marker;
    uint8_t     tail;                   /* 9th name byte, or 0 */
    uint8_t     reserved;
} USFM_MarkerRow;

#define USFM_ROW_NONE 0xFFFFu

/* Byte classes (USFM_ByteClass, generated). */
enum {
    USFM_BC_STOP = 0x01,                /* ends a fast text run:
                                           \ | / ~ CR LF TAB */
    USFM_BC_NAME = 0x02,                /* marker name: A-Z a-z 0-9 - */
    USFM_BC_ALPHA = 0x04,
    USFM_BC_DIGIT = 0x08,
    USFM_BC_SPACE = 0x10,               /* space, tab */
    USFM_BC_NEWLINE = 0x20,             /* CR, LF */
    USFM_BC_ESCAPE = 0x40               /* may follow \ as an escape:
                                           \ / | ~ " */
};

/* Byte order, for loading a name as a USFM_MarkerKeys value. Compilers
 * that don't say get the byte loop, which is correct everywhere. */
#if (defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && \
     __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) || defined(_MSC_VER)
#  define USFM__LITTLE_ENDIAN 1
#else
#  define USFM__LITTLE_ENDIAN 0
#endif

/* The USFM_MarkerKeys value of a name: its first min(length, 8) bytes as
 * a little-endian value, zero-padded; length is 1 to 9. `avail`
 * (>= length) bytes are readable at `name`: with 8 or more it is one
 * 8-byte load and a mask, otherwise (near the end of the input) only
 * `length` bytes are read. */
static uint64_t usfm__name_key(const char *name, uint32_t length, uint32_t avail)
{
    /* [length]: the bytes of a name of that length in a key */
    static const uint64_t mask[10] = {
        0, UINT64_C(0xFF), UINT64_C(0xFFFF), UINT64_C(0xFFFFFF), UINT64_C(0xFFFFFFFF),
        UINT64_C(0xFFFFFFFFFF), UINT64_C(0xFFFFFFFFFFFF), UINT64_C(0xFFFFFFFFFFFFFF),
        UINT64_MAX, UINT64_MAX
    };
    uint32_t n = length < 8u ? length : 8u, i;
    uint64_t key = 0;
    USFM_ASSERT(length >= 1u && length <= 9u);
#if USFM__LITTLE_ENDIAN
    if (avail >= 8u) {
        memcpy(&key, name, 8);          /* one load: a constant-size memcpy */
        return key & mask[length];
    }
#else
    (void)avail;
#endif
    /* A byte loop, not a variable-length memcpy: a library call here
     * would make the lookup save and restore registers on every call. */
    for (i = 0; i < n; i++) key |= (uint64_t)(uint8_t)name[i] << (8u * i);
    return key;
}

/* Perfect-hash input: a name's USFM_MarkerKeys value (usfm__name_key)
 * plus its length, which tells a 9-byte name from its 8-byte prefix. */
static uint64_t usfm__marker_hash(uint64_t key, uint32_t length)
{
    return key + length;                /* wraps on purpose */
}

/* Multiply-shift into 2^bits slots (1 <= bits <= 32): one multiply mixes
 * all eight key bytes, and the top bits are the slot. */
static uint32_t usfm__marker_slot(uint64_t hash, uint64_t seed, uint32_t bits)
{
    USFM_ASSERT(bits >= 1u && bits <= 32u);
    return (uint32_t)((hash * seed) >> (64u - bits));     /* wraps on purpose */
}

#ifndef USFM_CODEGEN_BOOTSTRAP
/* ---------------------------------------------------------------------
 * Generated tables (codegen/codegen.c; do not edit by hand)
 * ------------------------------------------------------------------- */
// USFM_CODEGEN character_class start
/* USFM_CODEGEN_COMMENT --------------------------------------------------- *
 * NOTE: This code is generated via codegen. Please do not modify manually!
 * Last generated: 2026-11-15 04:51:49 GMT
 * Hash: f1a55f81
 * USFM_CODEGEN_COMMENT --------------------------------------------------- */
static const uint8_t USFM_ByteClass[256] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x11, 0x21, 0x00, 0x00, 0x21, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x10, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x41,
    0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06,
    0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x00, 0x41, 0x00, 0x00, 0x00,
    0x00, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06,
    0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x00, 0x41, 0x00, 0x41, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
// USFM_CODEGEN character_class end

// USFM_CODEGEN utf8_dfa start
/* USFM_CODEGEN_COMMENT --------------------------------------------------- *
 * NOTE: This code is generated via codegen. Please do not modify manually!
 * Last generated: 2026-11-18 14:10:38 GMT
 * Hash: 7158fc84
 * USFM_CODEGEN_COMMENT --------------------------------------------------- */
/* UTF-8 validity as a shift DFA: state = (USFM_Utf8Dfa[byte] >> state)
 * & 63, starting and accepting at 0; 6 is the error state. */
static const uint64_t USFM_Utf8Dfa[256] = {
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull, 0x0006186186186180ull,
    0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull,
    0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull,
    0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull,
    0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull, 0x001218c192300186ull,
    0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull,
    0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull,
    0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull,
    0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull, 0x000648c192300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull, 0x0006486312300186ull,
    0x0006186186186186ull, 0x0006186186186186ull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull, 0x000618618618618cull,
    0x000618618618619eull, 0x0006186186186192ull, 0x0006186186186192ull, 0x0006186186186192ull,
    0x0006186186186192ull, 0x0006186186186192ull, 0x0006186186186192ull, 0x0006186186186192ull,
    0x0006186186186192ull, 0x0006186186186192ull, 0x0006186186186192ull, 0x0006186186186192ull,
    0x0006186186186192ull, 0x00061861861861a4ull, 0x0006186186186192ull, 0x0006186186186192ull,
    0x00061861861861aaull, 0x0006186186186198ull, 0x0006186186186198ull, 0x0006186186186198ull,
    0x00061861861861b0ull, 0x0006186186186186ull, 0x0006186186186186ull, 0x0006186186186186ull,
    0x0006186186186186ull, 0x0006186186186186ull, 0x0006186186186186ull, 0x0006186186186186ull,
    0x0006186186186186ull, 0x0006186186186186ull, 0x0006186186186186ull, 0x0006186186186186ull,
};
// USFM_CODEGEN utf8_dfa end

// USFM_CODEGEN marker_table start
/* USFM_CODEGEN_COMMENT --------------------------------------------------- *
 * NOTE: This code is generated via codegen. Please do not modify manually!
 * Last generated: 2026-11-27 04:57:35 GMT
 * Hash: 3539e302
 * USFM_CODEGEN_COMMENT --------------------------------------------------- */
#define USFM_MARKER_NAME_MAX 9u
#define USFM_MARKER_HASH_SEED UINT64_C(0x9a327bcc589beb1d)
#define USFM_MARKER_SLOT_BITS 11u
#define USFM_MARKER_SLOT_COUNT 2048u
static const uint64_t USFM_MarkerKeys[186] = {
    UINT64_C(0x0000000000006469), /* id */
    UINT64_C(0x000000006d667375), /* usfm */
    UINT64_C(0x0000000000656469), /* ide */
    UINT64_C(0x0000000000000068), /* h */
    UINT64_C(0x0000000000636f74), /* toc */
    UINT64_C(0x0000000061636f74), /* toca */
    UINT64_C(0x0000000000737473), /* sts */
    UINT64_C(0x0000000000000063), /* c */
    UINT64_C(0x0000000000006163), /* ca */
    UINT64_C(0x0000000000007063), /* cp */
    UINT64_C(0x0000000000000076), /* v */
    UINT64_C(0x0000000000006176), /* va */
    UINT64_C(0x0000000000007076), /* vp */
    UINT64_C(0x0000000000000062), /* b */
    UINT64_C(0x0000000000006463), /* cd */
    UINT64_C(0x0000000000006c63), /* cl */
    UINT64_C(0x0000000000736c63), /* cls */
    UINT64_C(0x0000000000000064), /* d */
    UINT64_C(0x0000000000006269), /* ib */
    UINT64_C(0x0000000000006569), /* ie */
    UINT64_C(0x0000000000786569), /* iex */
    UINT64_C(0x0000000000696c69), /* ili */
    UINT64_C(0x0000000000006d69), /* im */
    UINT64_C(0x0000000000696d69), /* imi */
    UINT64_C(0x0000000000716d69), /* imq */
    UINT64_C(0x0000000000746d69), /* imt */
    UINT64_C(0x0000000065746d69), /* imte */
    UINT64_C(0x0000000000006f69), /* io */
    UINT64_C(0x0000000000746f69), /* iot */
    UINT64_C(0x0000000000007069), /* ip */
    UINT64_C(0x0000000000637069), /* ipc */
    UINT64_C(0x0000000000697069), /* ipi */
    UINT64_C(0x0000000000717069), /* ipq */
    UINT64_C(0x0000000000727069), /* ipr */
    UINT64_C(0x0000000000007169), /* iq */
    UINT64_C(0x0000000000007369), /* is */
    UINT64_C(0x000000000000316b), /* k1 */
    UINT64_C(0x000000000000326b), /* k2 */
    UINT64_C(0x000000000000666c), /* lf */
    UINT64_C(0x000000000000686c), /* lh */
    UINT64_C(0x000000000000696c), /* li */
    UINT64_C(0x00000000006d696c), /* lim */
    UINT64_C(0x000000000074696c), /* lit */
    UINT64_C(0x000000000000006d), /* m */
    UINT64_C(0x000000000000696d), /* mi */
    UINT64_C(0x000000000000726d), /* mr */
    UINT64_C(0x000000000000736d), /* ms */
    UINT64_C(0x000000000000746d), /* mt */
    UINT64_C(0x000000000065746d), /* mte */
    UINT64_C(0x000000000000626e), /* nb */
    UINT64_C(0x0000000000000070), /* p */
    UINT64_C(0x0000000000006270), /* pb */
    UINT64_C(0x0000000000006370), /* pc */
    UINT64_C(0x0000000000006970), /* pi */
    UINT64_C(0x0000000000006d70), /* pm */
    UINT64_C(0x0000000000636d70), /* pmc */
    UINT64_C(0x00000000006f6d70), /* pmo */
    UINT64_C(0x0000000000726d70), /* pmr */
    UINT64_C(0x0000000000006f70), /* po */
    UINT64_C(0x0000000000007270), /* pr */
    UINT64_C(0x0000000000000071), /* q */
    UINT64_C(0x0000000000006171), /* qa */
    UINT64_C(0x0000000000006371), /* qc */
    UINT64_C(0x0000000000006471), /* qd */
    UINT64_C(0x0000000000006d71), /* qm */
    UINT64_C(0x0000000000007271), /* qr */
    UINT64_C(0x0000000000000072), /* r */
    UINT64_C(0x00000000006d6572), /* rem */
    UINT64_C(0x0000000000000073), /* s */
    UINT64_C(0x0000000000006473), /* sd */
    UINT64_C(0x0000000000007073), /* sp */
    UINT64_C(0x0000000000007273), /* sr */
    UINT64_C(0x0000000000007274), /* tr */
    UINT64_C(0x0000000000646461), /* add */
    UINT64_C(0x0000000000006462), /* bd */
    UINT64_C(0x0000000074696462), /* bdit */
    UINT64_C(0x0000000000006b62), /* bk */
    UINT64_C(0x0000000000006364), /* dc */
    UINT64_C(0x0000000000006d65), /* em */
    UINT64_C(0x0000000000006d66), /* fm */
    UINT64_C(0x0000000000007666), /* fv */
    UINT64_C(0x0000000000726f69), /* ior */
    UINT64_C(0x0000000000747169), /* iqt */
    UINT64_C(0x0000000000007469), /* it */
    UINT64_C(0x0000000000706d6a), /* jmp */
    UINT64_C(0x000000000000006b), /* k */
    UINT64_C(0x00000000006b696c), /* lik */
    UINT64_C(0x000000006c74696c), /* litl */
    UINT64_C(0x000000000076696c), /* liv */
    UINT64_C(0x000000000000646e), /* nd */
    UINT64_C(0x0000000000006f6e), /* no */
    UINT64_C(0x000000000064726f), /* ord */
    UINT64_C(0x0000000000006e70), /* pn */
    UINT64_C(0x0000000000676e70), /* png */
    UINT64_C(0x0000000000636171), /* qac */
    UINT64_C(0x0000000000007371), /* qs */
    UINT64_C(0x0000000000007471), /* qt */
    UINT64_C(0x0000000000006272), /* rb */
    UINT64_C(0x0000000000666572), /* ref */
    UINT64_C(0x0000000000007172), /* rq */
    UINT64_C(0x0000000000006373), /* sc */
    UINT64_C(0x0000000000676973), /* sig */
    UINT64_C(0x0000000000736c73), /* sls */
    UINT64_C(0x0000000000707573), /* sup */
    UINT64_C(0x0000000000006c74), /* tl */
    UINT64_C(0x0000000000000077), /* w */
    UINT64_C(0x0000000000006177), /* wa */
    UINT64_C(0x0000000000006777), /* wg */
    UINT64_C(0x0000000000006877), /* wh */
    UINT64_C(0x0000000000006a77), /* wj */
    UINT64_C(0x0000000000006665), /* ef */
    UINT64_C(0x0000000000656665), /* efe */
    UINT64_C(0x0000000000007865), /* ex */
    UINT64_C(0x0000000000000066), /* f */
    UINT64_C(0x0000000000006566), /* fe */
    UINT64_C(0x0000000000000078), /* x */
    UINT64_C(0x0000000000006b66), /* fk */
    UINT64_C(0x0000000000006c66), /* fl */
    UINT64_C(0x0000000000007066), /* fp */
    UINT64_C(0x0000000000007166), /* fq */
    UINT64_C(0x0000000000617166), /* fqa */
    UINT64_C(0x0000000000007266), /* fr */
    UINT64_C(0x0000000000007466), /* ft */
    UINT64_C(0x0000000000007766), /* fw */
    UINT64_C(0x0000000000006b78), /* xk */
    UINT64_C(0x0000000000746e78), /* xnt */
    UINT64_C(0x0000000000006f78), /* xo */
    UINT64_C(0x0000000000706f78), /* xop */
    UINT64_C(0x0000000000746f78), /* xot */
    UINT64_C(0x0000000000007178), /* xq */
    UINT64_C(0x0000000000007478), /* xt */
    UINT64_C(0x0000000000617478), /* xta */
    UINT64_C(0x0000000000006374), /* tc */
    UINT64_C(0x0000000000636374), /* tcc */
    UINT64_C(0x0000000000726374), /* tcr */
    UINT64_C(0x0000000000006874), /* th */
    UINT64_C(0x0000000000636874), /* thc */
    UINT64_C(0x0000000000726874), /* thr */
    UINT64_C(0x0000000000007374), /* ts */
    UINT64_C(0x0000000000746163), /* cat */
    UINT64_C(0x0000000000627365), /* esb */
    UINT64_C(0x0000000065627365), /* esbe */
    UINT64_C(0x0000000000676966), /* fig */
    UINT64_C(0x0000687069726570), /* periph */
    UINT64_C(0x0000006e70646461), /* addpn */
    UINT64_C(0x0000000000636466), /* fdc */
    UINT64_C(0x0000000000007366), /* fs */
    UINT64_C(0x0000000000006870), /* ph */
    UINT64_C(0x0000000000696870), /* phi */
    UINT64_C(0x00000000006f7270), /* pro */
    UINT64_C(0x0000000000636478), /* xdc */
    UINT64_C(0x00000000636e6f63), /* conc */
    UINT64_C(0x0000000000766f63), /* cov */
    UINT64_C(0x00000000006f6c67), /* glo */
    UINT64_C(0x0000000000786469), /* idx */
    UINT64_C(0x0000006f72746e69), /* intro */
    UINT64_C(0x000000007370616d), /* maps */
    UINT64_C(0x0000000066657270), /* pref */
    UINT64_C(0x0000000000007370), /* ps */
    UINT64_C(0x0000000000697370), /* psi */
    UINT64_C(0x0000000000627570), /* pub */
    UINT64_C(0x006f666e69627570), /* pubinfo */
    UINT64_C(0x000000656e697073), /* spine */
    UINT64_C(0x0000000000007277), /* wr */
    UINT64_C(0x00000000006d6665), /* efm */
    UINT64_C(0x000000000078646e), /* ndx */
    UINT64_C(0x0000006565537478), /* xtSee */
    UINT64_C(0x736c416565537478), /* xtSeeAlso */
    UINT64_C(0x0000000000717265), /* erq */
    UINT64_C(0x0000000065717265), /* erqe */
    UINT64_C(0x000000000065736d), /* mse */
    UINT64_C(0x000000006532736d), /* ms2e */
    UINT64_C(0x000000006533736d), /* ms3e */
    UINT64_C(0x0065726f74736572), /* restore */
    UINT64_C(0x0000000000653173), /* s1e */
    UINT64_C(0x0000000000653273), /* s2e */
    UINT64_C(0x0000000000653373), /* s3e */
    UINT64_C(0x0000000000653473), /* s4e */
    UINT64_C(0x0000000074696c69), /* ilit */
    UINT64_C(0x000000007473696c), /* list */
    UINT64_C(0x0000000000006c70), /* pl */
    UINT64_C(0x0000000000000074), /* t */
    UINT64_C(0x0000000000006174), /* ta */
    UINT64_C(0x000000656c626174), /* table */
    UINT64_C(0x0000000000646976), /* vid */
    UINT64_C(0x0000000000006c77), /* wl */
};
static const USFM_MarkerRow USFM_MarkerRows[186] = {
    { 2, USFM_ROLE_ID, 0, USFM_MP_ARG_WORD, USFM_M_ID, 0, 0 }, /* id */
    { 4, USFM_ROLE_HEADER, 0, USFM_MP_ARG_WORD, USFM_M_USFM, 0, 0 }, /* usfm */
    { 3, USFM_ROLE_HEADER, 0, 0, USFM_M_IDE, 0, 0 }, /* ide */
    { 1, USFM_ROLE_HEADER, 0, 0, USFM_M_H, 0, 0 }, /* h */
    { 3, USFM_ROLE_HEADER, 0, 0, USFM_M_TOC, 0, 0 }, /* toc */
    { 4, USFM_ROLE_HEADER, 0, 0, USFM_M_TOCA, 0, 0 }, /* toca */
    { 3, USFM_ROLE_HEADER, 0, 0, USFM_M_STS, 0, 0 }, /* sts */
    { 1, USFM_ROLE_CHAPTER, 0, USFM_MP_ARG_WORD, USFM_M_C, 0, 0 }, /* c */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_CA, 0, 0 }, /* ca */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_CP, 0, 0 }, /* cp */
    { 1, USFM_ROLE_VERSE, 0, USFM_MP_ARG_WORD, USFM_M_V, 0, 0 }, /* v */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_VA, 0, 0 }, /* va */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_VP, 0, 0 }, /* vp */
    { 1, USFM_ROLE_PARA, 0, 0, USFM_M_B, 0, 0 }, /* b */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_CD, 0, 0 }, /* cd */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_CL, 0, 0 }, /* cl */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_CLS, 0, 0 }, /* cls */
    { 1, USFM_ROLE_PARA, 0, 0, USFM_M_D, 0, 0 }, /* d */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_IB, 0, 0 }, /* ib */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_IE, 0, 0 }, /* ie */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IEX, 0, 0 }, /* iex */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_ILI, 0, 0 }, /* ili */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_IM, 0, 0 }, /* im */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IMI, 0, 0 }, /* imi */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IMQ, 0, 0 }, /* imq */
    { 3, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_IMT, 0, 0 }, /* imt */
    { 4, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_IMTE, 0, 0 }, /* imte */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_IO, 0, 0 }, /* io */
    { 3, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_IOT, 0, 0 }, /* iot */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_IP, 0, 0 }, /* ip */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IPC, 0, 0 }, /* ipc */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IPI, 0, 0 }, /* ipi */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IPQ, 0, 0 }, /* ipq */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IPR, 0, 0 }, /* ipr */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_IQ, 0, 0 }, /* iq */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_IS, 0, 0 }, /* is */
    { 2, USFM_ROLE_PARA, 1, 0, USFM_M_K, 0, 0 }, /* k1 */
    { 2, USFM_ROLE_PARA, 2, 0, USFM_M_K, 0, 0 }, /* k2 */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_LF, 0, 0 }, /* lf */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_LH, 0, 0 }, /* lh */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_LI, 0, 0 }, /* li */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_LIM, 0, 0 }, /* lim */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_LIT, 0, 0 }, /* lit */
    { 1, USFM_ROLE_PARA, 0, 0, USFM_M_M, 0, 0 }, /* m */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_MI, 0, 0 }, /* mi */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_MR, 0, 0 }, /* mr */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_MS, 0, 0 }, /* ms */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_MT, 0, 0 }, /* mt */
    { 3, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_MTE, 0, 0 }, /* mte */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_NB, 0, 0 }, /* nb */
    { 1, USFM_ROLE_PARA, 0, 0, USFM_M_P, 0, 0 }, /* p */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PB, 0, 0 }, /* pb */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PC, 0, 0 }, /* pc */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PI, 0, 0 }, /* pi */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PM, 0, 0 }, /* pm */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_PMC, 0, 0 }, /* pmc */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_PMO, 0, 0 }, /* pmo */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_PMR, 0, 0 }, /* pmr */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PO, 0, 0 }, /* po */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PR, 0, 0 }, /* pr */
    { 1, USFM_ROLE_PARA, 0, 0, USFM_M_Q, 0, 0 }, /* q */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_QA, 0, 0 }, /* qa */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_QC, 0, 0 }, /* qc */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_QD, 0, 0 }, /* qd */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_QM, 0, 0 }, /* qm */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_QR, 0, 0 }, /* qr */
    { 1, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_R, 0, 0 }, /* r */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_REM, 0, 0 }, /* rem */
    { 1, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_S, 0, 0 }, /* s */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_SD, 0, 0 }, /* sd */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_SP, 0, 0 }, /* sp */
    { 2, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_SR, 0, 0 }, /* sr */
    { 2, USFM_ROLE_ROW, 0, 0, USFM_M_TR, 0, 0 }, /* tr */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_ADD, 0, 0 }, /* add */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_BD, 0, 0 }, /* bd */
    { 4, USFM_ROLE_CHAR, 0, 0, USFM_M_BDIT, 0, 0 }, /* bdit */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_BK, 0, 0 }, /* bk */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_DC, 0, 0 }, /* dc */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_EM, 0, 0 }, /* em */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_FM, 0, 0 }, /* fm */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_FV, 0, 0 }, /* fv */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_IOR, 0, 0 }, /* ior */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_IQT, 0, 0 }, /* iqt */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_IT, 0, 0 }, /* it */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_JMP, 0, 0 }, /* jmp */
    { 1, USFM_ROLE_CHAR, 0, 0, USFM_M_K, 0, 0 }, /* k */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_LIK, 0, 0 }, /* lik */
    { 4, USFM_ROLE_CHAR, 0, 0, USFM_M_LITL, 0, 0 }, /* litl */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_LIV, 0, 0 }, /* liv */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_ND, 0, 0 }, /* nd */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_NO, 0, 0 }, /* no */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_ORD, 0, 0 }, /* ord */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_PN, 0, 0 }, /* pn */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_PNG, 0, 0 }, /* png */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_QAC, 0, 0 }, /* qac */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_QS, 0, 0 }, /* qs */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_QT, 0, 0 }, /* qt */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_RB, 0, 0 }, /* rb */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_REF, 0, 0 }, /* ref */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_RQ, 0, 0 }, /* rq */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_SC, 0, 0 }, /* sc */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_SIG, 0, 0 }, /* sig */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_SLS, 0, 0 }, /* sls */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_SUP, 0, 0 }, /* sup */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_TL, 0, 0 }, /* tl */
    { 1, USFM_ROLE_CHAR, 0, 0, USFM_M_W, 0, 0 }, /* w */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_WA, 0, 0 }, /* wa */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_WG, 0, 0 }, /* wg */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_WH, 0, 0 }, /* wh */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_WJ, 0, 0 }, /* wj */
    { 2, USFM_ROLE_NOTE, 0, USFM_MP_ARG_WORD, USFM_M_EF, 0, 0 }, /* ef */
    { 3, USFM_ROLE_NOTE, 0, USFM_MP_ARG_WORD, USFM_M_EFE, 0, 0 }, /* efe */
    { 2, USFM_ROLE_NOTE, 0, USFM_MP_ARG_WORD, USFM_M_EX, 0, 0 }, /* ex */
    { 1, USFM_ROLE_NOTE, 0, USFM_MP_ARG_WORD, USFM_M_F, 0, 0 }, /* f */
    { 2, USFM_ROLE_NOTE, 0, USFM_MP_ARG_WORD, USFM_M_FE, 0, 0 }, /* fe */
    { 1, USFM_ROLE_NOTE, 0, USFM_MP_ARG_WORD, USFM_M_X, 0, 0 }, /* x */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FK, 0, 0 }, /* fk */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FL, 0, 0 }, /* fl */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FP, 0, 0 }, /* fp */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FQ, 0, 0 }, /* fq */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FQA, 0, 0 }, /* fqa */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FR, 0, 0 }, /* fr */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FT, 0, 0 }, /* ft */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FW, 0, 0 }, /* fw */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XK, 0, 0 }, /* xk */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XNT, 0, 0 }, /* xnt */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XO, 0, 0 }, /* xo */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XOP, 0, 0 }, /* xop */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XOT, 0, 0 }, /* xot */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XQ, 0, 0 }, /* xq */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XT, 0, 0 }, /* xt */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XTA, 0, 0 }, /* xta */
    { 2, USFM_ROLE_CELL, 0, 0, USFM_M_TC, 0, 0 }, /* tc */
    { 3, USFM_ROLE_CELL, 0, 0, USFM_M_TCC, 0, 0 }, /* tcc */
    { 3, USFM_ROLE_CELL, 0, 0, USFM_M_TCR, 0, 0 }, /* tcr */
    { 2, USFM_ROLE_CELL, 0, 0, USFM_M_TH, 0, 0 }, /* th */
    { 3, USFM_ROLE_CELL, 0, 0, USFM_M_THC, 0, 0 }, /* thc */
    { 3, USFM_ROLE_CELL, 0, 0, USFM_M_THR, 0, 0 }, /* thr */
    { 2, USFM_ROLE_MILESTONE, 0, 0, USFM_M_TS, 0, 0 }, /* ts */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_CAT, 0, 0 }, /* cat */
    { 3, USFM_ROLE_SIDEBAR, 0, 0, USFM_M_ESB, 0, 0 }, /* esb */
    { 4, USFM_ROLE_SIDEBAR_END, 0, 0, USFM_M_ESBE, 0, 0 }, /* esbe */
    { 3, USFM_ROLE_FIGURE, 0, 0, USFM_M_FIG, 0, 0 }, /* fig */
    { 6, USFM_ROLE_PERIPH, 0, USFM_MP_ARG_LINE, USFM_M_PERIPH, 0, 0 }, /* periph */
    { 5, USFM_ROLE_CHAR, 0, 0, USFM_M_ADDPN, 0, 0 }, /* addpn */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FDC, 0, 0 }, /* fdc */
    { 2, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_FS, 0, 0 }, /* fs */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PH, 0, 0 }, /* ph */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_PHI, 0, 0 }, /* phi */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_PRO, 0, 0 }, /* pro */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XDC, 0, 0 }, /* xdc */
    { 4, USFM_ROLE_PARA, 0, 0, USFM_M_CONC, 0, 0 }, /* conc */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_COV, 0, 0 }, /* cov */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_GLO, 0, 0 }, /* glo */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_IDX, 0, 0 }, /* idx */
    { 5, USFM_ROLE_PARA, 0, 0, USFM_M_INTRO, 0, 0 }, /* intro */
    { 4, USFM_ROLE_PARA, 0, 0, USFM_M_MAPS, 0, 0 }, /* maps */
    { 4, USFM_ROLE_PARA, 0, 0, USFM_M_PREF, 0, 0 }, /* pref */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PS, 0, 0 }, /* ps */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_PSI, 0, 0 }, /* psi */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_PUB, 0, 0 }, /* pub */
    { 7, USFM_ROLE_PARA, 0, 0, USFM_M_PUBINFO, 0, 0 }, /* pubinfo */
    { 5, USFM_ROLE_PARA, 0, 0, USFM_M_SPINE, 0, 0 }, /* spine */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_WR, 0, 0 }, /* wr */
    { 3, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_EFM, 0, 0 }, /* efm */
    { 3, USFM_ROLE_CHAR, 0, 0, USFM_M_NDX, 0, 0 }, /* ndx */
    { 5, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XTSEE, 0, 0 }, /* xtSee */
    { 9, USFM_ROLE_NOTE_PART, 0, 0, USFM_M_XTSEEALSO, 111, 0 }, /* xtSeeAlso */
    { 3, USFM_ROLE_PARA, 0, 0, USFM_M_ERQ, 0, 0 }, /* erq */
    { 4, USFM_ROLE_PARA, 0, 0, USFM_M_ERQE, 0, 0 }, /* erqe */
    { 3, USFM_ROLE_PARA, 0, USFM_MP_HEADING, USFM_M_MSE, 0, 0 }, /* mse */
    { 4, USFM_ROLE_PARA, 2, USFM_MP_HEADING, USFM_M_MSE, 0, 0 }, /* ms2e */
    { 4, USFM_ROLE_PARA, 3, USFM_MP_HEADING, USFM_M_MSE, 0, 0 }, /* ms3e */
    { 7, USFM_ROLE_PARA, 0, 0, USFM_M_RESTORE, 0, 0 }, /* restore */
    { 3, USFM_ROLE_PARA, 1, USFM_MP_HEADING, USFM_M_SE, 0, 0 }, /* s1e */
    { 3, USFM_ROLE_PARA, 2, USFM_MP_HEADING, USFM_M_SE, 0, 0 }, /* s2e */
    { 3, USFM_ROLE_PARA, 3, USFM_MP_HEADING, USFM_M_SE, 0, 0 }, /* s3e */
    { 3, USFM_ROLE_PARA, 4, USFM_MP_HEADING, USFM_M_SE, 0, 0 }, /* s4e */
    { 4, USFM_ROLE_PARA, 0, 0, USFM_M_ILIT, 0, 0 }, /* ilit */
    { 4, USFM_ROLE_MILESTONE, 0, 0, USFM_M_LIST, 0, 0 }, /* list */
    { 2, USFM_ROLE_PARA, 0, 0, USFM_M_PL, 0, 0 }, /* pl */
    { 1, USFM_ROLE_MILESTONE, 0, 0, USFM_M_T, 0, 0 }, /* t */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_TA, 0, 0 }, /* ta */
    { 5, USFM_ROLE_MILESTONE, 0, 0, USFM_M_TABLE, 0, 0 }, /* table */
    { 3, USFM_ROLE_MILESTONE, 0, 0, USFM_M_VID, 0, 0 }, /* vid */
    { 2, USFM_ROLE_CHAR, 0, 0, USFM_M_WL, 0, 0 }, /* wl */
};
#define USFM_MARKER_SLOT_EMPTY 0xFFu
static const uint8_t USFM_MarkerSlots[2048] = {
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 106, 255, 255, 255, 255, 30, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 172, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 28, 255, 255, 255,
    255, 255, 113, 255, 255, 255, 255, 255, 255, 143, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 85, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 136, 255,
    255, 255, 50, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 81,
    255, 255, 255, 255, 128, 255, 255, 255, 255, 255, 133, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 161, 255, 255, 167, 255, 255, 255, 255, 255, 67,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    123, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 121, 255, 255,
    255, 255, 21, 255, 255, 35, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 15, 255, 255, 255, 255, 255, 255, 255, 79, 127, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 96, 255, 255, 255, 255, 255, 59, 255, 255, 255,
    151, 255, 255, 156, 255, 255, 255, 255, 255, 255, 255, 255, 99, 110, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 54, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 255, 255, 255, 255,
    177, 255, 255, 255, 255, 255, 147, 255, 255, 255, 255, 255, 255, 255, 48, 255,
    185, 255, 255, 89, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 52, 255, 255, 255, 255, 255, 255, 24, 255, 69, 255, 107, 255, 255,
    255, 255, 97, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 182, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 7, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 3, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 43, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 33, 255, 66, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 41, 255, 255, 255, 255, 255, 255, 255, 105, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 86, 255, 103, 255, 84, 255, 255, 73,
    255, 255, 255, 255, 255, 255, 137, 255, 255, 36, 255, 255, 255, 255, 255, 255,
    146, 255, 255, 255, 255, 178, 23, 255, 255, 83, 255, 255, 255, 255, 255, 255,
    255, 255, 134, 255, 255, 255, 255, 255, 255, 255, 255, 76, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 27, 255, 45, 255, 255, 255, 255, 255, 255, 255,
    158, 255, 255, 255, 255, 255, 255, 255, 255, 16, 255, 255, 255, 255, 90, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 92, 255, 255,
    255, 130, 255, 255, 255, 255, 255, 163, 255, 255, 255, 255, 255, 255, 12, 19,
    255, 255, 255, 255, 255, 255, 255, 255, 38, 255, 53, 104, 255, 126, 179, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 152,
    255, 108, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 61, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 11, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 149, 255, 255, 255, 255,
    255, 255, 255, 255, 82, 255, 255, 255, 255, 255, 255, 255, 255, 255, 120, 255,
    255, 255, 255, 255, 255, 255, 255, 56, 255, 4, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 155, 255, 255, 255, 255, 255, 255, 255, 255, 255, 164, 255,
    255, 255, 255, 255, 255, 255, 87, 5, 181, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 91, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 37, 255, 255,
    255, 255, 255, 255, 122, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 75, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 78, 255, 29, 255, 46, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 171, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 148, 255,
    255, 58, 14, 72, 255, 255, 255, 255, 255, 70, 114, 255, 255, 255, 255, 255,
    255, 6, 255, 255, 255, 44, 255, 255, 255, 255, 255, 255, 255, 255, 255, 183,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 174, 255, 255, 255, 255, 255, 255, 255, 135, 255, 124, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 101, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 132, 255, 111, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 157, 255, 255, 2, 255, 255, 255, 255, 255,
    255, 255, 255, 173, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 88, 255, 255, 255, 255, 255, 13, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 55, 255, 255, 255, 255,
    255, 255, 255, 255, 25, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 42, 255, 139, 255, 255, 255,
    255, 255, 255, 60, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 10, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 150, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 112, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 140, 255, 255, 255, 255, 255, 255, 255, 98, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 159, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 118, 255, 255, 255, 255, 255, 160, 255, 34, 255, 47,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 116, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 65, 255,
    255, 255, 255, 255, 255, 255, 255, 138, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 142, 255, 255, 255, 255, 255, 64, 255, 255, 255, 39,
    255, 255, 255, 255, 255, 129, 168, 255, 93, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 18, 255, 255, 255, 255, 175, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 32, 255, 255, 109, 255, 255, 49, 255, 255, 255, 255,
    255, 255, 255, 255, 62, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 154, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 165, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 153, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 17,
    255, 255, 255, 255, 255, 255, 255, 255, 145, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 26, 255,
    255, 255, 255, 255, 255, 255, 131, 68, 255, 255, 255, 255, 255, 255, 94, 255,
    125, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 115, 255,
    255, 255, 255, 166, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 57, 1, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 162, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 80, 255, 255, 255,
    255, 255, 31, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    9, 255, 255, 255, 255, 255, 255, 255, 255, 119, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 141, 255, 255, 255,
    255, 255, 255, 255, 255, 117, 255, 255, 255, 255, 255, 255, 255, 255, 22, 255,
    255, 255, 95, 184, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    74, 71, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 77,
    255, 255, 255, 40, 255, 180, 8, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 176, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 170, 255, 255, 255, 255, 255,
    255, 255, 102, 255, 255, 255, 255, 255, 63, 255, 255, 255, 255, 255, 51, 169,
    144, 255, 255, 255, 255, 255, 255, 100, 255, 255, 255, 255, 255, 255, 255, 20,
};
// USFM_CODEGEN marker_table end

/* ===== Allocator ===== */

/* Largest request the library makes: the largest u32 that is a multiple of 8. */
#define USFM__ALLOC_MAX 0xFFFFFFF8u

/* Every request is rounded to a multiple of 8 (allocator contract). */
static size_t usfm__round8(size_t size)
{
    USFM_ASSERT(size <= USFM__ALLOC_MAX);
    if (size == 0) size = 1;
    return (size + 7u) & ~(size_t)7u;
}

#ifndef USFM_NO_LIBC
static void *usfm__libc_alloc(void *ctx, size_t size)
{
    (void)ctx;
    return malloc(size);
}
static void *usfm__libc_resize(void *ctx, void *ptr, size_t old_size, size_t new_size)
{
    (void)ctx;
    (void)old_size;
    return realloc(ptr, new_size);
}
static void usfm__libc_dealloc(void *ctx, void *ptr, size_t size)
{
    (void)ctx;
    (void)size;
    free(ptr);
}
static const USFM_Alc usfm__libc_alc = {
    usfm__libc_alloc, usfm__libc_resize, usfm__libc_dealloc, NULL
};
#endif

/* The allocator to use, or NULL when none was given and libc is off. */
static const USFM_Alc *usfm__alc_or_default(const USFM_Alc *alc)
{
    if (alc != NULL) return alc;
#ifndef USFM_NO_LIBC
    return &usfm__libc_alc;
#else
    return NULL;
#endif
}

static void *usfm__alloc(const USFM_Alc *alc, size_t size)
{
    return alc->alloc(alc->ctx, usfm__round8(size));
}

static void usfm__free(const USFM_Alc *alc, void *ptr, size_t size)
{
    if (ptr != NULL) alc->dealloc(alc->ctx, ptr, usfm__round8(size));
}

/* New capacity for growing `capacity` to hold `needed` elements of
 * elem_size: doubles (first step 8), clamped so the array stays within
 * USFM__ALLOC_MAX bytes. Returns 0 if `needed` can't fit. */
static uint32_t usfm__grow_capacity(uint32_t capacity, uint32_t elem_size, uint32_t needed)
{
    uint32_t max_capacity;
    uint64_t new_capacity;
    uint32_t i;
    USFM_ASSERT(elem_size > 0);
    if (needed <= capacity) return capacity;
    max_capacity = USFM__ALLOC_MAX / elem_size;
    if (needed > max_capacity) return 0;
    new_capacity = capacity ? (uint64_t)capacity * 2u : 8u;
    /* Bounded: each pass doubles a 64-bit value toward a 32-bit target. */
    for (i = 0; i < 32 && new_capacity < needed; i++) new_capacity *= 2u;
    if (new_capacity > max_capacity) new_capacity = max_capacity;
    return (uint32_t)new_capacity;
}

/* Makes room for `needed` elements of elem_size, doubling *capacity
 * (clamped at USFM__ALLOC_MAX bytes). Returns the (possibly moved)
 * array, or NULL on failure; on failure the old block stays valid and
 * *capacity is unchanged. */
static void *usfm__grow(const USFM_Alc *alc, void *array, uint32_t *capacity,
                        uint32_t elem_size, uint32_t needed)
{
    uint32_t new_capacity;
    void *block;
    if (needed <= *capacity) return array;
    new_capacity = usfm__grow_capacity(*capacity, elem_size, needed);
    if (new_capacity == 0) return NULL;
    if (array == NULL) {
        block = usfm__alloc(alc, (size_t)new_capacity * elem_size);
    } else {
        block = alc->resize(alc->ctx, array,
                            usfm__round8((size_t)*capacity * elem_size),
                            usfm__round8((size_t)new_capacity * elem_size));
    }
    if (block == NULL) return NULL;
    *capacity = new_capacity;
    return block;
}

/* Sizes above USFM__ALLOC_MAX can never have been allocated by the
 * library, so such a call is ignored (nothing is freed). */
USFM_API void USFM_Alc_Free(const USFM_Alc *alc, void *ptr, size_t size)
{
    const USFM_Alc *a = usfm__alc_or_default(alc);
    if (ptr == NULL || a == NULL || size > USFM__ALLOC_MAX) return;
    usfm__free(a, ptr, size);
}

/* ===== Errors and diagnostics ===== */

static const char *usfm__status_message(uint32_t code)
{
    switch (code) {
    case USFM_OK: return "ok";
    case USFM_ERR_CAPACITY: return "output buffer too small";
    case USFM_ERR_DEPTH: return "nesting too deep";
    case USFM_ERR_INPUT_TOO_LARGE: return "input larger than USFM_INPUT_MAX";
    case USFM_ERR_INVALID_ARG: return "invalid argument";
    case USFM_ERR_NOMEM: return "out of memory";
    case USFM_ERR_NO_ALLOCATOR: return "no allocator (USFM_NO_LIBC)";
    case USFM_ERR_UNSUPPORTED_ENCODING: return "input is UTF-16 or UTF-32, not UTF-8";
    default: return "unknown error";
    }
}

static void usfm__set_err(USFM_Err *err, uint32_t code, uint32_t pos)
{
    if (err == NULL) return;
    err->code = code;
    err->pos = pos;
    err->msg = usfm__status_message(code);
}

static const uint8_t usfm__diag_severity[USFM_DIAGNOSTIC_CODE_COUNT] = {
    USFM_SEVERITY_NONE,                 /* NONE */
    USFM_SEVERITY_WARNING,              /* UNKNOWN_MARKER */
    USFM_SEVERITY_ERROR,                /* UNCLOSED_MARKER */
    USFM_SEVERITY_ERROR,                /* UNEXPECTED_CLOSE */
    USFM_SEVERITY_ERROR,                /* INVALID_NESTING */
    USFM_SEVERITY_ERROR,                /* INVALID_NUMBER */
    USFM_SEVERITY_ERROR,                /* DUPLICATE_NUMBER */
    USFM_SEVERITY_ERROR,                /* VERSE_BEFORE_CHAPTER */
    USFM_SEVERITY_ERROR,                /* INVALID_BOOK_CODE */
    USFM_SEVERITY_ERROR,                /* MISSING_CALLER */
    USFM_SEVERITY_ERROR,                /* UNTERMINATED_QUOTE */
    USFM_SEVERITY_WARNING,              /* UNKNOWN_ATTRIBUTE */
    USFM_SEVERITY_ERROR,                /* MISSING_ATTRIBUTE */
    USFM_SEVERITY_ERROR,                /* INVALID_ESCAPE */
    USFM_SEVERITY_ERROR,                /* MILESTONE_MISMATCH */
    USFM_SEVERITY_WARNING,              /* UNSUPPORTED_VERSION */
    USFM_SEVERITY_INFO,                 /* DUPLICATE_STYLE */
    USFM_SEVERITY_WARNING,              /* IMPLIED_PARAGRAPH */
    USFM_SEVERITY_ERROR,                /* TOO_DEEP */
    USFM_SEVERITY_ERROR                 /* INVALID_UTF8 */
};

static const char *const usfm__diag_message[USFM_DIAGNOSTIC_CODE_COUNT] = {
    "",
    "unknown marker",
    "unclosed marker",
    "end marker with no open marker",
    "invalid nesting",
    "invalid number",
    "duplicate number",
    "verse before the first chapter",
    "invalid book code",
    "missing note caller",
    "unterminated attribute quote",
    "unknown attribute",
    "missing required attribute",
    "invalid escape",
    "milestone start and end do not match",
    "unsupported USFM version",
    "style defined more than once",
    "implied paragraph",
    "nesting deeper than USFM_STACK_DEPTH",
    "invalid UTF-8"
};

USFM_API uint8_t USFM_DiagnosticCode_GetSeverity(uint16_t code)
{
    return code < USFM_DIAGNOSTIC_CODE_COUNT ? usfm__diag_severity[code]
                                             : (uint8_t)USFM_SEVERITY_NONE;
}

USFM_API const char *USFM_DiagnosticCode_GetMessage(uint16_t code)
{
    return code < USFM_DIAGNOSTIC_CODE_COUNT ? usfm__diag_message[code]
                                             : "unknown diagnostic";
}

/* Forces inlining of the small scanner helpers the main scan loop and
 * the parser's fast path share: without it the scalar build stops
 * inlining them into usfm__scan_next_with (measured: 2-3% slower on
 * plain text), of the token constructors (an outlined constructor
 * saves and restores callee-saved registers on every token) and of the
 * marker lookup. */
#if defined(__GNUC__) || defined(__clang__)
#  define USFM__INLINE static inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#  define USFM__INLINE static __forceinline
#else
#  define USFM__INLINE static inline
#endif

/* ===== Marker lookup ===== */

USFM_STATIC_ASSERT(marker_row_size, sizeof(USFM_MarkerRow) == 8);
USFM_STATIC_ASSERT(marker_name_max, USFM_MARKER_NAME_MAX <= 9u);

/* Returns the USFM_MarkerRows index of an exact key, or USFM_ROW_NONE.
 * The name's key (one 8-byte load) is hashed to a slot, then compared
 * with the slot's key (plus the 9th byte for 9-byte names): no pointer
 * to a name string, no byte loop. `avail`
 * (>= length) bytes are readable at `name`. */
USFM__INLINE uint32_t usfm__marker_find(const char *name, uint32_t length, uint32_t avail)
{
    uint32_t slot, index;
    uint64_t key;
    const USFM_MarkerRow *row;
    if (length == 0 || length > USFM_MARKER_NAME_MAX) return USFM_ROW_NONE;
    key = usfm__name_key(name, length, avail);
    slot = usfm__marker_slot(usfm__marker_hash(key, length), USFM_MARKER_HASH_SEED,
                             USFM_MARKER_SLOT_BITS);
    index = USFM_MarkerSlots[slot];
    if (index == USFM_MARKER_SLOT_EMPTY) return USFM_ROW_NONE;
    row = &USFM_MarkerRows[index];
    if (row->name_length != length || USFM_MarkerKeys[index] != key) return USFM_ROW_NONE;
    if (length > 8u && (uint8_t)name[8] != row->tail) return USFM_ROW_NONE;
    return index;
}

/* A token plus what the parser needs about its marker. 20 bytes, built
 * by one constructor per kind (usfm__tok_run, usfm__tok_marker) that
 * writes each field exactly once. The marker name is not stored: it
 * starts at usfm__tok_name_offset. */
typedef struct USFM_ScanToken {
    USFM_Token tok;
    uint16_t   row;                     /* MARKER, MARKER_END: USFM_MarkerRows
                                           index, or USFM_ROW_NONE; always
                                           USFM_ROW_NONE for other kinds */
    union {
        uint32_t name_length;           /* MARKER, MARKER_END: 0 for "\*"
                                           and a lone "\" */
        uint32_t first_loose;           /* every other kind: TEXT: offset of
                                           the first CR, LF or TAB, or
                                           USFM_NIL (always USFM_NIL for
                                           the others); lets the parser
                                           keep USFM_TF_HAS_LOOSE_WS exact
                                           after trimming in O(1) */
    } u;
} USFM_ScanToken;
USFM_STATIC_ASSERT(scan_token_size, sizeof(USFM_ScanToken) == 20);

/* Offset of a MARKER or MARKER_END token's name in the input: after the
 * backslash and the "+" of a nested marker. Meaningful only when
 * u.name_length > 0. */
static uint32_t usfm__tok_name_offset(const USFM_ScanToken *t)
{
    return t->tok.span.offset + 1u + ((t->tok.level_flags & USFM_TF_NESTED) ? 1u : 0u);
}

/* Sets t->row and t->tok.marker (each written once) from a marker name
 * and returns its level / milestone bits for t->tok.level_flags. `avail`
 * (>= length) bytes are readable at `name`. Tries the full name first
 * (k1, s1e), then base letters + level digits + optional -s / -e /
 * -<digits> (qt1-s, tc1-2). Anything else is USFM_M_UNKNOWN, including
 * a level above 15 and -s / -e on a marker that is not a character or
 * milestone marker (\p-s). */
static uint8_t usfm__classify(const char *name, uint32_t length, uint32_t avail,
                              USFM_ScanToken *t)
{
    uint32_t row = usfm__marker_find(name, length, avail);
    uint32_t i = 0, base, level = 0;
    uint8_t flags = 0;
    if (row != USFM_ROW_NONE) {
        t->row = (uint16_t)row;
        t->tok.marker = USFM_MarkerRows[row].marker;
        return USFM_MarkerRows[row].level;
    }
    while (i < length && (USFM_ByteClass[(uint8_t)name[i]] & USFM_BC_ALPHA)) i++;
    base = i;
    if (base == 0) {
        t->row = USFM_ROW_NONE;
        t->tok.marker = USFM_M_UNKNOWN;
        return 0;
    }
    while (i < length && (USFM_ByteClass[(uint8_t)name[i]] & USFM_BC_DIGIT)) {
        if (level < 100) level = level * 10u + (uint32_t)(name[i] - '0');
        i++;
    }
    if (i < length && name[i] == '-') {
        if (i + 2 == length && name[i + 1] == 's') {
            flags = USFM_TF_MILESTONE_START;
            i = length;
        } else if (i + 2 == length && name[i + 1] == 'e') {
            flags = USFM_TF_MILESTONE_END;
            i = length;
        } else if (level > 0) {         /* column span: \tc1-2 */
            uint32_t j = i + 1;
            while (j < length && (USFM_ByteClass[(uint8_t)name[j]] & USFM_BC_DIGIT)) j++;
            if (j > i + 1 && j == length) i = length;
        }
    }
    if (i == length && level <= 15u) {  /* else the level doesn't fit 4 bits */
        row = usfm__marker_find(name, base, avail);
        /* -s / -e only on char / milestone */
        if (row != USFM_ROW_NONE &&
            (flags == 0 || USFM_MarkerRows[row].role == USFM_ROLE_CHAR ||
             USFM_MarkerRows[row].role == USFM_ROLE_MILESTONE)) {
            t->row = (uint16_t)row;
            t->tok.marker = USFM_MarkerRows[row].marker;
            return (uint8_t)(level | flags);
        }
    }
    t->row = USFM_ROW_NONE;
    t->tok.marker = USFM_M_UNKNOWN;
    return 0;
}

/* ===== SIMD block classifier ===== */

/* The path is chosen at compile time from the compiler's target macros;
 * there is no runtime CPU detection. USFM__USE_BLOCKS is 1 when a SIMD
 * classifier exists; otherwise the scanner keeps its byte loops. */
#if defined(USFM_SIMD_NONE)
#  define USFM__SIMD_PATH "scalar (USFM_SIMD_NONE)"
#  define USFM__USE_BLOCKS 0
#elif defined(__AVX512BW__)
#  include <immintrin.h>
#  define USFM__SIMD_PATH "avx512bw"
#  define USFM__SIMD_AVX512 1
#  define USFM__USE_BLOCKS 1
#elif defined(__AVX2__)
#  include <immintrin.h>
#  define USFM__SIMD_PATH "avx2"
#  define USFM__SIMD_AVX2 1
#  define USFM__USE_BLOCKS 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#  include <emmintrin.h>
#  define USFM__SIMD_PATH "sse2"
#  define USFM__SIMD_SSE2 1
#  define USFM__USE_BLOCKS 1
#elif defined(__aarch64__) && defined(__ARM_NEON)
#  include <arm_neon.h>
#  define USFM__SIMD_PATH "neon"
#  define USFM__SIMD_NEON 1
#  define USFM__USE_BLOCKS 1
#elif defined(__wasm_simd128__)
#  include <wasm_simd128.h>
#  define USFM__SIMD_PATH "wasm-simd128"
#  define USFM__SIMD_WASM 1
#  define USFM__USE_BLOCKS 1
#else
#  define USFM__SIMD_PATH "scalar (no SIMD for this target)"
#  define USFM__USE_BLOCKS 0
#endif

/* How the block scanner finds the end of a text or attributes run.
 * USFM__WINDOW_SCAN 1 (AVX2, AVX-512BW): each probe classifies the 64
 * bytes starting at the run, so a run shorter than 64 bytes ends in its
 * first window and nothing is cached. 0 (SSE2/SSSE3, NEON, wasm): probes
 * classify aligned 64-byte blocks and cache the last one. With 128-bit
 * vectors classifying a window on every probe measured slower than the
 * cache on tag-dense text (SSSE3: WEB-STRONGS +4.5%, GRC-BYZ +2.1%
 * cycles); with AVX2 it was faster on every corpus (-2.6..-10%). */
#if defined(USFM__SIMD_AVX512) || defined(USFM__SIMD_AVX2)
#  define USFM__WINDOW_SCAN 1
#else
#  define USFM__WINDOW_SCAN 0
#endif

/* Bit i of each mask describes byte i of a 64-byte block. */
typedef struct USFM_BlockMasks {
    uint64_t backslash;                 /* '\\' */
    uint64_t pipe;                      /* '|' */
    uint64_t slash;                     /* '/' */
    uint64_t nbsp;                      /* '~' (flag only) */
    uint64_t loose_ws;                  /* CR, LF, TAB (flag only) */
} USFM_BlockMasks;

#if USFM__USE_BLOCKS && defined(USFM_TEST_SCAN_REFERENCE)
/* Reference classifier: every SIMD classifier is tested against it. */
static void usfm__classify_block_scalar(const char *p, USFM_BlockMasks *m)
{
    uint32_t i;
    memset(m, 0, sizeof *m);
    for (i = 0; i < 64u; i++) {
        uint64_t bit = (uint64_t)1 << i;
        switch (p[i]) {
        case '\\': m->backslash |= bit; break;
        case '|': m->pipe |= bit; break;
        case '/': m->slash |= bit; break;
        case '~': m->nbsp |= bit; break;
        case '\r': case '\n': case '\t': m->loose_ws |= bit; break;
        default: break;
        }
    }
}
#endif

#if USFM__USE_BLOCKS
/* Index of the lowest set bit; x must not be 0. */
#if defined(__GNUC__) || defined(__clang__)
static uint32_t usfm__ctz64(uint64_t x) { return (uint32_t)__builtin_ctzll(x); }
#else
static uint32_t usfm__ctz64(uint64_t x)
{
    /* Population count of the bits below the lowest set bit. */
    x = (x & (0 - x)) - 1u;
    x = x - ((x >> 1) & 0x5555555555555555ull);
    x = (x & 0x3333333333333333ull) + ((x >> 2) & 0x3333333333333333ull);
    x = (x + (x >> 4)) & 0x0F0F0F0F0F0F0F0Full;
    return (uint32_t)((x * 0x0101010101010101ull) >> 56);
}
#endif

#if !USFM__WINDOW_SCAN
/* Bits [from, to) of a block, 0 <= from <= to <= 64. */
static uint64_t usfm__bit_range(uint32_t from, uint32_t to)
{
    uint64_t hi = to >= 64u ? ~(uint64_t)0 : (((uint64_t)1 << to) - 1u);
    uint64_t lo = from >= 64u ? ~(uint64_t)0 : (((uint64_t)1 << from) - 1u);
    return hi & ~lo;
}
#endif

#if defined(USFM__SIMD_AVX512)
static void usfm__classify_block(const char *p, USFM_BlockMasks *m)
{
    __m512i x = _mm512_loadu_si512((const void *)p);
    m->backslash = (uint64_t)_mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('\\'));
    m->pipe = (uint64_t)_mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('|'));
    m->slash = (uint64_t)_mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('/'));
    m->nbsp = (uint64_t)_mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('~'));
    m->loose_ws = (uint64_t)(_mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('\r')) |
                             _mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('\n')) |
                             _mm512_cmpeq_epi8_mask(x, _mm512_set1_epi8('\t')));
}
#elif defined(USFM__SIMD_AVX2)
#if defined(USFM_TEST_SCAN_REFERENCE)
/* The scanner uses usfm__classify_text on this path; the full block
 * classifier is kept for the tests. */
static void usfm__classify_block(const char *p, USFM_BlockMasks *m)
{
    const __m256i bs = _mm256_set1_epi8('\\'), pi = _mm256_set1_epi8('|');
    const __m256i sl = _mm256_set1_epi8('/'), tl = _mm256_set1_epi8('~');
    const __m256i cr = _mm256_set1_epi8('\r'), lf = _mm256_set1_epi8('\n');
    const __m256i tab = _mm256_set1_epi8('\t');
    uint32_t k;
    memset(m, 0, sizeof *m);
    for (k = 0; k < 2u; k++) {
        __m256i x = _mm256_loadu_si256((const __m256i *)(const void *)(p + 32u * k));
        uint32_t shift = 32u * k;
        __m256i ws = _mm256_or_si256(_mm256_or_si256(_mm256_cmpeq_epi8(x, cr),
                                                     _mm256_cmpeq_epi8(x, lf)),
                                     _mm256_cmpeq_epi8(x, tab));
        m->backslash |= (uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, bs)) << shift;
        m->pipe |= (uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, pi)) << shift;
        m->slash |= (uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, sl)) << shift;
        m->nbsp |= (uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, tl)) << shift;
        m->loose_ws |= (uint64_t)(uint32_t)_mm256_movemask_epi8(ws) << shift;
    }
}
#endif
#elif defined(USFM__SIMD_SSE2)
static void usfm__classify_block(const char *p, USFM_BlockMasks *m)
{
    const __m128i bs = _mm_set1_epi8('\\'), pi = _mm_set1_epi8('|');
    const __m128i sl = _mm_set1_epi8('/'), tl = _mm_set1_epi8('~');
    const __m128i cr = _mm_set1_epi8('\r'), lf = _mm_set1_epi8('\n');
    const __m128i tab = _mm_set1_epi8('\t');
    uint32_t k;
    memset(m, 0, sizeof *m);
    for (k = 0; k < 4u; k++) {
        __m128i x = _mm_loadu_si128((const __m128i *)(const void *)(p + 16u * k));
        uint32_t shift = 16u * k;
        __m128i ws = _mm_or_si128(_mm_or_si128(_mm_cmpeq_epi8(x, cr), _mm_cmpeq_epi8(x, lf)),
                                  _mm_cmpeq_epi8(x, tab));
        m->backslash |= (uint64_t)(uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(x, bs)) << shift;
        m->pipe |= (uint64_t)(uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(x, pi)) << shift;
        m->slash |= (uint64_t)(uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(x, sl)) << shift;
        m->nbsp |= (uint64_t)(uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(x, tl)) << shift;
        m->loose_ws |= (uint64_t)(uint32_t)_mm_movemask_epi8(ws) << shift;
    }
}
#elif defined(USFM__SIMD_NEON)
/* NEON has no movemask: weight each lane by its bit and add the halves. */
static uint64_t usfm__neon_bits(uint8x16_t eq)
{
    static const uint8_t weights[16] = { 1, 2, 4, 8, 16, 32, 64, 128,
                                         1, 2, 4, 8, 16, 32, 64, 128 };
    uint8x16_t b = vandq_u8(eq, vld1q_u8(weights));
    return (uint64_t)vaddv_u8(vget_low_u8(b)) | ((uint64_t)vaddv_u8(vget_high_u8(b)) << 8);
}

static void usfm__classify_block(const char *p, USFM_BlockMasks *m)
{
    uint32_t k;
    memset(m, 0, sizeof *m);
    for (k = 0; k < 4u; k++) {
        uint8x16_t x = vld1q_u8((const uint8_t *)p + 16u * k);
        uint32_t shift = 16u * k;
        uint8x16_t ws = vorrq_u8(vorrq_u8(vceqq_u8(x, vdupq_n_u8('\r')), vceqq_u8(x, vdupq_n_u8('\n'))),
                                 vceqq_u8(x, vdupq_n_u8('\t')));
        m->backslash |= usfm__neon_bits(vceqq_u8(x, vdupq_n_u8('\\'))) << shift;
        m->pipe |= usfm__neon_bits(vceqq_u8(x, vdupq_n_u8('|'))) << shift;
        m->slash |= usfm__neon_bits(vceqq_u8(x, vdupq_n_u8('/'))) << shift;
        m->nbsp |= usfm__neon_bits(vceqq_u8(x, vdupq_n_u8('~'))) << shift;
        m->loose_ws |= usfm__neon_bits(ws) << shift;
    }
}
#elif defined(USFM__SIMD_WASM)
static void usfm__classify_block(const char *p, USFM_BlockMasks *m)
{
    uint32_t k;
    memset(m, 0, sizeof *m);
    for (k = 0; k < 4u; k++) {
        v128_t x = wasm_v128_load(p + 16u * k);
        uint32_t shift = 16u * k;
        v128_t ws = wasm_v128_or(wasm_v128_or(wasm_i8x16_eq(x, wasm_i8x16_splat('\r')),
                                              wasm_i8x16_eq(x, wasm_i8x16_splat('\n'))),
                                 wasm_i8x16_eq(x, wasm_i8x16_splat('\t')));
        m->backslash |= (uint64_t)wasm_i8x16_bitmask(wasm_i8x16_eq(x, wasm_i8x16_splat('\\'))) << shift;
        m->pipe |= (uint64_t)wasm_i8x16_bitmask(wasm_i8x16_eq(x, wasm_i8x16_splat('|'))) << shift;
        m->slash |= (uint64_t)wasm_i8x16_bitmask(wasm_i8x16_eq(x, wasm_i8x16_splat('/'))) << shift;
        m->nbsp |= (uint64_t)wasm_i8x16_bitmask(wasm_i8x16_eq(x, wasm_i8x16_splat('~'))) << shift;
        m->loose_ws |= (uint64_t)wasm_i8x16_bitmask(ws) << shift;
    }
}
#endif
#endif /* USFM__USE_BLOCKS */

/* ===== Scanner ===== */

enum { USFM_ARG_NONE = 0, USFM_ARG_WORD, USFM_ARG_LINE };

typedef struct USFM_Scanner {
    const char *input;
    uint32_t    length;
    uint32_t    position;
    uint8_t     expect_arg;             /* set after a marker that takes one */
    uint8_t     pipe_is_attr;           /* set by the parser before each call */
    uint16_t    reserved;
#if USFM__USE_BLOCKS && !USFM__WINDOW_SCAN
    uint32_t    block_base;             /* offset of the cached block, or
                                           USFM__NO_BLOCK */
    USFM_BlockMasks block;              /* masks of the cached block */
#endif
} USFM_Scanner;

/* Does the input start with a UTF-16 (FF FE, FE FF) or UTF-32
 * (FF FE 00 00, 00 00 FE FF) byte-order mark? */
static int usfm__wide_bom(const char *input, uint32_t length)
{
    const uint8_t *u = (const uint8_t *)input;
    if (length < 2) return 0;
    if ((u[0] == 0xFFu && u[1] == 0xFEu) || (u[0] == 0xFEu && u[1] == 0xFFu)) return 1;
    return length >= 4 && u[0] == 0 && u[1] == 0 && u[2] == 0xFEu && u[3] == 0xFFu;
}

#if USFM__USE_BLOCKS && !USFM__WINDOW_SCAN
#define USFM__NO_BLOCK 0xFFFFFFFFu
#endif

static void usfm__scan_init(USFM_Scanner *s, const char *input, uint32_t length)
{
    memset(s, 0, sizeof *s);
    s->input = input;
    s->length = length;
#if USFM__USE_BLOCKS && !USFM__WINDOW_SCAN
    s->block_base = USFM__NO_BLOCK;
#endif
    if (length >= 3 && (uint8_t)input[0] == 0xEF && (uint8_t)input[1] == 0xBB &&
        (uint8_t)input[2] == 0xBF) {
        s->position = 3;                /* UTF-8 BOM */
    }
}

static USFM_Span usfm__span(uint32_t offset, uint32_t length)
{
    USFM_Span s;
    s.offset = offset;
    s.length = length;
    return s;
}

/* A TEXT, ARGUMENT, ATTRIBUTES or OPTBREAK token. Writes every field
 * once; first_loose is USFM_NIL except for TEXT. */
USFM__INLINE void usfm__tok_run(USFM_ScanToken *t, uint8_t kind, uint32_t start, uint32_t end,
                                uint8_t level_flags, uint32_t first_loose)
{
    USFM_ASSERT(kind != USFM_TOK_MARKER && kind != USFM_TOK_MARKER_END);
    t->tok.span = usfm__span(start, end - start);
    t->tok.marker = USFM_M_NONE;
    t->tok.kind = kind;
    t->tok.level_flags = level_flags;
    t->row = USFM_ROW_NONE;
    t->u.first_loose = first_loose;
}

/* A MARKER or MARKER_END token named in[name_start, name_start +
 * name_length) (after "\" and an optional "+"). Writes every field
 * once: usfm__classify writes row and marker. */
USFM__INLINE void usfm__tok_marker(USFM_ScanToken *t, uint8_t kind, uint32_t start,
                                   uint32_t end, const char *in, uint32_t name_start,
                                   uint32_t name_length, uint8_t nested, uint32_t avail)
{
    USFM_ASSERT(kind == USFM_TOK_MARKER || kind == USFM_TOK_MARKER_END);
    t->tok.span = usfm__span(start, end - start);
    t->tok.kind = kind;
    t->u.name_length = name_length;
    t->tok.level_flags = (uint8_t)((nested ? USFM_TF_NESTED : 0) |
                                   usfm__classify(in + name_start, name_length, avail, t));
}

/* Consumes the one whitespace character that ends an opening marker or
 * an argument: space, tab, LF, CR or CRLF. */
static uint32_t usfm__skip_one_ws(const char *in, uint32_t len, uint32_t i)
{
    if (i >= len) return i;
    if (in[i] == ' ' || in[i] == '\t' || in[i] == '\n') return i + 1;
    if (in[i] == '\r') return (i + 1 < len && in[i + 1] == '\n') ? i + 2 : i + 1;
    return i;
}

/* in[i] is a backslash: is it an escape (\\ \/ \| \~ \") rather than a
 * marker? */
static int usfm__is_escape(const char *in, uint32_t len, uint32_t i)
{
    return i + 1 < len && (USFM_ByteClass[(uint8_t)in[i + 1]] & USFM_BC_ESCAPE) != 0;
}

static int usfm__scan_marker(USFM_Scanner *s, USFM_ScanToken *t)
{
    const char *in = s->input;
    uint32_t len = s->length;
    uint32_t start = s->position;
    uint32_t i = start + 1, name_start, name_length;
    uint8_t kind = USFM_TOK_MARKER, nested = 0;
    if (i < len && in[i] == '*') {      /* "\*" closes a milestone */
        t->tok.span = usfm__span(start, 2);
        t->tok.marker = USFM_M_NONE;
        t->tok.kind = USFM_TOK_MARKER_END;
        t->tok.level_flags = USFM_TF_SELF_CLOSED;
        t->row = USFM_ROW_NONE;
        t->u.name_length = 0;
        s->position = i + 1;
        return 1;
    }
    if (i < len && in[i] == '+') {
        nested = 1;
        i++;
    }
    name_start = i;
    while (i < len && (USFM_ByteClass[(uint8_t)in[i]] & USFM_BC_NAME)) i++;
    name_length = i - name_start;
    if (name_length > 0 && i < len && in[i] == '*') {
        kind = USFM_TOK_MARKER_END;
        i++;
    } else {
        i = usfm__skip_one_ws(in, len, i);
    }
    usfm__tok_marker(t, kind, start, i, in, name_start, name_length, nested, len - name_start);
    if (kind == USFM_TOK_MARKER && t->row != USFM_ROW_NONE &&
        !(t->tok.level_flags & (USFM_TF_MILESTONE_START | USFM_TF_MILESTONE_END))) {
        uint8_t props = USFM_MarkerRows[t->row].props;
        if (props & USFM_MP_ARG_WORD) s->expect_arg = USFM_ARG_WORD;
        else if (props & USFM_MP_ARG_LINE) s->expect_arg = USFM_ARG_LINE;
    }
    s->position = i;
    return 1;
}

/* Scans the argument a marker asked for. Returns 0 (consuming nothing)
 * if there is none. */
static int usfm__scan_argument(USFM_Scanner *s, USFM_ScanToken *t, uint8_t mode)
{
    const char *in = s->input;
    uint32_t len = s->length;
    uint32_t i = s->position, start, end;
    while (i < len && (in[i] == ' ' || in[i] == '\t')) i++;
    start = i;
    if (mode == USFM_ARG_WORD) {
        while (i < len && in[i] != '\\' &&
               !(USFM_ByteClass[(uint8_t)in[i]] & (USFM_BC_SPACE | USFM_BC_NEWLINE))) i++;
    } else {
        while (i < len && in[i] != '\\' && in[i] != '|' &&
               !(USFM_ByteClass[(uint8_t)in[i]] & USFM_BC_NEWLINE)) i++;
    }
    end = i;
    if (mode == USFM_ARG_LINE) {
        while (end > start && (in[end - 1] == ' ' || in[end - 1] == '\t')) end--;
    }
    if (end == start) return 0;
    usfm__tok_run(t, USFM_TOK_ARGUMENT, start, end, 0, USFM_NIL);
    s->position = mode == USFM_ARG_WORD ? usfm__skip_one_ws(in, len, i) : i;
    return 1;
}

/* End of a text run starting at `start` (byte loop); sets *flags. */
static uint32_t usfm__text_end_scalar(const USFM_Scanner *s, uint32_t start, uint8_t *flags,
                                      uint32_t *first_loose)
{
    const char *in = s->input;
    uint32_t len = s->length, i = start;
    uint8_t f = 0;
    while (i < len) {
        uint8_t b = (uint8_t)in[i];
        if (!(USFM_ByteClass[b] & USFM_BC_STOP)) {
            i++;
            continue;
        }
        if (b == '\\') {
            /* \" is accepted as an escape in text too, as in attributes:
             * deliberate and harmless, since \" can't start a marker. */
            if (!usfm__is_escape(in, len, i)) break;
            f |= USFM_TF_HAS_ESCAPE;
            i += 2;
            continue;
        }
        if (b == '|') {
            if (s->pipe_is_attr) break;
            i++;
            continue;
        }
        if (b == '/') {
            if (i + 1 < len && in[i + 1] == '/') break;
            i++;
            continue;
        }
        if (b == '~') {
            f |= USFM_TF_HAS_NBSP;
        } else {                                 /* CR, LF, TAB */
            if (!(f & USFM_TF_HAS_LOOSE_WS)) *first_loose = i;
            f |= USFM_TF_HAS_LOOSE_WS;
        }
        i++;
    }
    *flags = f;
    return i > len ? len : i;
}

/* End of an attributes run whose first byte after the '|' is at `i`
 * (byte loop): the next backslash that does not start an escape. */
static uint32_t usfm__attr_end_scalar(const USFM_Scanner *s, uint32_t i)
{
    const char *in = s->input;
    uint32_t len = s->length;
    while (i < len) {
        if (in[i] == '\\') {
            /* \= is an escape here only (field guide section 1). */
            if (!usfm__is_escape(in, len, i) && !(i + 1 < len && in[i + 1] == '=')) break;
            i += 2;
            continue;
        }
        i++;
    }
    return i > len ? len : i;
}

#if USFM__USE_BLOCKS && USFM__WINDOW_SCAN
/* Text-run masks of the 64 bytes at p: stops ('\\', '/', and '|' if
 * pipe is set), '~', and CR/LF/TAB. Fewer masks than a full block
 * classification: which stop it is gets read from the input. */
#if defined(USFM__SIMD_AVX2)
static void usfm__classify_text(const char *p, int pipe, uint64_t *stops, uint64_t *nbsp,
                                uint64_t *loose)
{
    const __m256i bs = _mm256_set1_epi8('\\'), sl = _mm256_set1_epi8('/');
    const __m256i pi = pipe ? _mm256_set1_epi8('|') : _mm256_set1_epi8('\\');
    const __m256i tl = _mm256_set1_epi8('~'), cr = _mm256_set1_epi8('\r');
    const __m256i lf = _mm256_set1_epi8('\n'), tab = _mm256_set1_epi8('\t');
    __m256i x0 = _mm256_loadu_si256((const __m256i *)(const void *)p);
    __m256i x1 = _mm256_loadu_si256((const __m256i *)(const void *)(p + 32));
#define USFM__TEXT_STOPS(x) _mm256_or_si256(_mm256_or_si256(_mm256_cmpeq_epi8(x, bs), _mm256_cmpeq_epi8(x, sl)), \
                                            _mm256_cmpeq_epi8(x, pi))
#define USFM__TEXT_LOOSE(x) _mm256_or_si256(_mm256_or_si256(_mm256_cmpeq_epi8(x, cr), _mm256_cmpeq_epi8(x, lf)), \
                                            _mm256_cmpeq_epi8(x, tab))
    *stops = (uint64_t)(uint32_t)_mm256_movemask_epi8(USFM__TEXT_STOPS(x0)) |
             ((uint64_t)(uint32_t)_mm256_movemask_epi8(USFM__TEXT_STOPS(x1)) << 32);
    *nbsp = (uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(x0, tl)) |
            ((uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(x1, tl)) << 32);
    *loose = (uint64_t)(uint32_t)_mm256_movemask_epi8(USFM__TEXT_LOOSE(x0)) |
             ((uint64_t)(uint32_t)_mm256_movemask_epi8(USFM__TEXT_LOOSE(x1)) << 32);
#undef USFM__TEXT_STOPS
#undef USFM__TEXT_LOOSE
}
#else   /* AVX-512BW: one 512-bit classification already gives each mask */
static void usfm__classify_text(const char *p, int pipe, uint64_t *stops, uint64_t *nbsp,
                                uint64_t *loose)
{
    USFM_BlockMasks m;
    usfm__classify_block(p, &m);
    *stops = m.backslash | m.slash | (pipe ? m.pipe : 0u);
    *nbsp = m.nbsp;
    *loose = m.loose_ws;
}
#endif

/* usfm__classify_text on the 64 bytes at `at` (at < length). Within 64
 * bytes of the end they are classified from a zero-padded copy, so
 * nothing past the input is ever read; zero bytes are not special, so
 * the padding sets no bits. */
static void usfm__text_window(const USFM_Scanner *s, uint32_t at, int pipe, uint64_t *stops,
                              uint64_t *nbsp, uint64_t *loose)
{
    if (s->length - at >= 64u) {
        usfm__classify_text(s->input + at, pipe, stops, nbsp, loose);
    } else {
        char tail[64];
        memset(tail, 0, sizeof tail);
        memcpy(tail, s->input + at, s->length - at);
        usfm__classify_text(tail, pipe, stops, nbsp, loose);
    }
}

/* End of a text run starting at `start`, from masks of the 64 bytes at
 * each probe. Gives the same end and flags as usfm__text_end_scalar:
 * escaped bytes are skipped (so an escaped '~' sets no NBSP flag), and
 * only the stop candidates ('\', '/', and '|' where attributes are
 * allowed) are inspected one by one. The window starts at the run, not
 * at a 64-byte boundary: a run shorter than 64 bytes then always ends in
 * the first window, where with aligned cached blocks whether it crossed
 * a boundary was a data-dependent branch (with whether the cached block
 * was still current). Bounded: each pass ends the run or advances i. */
static uint32_t usfm__text_end_blocks(USFM_Scanner *s, uint32_t start, uint8_t *flags,
                                      uint32_t *first_loose)
{
    const char *in = s->input;
    uint32_t len = s->length, i = start;
    uint64_t nbsp = 0, loose = 0;
    uint8_t f = 0;
    while (i < len) {
        uint64_t stops, wn, wl, below, lw;
        uint32_t j;
        usfm__text_window(s, i, s->pipe_is_attr, &stops, &wn, &wl);
        /* Bits below the first stop (all 64 if none; padding sets none). */
        below = (stops - 1u) & ~stops;
        lw = wl & below;
        nbsp |= wn & below;
        if (lw != 0 && loose == 0) *first_loose = i + usfm__ctz64(lw);
        loose |= lw;
        if (stops == 0) {                   /* no stop in these 64 bytes */
            i += 64u;
            continue;
        }
        j = i + usfm__ctz64(stops);
        if (in[j] == '\\') {
            if (!usfm__is_escape(in, len, j)) {
                i = j;
                break;
            }
            f |= USFM_TF_HAS_ESCAPE;
            i = j + 2u;                     /* skip the escaped byte too */
        } else if (in[j] == '|') {
            i = j;
            break;
        } else {                            /* '/' */
            if (j + 1u < len && in[j + 1u] == '/') {
                i = j;
                break;
            }
            i = j + 1u;
        }
    }
    if (nbsp != 0) f |= USFM_TF_HAS_NBSP;
    if (loose != 0) f |= USFM_TF_HAS_LOOSE_WS;
    *flags = f;
    return i > len ? len : i;
}

/* End of an attributes run from window masks: the next backslash that
 * starts neither an escape nor "\=". Bounded like the text run. */
static uint32_t usfm__attr_end_blocks(USFM_Scanner *s, uint32_t i)
{
    const char *in = s->input;
    uint32_t len = s->length;
    while (i < len) {
        uint64_t stops, wn, wl;
        uint32_t j;
        usfm__text_window(s, i, 0, &stops, &wn, &wl);  /* stops: '\\' and '/' */
        if (stops == 0) {
            i += 64u;
            continue;
        }
        j = i + usfm__ctz64(stops);
        if (in[j] == '/') {
            i = j + 1u;
            continue;
        }
        if (!usfm__is_escape(in, len, j) && !(j + 1u < len && in[j + 1u] == '=')) return j;
        i = j + 2u;
    }
    return len;
}

#elif USFM__USE_BLOCKS   /* !USFM__WINDOW_SCAN: aligned blocks, the last one cached */
/* Makes the 64-byte block at `base` (a multiple of 64, below the input
 * length) the cached block. A last, partial block is classified from a
 * zero-padded copy, so nothing past the input is ever read; zero bytes
 * are not special, so the padding sets no bits. */
static void usfm__load_block(USFM_Scanner *s, uint32_t base)
{
    if (s->block_base == base) return;
    if (s->length - base >= 64u) {
        usfm__classify_block(s->input + base, &s->block);
    } else {
        char tail[64];
        memset(tail, 0, sizeof tail);
        memcpy(tail, s->input + base, s->length - base);
        usfm__classify_block(tail, &s->block);
    }
    s->block_base = base;
}

/* Adds the flag-only bits of the cached block in [from, to) (input
 * offsets inside the cached block) to the running results. */
static void usfm__flag_span(const USFM_Scanner *s, uint32_t from, uint32_t to,
                            uint64_t *nbsp, uint64_t *loose, uint32_t *first_loose)
{
    uint64_t r, lw;
    if (to <= from) return;
    r = usfm__bit_range(from - s->block_base, to - s->block_base);
    lw = s->block.loose_ws & r;
    *nbsp |= s->block.nbsp & r;
    if (lw != 0 && *loose == 0) *first_loose = s->block_base + usfm__ctz64(lw);
    *loose |= lw;
}

/* End of a text run starting at `start`, from cached block masks. Gives
 * the same end and flags as usfm__text_end_scalar: escaped bytes are
 * skipped (so an escaped '~' sets no NBSP flag), and only the stop
 * candidates ('\', '/', and '|' where attributes are allowed) are
 * inspected one by one. Bounded: each pass ends the run or advances i. */
static uint32_t usfm__text_end_blocks(USFM_Scanner *s, uint32_t start, uint8_t *flags,
                                      uint32_t *first_loose)
{
    const char *in = s->input;
    uint32_t len = s->length, i = start;
    uint64_t nbsp = 0, loose = 0;
    uint8_t f = 0;
    while (i < len) {
        uint32_t base = i & ~63u, block_end = base + 64u, j;
        uint64_t stops;
        usfm__load_block(s, base);
        stops = s->block.backslash | s->block.slash | (s->pipe_is_attr ? s->block.pipe : 0u);
        stops &= usfm__bit_range(i - base, 64u);
        if (stops == 0) {                   /* no stop in the rest of this block */
            usfm__flag_span(s, i, block_end < len ? block_end : len, &nbsp, &loose, first_loose);
            i = block_end;
            continue;
        }
        j = base + usfm__ctz64(stops);
        usfm__flag_span(s, i, j, &nbsp, &loose, first_loose);
        if (in[j] == '\\') {
            if (!usfm__is_escape(in, len, j)) {
                i = j;
                break;
            }
            f |= USFM_TF_HAS_ESCAPE;
            i = j + 2u;                     /* skip the escaped byte too */
        } else if (in[j] == '|') {
            i = j;
            break;
        } else {                            /* '/' */
            if (j + 1u < len && in[j + 1u] == '/') {
                i = j;
                break;
            }
            i = j + 1u;
        }
    }
    if (nbsp != 0) f |= USFM_TF_HAS_NBSP;
    if (loose != 0) f |= USFM_TF_HAS_LOOSE_WS;
    *flags = f;
    return i > len ? len : i;
}

/* End of an attributes run from cached block masks: the next backslash
 * that starts neither an escape nor "\=". Bounded like the text run. */
static uint32_t usfm__attr_end_blocks(USFM_Scanner *s, uint32_t i)
{
    const char *in = s->input;
    uint32_t len = s->length;
    while (i < len) {
        uint32_t base = i & ~63u, j;
        uint64_t stops;
        usfm__load_block(s, base);
        stops = s->block.backslash & usfm__bit_range(i - base, 64u);
        if (stops == 0) {
            i = base + 64u;
            continue;
        }
        j = base + usfm__ctz64(stops);
        if (!usfm__is_escape(in, len, j) && !(j + 1u < len && in[j + 1u] == '=')) return j;
        i = j + 2u;
    }
    return len;
}
#endif /* USFM__USE_BLOCKS, USFM__WINDOW_SCAN */

/* An attributes token at s->position, which holds '|' (attributes are
 * allowed there): the run up to the next backslash that starts neither
 * an escape nor "\=", without trailing blanks. Shared by the scanner and
 * the parser's character-span fast path. */
USFM__INLINE void usfm__scan_attributes(USFM_Scanner *s, USFM_ScanToken *t, int use_blocks)
{
    const char *in = s->input;
    uint32_t start = s->position, i, end;
#if USFM__USE_BLOCKS
    i = use_blocks ? usfm__attr_end_blocks(s, start + 1u) : usfm__attr_end_scalar(s, start + 1u);
#else
    (void)use_blocks;
    i = usfm__attr_end_scalar(s, start + 1u);
#endif
    end = i;
    while (end > start + 1 &&      /* bounded by the run */
           (USFM_ByteClass[(uint8_t)in[end - 1]] & (USFM_BC_SPACE | USFM_BC_NEWLINE))) end--;
    usfm__tok_run(t, USFM_TOK_ATTRIBUTES, start, end, 0, USFM_NIL);
    s->position = i;
}

/* A text token at s->position, which starts neither a marker, nor
 * attributes, nor "//". Shared like usfm__scan_attributes. */
USFM__INLINE void usfm__scan_text(USFM_Scanner *s, USFM_ScanToken *t, int use_blocks)
{
    uint32_t start = s->position, i, first_loose = USFM_NIL;
    uint8_t flags = 0;
#if USFM__USE_BLOCKS
    i = use_blocks ? usfm__text_end_blocks(s, start, &flags, &first_loose)
                   : usfm__text_end_scalar(s, start, &flags, &first_loose);
#else
    (void)use_blocks;
    i = usfm__text_end_scalar(s, start, &flags, &first_loose);
#endif
    USFM_ASSERT(i > start);
    usfm__tok_run(t, USFM_TOK_TEXT, start, i, flags, first_loose);
    s->position = i;
}

/* Returns 1 and fills *t, or 0 at end of input. Every call that
 * returns 1 consumes at least one byte, so a caller's loop is bounded
 * by the input length. use_blocks selects the block loops (when
 * compiled in) or the byte loops; results are identical either way. */
static int usfm__scan_next_with(USFM_Scanner *s, USFM_ScanToken *t, int use_blocks)
{
    const char *in = s->input;
    uint32_t len = s->length;
    uint32_t start;
    if (s->expect_arg != USFM_ARG_NONE) {
        uint8_t mode = s->expect_arg;
        s->expect_arg = USFM_ARG_NONE;
        if (usfm__scan_argument(s, t, mode)) return 1;
    }
    start = s->position;
    if (start >= len) return 0;
    if (in[start] == '\\' && !usfm__is_escape(in, len, start)) return usfm__scan_marker(s, t);
    if (in[start] == '|' && s->pipe_is_attr) {
        usfm__scan_attributes(s, t, use_blocks);
        return 1;
    }
    if (in[start] == '/' && start + 1 < len && in[start + 1] == '/') {
        usfm__tok_run(t, USFM_TOK_OPTBREAK, start, start + 2, 0, USFM_NIL);
        s->position = start + 2;
        return 1;
    }
    usfm__scan_text(s, t, use_blocks);
    return 1;
}

static int usfm__scan_next(USFM_Scanner *s, USFM_ScanToken *t)
{
    return usfm__scan_next_with(s, t, USFM__USE_BLOCKS);
}

#if defined(USFM_TEST_SCAN_REFERENCE)
/* v0.1's byte-loop scanner: the reference the block scanner is tested
 * against. Test builds only. */
static int usfm__scan_next_scalar(USFM_Scanner *s, USFM_ScanToken *t)
{
    return usfm__scan_next_with(s, t, 0);
}
#endif

/* ===== AST handle ===== */

/* Nodes are stored as columns, one array per group of fields, all
 * indexed by node: span[i], end[i] and meta[i] (marker, kind and flags,
 * which are mostly read together). The three arrays share one block,
 * span first so every column stays aligned:
 *
 *     [ span: 8 B x capacity | end: 4 B x capacity | meta: 4 B x capacity ]
 *
 * 16 bytes per node. Read and write them only through a USFM__NodeView
 * and the USFM__N_* macros below. Parents are not stored: see
 * USFM_Node_GetParent. */
typedef struct USFM__NodeMeta {
    USFM_Marker marker;
    uint8_t     kind;
    uint8_t     level_flags;
} USFM__NodeMeta;

#define USFM__NODE_BYTES (sizeof(USFM_Span) + sizeof(uint32_t) + sizeof(USFM__NodeMeta))

struct USFM_Ast {
    USFM_Alc           alc;                 /* copy of the caller's allocator */
    const char        *input;
    char              *owned_input;         /* USFM_PARSE_COPY_INPUT, else NULL */
    uint32_t           input_length;
    uint8_t            version;             /* resolved enum USFM_Version */
    uint8_t            chapters_sorted;     /* strictly increasing numbers */
    uint8_t            verses_sorted;       /* per chapter: increasing, no overlap */
    uint8_t            reserved;
    USFM_Span         *node_span;           /* the node block (see above) */
    uint32_t          *node_end;            /* ... inside it */
    USFM__NodeMeta    *node_meta;           /* ... inside it */
    uint32_t           node_count, node_capacity;
    uint32_t          *parents;             /* node_count entries, built on
                                               first use; NULL until then */
    USFM_ChapterEntry *chapters;
    uint32_t           chapter_count, chapter_capacity;
    USFM_VerseEntry   *verses;
    uint32_t           verse_count, verse_capacity;
    USFM_Diagnostic   *diagnostics;
    uint32_t           diagnostic_count, diagnostic_capacity;
    uint32_t           dropped_diagnostics;
    uint32_t           first_dropped_offset;
    uint32_t           max_chapter;
    char               book_code[4];        /* NUL-terminated */
};

/* Node storage, seen through a view. Every read and write of node
 * fields inside the library goes through a view and the USFM__N_*
 * macros, so the storage layout (one array of structs today) can change
 * in one place.
 *
 * Take a view at the top of a function with usfm__node_view(ast) and
 * use it until the next usfm__append, which may move the storage. The
 * view is a local copy of the storage pointer(s): the compiler keeps it
 * in a register, where `ast->node_meta` would be reloaded after every
 * byte store (a uint8_t store may alias any memory, including `ast`). */
typedef struct USFM__NodeView {
    USFM_Span      *span;
    uint32_t       *end;
    USFM__NodeMeta *meta;
} USFM__NodeView;

static USFM__NodeView usfm__node_view(const USFM_Ast *ast)
{
    USFM__NodeView v;
    v.span = ast->node_span;
    v.end = ast->node_end;
    v.meta = ast->node_meta;
    return v;
}

/* Node fields, by index, through view v. Each is an lvalue: read it,
 * or assign to it. */
#define USFM__N_KIND(v, i)     ((v).meta[(i)].kind)
#define USFM__N_MARKER(v, i)   ((v).meta[(i)].marker)
#define USFM__N_FLAGS(v, i)    ((v).meta[(i)].level_flags)
#define USFM__N_END(v, i)      ((v).end[(i)])
#define USFM__N_SPAN(v, i)     ((v).span[(i)])
#define USFM__N_SPAN_OFF(v, i) ((v).span[(i)].offset)
#define USFM__N_SPAN_LEN(v, i) ((v).span[(i)].length)

/* Points ast's columns into `block`, which holds `capacity` nodes. */
static void usfm__set_node_block(USFM_Ast *ast, void *block, uint32_t capacity)
{
    ast->node_span = (USFM_Span *)block;
    ast->node_end = (uint32_t *)(ast->node_span + capacity);
    ast->node_meta = (USFM__NodeMeta *)(ast->node_end + capacity);
    ast->node_capacity = capacity;
}

/* Makes room for one more node: a block of twice the capacity, each
 * column copied to its new place, the old block freed. Returns 0 (and
 * leaves everything as it was) if the block can't be allocated. */
static int usfm__grow_nodes(USFM_Ast *ast)
{
    uint32_t n = ast->node_count;
    uint32_t capacity = usfm__grow_capacity(ast->node_capacity, (uint32_t)USFM__NODE_BYTES, n + 1);
    USFM_Span *old = ast->node_span;
    uint32_t *old_end = ast->node_end;
    USFM__NodeMeta *old_meta = ast->node_meta;
    uint32_t old_capacity = ast->node_capacity;
    void *block;
    if (capacity == 0) return 0;
    block = usfm__alloc(&ast->alc, (size_t)capacity * USFM__NODE_BYTES);
    if (block == NULL) return 0;
    usfm__set_node_block(ast, block, capacity);
    memcpy(ast->node_span, old, (size_t)n * sizeof *old);
    memcpy(ast->node_end, old_end, (size_t)n * sizeof *old_end);
    memcpy(ast->node_meta, old_meta, (size_t)n * sizeof *old_meta);
    usfm__free(&ast->alc, old, (size_t)old_capacity * USFM__NODE_BYTES);
    return 1;
}

USFM_API void USFM_Ast_Free(USFM_Ast *ast)
{
    USFM_Alc alc;
    if (ast == NULL) return;
    alc = ast->alc;
    usfm__free(&alc, ast->node_span, (size_t)ast->node_capacity * USFM__NODE_BYTES);
    usfm__free(&alc, ast->parents, (size_t)ast->node_count * sizeof(uint32_t));
    usfm__free(&alc, ast->chapters, (size_t)ast->chapter_capacity * sizeof(USFM_ChapterEntry));
    usfm__free(&alc, ast->verses, (size_t)ast->verse_capacity * sizeof(USFM_VerseEntry));
    usfm__free(&alc, ast->diagnostics,
               (size_t)ast->diagnostic_capacity * sizeof(USFM_Diagnostic));
    usfm__free(&alc, ast->owned_input, ast->input_length);
    usfm__free(&alc, ast, sizeof(USFM_Ast));
}

/* ===== Parser ===== */

enum { USFM_FRAME_NOTE_PART = 0x01 };

typedef struct USFM_Frame {
    uint32_t node;
    uint8_t  kind;                      /* USFM_AST_* of the node */
    uint8_t  flags;                     /* USFM_FRAME_* */
    uint16_t reserved;
} USFM_Frame;

/* One past the largest USFM_Marker id (USFM_M_WL = 180). A test checks
 * every USFM_MarkerRows entry against it. */
#define USFM__MARKER_ID_COUNT 181u
USFM_STATIC_ASSERT(marker_id_count, USFM_M_WL < USFM__MARKER_ID_COUNT && USFM_M_CUSTOM_BASE >= USFM__MARKER_ID_COUNT);
/* Slots in a closer table's unknown-name hash set (a power of two). */
#define USFM__NAME_SLOTS 64u

typedef struct USFM_NameSlot {
    uint32_t hash;                      /* FNV-1a of the marker name */
    uint32_t last;                      /* offset of its last closer */
    uint32_t stamp;                     /* == generation: slot in use */
} USFM_NameSlot;

/* Where each end marker last appears in one lookahead segment: the
 * stretch from `start` to the next token that ends every character span
 * (see usfm__closer_ahead). Entries are valid only when their stamp
 * equals `generation`, so a rescan never clears the arrays. */
typedef struct USFM_CloserTable {
    uint32_t      start;                /* scan position the segment began at */
    uint32_t      stop;                 /* offset of the stop token, or the
                                           input length */
    uint32_t      generation;           /* 0: no segment scanned yet */
    uint32_t      name_overflow;        /* segment had > USFM__NAME_SLOTS
                                           distinct unknown closer names */
    uint32_t      last_closer[USFM__MARKER_ID_COUNT];
    uint32_t      stamp[USFM__MARKER_ID_COUNT];
    USFM_NameSlot names[USFM__NAME_SLOTS];
} USFM_CloserTable;

typedef struct USFM_Parser {
    USFM_Ast        *ast;
    USFM_Scanner     scan;
    USFM_ScanToken   peeked;
    uint8_t          has_peeked;
    uint8_t          failed;            /* a tree array could not grow */
    uint8_t          version;           /* resolved; \usfm may change it */
    uint8_t          version_auto;      /* config said AUTO */
    uint8_t          chapter_open;      /* a \c is open: set by \c, cleared
                                           by \id and \periph */
    uint8_t          check_utf8;        /* validate TEXT, ARGUMENT and
                                           ATTRIBUTES runs */
    uint8_t          fast;              /* use the character-span fast path
                                           (0 only in tests, as the reference) */
    uint8_t          reserved[1];
#if defined(USFM_TEST_SCAN_REFERENCE)
    uint8_t          utf8_reference;    /* test-only hook: see
                                           USFM__ParseHooks */
#endif
    uint32_t         depth;
    uint32_t         last_end;          /* end of the last token placed */
    uint32_t         closed_at;         /* node count at the last close:
                                           see usfm__trim_last_text */
    uint32_t         text_node;         /* last TEXT node made from a TEXT
                                           token, or USFM_NIL ... */
    uint32_t         text_offset;       /* ... its span offset ... */
    uint32_t         text_first_loose;  /* ... and its first CR/LF/TAB */
    USFM_CloserTable closers[2];        /* [in_note]: see usfm__closer_ahead */
    USFM_Frame       stack[USFM_STACK_DEPTH];
} USFM_Parser;

/* Nonzero when a test asked for the reference UTF-8 validation (every
 * run checked on its own); always 0 outside the tests. */
#if defined(USFM_TEST_SCAN_REFERENCE)
#define USFM__UTF8_REFERENCE(p) ((p)->utf8_reference != 0)
#else
#define USFM__UTF8_REFERENCE(p) 0
#endif

static uint8_t usfm__top_kind(const USFM_Parser *p)
{
    return p->stack[p->depth - 1].kind;
}

static int usfm__is_block(uint8_t kind)
{
    return kind == USFM_AST_BOOK || kind == USFM_AST_SIDEBAR || kind == USFM_AST_PERIPHERAL;
}

static int usfm__is_blank(const char *in, USFM_Span s)
{
    uint32_t i;
    for (i = 0; i < s.length; i++) {
        char c = in[s.offset + i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return 0;
    }
    return 1;
}

/* The text flags of a span, as the scanner computes them for a TEXT
 * token. Used off the hot path: after trimming, and for text made from
 * other tokens. Bounded by the span length. */
static uint8_t usfm__text_flags(const char *in, USFM_Span s)
{
    uint32_t i = s.offset, end = s.offset + s.length;
    uint8_t flags = 0;
    while (i < end) {
        char c = in[i];
        if (c == '\\' && usfm__is_escape(in, end, i)) {
            flags |= USFM_TF_HAS_ESCAPE;
            i += 2;
            continue;
        }
        if (c == '~') flags |= USFM_TF_HAS_NBSP;
        else if (c == '\r' || c == '\n' || c == '\t') flags |= USFM_TF_HAS_LOOSE_WS;
        i++;
    }
    return flags;
}

/* Are s[0, n) valid UTF-8? 8 bytes at a time: pure-ASCII words are
 * skipped, others go through the DFA without branching. */
static int usfm__utf8_valid(const char *s, uint32_t n)
{
    const uint8_t *u = (const uint8_t *)s;
    uint32_t i = 0;
    uint64_t st = 0;
    while (n - i >= 8u) {               /* bounded: i grows by 8 */
        uint64_t w;
        memcpy(&w, u + i, 8);
        if (st == 0 && (w & 0x8080808080808080ull) == 0) {
            i += 8u;
            continue;
        }
        st = (USFM_Utf8Dfa[u[i]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 1]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 2]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 3]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 4]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 5]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 6]] >> st) & 63u;
        st = (USFM_Utf8Dfa[u[i + 7]] >> st) & 63u;
        i += 8u;
    }
    while (i < n) st = (USFM_Utf8Dfa[u[i++]] >> st) & 63u;   /* bounded: i grows */
    return st == 0;
}

/* Offset (from s) of the first invalid UTF-8 sequence in s[0, n), or n if
 * the bytes are valid. *bad is the invalid sequence's length (1-3): from
 * its first byte up to, not including, the first byte that cannot
 * continue it. Valid means RFC 3629: no overlong forms, no surrogates,
 * nothing above U+10FFFF, no sequence cut short by the end. Runs of
 * ASCII are skipped 8 bytes at a time. Bounded: every pass advances i. */
static uint32_t usfm__utf8_check(const char *s, uint32_t n, uint32_t *bad)
{
    const uint8_t *u = (const uint8_t *)s;
    uint32_t i = 0;
    *bad = 0;
    while (i < n) { /* bounded: each pass advances i */
        uint8_t b, lo = 0x80u, hi = 0xBFu;
        uint32_t need, k;
        if (n - i >= 8u) {
            uint64_t w;
            memcpy(&w, u + i, 8);
            if ((w & 0x8080808080808080ull) == 0) {
                i += 8u;
                continue;
            }
        }
        b = u[i];
        if (b < 0x80u) {
            i++;
            continue;
        }
        if (b >= 0xC2u && b <= 0xDFu) need = 1;
        else if (b == 0xE0u) { need = 2; lo = 0xA0u; }
        else if (b >= 0xE1u && b <= 0xECu) need = 2;
        else if (b == 0xEDu) { need = 2; hi = 0x9Fu; }
        else if (b >= 0xEEu && b <= 0xEFu) need = 2;
        else if (b == 0xF0u) { need = 3; lo = 0x90u; }
        else if (b >= 0xF1u && b <= 0xF3u) need = 3;
        else if (b == 0xF4u) { need = 3; hi = 0x8Fu; }
        else {
            *bad = 1;
            return i;
        }
        for (k = 1; k <= need; k++) {   /* bounded: need <= 3 */
            uint8_t c;
            if (i + k >= n) {
                *bad = k;
                return i;
            }
            c = u[i + k];
            if (k == 1 ? (c < lo || c > hi) : (c < 0x80u || c > 0xBFu)) {
                *bad = k;
                return i;
            }
        }
        i += need + 1u;
    }
    return n;
}

/* ---- SIMD UTF-8 validation ---- */

/* Keiser-Lemire error classes ("Validating UTF-8 in less than one
 * instruction per byte", 2021). TOO_LARGE_1000 and OVERLONG_4 share a
 * bit by design. */
#define USFM__U8_TOO_SHORT      (1 << 0)
#define USFM__U8_TOO_LONG       (1 << 1)
#define USFM__U8_OVERLONG_3     (1 << 2)
#define USFM__U8_TOO_LARGE      (1 << 3)
#define USFM__U8_SURROGATE      (1 << 4)
#define USFM__U8_OVERLONG_2     (1 << 5)
#define USFM__U8_TOO_LARGE_1000 (1 << 6)
#define USFM__U8_OVERLONG_4     (1 << 6)
#define USFM__U8_TWO_CONTS      (1 << 7)
/* Table entries are bytes; this keeps -Woverflow quiet for bit 7. */
#define USFM__U8_C(x) ((char)(x))
#define USFM__U8_CARRY (USFM__U8_TOO_SHORT | USFM__U8_TOO_LONG | USFM__U8_TWO_CONTS)

/* The three 16-entry lookup tables, shared by every SIMD path. */
#define USFM__U8_B1H \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TOO_LONG), \
    USFM__U8_C(USFM__U8_TWO_CONTS), \
    USFM__U8_C(USFM__U8_TWO_CONTS), \
    USFM__U8_C(USFM__U8_TWO_CONTS), \
    USFM__U8_C(USFM__U8_TWO_CONTS), \
    USFM__U8_C(USFM__U8_TOO_SHORT | USFM__U8_OVERLONG_2), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT | USFM__U8_OVERLONG_3 | USFM__U8_SURROGATE), \
    USFM__U8_C(USFM__U8_TOO_SHORT | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000 | USFM__U8_OVERLONG_4)
#define USFM__U8_B1L \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_OVERLONG_3 | USFM__U8_OVERLONG_2 | USFM__U8_OVERLONG_4), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_OVERLONG_2), \
    USFM__U8_C(USFM__U8_CARRY), \
    USFM__U8_C(USFM__U8_CARRY), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000 | USFM__U8_SURROGATE), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000), \
    USFM__U8_C(USFM__U8_CARRY | USFM__U8_TOO_LARGE | USFM__U8_TOO_LARGE_1000)
#define USFM__U8_B2H \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_LONG | USFM__U8_OVERLONG_2 | USFM__U8_TWO_CONTS | USFM__U8_OVERLONG_3 | USFM__U8_TOO_LARGE_1000 | USFM__U8_OVERLONG_4), \
    USFM__U8_C(USFM__U8_TOO_LONG | USFM__U8_OVERLONG_2 | USFM__U8_TWO_CONTS | USFM__U8_OVERLONG_3 | USFM__U8_TOO_LARGE), \
    USFM__U8_C(USFM__U8_TOO_LONG | USFM__U8_OVERLONG_2 | USFM__U8_TWO_CONTS | USFM__U8_SURROGATE | USFM__U8_TOO_LARGE), \
    USFM__U8_C(USFM__U8_TOO_LONG | USFM__U8_OVERLONG_2 | USFM__U8_TWO_CONTS | USFM__U8_SURROGATE | USFM__U8_TOO_LARGE), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT), \
    USFM__U8_C(USFM__U8_TOO_SHORT)
/* The last 3 bytes of the "incomplete" threshold: a lead byte there needs more bytes. */
#define USFM__U8_INCOMPLETE_LAST3 (char)(0xF0 - 1), (char)(0xE0 - 1), (char)(0xC0 - 1)
/* Saturating-subtract threshold byte for positions that can never be incomplete. */
#define USFM__U8_FF USFM__U8_C(0xFF)
#define USFM__U8_FF13 USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, \
    USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF
#define USFM__U8_FF16 USFM__U8_FF13, USFM__U8_FF, USFM__U8_FF, USFM__U8_FF

/* Whole-input validation is SIMD-only: on scalar builds a separate DFA
 * pass is slower than checking runs while parsing (see the spec). */
#if !defined(USFM_SIMD_NONE) && defined(__AVX512BW__)
#  include <immintrin.h>
#  define USFM__UTF8_SIMD 1
#  define USFM__UTF8_SIMD_PATH "avx512bw"
/* Keiser-Lemire UTF-8 validation, 64 bytes per step (AVX-512BW). Returns
 * 1 if s[0, n) is valid UTF-8. The bytes before s are taken to be ASCII;
 * a zero-padded last chunk and the final pending check catch a sequence
 * cut short by the end. Chunks with no high bit skip the lookups. */
static int usfm__utf8_valid_simd(const char *s, uint32_t n)
{
    const __m512i b1h = _mm512_broadcast_i32x4(_mm_setr_epi8(USFM__U8_B1H));
    const __m512i b1l = _mm512_broadcast_i32x4(_mm_setr_epi8(USFM__U8_B1L));
    const __m512i b2h = _mm512_broadcast_i32x4(_mm_setr_epi8(USFM__U8_B2H));
    /* A lead byte in the last 3 positions still needs continuation bytes. */
    static const char incomplete_bytes[64] = {
        USFM__U8_FF16, USFM__U8_FF16, USFM__U8_FF16, USFM__U8_FF13,
        USFM__U8_INCOMPLETE_LAST3};
    const __m512i incomplete_max = _mm512_loadu_si512((const void *)incomplete_bytes);
    const __m512i nib = _mm512_set1_epi8(0x0F);
    __m512i prev = _mm512_setzero_si512(), err = _mm512_setzero_si512(), pending = _mm512_setzero_si512();
    uint32_t i = 0;
    for (;;) {                          /* bounded: i grows by 64, then the tail ends it */
        __m512i in;
        if (n - i >= 64u) {
            in = _mm512_loadu_si512((const void *)(s + i));
            i += 64u;
        } else if (i < n) {
            char tail[64];
            memset(tail, 0, sizeof tail);
            memcpy(tail, s + i, n - i);
            in = _mm512_loadu_si512((const void *)tail);
            i = n;
        } else {
            break;
        }
        if (_mm512_movepi8_mask(in) == 0) {
            err = _mm512_or_si512(err, pending);   /* a sequence ended at an ASCII byte */
        } else {
            /* Lane k of t is the 16 bytes just before lane k of in. */
            __m512i t = _mm512_alignr_epi64(in, prev, 6);
            __m512i p1 = _mm512_alignr_epi8(in, t, 15);
            __m512i p2 = _mm512_alignr_epi8(in, t, 14);
            __m512i p3 = _mm512_alignr_epi8(in, t, 13);
            __m512i sc = _mm512_and_si512(
                _mm512_and_si512(_mm512_shuffle_epi8(b1h, _mm512_and_si512(_mm512_srli_epi16(p1, 4), nib)),
                                 _mm512_shuffle_epi8(b1l, _mm512_and_si512(p1, nib))),
                _mm512_shuffle_epi8(b2h, _mm512_and_si512(_mm512_srli_epi16(in, 4), nib)));
            __m512i m23 = _mm512_or_si512(_mm512_subs_epu8(p2, _mm512_set1_epi8((char)(0xE0 - 0x80))),
                                          _mm512_subs_epu8(p3, _mm512_set1_epi8((char)(0xF0 - 0x80))));
            err = _mm512_or_si512(err, _mm512_xor_si512(_mm512_and_si512(m23, _mm512_set1_epi8((char)0x80)), sc));
            pending = _mm512_subs_epu8(in, incomplete_max);
        }
        prev = in;
    }
    err = _mm512_or_si512(err, pending);   /* the input ended inside a sequence */
    return _mm512_test_epi8_mask(err, err) == 0;
}
#elif !defined(USFM_SIMD_NONE) && defined(__AVX2__) && !defined(__AVX512BW__)
#  include <immintrin.h>
#  define USFM__UTF8_SIMD 1
#  define USFM__UTF8_SIMD_PATH "avx2"
/* Keiser-Lemire UTF-8 validation, 32 bytes per step (AVX2). Returns 1
 * if s[0, n) is valid UTF-8. The bytes before s are taken to be ASCII;
 * a zero-padded last chunk and the final pending check catch a sequence
 * cut short by the end. Chunks with no high bit skip the lookups. */
static int usfm__utf8_valid_simd(const char *s, uint32_t n)
{
    const __m128i b1h_ = _mm_setr_epi8(USFM__U8_B1H);
    const __m128i b1l_ = _mm_setr_epi8(USFM__U8_B1L);
    const __m128i b2h_ = _mm_setr_epi8(USFM__U8_B2H);
    const __m256i b1h = _mm256_broadcastsi128_si256(b1h_);
    const __m256i b1l = _mm256_broadcastsi128_si256(b1l_);
    const __m256i b2h = _mm256_broadcastsi128_si256(b2h_);
    /* A lead byte in the last 3 positions still needs continuation bytes. */
    const __m256i incomplete_max = _mm256_setr_epi8(
        USFM__U8_FF16, USFM__U8_FF13,
        USFM__U8_INCOMPLETE_LAST3);
    const __m256i nib = _mm256_set1_epi8(0x0F);
    __m256i prev = _mm256_setzero_si256(), err = _mm256_setzero_si256(), pending = _mm256_setzero_si256();
    uint32_t i = 0;
    for (;;) {                          /* bounded: i grows by 32, then the tail ends it */
        __m256i in;
        if (n - i >= 32u) {
            in = _mm256_loadu_si256((const __m256i *)(const void *)(s + i));
            i += 32u;
        } else if (i < n) {
            char tail[32];
            memset(tail, 0, sizeof tail);
            memcpy(tail, s + i, n - i);
            in = _mm256_loadu_si256((const __m256i *)(const void *)tail);
            i = n;
        } else {
            break;
        }
        if (_mm256_movemask_epi8(in) == 0) {
            err = _mm256_or_si256(err, pending);   /* a sequence ended at an ASCII byte */
        } else {
            __m256i t = _mm256_permute2x128_si256(prev, in, 0x21);   /* prev.hi : in.lo */
            __m256i p1 = _mm256_alignr_epi8(in, t, 15);
            __m256i p2 = _mm256_alignr_epi8(in, t, 14);
            __m256i p3 = _mm256_alignr_epi8(in, t, 13);
            __m256i sc = _mm256_and_si256(
                _mm256_and_si256(_mm256_shuffle_epi8(b1h, _mm256_and_si256(_mm256_srli_epi16(p1, 4), nib)),
                                 _mm256_shuffle_epi8(b1l, _mm256_and_si256(p1, nib))),
                _mm256_shuffle_epi8(b2h, _mm256_and_si256(_mm256_srli_epi16(in, 4), nib)));
            __m256i m23 = _mm256_or_si256(_mm256_subs_epu8(p2, _mm256_set1_epi8((char)(0xE0 - 0x80))),
                                          _mm256_subs_epu8(p3, _mm256_set1_epi8((char)(0xF0 - 0x80))));
            err = _mm256_or_si256(err, _mm256_xor_si256(_mm256_and_si256(m23, _mm256_set1_epi8((char)0x80)), sc));
            pending = _mm256_subs_epu8(in, incomplete_max);
        }
        prev = in;
    }
    err = _mm256_or_si256(err, pending);   /* the input ended inside a sequence */
    return _mm256_testz_si256(err, err);
}
#elif !defined(USFM_SIMD_NONE) && defined(__SSSE3__) && !defined(__AVX512BW__)
#  include <tmmintrin.h>
#  define USFM__UTF8_SIMD 1
#  define USFM__UTF8_SIMD_PATH "ssse3"
/* Keiser-Lemire UTF-8 validation, 16 bytes per step (SSSE3). Returns 1
 * if s[0, n) is valid UTF-8. The bytes before s are taken to be ASCII;
 * a zero-padded last chunk and the final pending check catch a sequence
 * cut short by the end. Chunks with no high bit skip the lookups. */
static int usfm__utf8_valid_simd(const char *s, uint32_t n)
{
    const __m128i b1h = _mm_setr_epi8(USFM__U8_B1H);
    const __m128i b1l = _mm_setr_epi8(USFM__U8_B1L);
    const __m128i b2h = _mm_setr_epi8(USFM__U8_B2H);
    /* A lead byte in the last 3 positions still needs continuation bytes. */
    const __m128i incomplete_max = _mm_setr_epi8(USFM__U8_FF13,
                                                 USFM__U8_INCOMPLETE_LAST3);
    const __m128i nib = _mm_set1_epi8(0x0F);
    __m128i prev = _mm_setzero_si128(), err = _mm_setzero_si128(), pending = _mm_setzero_si128();
    uint32_t i = 0;
    for (;;) {                          /* bounded: i grows by 16, then the tail ends it */
        __m128i in;
        if (n - i >= 16u) {
            in = _mm_loadu_si128((const __m128i *)(const void *)(s + i));
            i += 16u;
        } else if (i < n) {
            char tail[16];
            memset(tail, 0, sizeof tail);
            memcpy(tail, s + i, n - i);
            in = _mm_loadu_si128((const __m128i *)(const void *)tail);
            i = n;
        } else {
            break;
        }
        if (_mm_movemask_epi8(in) == 0) {
            err = _mm_or_si128(err, pending);   /* a sequence ended at an ASCII byte */
        } else {
            __m128i p1 = _mm_alignr_epi8(in, prev, 15);
            __m128i p2 = _mm_alignr_epi8(in, prev, 14);
            __m128i p3 = _mm_alignr_epi8(in, prev, 13);
            __m128i sc = _mm_and_si128(
                _mm_and_si128(_mm_shuffle_epi8(b1h, _mm_and_si128(_mm_srli_epi16(p1, 4), nib)),
                              _mm_shuffle_epi8(b1l, _mm_and_si128(p1, nib))),
                _mm_shuffle_epi8(b2h, _mm_and_si128(_mm_srli_epi16(in, 4), nib)));
            __m128i m23 = _mm_or_si128(_mm_subs_epu8(p2, _mm_set1_epi8((char)(0xE0 - 0x80))),
                                       _mm_subs_epu8(p3, _mm_set1_epi8((char)(0xF0 - 0x80))));
            err = _mm_or_si128(err, _mm_xor_si128(_mm_and_si128(m23, _mm_set1_epi8((char)0x80)), sc));
            pending = _mm_subs_epu8(in, incomplete_max);
        }
        prev = in;
    }
    err = _mm_or_si128(err, pending);   /* the input ended inside a sequence */
    return _mm_movemask_epi8(_mm_cmpeq_epi8(err, _mm_setzero_si128())) == 0xFFFF;
}
#elif !defined(USFM_SIMD_NONE) && defined(__aarch64__) && defined(__ARM_NEON)
#  define USFM__UTF8_SIMD 1
#  define USFM__UTF8_SIMD_PATH "neon"
/* Keiser-Lemire UTF-8 validation, 16 bytes per step (NEON). Returns 1
 * if s[0, n) is valid UTF-8. The bytes before s are taken to be ASCII;
 * a zero-padded last chunk and the final pending check catch a sequence
 * cut short by the end. Chunks with no high bit skip the lookups. */
static int usfm__utf8_valid_simd(const char *s, uint32_t n)
{
    static const char b1h_t[16] = {USFM__U8_B1H};
    static const char b1l_t[16] = {USFM__U8_B1L};
    static const char b2h_t[16] = {USFM__U8_B2H};
    /* A lead byte in the last 3 positions still needs continuation bytes. */
    static const char inc_t[16] = {USFM__U8_FF13,
                                   USFM__U8_INCOMPLETE_LAST3};
    const uint8x16_t b1h = vld1q_u8((const uint8_t *)b1h_t);
    const uint8x16_t b1l = vld1q_u8((const uint8_t *)b1l_t);
    const uint8x16_t b2h = vld1q_u8((const uint8_t *)b2h_t);
    const uint8x16_t incomplete_max = vld1q_u8((const uint8_t *)inc_t);
    const uint8x16_t nib = vdupq_n_u8(0x0F);
    uint8x16_t prev = vdupq_n_u8(0), err = vdupq_n_u8(0), pending = vdupq_n_u8(0);
    uint32_t i = 0;
    for (;;) {                          /* bounded: i grows by 16, then the tail ends it */
        uint8x16_t in;
        if (n - i >= 16u) {
            in = vld1q_u8((const uint8_t *)(const void *)(s + i));
            i += 16u;
        } else if (i < n) {
            uint8_t tail[16];
            memset(tail, 0, sizeof tail);
            memcpy(tail, s + i, n - i);
            in = vld1q_u8(tail);
            i = n;
        } else {
            break;
        }
        if (vmaxvq_u8(in) < 0x80) {
            err = vorrq_u8(err, pending);   /* a sequence ended at an ASCII byte */
        } else {
            uint8x16_t p1 = vextq_u8(prev, in, 15);
            uint8x16_t p2 = vextq_u8(prev, in, 14);
            uint8x16_t p3 = vextq_u8(prev, in, 13);
            uint8x16_t sc = vandq_u8(
                vandq_u8(vqtbl1q_u8(b1h, vshrq_n_u8(p1, 4)),
                         vqtbl1q_u8(b1l, vandq_u8(p1, nib))),
                vqtbl1q_u8(b2h, vshrq_n_u8(in, 4)));
            uint8x16_t m23 = vorrq_u8(vqsubq_u8(p2, vdupq_n_u8(0xE0 - 0x80)),
                                      vqsubq_u8(p3, vdupq_n_u8(0xF0 - 0x80)));
            err = vorrq_u8(err, veorq_u8(vandq_u8(m23, vdupq_n_u8(0x80)), sc));
            pending = vqsubq_u8(in, incomplete_max);
        }
        prev = in;
    }
    err = vorrq_u8(err, pending);   /* the input ended inside a sequence */
    return vmaxvq_u8(err) == 0;
}
#elif !defined(USFM_SIMD_NONE) && defined(__wasm_simd128__)
#  define USFM__UTF8_SIMD 1
#  define USFM__UTF8_SIMD_PATH "wasm-simd128"
/* Keiser-Lemire UTF-8 validation, 16 bytes per step (wasm simd128). Returns 1
 * if s[0, n) is valid UTF-8. The bytes before s are taken to be ASCII;
 * a zero-padded last chunk and the final pending check catch a sequence
 * cut short by the end. Chunks with no high bit skip the lookups. */
static int usfm__utf8_valid_simd(const char *s, uint32_t n)
{
    static const char b1h_t[16] = {USFM__U8_B1H};
    static const char b1l_t[16] = {USFM__U8_B1L};
    static const char b2h_t[16] = {USFM__U8_B2H};
    /* A lead byte in the last 3 positions still needs continuation bytes. */
    static const char inc_t[16] = {USFM__U8_FF13,
                                   USFM__U8_INCOMPLETE_LAST3};
    const v128_t b1h = wasm_v128_load(b1h_t);
    const v128_t b1l = wasm_v128_load(b1l_t);
    const v128_t b2h = wasm_v128_load(b2h_t);
    const v128_t incomplete_max = wasm_v128_load(inc_t);
    const v128_t nib = wasm_u8x16_splat(0x0F);
    v128_t prev = wasm_i8x16_splat(0), err = wasm_i8x16_splat(0), pending = wasm_i8x16_splat(0);
    uint32_t i = 0;
    for (;;) {                          /* bounded: i grows by 16, then the tail ends it */
        v128_t in;
        if (n - i >= 16u) {
            in = wasm_v128_load(s + i);
            i += 16u;
        } else if (i < n) {
            char tail[16];
            memset(tail, 0, sizeof tail);
            memcpy(tail, s + i, n - i);
            in = wasm_v128_load(tail);
            i = n;
        } else {
            break;
        }
        if (wasm_i8x16_bitmask(in) == 0) {
            err = wasm_v128_or(err, pending);   /* a sequence ended at an ASCII byte */
        } else {
            v128_t p1 = wasm_i8x16_shuffle(prev, in, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30);
            v128_t p2 = wasm_i8x16_shuffle(prev, in, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29);
            v128_t p3 = wasm_i8x16_shuffle(prev, in, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28);
            v128_t sc = wasm_v128_and(
                wasm_v128_and(wasm_i8x16_swizzle(b1h, wasm_u8x16_shr(p1, 4)),
                              wasm_i8x16_swizzle(b1l, wasm_v128_and(p1, nib))),
                wasm_i8x16_swizzle(b2h, wasm_u8x16_shr(in, 4)));
            v128_t m23 = wasm_v128_or(wasm_u8x16_sub_sat(p2, wasm_u8x16_splat(0xE0 - 0x80)),
                                      wasm_u8x16_sub_sat(p3, wasm_u8x16_splat(0xF0 - 0x80)));
            err = wasm_v128_or(err, wasm_v128_xor(wasm_v128_and(m23, wasm_u8x16_splat(0x80)), sc));
            pending = wasm_u8x16_sub_sat(in, incomplete_max);
        }
        prev = in;
    }
    err = wasm_v128_or(err, pending);   /* the input ended inside a sequence */
    return !wasm_v128_any_true(err);
}
#else
#  define USFM__UTF8_SIMD 0
#  define USFM__UTF8_SIMD_PATH "none"
/* usfm__utf8_valid for a whole input (the scalar build's one pass):
 * the ASCII skip tests 32 bytes at a time. In CJK or Arabic text the
 * short ASCII markup between runs then rarely fills a whole step, so the
 * test stays predictable; mostly-ASCII text still skips. */
static int usfm__utf8_valid_input(const char *s, uint32_t n)
{
    const uint8_t *u = (const uint8_t *)s;
    uint32_t i = 0, k;
    uint64_t st = 0;
    while (n - i >= 32u) {              /* bounded: i grows by 32 */
        uint64_t w0, w1, w2, w3;
        memcpy(&w0, u + i, 8);
        memcpy(&w1, u + i + 8u, 8);
        memcpy(&w2, u + i + 16u, 8);
        memcpy(&w3, u + i + 24u, 8);
        if (st == 0 && ((w0 | w1 | w2 | w3) & 0x8080808080808080ull) == 0) {
            i += 32u;
            continue;
        }
        for (k = 0; k < 32u; k++) st = (USFM_Utf8Dfa[u[i + k]] >> st) & 63u;   /* bounded: 32 */
        i += 32u;
    }
    while (i < n) st = (USFM_Utf8Dfa[u[i++]] >> st) & 63u;   /* bounded: i grows */
    return st == 0;
}
#endif

static void usfm__diag(USFM_Parser *p, uint16_t code, USFM_Span span, USFM_Marker marker);

/* Keeps a rarely-needed slow path out of the hot token loop. */
#if defined(__GNUC__) || defined(__clang__)
#  define USFM__NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#  define USFM__NOINLINE __declspec(noinline)
#else
#  define USFM__NOINLINE
#endif

/* Validates a TEXT, ARGUMENT or ATTRIBUTES token just scanned: on
 * invalid bytes, returns USFM_TF_INVALID_UTF8 (for the caller to set on
 * the token) and reports one diagnostic for the run, spanning its first
 * invalid sequence; otherwise returns 0. Not inlined on purpose:
 * measured, inlining it slowed tag-dense parsing ~5% even with
 * validation off. The token is passed by value so that a caller's token
 * never has its address taken and can stay in registers. */
USFM__NOINLINE static uint8_t usfm__check_utf8(USFM_Parser *p, uint8_t kind, USFM_Span span)
{
    uint32_t at, bad;
    USFM_Marker context = USFM_M_NONE;
    if (kind != USFM_TOK_TEXT && kind != USFM_TOK_ARGUMENT && kind != USFM_TOK_ATTRIBUTES) {
        return 0;
    }
    if (usfm__utf8_valid(p->ast->input + span.offset, span.length)) return 0;
    at = usfm__utf8_check(p->ast->input + span.offset, span.length, &bad);
    USFM_ASSERT(at < span.length && bad >= 1 && bad <= 3);
    if (p->depth > 0) context = USFM__N_MARKER(usfm__node_view(p->ast), p->stack[p->depth - 1].node);
    usfm__diag(p, USFM_DIAGNOSTIC_INVALID_UTF8, usfm__span(span.offset + at, bad), context);
    return USFM_TF_INVALID_UTF8;
}

static int usfm__next(USFM_Parser *p, USFM_ScanToken *t)
{
    uint8_t top;
    if (p->has_peeked) {
        *t = p->peeked;
        p->has_peeked = 0;
        return 1;
    }
    top = usfm__top_kind(p);
    p->scan.pipe_is_attr = (uint8_t)(top == USFM_AST_CHAR || top == USFM_AST_MILESTONE ||
                                     top == USFM_AST_FIGURE || top == USFM_AST_PERIPHERAL);
    if (!usfm__scan_next(&p->scan, t)) return 0;
    if (p->check_utf8) t->tok.level_flags |= usfm__check_utf8(p, t->tok.kind, t->tok.span);
    return 1;
}

static void usfm__push_back(USFM_Parser *p, const USFM_ScanToken *t)
{
    p->peeked = *t;
    p->has_peeked = 1;
}

/* Diagnostics never fail the parse: if the array can't grow, the
 * diagnostic is counted as dropped. */
static void usfm__diag(USFM_Parser *p, uint16_t code, USFM_Span span, USFM_Marker marker)
{
    USFM_Ast *ast = p->ast;
    USFM_Diagnostic *d;
    if (ast->diagnostic_count == ast->diagnostic_capacity) {
        void *grown = usfm__grow(&ast->alc, ast->diagnostics, &ast->diagnostic_capacity,
                                 sizeof(USFM_Diagnostic), ast->diagnostic_count + 1);
        if (grown == NULL) {
            if (ast->dropped_diagnostics == 0) ast->first_dropped_offset = span.offset;
            ast->dropped_diagnostics++;
            return;
        }
        ast->diagnostics = (USFM_Diagnostic *)grown;
    }
    d = &ast->diagnostics[ast->diagnostic_count++];
    d->span = span;
    d->code = code;
    d->marker = marker;
}

/* Appends a node as a child of the top frame. Returns its index, or
 * USFM_NIL (and sets p->failed) if the node array can't grow. */
USFM__INLINE uint32_t usfm__append(USFM_Parser *p, uint8_t kind, USFM_Span span,
                             USFM_Marker marker, uint8_t level_flags)
{
    USFM_Ast *ast = p->ast;
    USFM__NodeView v;
    uint32_t index, span_end;
    if (p->failed) return USFM_NIL;
    if (ast->node_count == ast->node_capacity) {
        if (!usfm__grow_nodes(ast)) {
            p->failed = 1;
            return USFM_NIL;
        }
    }
    index = ast->node_count++;
    v = usfm__node_view(ast);           /* after any growth */
    USFM__N_END(v, index) = index + 1;
    USFM__N_SPAN(v, index) = span;
    USFM__N_MARKER(v, index) = marker;
    USFM__N_KIND(v, index) = kind;
    USFM__N_FLAGS(v, index) = level_flags;
    span_end = span.offset + span.length;
    if (span_end > p->last_end) p->last_end = span_end;
    return index;
}

/* Appends a container and pushes it. Returns USFM_NIL if the stack is
 * full (diagnostic added) or memory ran out (p->failed). */
static uint32_t usfm__open(USFM_Parser *p, uint8_t kind, USFM_Span span, USFM_Marker marker,
                           uint8_t level_flags, uint8_t frame_flags)
{
    uint32_t node;
    if (p->depth >= USFM_STACK_DEPTH) {
        usfm__diag(p, USFM_DIAGNOSTIC_TOO_DEEP, span, marker);
        return USFM_NIL;
    }
    node = usfm__append(p, kind, span, marker, level_flags);
    if (node == USFM_NIL) return USFM_NIL;
    p->stack[p->depth].node = node;
    p->stack[p->depth].kind = kind;
    p->stack[p->depth].flags = frame_flags;
    p->stack[p->depth].reserved = 0;
    p->depth++;
    return node;
}

/* Opens a container for a marker token. If the stack is full, the
 * marker is kept as plain text instead. */
static uint32_t usfm__open_tok(USFM_Parser *p, uint8_t kind, const USFM_ScanToken *t,
                               uint8_t level_flags, uint8_t frame_flags)
{
    uint32_t node = usfm__open(p, kind, t->tok.span, t->tok.marker, level_flags, frame_flags);
    if (node == USFM_NIL && !p->failed) {
        usfm__append(p, USFM_AST_TEXT, t->tok.span, USFM_M_NONE,
                     usfm__text_flags(p->ast->input, t->tok.span));
    }
    return node;
}

/* Pops the top frame. Its span grows to the last byte placed inside it
 * (or to an end marker the caller just accounted for in last_end). */
static void usfm__close_top(USFM_Parser *p)
{
    USFM__NodeView v = usfm__node_view(p->ast);
    uint32_t node;
    USFM_ASSERT(p->depth > 1);
    node = p->stack[--p->depth].node;
    p->closed_at = p->ast->node_count;
    USFM__N_END(v, node) = p->ast->node_count;
    if (p->last_end > USFM__N_SPAN_OFF(v, node) + USFM__N_SPAN_LEN(v, node)) {
        USFM__N_SPAN_LEN(v, node) = p->last_end - USFM__N_SPAN_OFF(v, node);
    }
}

/* Closes the top frame without an end marker, reporting it when the
 * version requires an explicit close. */
static void usfm__close_implicit(USFM_Parser *p)
{
    const USFM_Frame *f = &p->stack[p->depth - 1];
    int report = f->kind == USFM_AST_NOTE || f->kind == USFM_AST_FIGURE ||
                 (f->kind == USFM_AST_CHAR && !(f->flags & USFM_FRAME_NOTE_PART) &&
                  p->version >= USFM_VERSION_3_1);
    if (report) {
        USFM__NodeView v = usfm__node_view(p->ast);
        usfm__diag(p, USFM_DIAGNOSTIC_UNCLOSED_MARKER, USFM__N_SPAN(v, f->node),
                   USFM__N_MARKER(v, f->node));
    }
    usfm__close_top(p);
}

/* Bounded by the stack depth. */
static void usfm__close_to_depth(USFM_Parser *p, uint32_t depth)
{
    while (p->depth > depth && p->depth > 1) usfm__close_implicit(p);
}

/* Closes everything above the nearest BOOK / SIDEBAR / PERIPHERAL
 * (and above a TABLE too, if keep_table). */
static void usfm__close_to_block(USFM_Parser *p, int keep_table)
{
    while (p->depth > 1) {
        uint8_t k = usfm__top_kind(p);
        if (usfm__is_block(k) || (keep_table && k == USFM_AST_TABLE)) break;
        usfm__close_implicit(p);
    }
}

/* Depth (index + 1) of the nearest open frame of `kind`, or 0. */
static uint32_t usfm__find_kind(const USFM_Parser *p, uint8_t kind)
{
    uint32_t d;
    for (d = p->depth; d > 0; d--) {
        if (p->stack[d - 1].kind == kind) return d;
    }
    return 0;
}

/* Trims trailing whitespace from the last TEXT node if it belongs to the
 * open top container, removing the node if nothing is left. A node
 * belongs to the top exactly when no frame closed after it was
 * appended: only closes change the top without appending, and the
 * first close after it pops the frame it went into. So the test is
 * "its index is at least p->closed_at". It still holds for the node
 * before, after a removal. Called
 * before paragraph-level markers, \v and the end of input. The scanner
 * set HAS_LOOSE_WS from the untrimmed text, so it is recomputed from
 * what is left (only whitespace is trimmed: the other flags stay). */
static void usfm__trim_last_text(USFM_Parser *p)
{
    USFM_Ast *ast = p->ast;
    USFM__NodeView v = usfm__node_view(ast);
    uint32_t last;
    if (ast->node_count <= p->closed_at) return;
    last = ast->node_count - 1;
    if (USFM__N_KIND(v, last) != USFM_AST_TEXT) return;
    while (USFM__N_SPAN_LEN(v, last) > 0) {
        char c = ast->input[USFM__N_SPAN_OFF(v, last) + USFM__N_SPAN_LEN(v, last) - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
        USFM__N_SPAN_LEN(v, last)--;
    }
    if (USFM__N_SPAN_LEN(v, last) == 0) {
        ast->node_count--;
    } else if (USFM__N_FLAGS(v, last) & USFM_TF_HAS_LOOSE_WS) {
        /* Only the CR/LF/TAB flag can change: trimmed bytes are ASCII
         * blanks, so validity (USFM_TF_INVALID_UTF8) is unchanged too.
         * For a node straight from a TEXT token the scanner recorded its
         * first CR/LF/TAB, so this is O(1); otherwise rescan (rare). */
        if (last == p->text_node && USFM__N_SPAN_OFF(v, last) == p->text_offset) {
            if (p->text_first_loose >= USFM__N_SPAN_OFF(v, last) + USFM__N_SPAN_LEN(v, last)) {
                USFM__N_FLAGS(v, last) &= (uint8_t)~USFM_TF_HAS_LOOSE_WS;
            }
        } else {
            USFM__N_FLAGS(v, last) = (uint8_t)(usfm__text_flags(ast->input, USFM__N_SPAN(v, last)) |
                                                 (USFM__N_FLAGS(v, last) & USFM_TF_INVALID_UTF8));
        }
    }
}

/* Inline content with no paragraph open gets an implied \p. */
static void usfm__ensure_inline(USFM_Parser *p, uint32_t offset)
{
    uint8_t k = usfm__top_kind(p);
    USFM_Span at;
    if (!usfm__is_block(k) && k != USFM_AST_TABLE) return;
    at = usfm__span(offset, 0);
    usfm__diag(p, USFM_DIAGNOSTIC_IMPLIED_PARAGRAPH, at, USFM_M_P);
    usfm__open(p, USFM_AST_PARA, at, USFM_M_P, USFM_NF_IMPLIED, 0);
}

/* Takes the ARGUMENT token the scanner produced after a marker, as a
 * leaf child of the top frame. Returns 0 if there was none (the next
 * token is pushed back; *arg is a zero-length span at `missing_at`). */
static int usfm__take_argument(USFM_Parser *p, USFM_Span *arg, uint32_t missing_at)
{
    USFM_ScanToken t;
    if (usfm__next(p, &t)) {
        if (t.tok.kind == USFM_TOK_ARGUMENT) {
            usfm__append(p, USFM_AST_ARGUMENT, t.tok.span, USFM_M_NONE,
                         (uint8_t)(t.tok.level_flags & USFM_TF_INVALID_UTF8));
            *arg = t.tok.span;
            return 1;
        }
        usfm__push_back(p, &t);
    }
    *arg = usfm__span(missing_at, 0);
    return 0;
}

static uint32_t usfm__tok_end(const USFM_ScanToken *t)
{
    return t->tok.span.offset + t->tok.span.length;
}

/* Reads decimal digits at in[*i]; fails on no digits or > 65535. */
static int usfm__read_uint(const char *in, uint32_t *i, uint32_t end, uint32_t *value)
{
    uint32_t start = *i, v = 0;
    while (*i < end && in[*i] >= '0' && in[*i] <= '9') {
        if (v <= 65535u) v = v * 10u + (uint32_t)(in[*i] - '0');
        (*i)++;
    }
    *value = v;
    return *i > start && v <= 65535u;
}

/* "3", "3a", "3-5", "3a-5b". Returns 0 if malformed; *ref keeps what
 * was read. */
static int usfm__parse_verse(const char *in, USFM_Span s, USFM_VerseRef *ref)
{
    uint32_t i = s.offset, end = s.offset + s.length, v;
    if (!usfm__read_uint(in, &i, end, &v)) return 0;
    ref->verse_first = ref->verse_last = (uint16_t)v;
    if (i < end && in[i] >= 'a' && in[i] <= 'z') {
        ref->segment_first = ref->segment_last = (uint8_t)(in[i] - 'a' + 1);
        i++;
    }
    if (i < end && in[i] == '-') {
        i++;
        if (!usfm__read_uint(in, &i, end, &v)) return 0;
        ref->verse_last = (uint16_t)v;
        ref->segment_last = 0;
        if (i < end && in[i] >= 'a' && in[i] <= 'z') {
            ref->segment_last = (uint8_t)(in[i] - 'a' + 1);
            i++;
        }
        if (ref->verse_last < ref->verse_first) return 0;
    }
    return i == end;
}

/* Three bytes, A-Z or 0-9, at least one letter (USFM 3.1.1). */
static int usfm__valid_book_code(const char *in, USFM_Span s)
{
    uint32_t i;
    int letters = 0;
    if (s.length != 3) return 0;
    for (i = 0; i < 3; i++) {
        char c = in[s.offset + i];
        if (c >= 'A' && c <= 'Z') letters++;
        else if (c < '0' || c > '9') return 0;
    }
    return letters > 0;
}

/* The most recent verse ends where the next verse or chapter starts. */
static void usfm__end_open_verse(USFM_Parser *p, uint32_t node)
{
    USFM_Ast *ast = p->ast;
    if (ast->verse_count > 0 && ast->verses[ast->verse_count - 1].end_node == USFM_NIL) {
        ast->verses[ast->verse_count - 1].end_node = node;
    }
}

static void usfm__add_chapter(USFM_Parser *p, uint32_t node, uint32_t number)
{
    USFM_Ast *ast = p->ast;
    USFM_ChapterEntry *e;
    void *grown;
    usfm__end_open_verse(p, node);
    if (ast->chapter_count > 0) {
        USFM_ChapterEntry *prev = &ast->chapters[ast->chapter_count - 1];
        if (prev->end_node == USFM_NIL) prev->end_node = node;
        if (number <= prev->number) ast->chapters_sorted = 0;
    }
    grown = usfm__grow(&ast->alc, ast->chapters, &ast->chapter_capacity,
                       sizeof(USFM_ChapterEntry), ast->chapter_count + 1);
    if (grown == NULL) {
        p->failed = 1;
        return;
    }
    ast->chapters = (USFM_ChapterEntry *)grown;
    e = &ast->chapters[ast->chapter_count++];
    memset(e, 0, sizeof *e);
    e->number = (uint16_t)number;
    e->node = node;
    e->end_node = USFM_NIL;
    e->first_verse = ast->verse_count;
    if (number > ast->max_chapter) ast->max_chapter = number;
    p->chapter_open = 1;
}

/* \id and \periph start a new top-level division: the open verse and
 * chapter end there, so their content never runs into it. Verses after
 * it belong to no chapter until the next \c. */
static void usfm__end_division(USFM_Parser *p, uint32_t node)
{
    USFM_Ast *ast = p->ast;
    usfm__end_open_verse(p, node);
    p->chapter_open = 0;
    if (ast->chapter_count > 0 && ast->chapters[ast->chapter_count - 1].end_node == USFM_NIL) {
        ast->chapters[ast->chapter_count - 1].end_node = node;
    }
}

/* True if `next` can follow `prev` in a chapter's verse table without
 * breaking the sorted-and-non-overlapping order: it starts after prev
 * ends, or both share a verse number and next's segment starts after
 * prev's last segment (`\v 3a` then `\v 3b`). */
static int usfm__verse_follows(const USFM_VerseRef *prev, const USFM_VerseRef *next)
{
    if (next->verse_first > prev->verse_last) return 1;
    return next->verse_first == prev->verse_last && prev->segment_last != 0 &&
           next->segment_first > prev->segment_last;
}

static void usfm__add_verse(USFM_Parser *p, uint32_t node, const USFM_VerseRef *ref)
{
    USFM_Ast *ast = p->ast;
    USFM_VerseEntry *e;
    void *grown;
    usfm__end_open_verse(p, node);
    grown = usfm__grow(&ast->alc, ast->verses, &ast->verse_capacity,
                       sizeof(USFM_VerseEntry), ast->verse_count + 1);
    if (grown == NULL) {
        p->failed = 1;
        return;
    }
    ast->verses = (USFM_VerseEntry *)grown;
    e = &ast->verses[ast->verse_count++];
    e->ref = *ref;
    e->node = node;
    e->end_node = USFM_NIL;
    /* A reversed range (\v 7-4, diagnosed) breaks the binary search's
     * assumption that verse_last never decreases. */
    if (ref->verse_first > ref->verse_last) ast->verses_sorted = 0;
    if (p->chapter_open) {
        USFM_ChapterEntry *chapter = &ast->chapters[ast->chapter_count - 1];
        if (chapter->verse_count > 0 &&
            !usfm__verse_follows(&ast->verses[ast->verse_count - 2].ref, ref)) {
            ast->verses_sorted = 0;
        }
        chapter->verse_count++;
    }
}

static void usfm__set_version(USFM_Parser *p, USFM_Span arg)
{
    const char *s = p->ast->input + arg.offset;
    uint32_t i = 0, major = 0, minor = 0;
    uint8_t v;
    if (!p->version_auto) return;
    while (i < arg.length && s[i] >= '0' && s[i] <= '9' && major < 100) major = major * 10u + (uint32_t)(s[i++] - '0');
    if (i < arg.length && s[i] == '.') {
        i++;
        while (i < arg.length && s[i] >= '0' && s[i] <= '9' && minor < 100) minor = minor * 10u + (uint32_t)(s[i++] - '0');
    }
    if (major == 1) v = USFM_VERSION_1;
    else if (major == 2) v = USFM_VERSION_2;
    else if (major == 3 && minor == 0) v = USFM_VERSION_3_0;
    else if (major == 3) v = USFM_VERSION_3_1;
    else {
        usfm__diag(p, USFM_DIAGNOSTIC_UNSUPPORTED_VERSION, arg, USFM_M_USFM);
        v = USFM_VERSION_3_1;
    }
    p->version = v;
}

static void usfm__on_text(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint8_t k = usfm__top_kind(p);
    uint32_t node;
    if ((usfm__is_block(k) || k == USFM_AST_TABLE || k == USFM_AST_MILESTONE) &&
        usfm__is_blank(p->ast->input, t->tok.span)) {
        return;                         /* layout whitespace between blocks */
    }
    usfm__ensure_inline(p, t->tok.span.offset);
    /* An unclaimed ARGUMENT or stray ATTRIBUTES token has no text flags
     * from the scanner; compute them (rare). */
    node = usfm__append(p, USFM_AST_TEXT, t->tok.span, USFM_M_NONE,
                        (uint8_t)((t->tok.kind == USFM_TOK_TEXT
                                       ? (t->tok.level_flags & USFM_TEXT_FLAGS_COOK)
                                       : usfm__text_flags(p->ast->input, t->tok.span)) |
                                  (t->tok.level_flags & USFM_TF_INVALID_UTF8)));
    if (t->tok.kind == USFM_TOK_TEXT && node != USFM_NIL) {
        p->text_node = node;
        p->text_offset = t->tok.span.offset;
        p->text_first_loose = t->u.first_loose;
    }
}

static void usfm__on_optbreak(USFM_Parser *p, const USFM_ScanToken *t)
{
    usfm__ensure_inline(p, t->tok.span.offset);
    usfm__append(p, USFM_AST_OPTBREAK, t->tok.span, USFM_M_NONE, 0);
}

static void usfm__on_para(USFM_Parser *p, const USFM_ScanToken *t, uint8_t kind)
{
    const USFM_MarkerRow *row = &USFM_MarkerRows[t->row];
    uint8_t level_flags = USFM_LEVEL(t->tok.level_flags);
    uint32_t node;
    USFM_Span arg;
    usfm__trim_last_text(p);
    usfm__close_to_block(p, 0);
    if (kind == USFM_AST_PARA && (row->props & USFM_MP_HEADING)) level_flags |= USFM_NF_HEADING;
    node = usfm__open_tok(p, kind, t, level_flags, 0);
    if (node == USFM_NIL || !(row->props & USFM_MP_ARG_WORD)) return;
    if (usfm__take_argument(p, &arg, usfm__tok_end(t)) && t->tok.marker == USFM_M_USFM) {
        usfm__set_version(p, arg);
    }
}

static void usfm__on_id(USFM_Parser *p, const USFM_ScanToken *t)
{
    USFM_Ast *ast = p->ast;
    USFM_Span arg;
    int has;
    usfm__trim_last_text(p);
    usfm__close_to_depth(p, 1);
    usfm__end_division(p, p->ast->node_count);
    if (usfm__open_tok(p, USFM_AST_HEADER, t, 0, 0) == USFM_NIL) return;
    has = usfm__take_argument(p, &arg, usfm__tok_end(t));
    if (!has || !usfm__valid_book_code(ast->input, arg)) {
        usfm__diag(p, USFM_DIAGNOSTIC_INVALID_BOOK_CODE, arg, USFM_M_ID);
    }
    if (has && usfm__valid_book_code(ast->input, arg) && ast->book_code[0] == '\0') {
        memcpy(ast->book_code, ast->input + arg.offset, 3);
        ast->book_code[3] = '\0';
    }
}

static void usfm__on_chapter(USFM_Parser *p, const USFM_ScanToken *t)
{
    USFM_Span arg;
    uint32_t node, number = 0, i;
    int valid;
    usfm__trim_last_text(p);
    usfm__close_to_depth(p, 1);
    node = usfm__open_tok(p, USFM_AST_CHAPTER, t, 0, 0);
    if (node == USFM_NIL) return;
    valid = usfm__take_argument(p, &arg, usfm__tok_end(t));
    usfm__close_top(p);
    i = arg.offset;
    valid = valid && usfm__read_uint(p->ast->input, &i, arg.offset + arg.length, &number) &&
            i == arg.offset + arg.length && number > 0;
    if (!valid) {
        usfm__diag(p, USFM_DIAGNOSTIC_INVALID_NUMBER, arg, USFM_M_C);
        number = 0;
    }
    usfm__add_chapter(p, node, number);
}

static void usfm__on_verse(USFM_Parser *p, const USFM_ScanToken *t)
{
    USFM_Ast *ast = p->ast;
    USFM_VerseRef ref;
    USFM_Span arg;
    uint32_t node, note;
    uint8_t k;
    usfm__trim_last_text(p);
    /* A verse can't be inside a note: the note was left open. */
    note = usfm__find_kind(p, USFM_AST_NOTE);
    if (note != 0) usfm__close_to_depth(p, note - 1);
    /* Character spans end at a verse. Bounded by the stack depth. */
    while (p->depth > 1) {
        k = usfm__top_kind(p);
        if (k != USFM_AST_CHAR && k != USFM_AST_MILESTONE && k != USFM_AST_FIGURE) break;
        usfm__close_implicit(p);
    }
    /* A verse inside a heading closes the heading. */
    k = usfm__top_kind(p);
    if (p->depth > 1 &&
        (k == USFM_AST_HEADER ||
         (k == USFM_AST_PARA && (USFM__N_FLAGS(usfm__node_view(ast), p->stack[p->depth - 1].node) & USFM_NF_HEADING)))) {
        usfm__close_implicit(p);
    }
    usfm__ensure_inline(p, t->tok.span.offset);
    node = usfm__open_tok(p, USFM_AST_VERSE, t, 0, 0);
    if (node == USFM_NIL) return;
    memset(&ref, 0, sizeof ref);
    if (!usfm__take_argument(p, &arg, usfm__tok_end(t)) ||
        !usfm__parse_verse(ast->input, arg, &ref)) {
        usfm__diag(p, USFM_DIAGNOSTIC_INVALID_NUMBER, arg, USFM_M_V);
    }
    usfm__close_top(p);
    /* No open chapter (before the first \c, or after \id / \periph):
     * the verse belongs to no chapter. */
    if (!p->chapter_open) {
        usfm__diag(p, USFM_DIAGNOSTIC_VERSE_BEFORE_CHAPTER, t->tok.span, USFM_M_V);
    } else {
        ref.chapter = ast->chapters[ast->chapter_count - 1].number;
    }
    usfm__add_verse(p, node, &ref);
}

/* Name bytes of a marker node: after "\" and an optional "+". */
static void usfm__node_name(const USFM_Parser *p, uint32_t node, uint32_t *offset,
                            uint32_t *length)
{
    const char *in = p->ast->input;
    uint32_t len = p->ast->input_length;
    uint32_t i = USFM__N_SPAN_OFF(usfm__node_view(p->ast), node) + 1, start;
    if (i < len && in[i] == '+') i++;
    start = i;
    while (i < len && (USFM_ByteClass[(uint8_t)in[i]] & USFM_BC_NAME)) i++;
    *offset = start;
    *length = i - start;
}

/* Does end marker `closer` close a span of `marker`? Unknown markers
 * match by name. */
static int usfm__closer_matches(const USFM_Parser *p, const USFM_ScanToken *closer,
                                USFM_Marker marker, uint32_t name_offset, uint32_t name_length)
{
    if (closer->u.name_length == 0) return 0;
    if (marker != USFM_M_UNKNOWN) return closer->tok.marker == marker;
    return closer->tok.marker == USFM_M_UNKNOWN && closer->u.name_length == name_length &&
           memcmp(p->ast->input + usfm__tok_name_offset(closer), p->ast->input + name_offset,
                  name_length) == 0;
}

static int usfm__frame_matches(const USFM_Parser *p, const USFM_Frame *f,
                               const USFM_ScanToken *closer)
{
    USFM_Marker marker = USFM__N_MARKER(usfm__node_view(p->ast), f->node);
    uint32_t offset = 0, length = 0;
    if (marker == USFM_M_UNKNOWN) usfm__node_name(p, f->node, &offset, &length);
    return usfm__closer_matches(p, closer, marker, offset, length);
}

/* 32-bit FNV-1a of an unknown marker's name bytes. */
static uint32_t usfm__name_hash(const char *name, uint32_t length)
{
    uint32_t h = 2166136261u, i;
    for (i = 0; i < length; i++) {
        h ^= (uint8_t)name[i];
        h *= 16777619u;
    }
    return h;
}

/* Only spaces and tabs between the previous line break (or the start of
 * the input) and `offset`? Bounded by `offset`. */
static int usfm__at_line_start(const char *in, uint32_t offset)
{
    while (offset > 0 && (in[offset - 1] == ' ' || in[offset - 1] == '\t')) offset--;
    return offset == 0 || in[offset - 1] == '\n' || in[offset - 1] == '\r';
}

/* Is the byte run at `after` a "|" or a "\*"? That makes an unknown
 * marker the start of a milestone. */
static int usfm__milestone_follows(const char *in, uint32_t len, uint32_t after)
{
    /* Extra blanks may sit before the "|" or "\*". Bounded by the input;
     * the blanks are scanned again only as the following text token. */
    while (after < len && (in[after] == ' ' || in[after] == '\t')) after++;
    return after < len &&
           (in[after] == '|' || (in[after] == '\\' && after + 1 < len && in[after + 1] == '*'));
}

/* Will the parser turn unknown marker token `t` into a paragraph? Yes at
 * line start unless it is followed by "|" or "\*" (then it is a
 * milestone). The one place this is decided: usfm__on_unknown and
 * usfm__is_segment_stop both call it, so lookahead and parser agree. */
static int usfm__unknown_starts_para(const USFM_Parser *p, const USFM_ScanToken *t)
{
    const char *in = p->ast->input;
    return usfm__at_line_start(in, t->tok.span.offset) &&
           !usfm__milestone_follows(in, p->ast->input_length, usfm__tok_end(t));
}

/* Does marker token `t` end every open character span (the end of a
 * lookahead segment)? A known marker whose role is not character-level,
 * a note part or note end marker inside a note, and an unknown marker
 * that the parser will turn into a paragraph (at line start, not
 * followed by "|" or "\*"). */
static int usfm__is_segment_stop(const USFM_Parser *p, const USFM_ScanToken *t, int in_note)
{
    uint8_t role;
    if (t->tok.kind == USFM_TOK_MARKER_END) {
        return in_note && t->row != USFM_ROW_NONE &&
               USFM_MarkerRows[t->row].role == USFM_ROLE_NOTE;
    }
    if (t->tok.kind != USFM_TOK_MARKER) return 0;
    if (t->row == USFM_ROW_NONE) return usfm__unknown_starts_para(p, t);
    role = USFM_MarkerRows[t->row].role;
    if (role == USFM_ROLE_CHAR || role == USFM_ROLE_NOTE || role == USFM_ROLE_FIGURE ||
        role == USFM_ROLE_MILESTONE) {
        return 0;
    }
    return role != USFM_ROLE_NOTE_PART || in_note;
}

/* Records an unknown marker's closer at `offset` in c->names. Probing is
 * bounded by USFM__NAME_SLOTS. */
static void usfm__record_name(USFM_CloserTable *c, uint32_t hash, uint32_t offset)
{
    uint32_t i, slot;
    for (i = 0; i < USFM__NAME_SLOTS; i++) {
        USFM_NameSlot *n;
        slot = (hash + i) & (USFM__NAME_SLOTS - 1u);
        n = &c->names[slot];
        if (n->stamp != c->generation) {
            n->hash = hash;
            n->last = offset;
            n->stamp = c->generation;
            return;
        }
        if (n->hash == hash) {
            n->last = offset;
            return;
        }
    }
    c->name_overflow = 1;               /* table full: name not recorded */
}

/* Offset of the last closer recorded for an unknown name, or 0 with
 * *found = 0. Bounded by USFM__NAME_SLOTS. */
static uint32_t usfm__lookup_name(const USFM_CloserTable *c, uint32_t hash, int *found)
{
    uint32_t i, slot;
    *found = 0;
    for (i = 0; i < USFM__NAME_SLOTS; i++) {
        const USFM_NameSlot *n;
        slot = (hash + i) & (USFM__NAME_SLOTS - 1u);
        n = &c->names[slot];
        if (n->stamp != c->generation) return 0;     /* empty: not present */
        if (n->hash == hash) {
            *found = 1;
            return n->last;
        }
    }
    return 0;
}

/* Scans one segment: from the current scan position to the first stop
 * token (usfm__is_segment_stop), recording the offset of the last end
 * marker of each marker id, and of each unknown name, in it. Scans a
 * copy of the scanner, so it consumes nothing. Bounded by the input
 * length. */
static void usfm__scan_segment(USFM_Parser *p, USFM_CloserTable *c, int in_note)
{
    USFM_Scanner s = p->scan;
    USFM_ScanToken t;
    c->generation++;                    /* invalidates every entry */
    c->start = p->scan.position;
    c->stop = p->ast->input_length;
    c->name_overflow = 0;
    s.pipe_is_attr = 0;
    while (usfm__scan_next(&s, &t)) {
        if (usfm__is_segment_stop(p, &t, in_note)) {
            c->stop = t.tok.span.offset;
            return;
        }
        if (t.tok.kind != USFM_TOK_MARKER_END || t.u.name_length == 0) continue;
        if (t.tok.marker == USFM_M_UNKNOWN) {
            usfm__record_name(c,
                              usfm__name_hash(p->ast->input + usfm__tok_name_offset(&t),
                                              t.u.name_length),
                              t.tok.span.offset);
            continue;
        }
        USFM_ASSERT((uint32_t)t.tok.marker < USFM__MARKER_ID_COUNT);
        c->last_closer[t.tok.marker] = t.tok.span.offset;
        c->stamp[t.tok.marker] = c->generation;
    }
}

/* Does the end marker for (marker, name) appear before the span must
 * end anyway: at a paragraph-level marker, a verse, a cell, or (inside
 * a note) the next note part or the note's end?
 *
 * Each segment is scanned once (usfm__scan_segment) into a per-segment
 * closer table, one for in_note = 0 and one for in_note = 1, and every
 * question about a position inside it is answered in O(1): the closer is
 * ahead if the last one in the segment starts at or after the current
 * position. Scan positions only grow, so a rescan starts past the
 * previous segment's stop and the scans cost O(input length) in total.
 *
 * Unknown markers match by a 32-bit FNV-1a hash of their name; two
 * different names with equal hashes (probability about 2^-32 per pair)
 * would be treated as the same name. If a segment has more distinct
 * unknown closer names than USFM__NAME_SLOTS, the extra names are not
 * recorded and a question about one answers "no": deterministic and
 * conservative (the span is closed, or the marker stays a milestone). */
static int usfm__closer_ahead(USFM_Parser *p, USFM_Marker marker, uint32_t name_offset,
                              uint32_t name_length)
{
    int in_note = usfm__find_kind(p, USFM_AST_NOTE) != 0;
    USFM_CloserTable *c = &p->closers[in_note];
    uint32_t pos = p->scan.position, last;
    int found;
    if (c->generation == 0 || pos < c->start || pos > c->stop) {
        usfm__scan_segment(p, c, in_note);
    }
    if (marker != USFM_M_UNKNOWN) {
        USFM_ASSERT((uint32_t)marker < USFM__MARKER_ID_COUNT);
        return c->stamp[marker] == c->generation && c->last_closer[marker] >= pos;
    }
    if (name_length == 0) return 0;
    last = usfm__lookup_name(c, usfm__name_hash(p->ast->input + name_offset, name_length),
                             &found);
    return found && last >= pos;
}

/* Closes the top frame, a character span whose end marker ends at
 * `end`, as usfm__on_close does. Returns 1 if the fast path may go on:
 * the new top frame is PARA, CELL, NOTE or CHAR. */
USFM__INLINE int usfm__fast_close(USFM_Parser *p, uint32_t end)
{
    uint8_t top;
    if (end > p->last_end) p->last_end = end;
    usfm__close_top(p);
    top = usfm__top_kind(p);
    return top == USFM_AST_PARA || top == USFM_AST_CELL || top == USFM_AST_NOTE ||
           top == USFM_AST_CHAR;
}

/* Byte compare for the fast path's closer check. The opening marker is
 * short ("\\" + optional "+" + name, typically 2-6 bytes), and a memcmp
 * call costs more than the compare (1.6% of instructions on
 * WEB-STRONGS). Bounded: n iterations at most. */
USFM__INLINE int usfm__same_bytes(const char *a, const char *b, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

/* Character-span fast path (docs/superpowers/specs/
 * 2026-11-18-merged-parser-loop-design.md). Right after a character span
 * opens, reads its text, attributes and own closer, then any text after
 * the closer, without going round the main loop: no token struct is
 * handed over, no push-back check, no dispatch. Each token is scanned by
 * the scanner's own helpers and handled exactly as the generic handler
 * would handle it for the same top frame, so the tree, diagnostics and
 * parser state are identical. Anything else is left to the main loop; a
 * marker already scanned is handed over through the push-back slot.
 * Bounded: each pass consumes input or returns. */
static void usfm__char_body_fast(USFM_Parser *p, uint32_t open_offset, uint32_t open_length)
{
    USFM_Scanner *s = &p->scan;
    const char *in = s->input;
    uint32_t len = s->length;
    USFM_ScanToken t;                   /* runs: only inlined code sees its
                                           address, so it can stay in
                                           registers */
    USFM_ScanToken m;                   /* markers */
    int closed = 0;
    for (;;) {
        uint32_t pos = s->position, node;
        uint8_t top = usfm__top_kind(p);
        if (p->failed || pos >= len) return;
        USFM_ASSERT(s->expect_arg == USFM_ARG_NONE && !p->has_peeked);
        USFM_ASSERT(closed || top == USFM_AST_CHAR);
        if (in[pos] == '\\' && !usfm__is_escape(in, len, pos)) {
            if (closed) return;         /* the next marker: the main loop's */
            /* The usual closer repeats the opening marker byte for byte
             * ("\\+w" ... "\\+w*"); it then classifies exactly as the
             * opening marker did, so it matches the top frame. Any other
             * spelling goes through the scanner and usfm__frame_matches. */
            if (len - pos > open_length &&
                usfm__same_bytes(in + pos, in + open_offset, open_length) && in[pos + open_length] == '*') {
                uint32_t end = pos + open_length + 1u;
                s->position = end;
                closed = 1;
                if (!usfm__fast_close(p, end)) return;
                USFM_ASSERT(s->position > pos);
                continue;
            }
            usfm__scan_marker(s, &m);
            if (m.tok.kind == USFM_TOK_MARKER_END && m.u.name_length != 0 &&
                usfm__frame_matches(p, &p->stack[p->depth - 1], &m)) {
                closed = 1;
                if (!usfm__fast_close(p, usfm__tok_end(&m))) return;
                USFM_ASSERT(s->position > pos);
                continue;
            }
            usfm__push_back(p, &m);
            return;
        }
        /* The top frame is PARA, CELL, NOTE or CHAR here; this is the value
         * usfm__next computes for those. */
        s->pipe_is_attr = (uint8_t)(top == USFM_AST_CHAR);
        if (in[pos] == '|' && s->pipe_is_attr) {
            usfm__scan_attributes(s, &t, USFM__USE_BLOCKS);
            if (p->check_utf8) t.tok.level_flags |= usfm__check_utf8(p, t.tok.kind, t.tok.span);
            usfm__append(p, USFM_AST_ATTRIBUTES, t.tok.span, USFM_M_NONE,
                         (uint8_t)(t.tok.level_flags & USFM_TF_INVALID_UTF8));
            USFM_ASSERT(s->position > pos);
            continue;
        }
        if (in[pos] == '/' && pos + 1 < len && in[pos + 1] == '/') return;
        usfm__scan_text(s, &t, USFM__USE_BLOCKS);
        if (p->check_utf8) t.tok.level_flags |= usfm__check_utf8(p, t.tok.kind, t.tok.span);
        /* usfm__on_text for a PARA, CELL, NOTE or CHAR top frame: no blank
         * skip, and no implied paragraph. */
        node = usfm__append(p, USFM_AST_TEXT, t.tok.span, USFM_M_NONE,
                            (uint8_t)(t.tok.level_flags &
                                      (USFM_TEXT_FLAGS_COOK | USFM_TF_INVALID_UTF8)));
        if (node != USFM_NIL) {
            p->text_node = node;
            p->text_offset = t.tok.span.offset;
            p->text_first_loose = t.u.first_loose;
        }
        USFM_ASSERT(s->position > pos);
    }
}

/* A plain (non-\+) character marker inside open character spans closes
 * them, innermost first, until one whose end marker is still ahead
 * (usfm__closer_ahead); it nests inside that one. Note parts are never
 * closed here. Bounded by the stack depth. */
static void usfm__on_char(USFM_Parser *p, const USFM_ScanToken *t)
{
    usfm__ensure_inline(p, t->tok.span.offset);
    if (!(t->tok.level_flags & USFM_TF_NESTED)) {
        while (p->depth > 1) {
            const USFM_Frame *top = &p->stack[p->depth - 1];
            USFM_Marker outer;
            uint32_t offset = 0, length = 0;
            if (top->kind != USFM_AST_CHAR || (top->flags & USFM_FRAME_NOTE_PART)) break;
            outer = USFM__N_MARKER(usfm__node_view(p->ast), top->node);
            if (outer == USFM_M_UNKNOWN) usfm__node_name(p, top->node, &offset, &length);
            if (usfm__closer_ahead(p, outer, offset, length)) break;
            usfm__close_implicit(p);
        }
    }
    if (usfm__open_tok(p, USFM_AST_CHAR, t, t->tok.level_flags, 0) != USFM_NIL && p->fast &&
        !p->has_peeked) {
        /* The opening marker's bytes: "\\", an optional "+", the name. */
        usfm__char_body_fast(p, t->tok.span.offset,
                             usfm__tok_name_offset(t) + t->u.name_length - t->tok.span.offset);
    }
}

static void usfm__on_attributes(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint8_t k = usfm__top_kind(p);
    if (k == USFM_AST_CHAR || k == USFM_AST_MILESTONE || k == USFM_AST_FIGURE ||
        k == USFM_AST_PERIPHERAL) {
        usfm__append(p, USFM_AST_ATTRIBUTES, t->tok.span, USFM_M_NONE,
                     (uint8_t)(t->tok.level_flags & USFM_TF_INVALID_UTF8));
    } else {
        usfm__on_text(p, t);
    }
}

static void usfm__on_note(USFM_Parser *p, const USFM_ScanToken *t)
{
    USFM_Span arg;
    uint32_t note = usfm__find_kind(p, USFM_AST_NOTE);
    if (note != 0) usfm__close_to_depth(p, note - 1);   /* notes can't nest */
    /* No implied paragraph: USFM 3.1 allows notes directly after \c. */
    if (usfm__open_tok(p, USFM_AST_NOTE, t, USFM_LEVEL(t->tok.level_flags), 0) == USFM_NIL) return;
    if (!usfm__take_argument(p, &arg, usfm__tok_end(t))) {
        usfm__diag(p, USFM_DIAGNOSTIC_MISSING_CALLER, arg, t->tok.marker);
    }
}

static void usfm__on_note_part(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint32_t note = usfm__find_kind(p, USFM_AST_NOTE);
    if (note == 0) {                    /* \xt outside a note (3.1) */
        usfm__on_char(p, t);
        return;
    }
    /* Close the previous part and every span opened inside it. */
    usfm__close_to_depth(p, note);
    usfm__open_tok(p, USFM_AST_CHAR, t, USFM_LEVEL(t->tok.level_flags), USFM_FRAME_NOTE_PART);
}

static void usfm__on_close(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint32_t d, end = usfm__tok_end(t);
    if (t->u.name_length == 0) {          /* "\*" ends a milestone */
        if (usfm__top_kind(p) == USFM_AST_MILESTONE) {
            USFM__N_FLAGS(usfm__node_view(p->ast), p->stack[p->depth - 1].node) |= USFM_TF_SELF_CLOSED;
            if (end > p->last_end) p->last_end = end;
            usfm__close_top(p);
        } else {
            usfm__diag(p, USFM_DIAGNOSTIC_UNEXPECTED_CLOSE, t->tok.span, USFM_M_NONE);
        }
        return;
    }
    /* Search open spans in the current paragraph or note. Bounded by
     * the stack depth. */
    for (d = p->depth; d > 1; d--) {
        const USFM_Frame *f = &p->stack[d - 1];
        if (f->kind != USFM_AST_CHAR && f->kind != USFM_AST_NOTE && f->kind != USFM_AST_FIGURE) break;
        if (usfm__frame_matches(p, f, t)) {
            while (p->depth > d) usfm__close_implicit(p);
            if (end > p->last_end) p->last_end = end;
            usfm__close_top(p);
            return;
        }
        if (f->kind == USFM_AST_NOTE) break;
    }
    /* \fr* after \fr already closed: explicit close of a note part. */
    if (t->row != USFM_ROW_NONE && USFM_MarkerRows[t->row].role == USFM_ROLE_NOTE_PART) return;
    usfm__diag(p, USFM_DIAGNOSTIC_UNEXPECTED_CLOSE, t->tok.span, t->tok.marker);
}

static void usfm__on_milestone(USFM_Parser *p, const USFM_ScanToken *t)
{
    /* Open until "\*" or any other token arrives (see usfm__parse).
     * Milestones may sit anywhere, so there is no implied paragraph. */
    usfm__open_tok(p, USFM_AST_MILESTONE, t, t->tok.level_flags, 0);
}

static void usfm__on_row(USFM_Parser *p, const USFM_ScanToken *t)
{
    usfm__trim_last_text(p);
    usfm__close_to_block(p, 1);
    if (usfm__top_kind(p) != USFM_AST_TABLE) {
        usfm__open(p, USFM_AST_TABLE, usfm__span(t->tok.span.offset, 0), USFM_M_NONE, 0, 0);
    }
    usfm__open_tok(p, USFM_AST_ROW, t, USFM_LEVEL(t->tok.level_flags), 0);
}

static void usfm__on_cell(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint32_t row;
    usfm__trim_last_text(p);
    row = usfm__find_kind(p, USFM_AST_ROW);
    if (row == 0) {
        USFM_Span at = usfm__span(t->tok.span.offset, 0);
        usfm__diag(p, USFM_DIAGNOSTIC_INVALID_NESTING, t->tok.span, t->tok.marker);
        usfm__close_to_block(p, 1);
        if (usfm__top_kind(p) != USFM_AST_TABLE) {
            usfm__open(p, USFM_AST_TABLE, at, USFM_M_NONE, 0, 0);
        }
        usfm__open(p, USFM_AST_ROW, at, USFM_M_TR, 0, 0);
    } else {
        usfm__close_to_depth(p, row);   /* the previous cell */
    }
    usfm__open_tok(p, USFM_AST_CELL, t, USFM_LEVEL(t->tok.level_flags), 0);
}

static void usfm__on_sidebar(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint32_t open = usfm__find_kind(p, USFM_AST_SIDEBAR);
    usfm__trim_last_text(p);
    if (open != 0) {
        /* Sidebars can't nest: the open one was never closed by \esbe. */
        USFM__NodeView v = usfm__node_view(p->ast);
        uint32_t node = p->stack[open - 1].node;
        usfm__close_to_depth(p, open);
        usfm__diag(p, USFM_DIAGNOSTIC_UNCLOSED_MARKER, USFM__N_SPAN(v, node), USFM__N_MARKER(v, node));
        usfm__close_top(p);
    }
    usfm__close_to_block(p, 0);
    usfm__open_tok(p, USFM_AST_SIDEBAR, t, 0, 0);
}

static void usfm__on_sidebar_end(USFM_Parser *p, const USFM_ScanToken *t)
{
    uint32_t open = usfm__find_kind(p, USFM_AST_SIDEBAR);
    uint32_t end = usfm__tok_end(t);
    usfm__trim_last_text(p);
    if (open == 0) {
        usfm__diag(p, USFM_DIAGNOSTIC_UNEXPECTED_CLOSE, t->tok.span, t->tok.marker);
        return;
    }
    usfm__close_to_depth(p, open);
    if (end > p->last_end) p->last_end = end;
    usfm__close_top(p);
}

static void usfm__on_periph(USFM_Parser *p, const USFM_ScanToken *t)
{
    USFM_Span arg;
    usfm__trim_last_text(p);
    usfm__close_to_depth(p, 1);
    usfm__end_division(p, p->ast->node_count);
    if (usfm__open_tok(p, USFM_AST_PERIPHERAL, t, 0, 0) == USFM_NIL) return;
    usfm__take_argument(p, &arg, usfm__tok_end(t));
}

static void usfm__on_figure(USFM_Parser *p, const USFM_ScanToken *t)
{
    usfm__open_tok(p, USFM_AST_FIGURE, t, 0, 0);
}

/* Guide section 2: followed by "\*" or "|" -> milestone; at line start
 * -> paragraph (usfm__unknown_starts_para); a matching \name* ahead ->
 * character span; otherwise an inline milestone leaf. The text after it
 * is never dropped. */
static void usfm__on_unknown(USFM_Parser *p, const USFM_ScanToken *t)
{
    const char *in = p->ast->input;
    if (t->u.name_length == 0 || in[usfm__tok_name_offset(t)] != 'z') {
        usfm__diag(p, USFM_DIAGNOSTIC_UNKNOWN_MARKER, t->tok.span, USFM_M_UNKNOWN);
    }
    if (usfm__unknown_starts_para(p, t)) {
        usfm__trim_last_text(p);
        usfm__close_to_block(p, 0);
        usfm__open_tok(p, USFM_AST_PARA, t, 0, 0);
        return;
    }
    if (usfm__milestone_follows(in, p->ast->input_length, usfm__tok_end(t))) {
        usfm__on_milestone(p, t);
        return;
    }
    if (t->u.name_length > 0 &&
        usfm__closer_ahead(p, USFM_M_UNKNOWN, usfm__tok_name_offset(t), t->u.name_length)) {
        usfm__on_char(p, t);
        return;
    }
    usfm__append(p, USFM_AST_MILESTONE, t->tok.span, USFM_M_UNKNOWN, 0);
}

static void usfm__on_marker(USFM_Parser *p, USFM_ScanToken *t)
{
    if (USFM_FLAGS(t->tok.level_flags) & (USFM_TF_MILESTONE_START | USFM_TF_MILESTONE_END)) {
        usfm__on_milestone(p, t);
        return;
    }
    if (t->row == USFM_ROW_NONE) {
        usfm__on_unknown(p, t);
        return;
    }
    switch (USFM_MarkerRows[t->row].role) {
    case USFM_ROLE_PARA: usfm__on_para(p, t, USFM_AST_PARA); break;
    case USFM_ROLE_HEADER: usfm__on_para(p, t, USFM_AST_HEADER); break;
    case USFM_ROLE_ID: usfm__on_id(p, t); break;
    case USFM_ROLE_CHAPTER: usfm__on_chapter(p, t); break;
    case USFM_ROLE_VERSE: usfm__on_verse(p, t); break;
    case USFM_ROLE_CHAR: usfm__on_char(p, t); break;
    case USFM_ROLE_NOTE: usfm__on_note(p, t); break;
    case USFM_ROLE_NOTE_PART: usfm__on_note_part(p, t); break;
    case USFM_ROLE_ROW: usfm__on_row(p, t); break;
    case USFM_ROLE_CELL: usfm__on_cell(p, t); break;
    case USFM_ROLE_MILESTONE: usfm__on_milestone(p, t); break;
    case USFM_ROLE_SIDEBAR: usfm__on_sidebar(p, t); break;
    case USFM_ROLE_SIDEBAR_END: usfm__on_sidebar_end(p, t); break;
    case USFM_ROLE_PERIPH: usfm__on_periph(p, t); break;
    case USFM_ROLE_FIGURE: usfm__on_figure(p, t); break;
    default:
        /* Unreachable: every generated row has one of the roles above.
         * Release builds fall back to treating the marker as unknown. */
        USFM_ASSERT(0);
        usfm__on_unknown(p, t);
        break;
    }
}

/* The main loop. Bounded: every token consumes at least one input byte,
 * and a pushed-back token is consumed by the next iteration. */
static void usfm__parse(USFM_Parser *p)
{
    USFM_ScanToken t;
    while (!p->failed && usfm__next(p, &t)) {
        if (usfm__top_kind(p) == USFM_AST_MILESTONE) {
            int keep = t.tok.kind == USFM_TOK_ATTRIBUTES ||
                       (t.tok.kind == USFM_TOK_MARKER_END && t.u.name_length == 0) ||
                       (t.tok.kind == USFM_TOK_TEXT && usfm__is_blank(p->ast->input, t.tok.span));
            if (!keep) usfm__close_top(p);
        }
        switch (t.tok.kind) {
        case USFM_TOK_TEXT: usfm__on_text(p, &t); break;
        case USFM_TOK_ARGUMENT: usfm__on_text(p, &t); break;   /* unclaimed */
        case USFM_TOK_ATTRIBUTES: usfm__on_attributes(p, &t); break;
        case USFM_TOK_OPTBREAK: usfm__on_optbreak(p, &t); break;
        case USFM_TOK_MARKER_END: usfm__on_close(p, &t); break;
        case USFM_TOK_MARKER: usfm__on_marker(p, &t); break;
        default: break;
        }
    }
}

static void usfm__finish(USFM_Parser *p)
{
    USFM_Ast *ast = p->ast;
    usfm__trim_last_text(p);
    while (p->depth > 1) usfm__close_implicit(p);
    USFM__N_END(usfm__node_view(ast), 0) = ast->node_count;
    if (ast->chapter_count > 0 && ast->chapters[ast->chapter_count - 1].end_node == USFM_NIL) {
        ast->chapters[ast->chapter_count - 1].end_node = ast->node_count;
    }
    if (ast->verse_count > 0 && ast->verses[ast->verse_count - 1].end_node == USFM_NIL) {
        ast->verses[ast->verse_count - 1].end_node = ast->node_count;
    }
}

/* Cap on the initial node-array estimate (1 << 20 nodes = 16 MiB). */
#define USFM__NODE_ESTIMATE_MAX (1u << 20)

/* Builds the parent column. Returns 0 if it can't be allocated. The
 * parent of i is the nearest of i - 1, its parent, its grandparent ...
 * whose subtree reaches past i: in preorder, i - 1 is either i's parent
 * or a descendant of one of i's earlier siblings. Each step up passes a
 * subtree that ended before i and is never passed again, so the whole
 * pass is O(n). The root's subtree covers every node, so the climb
 * always stops. */
static int usfm__build_parents(USFM_Ast *ast)
{
    USFM__NodeView v = usfm__node_view(ast);
    uint32_t n = ast->node_count, i;
    uint32_t *parents;
    if (ast->parents != NULL) return 1;
    parents = (uint32_t *)usfm__alloc(&ast->alc, (size_t)n * sizeof *parents);
    if (parents == NULL) return 0;
    parents[0] = USFM_NIL;
    for (i = 1; i < n; i++) {
        uint32_t c = i - 1;
        while (USFM__N_END(v, c) <= i) c = parents[c];
        parents[i] = c;
    }
    ast->parents = parents;
    return 1;
}

/* Internal parse options: the seams the tests drive. USFM_Ast_ParseOpts
 * passes NULL, meaning all defaults. */
typedef struct USFM__ParseHooks {
    uint8_t  fast;              /* character-span fast path; 0 is the
                                   reference the tests compare it with */
#if defined(USFM_TEST_SCAN_REFERENCE)
    uint8_t  utf8_reference;    /* check every TEXT, ARGUMENT and ATTRIBUTES
                                   run on its own, with no whole-input
                                   validation: the reference UTF-8
                                   validation is compared with */
#endif
} USFM__ParseHooks;

static USFM_Ast *usfm__parse_opts_impl(const char *input, uint32_t input_length,
                                       const USFM_Config *config, uint32_t flags,
                                       const USFM_Alc *alc_in, USFM_Err *err,
                                       const USFM__ParseHooks *hooks)
{
    const USFM_Alc *alc = usfm__alc_or_default(alc_in);
    USFM_Ast *ast;
    USFM_Parser p;
    const char *text = input != NULL ? input : "";
    uint8_t version = config != NULL ? config->version : (uint8_t)USFM_VERSION_AUTO;
    uint32_t estimate;
    void *grown;

    usfm__set_err(err, USFM_OK, 0);
    if (alc == NULL) {
        usfm__set_err(err, USFM_ERR_NO_ALLOCATOR, 0);
        return NULL;
    }
    if ((input == NULL && input_length > 0) || version > USFM_VERSION_3_1) {
        usfm__set_err(err, USFM_ERR_INVALID_ARG, 0);
        return NULL;
    }
    if (input_length > USFM_INPUT_MAX) {
        usfm__set_err(err, USFM_ERR_INPUT_TOO_LARGE, 0);
        return NULL;
    }
    if (usfm__wide_bom(text, input_length)) {
        usfm__set_err(err, USFM_ERR_UNSUPPORTED_ENCODING, 0);
        return NULL;
    }
    ast = (USFM_Ast *)usfm__alloc(alc, sizeof(USFM_Ast));
    if (ast == NULL) {
        usfm__set_err(err, USFM_ERR_NOMEM, 0);
        return NULL;
    }
    memset(ast, 0, sizeof *ast);
    ast->alc = *alc;
    ast->chapters_sorted = 1;
    ast->verses_sorted = 1;
    if (input_length == 0) {
        text = ""; /* never hand back a caller pointer for an empty input */
    } else if (flags & USFM_PARSE_COPY_INPUT) {
        ast->owned_input = (char *)usfm__alloc(alc, input_length);
        if (ast->owned_input == NULL) {
            USFM_Ast_Free(ast);
            usfm__set_err(err, USFM_ERR_NOMEM, 0);
            return NULL;
        }
        memcpy(ast->owned_input, input, input_length);
        text = ast->owned_input;
    }
    ast->input = text;
    ast->input_length = input_length;

    /* Initial node capacity from the input length: about one node per 6
     * bytes (WEB averages one per 7, so most books never grow). It is
     * allocated at exactly this size, not rounded up to a power of two,
     * and grown x2 only if the tree needs more. The estimate is capped
     * so a huge input never fails on the estimate alone: past the cap,
     * growth allocates only what the tree really needs. */
    estimate = input_length / 6u + 16u;
    if (estimate > USFM__NODE_ESTIMATE_MAX) estimate = USFM__NODE_ESTIMATE_MAX;
    grown = usfm__alloc(alc, (size_t)estimate * USFM__NODE_BYTES);
    if (grown == NULL) {
        USFM_Ast_Free(ast);
        usfm__set_err(err, USFM_ERR_NOMEM, 0);
        return NULL;
    }
    usfm__set_node_block(ast, grown, estimate);

    memset(&p, 0, sizeof p);
    p.ast = ast;
    p.version_auto = version == USFM_VERSION_AUTO;
    p.fast = (uint8_t)(hooks == NULL || hooks->fast != 0);
    p.check_utf8 = (flags & USFM_PARSE_NO_UTF8_CHECK) == 0;
#if defined(USFM_TEST_SCAN_REFERENCE)
    if (hooks != NULL) {
        p.utf8_reference = hooks->utf8_reference;
    }
#endif
#if USFM__UTF8_SIMD
    /* Valid as a whole means every run is valid: bytes outside runs are
     * ASCII (or the UTF-8 BOM) and no sequence contains an ASCII byte. So
     * one SIMD pass replaces the per-run checks; on invalid input every
     * run is still checked, and diagnostics match the scalar build. */
    if (p.check_utf8 && !USFM__UTF8_REFERENCE(&p) && usfm__utf8_valid_simd(text, input_length)) {
        p.check_utf8 = 0;
    }
#else
    /* The same whole-input pass with the scalar validator: one long loop
     * instead of one short loop per run, whose trip counts (run length,
     * 8-byte words, tail bytes) mispredict. */
    if (p.check_utf8 && !USFM__UTF8_REFERENCE(&p) && usfm__utf8_valid_input(text, input_length)) {
        p.check_utf8 = 0;
    }
#endif
    p.version = p.version_auto ? (uint8_t)USFM_VERSION_3_1 : version;
    p.text_node = USFM_NIL;
    usfm__scan_init(&p.scan, text, input_length);
    usfm__open(&p, USFM_AST_BOOK, usfm__span(0, input_length), USFM_M_NONE, 0, 0);
    /* The BOOK span covers the whole input, which would otherwise make
     * every later container stretch to the end of the input on close. */
    p.last_end = 0;
    usfm__parse(&p);
    if (!p.failed) usfm__finish(&p);
    if (p.failed) {
        uint32_t pos = p.scan.position;
        USFM_Ast_Free(ast);
        usfm__set_err(err, USFM_ERR_NOMEM, pos);
        return NULL;
    }
    ast->version = p.version;
    if ((flags & USFM_PARSE_BUILD_PARENTS) && !usfm__build_parents(ast)) {
        USFM_Ast_Free(ast);
        usfm__set_err(err, USFM_ERR_NOMEM, input_length);
        return NULL;
    }
    if (ast->dropped_diagnostics > 0) {
        usfm__set_err(err, USFM_ERR_NOMEM, ast->first_dropped_offset);
    }
    return ast;
}

USFM_API USFM_Ast *USFM_Ast_ParseOpts(const char *input, uint32_t input_length,
                                      const USFM_Config *config, uint32_t flags,
                                      const USFM_Alc *alc_in, USFM_Err *err)
{
    return usfm__parse_opts_impl(input, input_length, config, flags, alc_in, err, NULL);
}

USFM_API USFM_Ast *USFM_Ast_Parse(const char *input, uint32_t input_length,
                                  const USFM_Config *config, USFM_Err *err)
{
    return USFM_Ast_ParseOpts(input, input_length, config, USFM_PARSE_DEFAULT, NULL, err);
}

/* ===== Lookups ===== */

USFM_API uint8_t USFM_Node_GetLevel(const USFM_Node *node) { return USFM_LEVEL(node->level_flags); }
USFM_API uint8_t USFM_Node_GetFlags(const USFM_Node *node) { return USFM_FLAGS(node->level_flags); }
USFM_API int USFM_Node_HasFlags(const USFM_Node *node, uint32_t flags)
{
    return (USFM_FLAGS(node->level_flags) & flags) == flags;
}

USFM_API const char *USFM_Ast_GetInput(const USFM_Ast *ast, uint32_t *length)
{
    if (length) *length = ast ? ast->input_length : 0;
    return ast ? ast->input : NULL;
}

USFM_API const USFM_Diagnostic *USFM_Ast_GetDiagnostics(const USFM_Ast *ast, uint32_t *count)
{
    if (count) *count = ast ? ast->diagnostic_count : 0;
    return ast ? ast->diagnostics : NULL;
}

USFM_API uint32_t USFM_Ast_GetDroppedDiagnosticCount(const USFM_Ast *ast)
{
    return ast ? ast->dropped_diagnostics : 0;
}

/* ===== Reading nodes ===== */

USFM_API uint32_t USFM_Ast_GetNodeCount(const USFM_Ast *ast)
{
    return ast ? ast->node_count : 0;
}

USFM_API USFM_Node USFM_Ast_GetNode(const USFM_Ast *ast, uint32_t i)
{
    USFM_Node n;
    USFM__NodeView v;
    memset(&n, 0, sizeof n);
    if (ast == NULL || i >= ast->node_count) return n;
    v = usfm__node_view(ast);
    n.span = USFM__N_SPAN(v, i);
    n.end = USFM__N_END(v, i);
    n.marker = USFM__N_MARKER(v, i);
    n.kind = USFM__N_KIND(v, i);
    n.level_flags = USFM__N_FLAGS(v, i);
    return n;
}

USFM_API uint8_t USFM_Ast_GetNodeKind(const USFM_Ast *ast, uint32_t i)
{
    return ast && i < ast->node_count ? USFM__N_KIND(usfm__node_view(ast), i) : 0;
}

USFM_API USFM_Marker USFM_Ast_GetNodeMarker(const USFM_Ast *ast, uint32_t i)
{
    return ast && i < ast->node_count ? USFM__N_MARKER(usfm__node_view(ast), i) : 0;
}

USFM_API uint8_t USFM_Ast_GetNodeLevelFlags(const USFM_Ast *ast, uint32_t i)
{
    return ast && i < ast->node_count ? USFM__N_FLAGS(usfm__node_view(ast), i) : 0;
}

USFM_API USFM_Span USFM_Ast_GetNodeSpan(const USFM_Ast *ast, uint32_t i)
{
    return ast && i < ast->node_count ? USFM__N_SPAN(usfm__node_view(ast), i) : usfm__span(0, 0);
}

USFM_API uint32_t USFM_Ast_GetNodeEnd(const USFM_Ast *ast, uint32_t i)
{
    return ast && i < ast->node_count ? USFM__N_END(usfm__node_view(ast), i) : 0;
}

USFM_API uint32_t USFM_Node_GetParent(const USFM_Ast *ast, uint32_t i)
{
    USFM__NodeView v;
    uint32_t c;
    if (ast == NULL || i >= ast->node_count) return USFM_NIL;
    /* The AST is const to callers; the column is a cache it owns. */
    if (ast->parents != NULL || usfm__build_parents((USFM_Ast *)ast)) {
        return ast->parents[i];
    }
    /* No memory for the column: the parent is the nearest earlier node
     * whose subtree reaches past i (O(i)). */
    v = usfm__node_view(ast);
    for (c = i; c > 0; c--) {
        if (USFM__N_END(v, c - 1) > i) return c - 1;
    }
    return USFM_NIL;
}

USFM_API uint32_t USFM_Node_GetFirstChild(const USFM_Ast *ast, uint32_t i)
{
    if (ast == NULL || i >= ast->node_count) return USFM_NIL;
    return i + 1 < USFM__N_END(usfm__node_view(ast), i) ? i + 1 : USFM_NIL;
}

USFM_API uint32_t USFM_Node_GetNextSibling(const USFM_Ast *ast, uint32_t i)
{
    USFM__NodeView v;
    uint32_t parent, next;
    if (ast == NULL || i >= ast->node_count) return USFM_NIL;
    parent = USFM_Node_GetParent(ast, i);
    if (parent == USFM_NIL) return USFM_NIL;
    v = usfm__node_view(ast);
    next = USFM__N_END(v, i);
    return next < USFM__N_END(v, parent) ? next : USFM_NIL;
}

USFM_API const char *USFM_Node_GetText(const USFM_Ast *ast, uint32_t i, uint32_t *length)
{
    USFM_Span span;
    if (ast == NULL || i >= ast->node_count) {
        if (length) *length = 0;
        return NULL;
    }
    span = USFM__N_SPAN(usfm__node_view(ast), i);
    if (length) *length = span.length;
    return ast->input + span.offset;
}

USFM_API const USFM_ChapterEntry *USFM_Ast_GetChapters(const USFM_Ast *ast, uint32_t *count)
{
    if (count) *count = ast ? ast->chapter_count : 0;
    return ast ? ast->chapters : NULL;
}

USFM_API const USFM_VerseEntry *USFM_Ast_GetVerses(const USFM_Ast *ast, uint32_t *count)
{
    if (count) *count = ast ? ast->verse_count : 0;
    return ast ? ast->verses : NULL;
}

USFM_API uint32_t USFM_Ast_GetMaxChapterNumber(const USFM_Ast *ast)
{
    return ast ? ast->max_chapter : 0;
}

USFM_API const char *USFM_Ast_GetBookCode(const USFM_Ast *ast)
{
    return ast ? ast->book_code : "";
}

USFM_API uint8_t USFM_Ast_GetVersion(const USFM_Ast *ast)
{
    return ast ? ast->version : (uint8_t)USFM_VERSION_AUTO;
}

static uint32_t usfm__find_chapter_index(const USFM_Ast *ast, uint16_t number)
{
    uint32_t lo = 0, hi = ast->chapter_count, i;
    if (ast->chapters_sorted) {
        /* Bounded: the range halves each pass. */
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2u;
            if (ast->chapters[mid].number < number) lo = mid + 1;
            else hi = mid;
        }
        return (lo < ast->chapter_count && ast->chapters[lo].number == number) ? lo : USFM_NIL;
    }
    /* Bounded by chapter_count. */
    for (i = 0; i < ast->chapter_count; i++) {
        if (ast->chapters[i].number == number) return i;
    }
    return USFM_NIL;
}

USFM_API uint32_t USFM_Ast_FindChapter(const USFM_Ast *ast, uint16_t chapter,
                                       USFM_ChapterEntry *out)
{
    uint32_t index;
    if (ast == NULL) return USFM_NIL;
    index = usfm__find_chapter_index(ast, chapter);
    if (index == USFM_NIL) return USFM_NIL;
    if (out) *out = ast->chapters[index];
    return ast->chapters[index].node;
}

USFM_API uint32_t USFM_Ast_FindVerse(const USFM_Ast *ast, uint16_t chapter, uint16_t verse,
                                     USFM_VerseEntry *out)
{
    uint32_t ci, first, end, i, found = USFM_NIL;
    if (ast == NULL) return USFM_NIL;
    ci = usfm__find_chapter_index(ast, chapter);
    if (ci == USFM_NIL) return USFM_NIL;
    first = ast->chapters[ci].first_verse;
    end = first + ast->chapters[ci].verse_count;
    if (ast->verses_sorted) {
        /* Lower bound: the first entry whose verse_last >= verse (this
         * is the first segment of a split verse), then check its start.
         * Bounded: the range halves each pass. */
        uint32_t lo = first, hi = end;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2u;
            if (ast->verses[mid].ref.verse_last < verse) lo = mid + 1;
            else hi = mid;
        }
        if (lo < end && ast->verses[lo].ref.verse_first <= verse) found = lo;
    } else {
        /* Bounded by verse_count. */
        for (i = first; i < end; i++) {
            if (ast->verses[i].ref.verse_first <= verse && verse <= ast->verses[i].ref.verse_last) {
                found = i;
                break;
            }
        }
    }
    if (found == USFM_NIL) return USFM_NIL;
    if (out) *out = ast->verses[found];
    return ast->verses[found].node;
}

/* ===== Iterators ===== */

USFM_API void USFM_ChapterIter_Init(USFM_ChapterIter *it, const USFM_Ast *ast)
{
    it->ast = ast;
    it->position = 0;
    it->end = ast ? ast->chapter_count : 0;
}

USFM_API int USFM_ChapterIter_Next(USFM_ChapterIter *it, USFM_ChapterEntry *chapter)
{
    if (it->ast == NULL || it->position >= it->end) return 0;
    *chapter = it->ast->chapters[it->position++];
    return 1;
}

USFM_API void USFM_ChapterVerseIter_Init(USFM_ChapterVerseIter *it, const USFM_Ast *ast,
                                         const USFM_ChapterEntry *chapter)
{
    it->ast = ast;
    it->position = 0;
    it->end = 0;
    if (ast == NULL || chapter == NULL) return;
    it->position = chapter->first_verse;
    it->end = chapter->first_verse + chapter->verse_count;
    if (it->end > ast->verse_count) it->end = ast->verse_count;
}

USFM_API int USFM_ChapterVerseIter_Next(USFM_ChapterVerseIter *it, USFM_VerseEntry *verse)
{
    if (it->ast == NULL || it->position >= it->end) return 0;
    *verse = it->ast->verses[it->position++];
    return 1;
}

/* Spans that sit inside a paragraph-level node (PARA, HEADER, CELL).
 * Nothing above a paragraph-level node is a span or a PARA: the parser
 * opens paragraphs, tables and headers only directly in a block (BOOK,
 * SIDEBAR or PERIPHERAL). */
static int usfm__is_inline_span(uint8_t kind)
{
    return kind == USFM_AST_CHAR || kind == USFM_AST_NOTE || kind == USFM_AST_FIGURE ||
           kind == USFM_AST_MILESTONE;
}

USFM_API void USFM_VerseIter_Init(USFM_VerseIter *it, const USFM_Ast *ast,
                                  const USFM_VerseEntry *entry, uint32_t flags)
{
    USFM__NodeView v;
    uint32_t verse, j, n = 0;
    it->ast = ast;
    it->flags = flags;
    it->position = 0;
    it->end = 0;
    it->depth = 0;
    if (ast == NULL || entry == NULL || entry->node >= ast->node_count) return;
    v = usfm__node_view(ast);
    verse = entry->node;
    it->position = USFM__N_END(v, verse);   /* skip VERSE + ARGUMENT */
    it->end = entry->end_node <= ast->node_count ? entry->end_node : ast->node_count;
    /* The verse's open containers, found without parents: a node before
     * the verse is its ancestor exactly when its subtree reaches past
     * it. Collected innermost first, up to the first that is not an
     * inline span (its paragraph); the ancestors above that are blocks,
     * which no item reports. Costs the nodes between the paragraph's
     * start and the verse. */
    for (j = verse; j > 0 && n < USFM_STACK_DEPTH; j--) {
        if (USFM__N_END(v, j - 1) > verse) {
            it->stack[n++] = j - 1;
            if (!usfm__is_inline_span(USFM__N_KIND(v, j - 1))) break;
        }
    }
    /* Outermost first. */
    for (j = 0; j < n / 2; j++) {
        uint32_t t = it->stack[j];
        it->stack[j] = it->stack[n - 1 - j];
        it->stack[n - 1 - j] = t;
    }
    it->depth = n;
}

/* Fills item for node, whose open containers are it->stack. */
static void usfm__verse_item(const USFM_VerseIter *it, USFM__NodeView v, uint32_t node,
                             uint8_t kind, USFM_VerseItem *item)
{
    uint32_t d;
    memset(item, 0, sizeof *item);
    item->kind = kind;
    item->node = node;
    item->para = kind == USFM_VITEM_PARA_BREAK ? node : USFM_NIL;
    item->style = USFM_NIL;
    item->text = (kind == USFM_VITEM_TEXT || kind == USFM_VITEM_OPTBREAK)
                     ? USFM__N_SPAN(v, node) : usfm__span(USFM__N_SPAN_OFF(v, node), 0);
    for (d = it->depth; d > 0; d--) {          /* innermost first */
        uint32_t a = it->stack[d - 1];
        uint8_t k = USFM__N_KIND(v, a);
        if (k == USFM_AST_CHAR && item->style == USFM_NIL) item->style = a;
        if (k == USFM_AST_NOTE) item->in_note = 1;
        if (k == USFM_AST_PARA && item->para == USFM_NIL) item->para = a;
    }
}

/* Steps into node i: the walk goes on at i + 1, inside it. */
static void usfm__verse_enter(USFM_VerseIter *it, USFM__NodeView v, uint32_t i)
{
    it->position = i + 1;
    if (USFM__N_END(v, i) > i + 1) {
        USFM_ASSERT(it->depth < USFM_STACK_DEPTH);
        if (it->depth < USFM_STACK_DEPTH) it->stack[it->depth++] = i;
    }
}

USFM_API int USFM_VerseIter_Next(USFM_VerseIter *it, USFM_VerseItem *item)
{
    const USFM_Ast *ast = it->ast;
    USFM__NodeView v;
    if (ast == NULL) return 0;
    v = usfm__node_view(ast);
    /* Bounded: position strictly increases and never passes end. */
    while (it->position < it->end) {
        uint32_t i = it->position;
        uint32_t end = USFM__N_END(v, i);
        uint32_t skip_to = end < it->end ? end : it->end;
        /* Leave the containers that ended before i. */
        while (it->depth > 0 && USFM__N_END(v, it->stack[it->depth - 1]) <= i) it->depth--;
        switch (USFM__N_KIND(v, i)) {
        case USFM_AST_TEXT:
            it->position = i + 1;
            usfm__verse_item(it, v, i, USFM_VITEM_TEXT, item);
            return 1;
        case USFM_AST_OPTBREAK:
            it->position = i + 1;
            usfm__verse_item(it, v, i, USFM_VITEM_OPTBREAK, item);
            return 1;
        case USFM_AST_NOTE:
            /* The item first: the note is not its own ancestor. */
            if (it->flags & USFM_VI_REPORT_NOTES) usfm__verse_item(it, v, i, USFM_VITEM_NOTE, item);
            if (it->flags & USFM_VI_INCLUDE_NOTES) usfm__verse_enter(it, v, i);
            else it->position = skip_to;
            if (it->flags & USFM_VI_REPORT_NOTES) return 1;
            break;
        case USFM_AST_PARA:
            if ((USFM__N_FLAGS(v, i) & USFM_NF_HEADING) && !(it->flags & USFM_VI_INCLUDE_HEADINGS)) {
                it->position = skip_to;
                break;
            }
            if (it->flags & USFM_VI_REPORT_BREAKS) usfm__verse_item(it, v, i, USFM_VITEM_PARA_BREAK, item);
            usfm__verse_enter(it, v, i);
            if (it->flags & USFM_VI_REPORT_BREAKS) return 1;
            break;
        default:                        /* containers: step in; leaves:
                                           ARGUMENT / ATTRIBUTES skipped */
            usfm__verse_enter(it, v, i);
            break;
        }
    }
    return 0;
}

#endif /* USFM_CODEGEN_BOOTSTRAP */
#endif /* USFM_IMPLEMENTATION_INCLUDED */
#endif /* USFM_IMPLEMENTATION */
