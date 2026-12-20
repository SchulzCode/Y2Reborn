# Reborn maintainer handoff

**First check** · Match [the release](https://github.com/SchulzCode/Y2Linux/releases/latest) to both repositories' baseline tags. [Cargo.toml](Cargo.toml) describes this source tree. Read the corresponding Linux validation report before claiming hardware coverage.

| Work | First action | Evidence |
|---|---|---|
| C01 · Preparing storage | Compare last boot stage with Linux before changing any UI string | [Reborn #307](https://github.com/SchulzCode/Y2Reborn/issues/307) and [Linux #187](https://github.com/SchulzCode/Y2Linux/issues/187) |
| E01 · Long books | Compare stopped and playing states on the same book | [Linux #192](https://github.com/SchulzCode/Y2Linux/issues/192) · [Local protocol](docs/performance/BOOKS.md) |
| D01 · Startup | Trace ownership and event ordering before moving code | [Runtime guide](ARCHITECTURE.md) |

Use [the joint plan](https://github.com/SchulzCode/Y2Linux/blob/main/ROADMAP.md) and [backlog](https://github.com/SchulzCode/Y2Linux/blob/main/BACKLOG.csv) for sequencing. Follow [design](DESIGN.md), [decisions](docs/decisions/README.md) and [working rules](AGENTS.md). Use [historical records](docs/archive/README.md) for a specific build.

Update this page when the next action changes. Keep measurements with the report, and live issue status on GitHub.
