static const char *iter_doc =
    "\\c 1\n\\p\n\\v 1 a\n\\v 2 b \\f + \\ft n\\f* c\n\\s1 H\n\\p\n\\v 3 d\n"
    "\\c 2\n\\p\n\\v 1 e\n";

/* Concatenates the TEXT items of verse (chapter, verse) under flags. */
static void verse_text(const USFM_Ast *ast, uint16_t chapter, uint16_t verse,
                       uint32_t flags, char *out, size_t cap)
{
    USFM_VerseEntry entry;
    USFM_VerseIter it;
    USFM_VerseItem item;
    uint32_t input_length;
    const char *input = USFM_Ast_GetInput(ast, &input_length);
    size_t len = 0;
    out[0] = '\0';
    if (USFM_Ast_FindVerse(ast, chapter, verse, &entry) == USFM_NIL) return;
    USFM_VerseIter_Init(&it, ast, &entry, flags);
    while (USFM_VerseIter_Next(&it, &item)) {
        if (item.kind != USFM_VITEM_TEXT) continue;
        if (len + item.text.length + 1 > cap) break;
        memcpy(out + len, input + item.text.offset, item.text.length);
        len += item.text.length;
        out[len] = '\0';
    }
}

static void test_find_chapter_and_verse(void)
{
    USFM_Ast *ast = parse_with_version(iter_doc, USFM_VERSION_AUTO);
    USFM_ChapterEntry chapter;
    USFM_VerseEntry verse;
    CHECK(USFM_Ast_FindChapter(ast, 2, &chapter) != USFM_NIL);
    CHECK_EQ(chapter.number, 2);
    CHECK_EQ(USFM_Ast_GetNode(ast, chapter.node).kind, USFM_AST_CHAPTER);
    CHECK_EQ(USFM_Ast_FindChapter(ast, 3, &chapter), USFM_NIL);
    CHECK(USFM_Ast_FindVerse(ast, 1, 2, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 2);
    CHECK_EQ(USFM_Ast_FindVerse(ast, 1, 9, &verse), USFM_NIL);
    CHECK_EQ(USFM_Ast_FindVerse(ast, 5, 1, &verse), USFM_NIL);
    USFM_Ast_Free(ast);
}

static void test_find_verse_in_range(void)
{
    USFM_Ast *ast = parse_with_version("\\c 1\n\\p \\v 1 a \\v 2-4 b \\v 5 c", USFM_VERSION_AUTO);
    USFM_VerseEntry verse;
    CHECK(USFM_Ast_FindVerse(ast, 1, 3, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 2);
    CHECK_EQ(verse.ref.verse_last, 4);
    CHECK(USFM_Ast_FindVerse(ast, 1, 5, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 5);
    USFM_Ast_Free(ast);
}

static void test_find_unsorted_and_repeated_chapters(void)
{
    USFM_Ast *ast = parse_with_version("\\c 2\n\\c 1\n\\c 1\n", USFM_VERSION_AUTO);
    USFM_ChapterEntry chapter;
    uint32_t count;
    const USFM_ChapterEntry *chapters = USFM_Ast_GetChapters(ast, &count);
    CHECK_EQ(count, 3);
    CHECK_EQ(USFM_Ast_FindChapter(ast, 1, &chapter), chapters[1].node);
    CHECK_EQ(USFM_Ast_FindChapter(ast, 2, &chapter), chapters[0].node);
    USFM_Ast_Free(ast);
}

static void test_verse_iterator_flags(void)
{
    USFM_Ast *ast = parse_with_version(iter_doc, USFM_VERSION_AUTO);
    char text[256];
    verse_text(ast, 1, 1, 0, text, sizeof text);
    CHECK_STR(text, "a");
    verse_text(ast, 1, 2, 0, text, sizeof text);
    CHECK_STR(text, "b  c");
    verse_text(ast, 1, 2, USFM_VI_INCLUDE_NOTES, text, sizeof text);
    CHECK_STR(text, "b n c");
    verse_text(ast, 1, 2, USFM_VI_INCLUDE_HEADINGS, text, sizeof text);
    CHECK_STR(text, "b  cH");
    verse_text(ast, 1, 3, 0, text, sizeof text);
    CHECK_STR(text, "d");
    verse_text(ast, 2, 1, 0, text, sizeof text);
    CHECK_STR(text, "e");
    USFM_Ast_Free(ast);
}

static void test_verse_iterator_items(void)
{
    USFM_Ast *ast = parse_with_version(iter_doc, USFM_VERSION_AUTO);
    USFM_VerseEntry entry;
    USFM_VerseIter it;
    USFM_VerseItem item;
    uint32_t texts = 0, notes = 0, breaks = 0;
    USFM_Ast_FindVerse(ast, 1, 2, &entry);
    USFM_VerseIter_Init(&it, ast, &entry,
                        USFM_VI_REPORT_NOTES | USFM_VI_REPORT_BREAKS | USFM_VI_INCLUDE_NOTES);
    while (USFM_VerseIter_Next(&it, &item)) {
        if (item.kind == USFM_VITEM_TEXT) {
            texts++;
            CHECK(item.para != USFM_NIL);
            CHECK_EQ(USFM_Ast_GetNode(ast, item.para).kind, USFM_AST_PARA);
            if (item.in_note) {
                CHECK(item.style != USFM_NIL);
                CHECK_EQ(USFM_Ast_GetNode(ast, item.style).marker, USFM_M_FT);
            }
        } else if (item.kind == USFM_VITEM_NOTE) {
            notes++;
            CHECK_EQ(USFM_Ast_GetNode(ast, item.node).kind, USFM_AST_NOTE);
        } else if (item.kind == USFM_VITEM_PARA_BREAK) {
            breaks++;
        }
    }
    CHECK_EQ(texts, 3);         /* "b ", "n", " c" */
    CHECK_EQ(notes, 1);
    CHECK_EQ(breaks, 1);        /* the \p before verse 3; \s1 is skipped */
    USFM_Ast_Free(ast);
}

static void test_chapter_iterators(void)
{
    USFM_Ast *ast = parse_with_version(iter_doc, USFM_VERSION_AUTO);
    USFM_ChapterIter chapters;
    USFM_ChapterEntry chapter;
    uint32_t chapter_count = 0, verse_counts[2] = {0, 0};
    USFM_ChapterIter_Init(&chapters, ast);
    while (USFM_ChapterIter_Next(&chapters, &chapter)) {
        USFM_ChapterVerseIter verses;
        USFM_VerseEntry verse;
        USFM_ChapterVerseIter_Init(&verses, ast, &chapter);
        while (USFM_ChapterVerseIter_Next(&verses, &verse)) {
            CHECK_EQ(verse.ref.chapter, chapter.number);
            if (chapter_count < 2) verse_counts[chapter_count]++;
        }
        chapter_count++;
    }
    CHECK_EQ(chapter_count, 2);
    CHECK_EQ(verse_counts[0], 3);
    CHECK_EQ(verse_counts[1], 1);
    USFM_Ast_Free(ast);
}

static void test_find_verse_segments_and_overlap(void)
{
    USFM_Ast *ast = parse_with_version("\\c 1\n\\p \\v 3a a \\v 3b b \\v 4 c", USFM_VERSION_AUTO);
    USFM_VerseEntry verse;
    CHECK(USFM_Ast_FindVerse(ast, 1, 3, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.segment_first, 1);
    CHECK(USFM_Ast_FindVerse(ast, 1, 4, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 4);
    USFM_Ast_Free(ast);
    /* Unsorted chapter: the linear path returns the first containing entry. */
    ast = parse_with_version("\\c 1\n\\p \\v 1-5 a \\v 3 b", USFM_VERSION_AUTO);
    CHECK(USFM_Ast_FindVerse(ast, 1, 4, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 1);
    CHECK_EQ(verse.ref.verse_last, 5);
    USFM_Ast_Free(ast);
}

static void test_find_verse_reversed_range(void)
{
    USFM_Ast *ast = parse_with_version("\\c 1\n\\p \\v 3-6 a \\v 7-4 b \\v 8 c", USFM_VERSION_AUTO);
    USFM_VerseEntry verse;
    CHECK(USFM_Ast_FindVerse(ast, 1, 5, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 3);
    CHECK(USFM_Ast_FindVerse(ast, 1, 8, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.verse_first, 8);
    USFM_Ast_Free(ast);
}

static void test_last_verse_ends_at_periph(void)
{
    USFM_Ast *ast = parse_with_version(
        "\\id GEN\n\\c 1\n\\p \\v 1 a\n\\periph X\n\\p peripheral text", USFM_VERSION_AUTO);
    char text[256];
    uint32_t count;
    const USFM_ChapterEntry *chapters = USFM_Ast_GetChapters(ast, &count);
    verse_text(ast, 1, 1, 0, text, sizeof text);
    CHECK_STR(text, "a");
    CHECK_EQ(USFM_Ast_GetNode(ast, chapters[0].end_node).kind, USFM_AST_PERIPHERAL);
    CHECK_EQ(check_ast(ast), 0);
    USFM_Ast_Free(ast);
}

/* After \id or \periph no chapter is open: a verse there belongs to no
 * chapter, exactly like a verse before the first \c. */
static void test_verse_after_division_is_chapterless(void)
{
    static const char *docs[2] = {
        "\\id GEN\n\\c 1\n\\p \\v 1 a\n\\id EXO\n\\p \\v 1 b",
        "\\id GEN\n\\c 1\n\\p \\v 1 a\n\\periph X\n\\p \\v 1 b"
    };
    int d;
    for (d = 0; d < 2; d++) {
        USFM_Ast *ast = parse_with_version(docs[d], USFM_VERSION_AUTO);
        uint32_t chapter_count, verse_count, diag_count;
        const USFM_ChapterEntry *chapters = USFM_Ast_GetChapters(ast, &chapter_count);
        const USFM_VerseEntry *verses = USFM_Ast_GetVerses(ast, &verse_count);
        const USFM_Diagnostic *diags = USFM_Ast_GetDiagnostics(ast, &diag_count);
        CHECK_EQ(chapter_count, 1);
        CHECK_EQ(chapters[0].verse_count, 1);
        CHECK_EQ(verse_count, 2);
        CHECK_EQ(verses[0].ref.chapter, 1);
        CHECK_EQ(verses[1].ref.chapter, 0);
        CHECK_EQ(diag_count, 1);
        if (diag_count == 1) CHECK_EQ(diags[0].code, USFM_DIAGNOSTIC_VERSE_BEFORE_CHAPTER);
        CHECK_EQ(check_ast(ast), 0);
        USFM_Ast_Free(ast);
    }
    /* A \c after the division opens a chapter again. */
    {
        USFM_Ast *ast = parse_with_version("\\id GEN\n\\c 1\n\\p \\v 1 a\n\\id EXO\n\\c 1\n\\p \\v 1 b",
                                           USFM_VERSION_AUTO);
        uint32_t verse_count, diag_count;
        const USFM_VerseEntry *verses = USFM_Ast_GetVerses(ast, &verse_count);
        USFM_Ast_GetDiagnostics(ast, &diag_count);
        CHECK_EQ(verse_count, 2);
        if (verse_count == 2) CHECK_EQ(verses[1].ref.chapter, 1);
        CHECK_EQ(diag_count, 0);
        USFM_Ast_Free(ast);
    }
}

/* Parent, first child, next sibling and text on a small tree:
 *     0 BOOK
 *     1   PARA p
 *     2     TEXT "a "
 *     3     CHAR w
 *     4       TEXT "b"
 *     5     TEXT " c"
 */
static void test_node_structure(void)
{
    static const char doc[] = "\\p a \\w b\\w* c";
    USFM_Ast *ast = parse_with_version(doc, USFM_VERSION_AUTO);
    uint32_t count = USFM_Ast_GetNodeCount(ast), length = 7;
    const char *text;
    CHECK_EQ(count, 6);
    if (count != 6) { USFM_Ast_Free(ast); return; }
    CHECK_EQ(USFM_Ast_GetNodeKind(ast, 3), USFM_AST_CHAR);
    CHECK_EQ(USFM_Node_GetParent(ast, 0), USFM_NIL);
    CHECK_EQ(USFM_Node_GetParent(ast, 4), 3);
    CHECK_EQ(USFM_Node_GetParent(ast, 5), 1);
    CHECK_EQ(USFM_Node_GetFirstChild(ast, 0), 1);
    CHECK_EQ(USFM_Node_GetFirstChild(ast, 3), 4);
    CHECK_EQ(USFM_Node_GetFirstChild(ast, 2), USFM_NIL);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, 0), USFM_NIL);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, 1), USFM_NIL);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, 2), 3);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, 3), 5);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, 4), USFM_NIL);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, 5), USFM_NIL);
    text = USFM_Node_GetText(ast, 3, &length);
    CHECK(text != NULL && length == 7 && memcmp(text, "\\w b\\w*", 7) == 0);
    /* Out of range. */
    CHECK_EQ(USFM_Ast_GetNode(ast, count).kind, 0);
    CHECK_EQ(USFM_Ast_GetNodeSpan(ast, count).length, 0);
    CHECK_EQ(USFM_Node_GetParent(ast, count), USFM_NIL);
    CHECK_EQ(USFM_Node_GetFirstChild(ast, count), USFM_NIL);
    CHECK_EQ(USFM_Node_GetNextSibling(ast, count), USFM_NIL);
    CHECK(USFM_Node_GetText(ast, count, &length) == NULL);
    CHECK_EQ(length, 0);
    CHECK_EQ(check_ast(ast), 0);
    USFM_Ast_Free(ast);
}

