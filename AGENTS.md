# Y2Reborn working rules

## Start and finish a change

Read [STATUS.md](STATUS.md) and the linked task. Check both revisions and the original issue, then read the affected module and its tests. Treat historical notes as evidence for their recorded build. Keep each change focused.

Before review, link the task and reproduction, record checks and remaining device work, and update the affected guide. Replace the next action in STATUS.md when it changes. Keep raw diagnostic captures private. Check documentation from the parent directory with `python3 Y2Linux/tools/development/check-docs.py`.

## Existing engineering rules

Write code to [the coding standard](https://github.com/SchulzCode/Y2Linux/blob/main/docs/CODING-STANDARD.md)
(Y2Linux `docs/CODING-STANDARD.md`; it covers Reborn and the platform alike). Before a commit: `cargo fmt --all`,
`cargo clippy --workspace --all-targets` without a warning, `cargo test --workspace` without a failure, then Y2Linux's
`tools/development/platform-gate.sh`, which runs Reborn's contract test and the code-quality ratchet over Reborn.

Records from the platform are read in their `y2p-contract` types; the contract crate is edited in Y2Linux only and
copied here with `release.py sync-contract`.

Preserve the existing configured Git author/committer identity. Do not modify identity settings or add model
attribution.
