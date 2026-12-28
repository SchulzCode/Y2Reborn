# Designing for the click wheel

Start with the [native layout guide](docs/ui/REBORN-PRODUCT-UI-V4.md), [settings map](docs/ui/REBORN-SETTINGS-MAP.md) and [skin format](docs/skins.md). The following review cases apply to changes in existing screens.

| Journey | Check on a preview | Check on the player |
|---|---|---|
| Browse and add to queue | Focus remains distinct from playback state and action feedback | Add a song mid-list, return and verify selection and scroll offset |
| Open a book | Test long names, missing art, progress, first and last chapters | Spin in both directions while chapters arrive and verify the selected title starts |
| Change an output | Show connection and selection clearly | Switch output and return with the wheel without losing focus |
| Startup failure | Preserve readable progress and a clear recovery instruction | Compare the displayed phase to the boot trace before editing a label |

Use the [preview command](readme.md) with a fresh output directory and compare the same states before and after. Include the default look and one custom skin. Compare empty, loading, populated and failed states where supported. Keep diagnostic detail in diagnostics. A preview proves layout only. Use [wheel measurements](docs/ui/REBORN-WHEEL-CADENCE.md) when judging responsiveness.