/* Spans nested to the depth limit after a verse: every TEXT item still
 * reports its innermost span and its paragraph, so the iterator's
 * stack holds the deepest nesting the parser builds. */
static void test_verse_iterator_deep_nesting(void)
{
    char doc[16 + 62 * 6];
    size_t len = 0;
    uint32_t i, texts = 0, wrong = 0;
    USFM_Ast *ast;
    USFM_VerseEntry entry;
    USFM_VerseIter it;
    USFM_VerseItem item;
    memcpy(doc, "\\c 1\n\\p \\v 1 ", 13);
    len = 13;
    for (i = 0; i < 62; i++) {          /* BOOK + PARA + 62 spans = 64 */
        memcpy(doc + len, "\\+w x", 5);
        len += 5;
    }
    doc[len] = '\0';
    ast = parse_with_version(doc, USFM_VERSION_AUTO);
    CHECK(ast != NULL && USFM_Ast_FindVerse(ast, 1, 1, &entry) != USFM_NIL);
    if (ast == NULL) return;
    USFM_VerseIter_Init(&it, ast, &entry, 0);
    while (USFM_VerseIter_Next(&it, &item)) {
        texts++;
        wrong += item.para != USFM_Node_GetParent(ast, entry.node);
        wrong += item.style != USFM_Node_GetParent(ast, item.node);
        wrong += USFM_Ast_GetNodeKind(ast, item.style) != USFM_AST_CHAR;
    }
    CHECK_EQ(texts, 62);
    CHECK_EQ(wrong, 0);
    USFM_Ast_Free(ast);
}

