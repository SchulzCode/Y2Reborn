# Player decisions

| ID | Status | Reason and trade-off | Review trigger |
|---|---|---|---|
| P01 | Existing | [Linux owns shared records](../../AGENTS.md). The copy simplifies builds and needs synchronization. | A reader or compatibility test fails |
| P02 | Existing | [Native screens and skins](../ui/REBORN-PRODUCT-UI-V4.md) support distinct layouts. Both need preview checks. | A shared interaction breaks on one layout |
| P03 | Proposed | [Measure chapter paths](../performance/BOOKS.md) before caching. Extra memory and stale marks can outweigh saved work. | E01 identifies the dominant cost |

For an accepted change add a date, evidence, alternatives, trade-off and a review trigger. Keep the old entry and link the successor.
