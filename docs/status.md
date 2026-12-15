# openui-juce Development Status

Last updated: 2026-12-15 (JST)

## Baseline & Environment
- Host: MacBook Air M1 (arm64, 8GB RAM), macOS, Xcode Command Line Tools
- Toolchain: CMake 4.5.1, Ninja 1.13.2, Rust/Cargo 1.100.1 (Homebrew)
- Upstream references:
  - OpenUI Spec: `thesysdev/openui` commit `c279b04f27a1cd5b22eb8092618f67561197b989` (OpenUI Lang 1.0 fixtures in `tests/fixtures/openui-1.0`)
  - Rust parser/runtime: `openui-lang = 0.1.1` (`wenod/openui-lang`, MIT + `@openuidev/lang-core` MIT)
  - JUCE: `8.0.6` (fetched via CMake FetchContent; not vendored)

## Spike Verification (initial local spike)
- Rust bridge unit test (`cargo test --locked -j 2`): PASS
- C++ incremental rebuild (3 runs): 1.928s / 1.617s / 1.629s (avg 1.725s, target <10s); v2 rebuild: 2.65s
- macOS real audio device run (`mac2.log`):
  - `push_to_layout_ms`: 1.70ms (initial), 0.723ms (Tone insert)
  - UI continuity: `drag=1 before=0.599 after=0.599 same=1`, `tone_changed=1`, `gain_revisited=1`
  - Audio: `blocks=187->242->258->1426`, `xruns=0,0`, audible check OK (no dropouts/clicks)
  - Decision: **GO with JUCE**

## Current Progress
- [x] Repository initialized at `~/openui-juce`
- [x] Official OpenUI 1.0 conformance fixtures copied (`tests/fixtures/openui-1.0`)
- [ ] Step 2: Rust C ABI bridge (`openui_juce_bridge`) + conformance test harness
- [ ] Step 3: C++ core (`BridgeSession`, `Snapshot`, `Reconciler`, `StreamController`) + unit tests
- [ ] Step 4: JUCE `RendererComponent`, `ComponentRegistry`, built-in widgets
- [ ] Step 5: Examples (`minimal`, `kitchen-sink`, `morph`)
- [ ] Step 6: Full test run, clean-room build, live verification
- [ ] Step 7: English README, THIRD_PARTY_NOTICES, demo script, X post draft

## Next Action
Design and implement `rust/openui_juce_bridge` + C ABI header `include/openui_juce/bridge_c.h` via Commander Loop (`astra-code` -> `oc-review`).