/* The NULL rules documented in usfm.h. */
static void test_null_ast_is_accepted(void)
{
    USFM_ChapterIter chapters;
    USFM_ChapterVerseIter chapter_verses;
    USFM_VerseIter verses;
    USFM_ChapterEntry chapter;
    USFM_VerseEntry verse;
    USFM_VerseItem item;
    uint32_t count = 7;
    CHECK(USFM_Ast_GetInput(NULL, &count) == NULL);
    CHECK_EQ(count, 0);
    CHECK_EQ(USFM_Ast_GetNodeCount(NULL), 0);
    CHECK_EQ(USFM_Ast_GetNode(NULL, 0).kind, 0);
    CHECK_EQ(USFM_Ast_GetNodeKind(NULL, 0), 0);
    CHECK_EQ(USFM_Ast_GetNodeEnd(NULL, 0), 0);
    CHECK_EQ(USFM_Node_GetParent(NULL, 0), USFM_NIL);
    CHECK_EQ(USFM_Node_GetFirstChild(NULL, 0), USFM_NIL);
    CHECK_EQ(USFM_Node_GetNextSibling(NULL, 0), USFM_NIL);
    CHECK(USFM_Node_GetText(NULL, 0, &count) == NULL);
    CHECK_EQ(count, 0);
    count = 7;
    CHECK(USFM_Ast_GetChapters(NULL, &count) == NULL);
    CHECK(USFM_Ast_GetVerses(NULL, &count) == NULL);
    CHECK(USFM_Ast_GetDiagnostics(NULL, &count) == NULL);
    CHECK_EQ(USFM_Ast_GetDroppedDiagnosticCount(NULL), 0);
    CHECK_EQ(USFM_Ast_GetMaxChapterNumber(NULL), 0);
    CHECK_STR(USFM_Ast_GetBookCode(NULL), "");
    CHECK_EQ(USFM_Ast_GetVersion(NULL), USFM_VERSION_AUTO);
    CHECK_EQ(USFM_Ast_FindChapter(NULL, 1, &chapter), USFM_NIL);
    CHECK_EQ(USFM_Ast_FindVerse(NULL, 1, 1, &verse), USFM_NIL);
    USFM_ChapterIter_Init(&chapters, NULL);
    CHECK_EQ(USFM_ChapterIter_Next(&chapters, &chapter), 0);
    USFM_ChapterVerseIter_Init(&chapter_verses, NULL, NULL);
    CHECK_EQ(USFM_ChapterVerseIter_Next(&chapter_verses, &verse), 0);
    USFM_VerseIter_Init(&verses, NULL, NULL, 0);
    CHECK_EQ(USFM_VerseIter_Next(&verses, &item), 0);
    USFM_Ast_Free(NULL);
}

