# openui-juce Status

Last updated: 2026-12-16 JST

## Completed Milestones
1. **Rust C ABI Bridge (`rust/openui_juce_bridge/`)**:
   - 17 exported C ABI symbols (`openui_session_push_patch`, `openui_session_cancel_patch`, `openui_session_source` added for state-preserving live LLM streaming patches).
   - `cargo test --locked`: **14/14** bridge unit tests PASS + **57/59** OpenUI 1.0 conformance fixtures PASS (2 skip for upstream `@Upper` custom function hook, 0 fail) + **12/12** interactions PASS.
2. **C++17 Headless Core (`openui::juce_core`)**:
   - Added `Session::pushPatch`, `Session::cancelPatch`, `Session::currentSource`.
   - Hardened `LlmStreamClient`: monotonic `currentGeneration()` tokens, non-blocking cancel (with retired worker cleanup), unexpected mid-stream disconnect detection (`!sawTerminalSignal()`), `maxResponseBytes` cap (512 KiB default), `OPENAI_REASONING_EFFORT` support.
   - `openui_juce_core_tests`: **34/34 PASS**.
3. **Native JUCE Renderer (`openui::juce`)**:
   - 18 built-in native JUCE widgets + spec §10 unknown-component diagnostic fallback + extensible `ComponentRegistry`.
   - Added `RendererComponent::pushPatchChunk`, `cancelPatchStream`, `currentSource`.
   - macOS foreground activation (`src/juce/platform_mac.mm`) so CLI-launched demos receive keyboard & IME focus.
   - `openui_juce_gui_tests`: **12/12 PASS**.
4. **Examples (`minimal`, `kitchen-sink`, `morph`, `external-consumer`)**:
   - Both `morph` and `kitchen-sink` now use generation-guarded, burst-coalesced `pushPatchChunk()` + `cancelPatchStream()` for Live LLM so existing controls, active drags (`same_ptr=YES`), user edits, and audio survive live AI generation.
   - `morph` DSP maps LLM-generated `Knob`, `Slider`, and `Toggle` parameters (with exact declared `min..max` normalization and broad alias classification) directly to lock-free `MorphSynth` atomics.
   - `openui_morph --self-test` verifies **Mid-drag Live LLM Streaming Patch** (`same_ptr=YES`, `getThumbBeingDragged() == 0`, user-dragged `$gain` preserved, new `driveKnob` mounted & synced, audio uninterrupted).
5. **Benchmarks (M1 Air 8GB, macOS arm64, Release, 100 iters each)**:
   - Reactive State Updates: 20 nodes `0.381ms` P50 (`0.418ms` P99), 100 nodes `0.993ms` P50 (`1.059ms` P99), 500 nodes `4.434ms` P50 (`5.112ms` P99), 1,000 nodes `9.354ms` P50 (`10.706ms` P99, Layout `0.249ms`).
   - Structural Patch Churn (+10/-10 widgets in-place): 30 nodes `0.392ms` P50, 110 nodes `1.448ms` P50, 510 nodes `7.137ms` P50.
   - 15s Continuous Streaming Soak (simulated 48kHz/256 audio thread, non-eliminated DSP checksum `122.900`): `641` UI frames, `P50=2.050ms`, `max=11.579ms`, `audio_blocks=2815`, `sim_late_callbacks=0`.

## Next Step
- Record the 60-second uncut demo video following `docs/demo-script-and-submission.md` and submit to Burn The Chat (Renderer track) before 2026-12-20 23:59 PT (2026-12-21 16:59 JST).
