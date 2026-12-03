# Current Handoff

## Current state

Source revision: `27f827996` on `main` (CI run [47170016081](https://github.com/JEschete/VS-NativePort/actions/runs/47170016081), success). [#62](https://github.com/JEschete/VS-NativePort/issues/62) is complete. The evidence for its six acceptance criteria and the adoption report are in [the #62 evidence comment](https://github.com/JEschete/VS-NativePort/issues/62#issuecomment-7387758201).

- **Clear commit.** The ending commits the clear once:
  - `Ending::ResolveClear` returns a validated `ClearOutcome` or a `ClearRefusal`;
  - `ApplyClear` is the only commit;
  - presentation reads only the precomputed `ClearResults`.
- **Clear-save offer.** A committed clear leaves a one-shot `Boot::SessionState::clear_save`.
  - The next title takes it once, and platform initialization discards it.
  - The title file menu writes it as a native clear save, refused unless it is staged with a matching clear count. Continue on that save starts the next game.
  - The reminder keeps its YES/NO options in the title's owned file state ([#555](https://github.com/JEschete/VS-NativePort/issues/555)).
- **Results screens.** They read the `dis-png` conversions of `END*.DIS` and the `ending-results` catalog ([ENDING_RESULTS.md](pipeline/ENDING_RESULTS.md)). The countable rooms and their total come from `catalogs\world\field-locations.csv`.
- **Staff roll.** Its data is all converted:
  - the typed JSON timeline in `catalogs\ending\credits-timeline.json`;
  - the font metrics in `credits-font.csv`;
  - 23 PNG images;
  - `audio.xa.ending` by semantic ID.
- **Title.** It loads 11 PNG images through `TitleArt` and converted save-screen assets.
- **Module loads.** The session loads neither `TITLE.PRG` nor `ENDING.PRG` (F03418 and F03419 are retired). Only the battle modules still load into overlay slots ([#488](https://github.com/JEschete/VS-NativePort/issues/488)).
- **Live routes.** `tools\test\verify_ending.ps1 -Config Debug|Release` drives two routes, from the first save (`build\Debug\replay-saves\first-save`) through the ending, credits, results and clear-save offer back to the title and Continue. Captures and saves are local.

## Next

- Follow #217's order. #62 was step 39 of 39. The open steps before the final cross-system checkpoint are:
  - 16-22: [#203](https://github.com/JEschete/VS-NativePort/issues/203), #204, #205, #206, #207, #200, #199;
  - 27-30A: [#202](https://github.com/JEschete/VS-NativePort/issues/202), #210, [#198](https://github.com/JEschete/VS-NativePort/issues/198), #201, #253;
  - 32: [#216](https://github.com/JEschete/VS-NativePort/issues/216);
  - 35-38: [#209](https://github.com/JEschete/VS-NativePort/issues/209), [#211](https://github.com/JEschete/VS-NativePort/issues/211), #213, #212.

  Step 16 (#203) is the earliest open step.
- Follow-ups from #62, each with its own issue:
  - [#556](https://github.com/JEschete/VS-NativePort/issues/556) (EC-01): the ending and title still draw through GP0 packets, ordering tables and legacy draw environments.
  - [#557](https://github.com/JEschete/VS-NativePort/issues/557) (EC-04): the boot/title SLUS globals that `CaptureClearGame` reads.
  - [#558](https://github.com/JEschete/VS-NativePort/issues/558): Continue's picker opens on slot 1 instead of the newest save.
  - [#559](https://github.com/JEschete/VS-NativePort/issues/559): clang-tidy debt in the zone, ZND and catalog code.
- Older follow-ups:
  - [#552](https://github.com/JEschete/VS-NativePort/issues/552): the Setup list cancel sentinel.
  - [#554](https://github.com/JEschete/VS-NativePort/issues/554): the menu Score keeps its own rank rules.

## Open limits

- The live ending routes enter the ending with `--debug-zone-jump` from the first save, not through a full playthrough. They run at `--speed 32`, so the music is not listening evidence. There is no original-game capture to compare.
- Persistent state is still the §6.8.2 global set, and `GameState` as one owned object is still the target. PS1 save import, old-schema migration and full-story/NG+ round trips remain EC-09 work.
- The images in `MENU\`, `SYSTEM.DAT` and the remaining module data blobs are open under [#498](https://github.com/JEschete/VS-NativePort/issues/498) and [#502](https://github.com/JEschete/VS-NativePort/issues/502).
- Deterministic replays and CombatLab comparisons need `--fixed-frame-ticks 7`.