/* A \c with an invalid number is chapter 0, and FindChapter(0) finds it. */
static void test_find_chapter_zero(void)
{
    USFM_Ast *ast = parse_with_version("\\c x\n\\p \\v 1 a\n\\c 2\n\\p \\v 1 b",
                                       USFM_VERSION_AUTO);
    USFM_ChapterEntry chapter;
    USFM_VerseEntry verse;
    CHECK(USFM_Ast_FindChapter(ast, 0, &chapter) != USFM_NIL);
    CHECK_EQ(chapter.number, 0);
    CHECK_EQ(chapter.verse_count, 1);
    CHECK(USFM_Ast_FindVerse(ast, 0, 1, &verse) != USFM_NIL);
    CHECK_EQ(verse.ref.chapter, 0);
    USFM_Ast_Free(ast);
}

static void run_iter_tests(void)
{
    RUN(test_find_chapter_and_verse);
    RUN(test_find_verse_in_range);
    RUN(test_find_verse_segments_and_overlap);
    RUN(test_find_unsorted_and_repeated_chapters);
    RUN(test_verse_iterator_flags);
    RUN(test_verse_iterator_items);
    RUN(test_chapter_iterators);
    RUN(test_find_verse_reversed_range);
    RUN(test_last_verse_ends_at_periph);
    RUN(test_verse_after_division_is_chapterless);
    RUN(test_node_structure);
    RUN(test_verse_iterator_deep_nesting);
    RUN(test_null_ast_is_accepted);
    RUN(test_find_chapter_zero);
}
