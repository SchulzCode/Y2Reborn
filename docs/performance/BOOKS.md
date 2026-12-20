# E01 · Trace a chapter selection

[Issue #192](https://github.com/SchulzCode/Y2Linux/issues/192) concerns a book with many individual files. Keep this separate from parsing chapter atoms inside one M4B.

1. Reproduce the 600, 1,040 and 1,600 file examples with synthetic tracks. Match storage, skin, cover and input trace. Compare a currently playing book and a different book.
2. Count calls and elapsed time per input for [Screen::Book rows](../../crates/reborn-ui/src/rows.rs) and [page_rows, listening and book_page](../../crates/reborn-ui/src/views_books.rs). The full row path iterates chapters. The drawing path can request a subset. Determine which runs during a turn.
3. Compare newly arrived marks from [receive_chapters](../../app/reborn/src/books.rs) with a settled book. Log selection key, part, start time and visible window after each step.
4. Replay a fixed trace and one trace following [measured detent timing](../ui/REBORN-WHEEL-CADENCE.md). Separate gaps already present in input from delay after receipt. Use the [shared measurement protocol](https://github.com/SchulzCode/Y2Linux/blob/main/docs/PERFORMANCE_PLAN.md) for comparison.
5. Reject a faster result if Continue, Start Over or selecting the last chapter opens a different position. Attach run summaries and the exact revisions to the report.
