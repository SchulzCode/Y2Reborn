# Reborn runtime map

[The application](app/reborn/Cargo.toml) wires the player crates together. Start with one user action and trace the boundary it crosses.

```mermaid
flowchart TD
  I["Platform input"] --> L["MainLoop pass"]
  L --> M["Core model"]
  L --> B["Library and book workers"]
  B --> M
  M --> U["UI rows and views"]
  U --> G["Graphics and presentation"]
  L --> P["Playback"]
  P --> D["Media decoding"]
  P --> O["Audio output"]
```

| Path | Read first | What to preserve |
|---|---|---|
| Startup and shutdown | [run, pass and shut_down](app/reborn/src/main_loop.rs), [presentation](app/reborn/src/main_loop/render.rs) | Splash handoff, first frame, worker ownership and persistence |
| Input and platform | [Input](crates/reborn-platform/src/input.rs), [platform polling](app/reborn/src/runtime/platform.rs) | Event order, selected identity, screen-off behavior |
| Commands and diagnostics | [Control](crates/reborn-control), [observability](crates/reborn-observability) | Keep diagnostics out of normal pages |
| Indexing | [Library](crates/reborn-library/src/lib.rs) and [benchmark](crates/reborn-library/src/benchmark.rs) | Query order and existing database compatibility |
| Chapters | [Worker](app/reborn/src/books.rs), [spans](crates/reborn-core/src/books.rs), [views](crates/reborn-ui/src/views_books.rs) | Resume position and late chapter marks |
| Playback | [Coordinator](app/reborn/src/playback.rs), [media](crates/reborn-media), [audio](crates/reborn-audio) | Distinguish an empty stream from output refusing queued samples |
| Drawing | [UI](crates/reborn-ui), [graphics](crates/reborn-graphics) | Preserve skin behavior and frame pacing |

## D01 · Before extracting startup logic

At 49c05d3, run ends at line 589. MainLoop::pass already delegates to smaller methods. Capture the initialization sequence, error exits, owned handles, first frame and shutdown ordering. Pick one responsibility with observable inputs and outputs. Compare startup failure, normal playback and shutdown traces before moving another boundary.

For platform data use [typed records](crates/reborn-platform/src/contract.rs). Change their source in Y2Linux only. See [the boundary notes](docs/architecture/platform-api-boundary.md) for context and [working rules](AGENTS.md) for the sync step.
