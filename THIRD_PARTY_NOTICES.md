# Third-Party Notices & Licensing

`openui-juce` original code is licensed under the MIT License (`LICENSE`).
When building or distributing binaries linked against dependencies below, you
must comply with each dependency's license terms.

---

## 1. JUCE 8.0.6 (Not Vendored — Fetched by CMake)

- Upstream: https://github.com/juce-framework/JUCE (tag `8.0.6`)
- Licensing: https://juce.com/get-juce/
- **Important**: JUCE is **not** MIT-licensed and is **not** vendored in this
  repository. CMake downloads JUCE 8.0.6 via `FetchContent` unless your host
  project already provides `juce::juce_core` / `juce::juce_gui_basics`.
- Distribution of applications or binaries linked with JUCE requires complying
  with JUCE 8's AGPLv3 license (including source availability obligations) or
  holding an appropriate commercial JUCE license.

---

## 2. `openui-lang` 0.1.1 (Rust Crate)

- Upstream: https://github.com/wenod/openui-lang (crate `openui-lang = 0.1.1`)
- License: MIT License

```text
MIT License

Copyright (c) 2026 Vinod Ponmanadiyil

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 3. OpenUI Specification, `@openuidev/lang-core`, and Conformance Fixtures 1.0

- Upstream: https://github.com/thesysdev/openui
- Reference commit: `c279b04f27a1cd5b22eb8092618f67561197b989`
- Vendored test data: `tests/fixtures/openui-1.0/`
- License: MIT License (also carried upstream by `openui-lang` as `LICENSE-openui`)

```text
The MIT License (MIT)

Copyright (c) 2011-2024 Thesys Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 4. Transitive Rust Crates

`rust/openui_juce_bridge/Cargo.lock` pins transitive Rust dependencies
(`serde_json`, `serde`, `indexmap`, `regex`, `url`, `icu_collator`, etc.),
which are permissively licensed (MIT / Apache-2.0 / Unicode-3.0). Inspect exact
versions and metadata in `rust/openui_juce_bridge/Cargo.lock`.
