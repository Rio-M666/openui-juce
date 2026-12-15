use std::collections::HashMap;
use std::sync::Arc;

use openui_lang::ordered::OJ;
use openui_lang::runtime::{Effect, Runtime, ToolError};
use openui_lang::{merge, parse, Eval, Host, Library, Map, Node, Parsed, Plan, Stream, Value};
use serde_json::Value as Json;

pub(crate) struct Session {
    pub runtime: Runtime,
    pub source_buf: String,
    pub streaming: bool,
    pub plans: HashMap<u64, Plan>,
    lib: Arc<Library>,
    stream: Stream,
    patch_base: Option<String>,
    patch_buf: String,
    // Runtime's Page host is private. Keep only the mutation information
    // needed to evaluate deferred @Set arguments in the public summary.
    mutations: HashMap<String, Mutation>,
}

enum Mutation {
    Loading(u64),
    Done(Result<Value, String>),
}

impl Session {
    pub fn new(spec: &str) -> Result<Self, String> {
        // Library::from_text preserves positional parameter order but also
        // accepts arbitrary JSON (including null) as a component-less library.
        let lib = Library::from_text(spec).map_err(|e| format!("invalid LibrarySpec JSON: {e}"))?;
        let schema = lib.spec.get("schema").unwrap_or(&lib.spec);
        let defs = schema
            .get("$defs")
            .and_then(OJ::as_object)
            .ok_or("invalid LibrarySpec: missing $defs")?;
        if lib.components.is_empty()
            || lib
                .components
                .keys()
                .any(|key| key.is_empty() || defs.get(key).and_then(OJ::as_object).is_none())
        {
            return Err("invalid LibrarySpec: expected component definitions".into());
        }
        if lib.spec.get("root").is_some()
            && lib
                .root
                .as_ref()
                .is_none_or(|name| !lib.components.contains_key(name))
        {
            return Err("invalid LibrarySpec: unknown root".into());
        }
        Ok(Self::empty(Arc::new(lib)))
    }

    fn empty(lib: Arc<Library>) -> Self {
        Self {
            runtime: Runtime::new(lib.clone()),
            lib,
            stream: Stream::new(),
            patch_base: None,
            patch_buf: String::new(),
            source_buf: String::new(),
            streaming: false,
            plans: HashMap::new(),
            mutations: HashMap::new(),
        }
    }

    pub fn reset(&mut self) {
        *self = Self::empty(self.lib.clone());
    }

    pub fn push(&mut self, chunk: &str, is_final: bool) -> Vec<Effect> {
        self.patch_base = None;
        self.patch_buf.clear();
        if !self.streaming {
            self.stream = Stream::new();
            self.source_buf.clear();
        }
        self.source_buf.push_str(chunk);
        let parsed = self.stream.push(chunk, is_final, &self.lib);
        self.streaming = !is_final;
        let mut effects = self.runtime.set_program(parsed, true);
        if is_final {
            effects.extend(self.runtime.stream_ended());
        }
        effects
    }

    pub fn patch(&mut self, patch: &str) -> Vec<Effect> {
        self.patch_base = None;
        self.patch_buf.clear();
        self.source_buf = merge::merge(&self.source_buf, patch);
        self.streaming = false;
        let parsed = parse::parse(&self.source_buf, &self.lib);
        self.runtime.set_program(parsed, false)
    }

    /// Incrementally stream an OpenUI edit patch onto the current program while
    /// preserving live runtime state, existing statement IDs, and avoiding blank
    /// intermediate frames while new statements are still arriving.
    pub fn push_patch(&mut self, chunk: &str, is_final: bool) -> (Vec<Effect>, Option<String>) {
        if self.patch_base.is_none() {
            self.patch_base = Some(self.source_buf.clone());
            self.patch_buf.clear();
        }
        self.patch_buf.push_str(chunk);

        let complete_patch = if is_final {
            self.patch_buf.as_str()
        } else if let Some(last_nl) = self.patch_buf.rfind('\n') {
            &self.patch_buf[..=last_nl]
        } else {
            self.streaming = true;
            return (vec![], None);
        };

        let base = self.patch_base.as_deref().unwrap_or("");
        let merged = if complete_patch.trim().is_empty() {
            base.to_string()
        } else {
            merge::merge(base, complete_patch)
        };
        let parsed = parse::parse(&merged, &self.lib);

        if !is_final {
            self.streaming = true;
            if base_has_tree(&self.runtime) && is_empty_streaming_root(&parsed) {
                return (vec![], None);
            }
            return (self.runtime.set_program(parsed, true), None);
        }

        let patch_incomplete =
            !complete_patch.trim().is_empty() && parse::parse(complete_patch, &self.lib).incomplete;
        let base_saved = self.patch_base.take().unwrap_or_default();
        self.patch_buf.clear();
        self.streaming = false;

        let valid_root = parsed.root.is_some() || parsed.root_expr.is_some();
        if (!valid_root || parsed.incomplete || patch_incomplete) && !base_saved.trim().is_empty() {
            // Final patch ended truncated or without a renderable root; restore pre-patch
            // program and preserve any effects (e.g. Wake timers) emitted by restoring it.
            self.source_buf = base_saved;
            let restored = parse::parse(&self.source_buf, &self.lib);
            let mut effects = self.runtime.set_program(restored, false);
            effects.extend(self.runtime.stream_ended());
            return (
                effects,
                Some("streaming patch ended incomplete or invalid; restored previous program".into()),
            );
        }

        self.source_buf = merged;
        let mut effects = self.runtime.set_program(parsed, false);
        effects.extend(self.runtime.stream_ended());
        (effects, None)
    }

    pub fn cancel_patch(&mut self) -> Vec<Effect> {
        self.streaming = false;
        self.patch_buf.clear();
        if let Some(base) = self.patch_base.take() {
            self.source_buf = base;
            let parsed = parse::parse(&self.source_buf, &self.lib);
            return self.runtime.set_program(parsed, false);
        }
        vec![]
    }

    pub fn source(&self) -> &str {
        &self.source_buf
    }

    pub fn track_mutations(&mut self, effects: &[Effect]) {
        let parsed = self.runtime.parsed();
        self.mutations
            .retain(|key, _| parsed.mutations.iter().any(|m| m.id == *key));
        for effect in effects {
            if let Effect::Fetch {
                id,
                statement,
                mutation: true,
                ..
            } = effect
            {
                self.mutations
                    .insert(statement.clone(), Mutation::Loading(*id));
            }
        }
    }

    pub fn deliver(
        &mut self,
        id: u64,
        ok: bool,
        payload: &str,
        now: u64,
    ) -> Result<Vec<Effect>, String> {
        let result = if ok {
            Ok(crate::value_json(payload)?)
        } else {
            Err(tool_error(payload))
        };
        let mutation = self
            .mutations
            .iter_mut()
            .find(|(_, m)| matches!(m, Mutation::Loading(i) if *i == id));
        // Only mutation summaries need a second copy of the payload.
        let completed = mutation.map(|(name, status)| {
            let value = result.clone().map_err(|err| match err {
                ToolError::Failed(message) => message,
                ToolError::NotFound { .. } => {
                    let tool = self
                        .runtime
                        .parsed()
                        .mutations
                        .iter()
                        .find(|m| m.id == *name)
                        .and_then(|m| match &m.tool {
                            Some(Node::Str(s)) => Some(s.as_str()),
                            _ => None,
                        })
                        .unwrap_or_default();
                    format!("No data tool \"{tool}\"")
                }
            });
            (status, Mutation::Done(value))
        });
        // Runtime ignores stale ids. A live delivery always returns at least a redraw.
        let effects = self.runtime.deliver(id, result, now);
        if effects.is_empty() {
            return Err("unknown fetch_id".into());
        }
        if let Some((status, value)) = completed {
            *status = value;
        }
        Ok(effects)
    }
}

fn base_has_tree(runtime: &Runtime) -> bool {
    runtime.parsed().root.is_some() || runtime.parsed().root_expr.is_some()
}

fn is_empty_streaming_root(parsed: &Parsed) -> bool {
    if parsed.root.is_none() && parsed.root_expr.is_none() {
        return true;
    }
    if parsed.unresolved.is_empty() {
        return false;
    }
    if let Some(el) = &parsed.root {
        if let Some(Value::List(children)) = el.props.get("children") {
            return children.is_empty();
        }
    }
    false
}

fn tool_error(payload: &str) -> ToolError {
    if let Ok(mut obj) = serde_json::from_str::<Json>(payload) {
        if obj["not_found"] == true {
            if let Ok(tools) = serde_json::from_value(obj["tools"].take()) {
                return ToolError::NotFound { tools };
            }
        }
    }
    ToolError::Failed(payload.to_owned())
}

// Only used for Appendix B. Actual actions are always executed by Runtime::act.
impl Host for Session {
    fn state(&self, name: &str) -> Value {
        self.runtime
            .store()
            .get(name)
            .cloned()
            .unwrap_or(Value::Null)
    }

    fn result(&self, name: &str) -> Value {
        let parsed = self.runtime.parsed();
        if let Some(query) = parsed.queries.iter().find(|q| q.id == name) {
            if let Some(saved) = self.runtime.saved().shift_remove(name) {
                return saved.value;
            }
            return query.defaults.as_ref().map_or(Value::Null, |node| {
                Eval::new(&self.lib, self).eval(node, false)
            });
        }
        if !parsed.mutations.iter().any(|m| m.id == name) {
            return Value::Null;
        }
        let (status, data, error) = match self.mutations.get(name) {
            None => ("idle", Value::Null, Value::Null),
            Some(Mutation::Loading(_)) => ("loading", Value::Null, Value::Null),
            Some(Mutation::Done(Ok(v))) => ("success", v.clone(), Value::Null),
            Some(Mutation::Done(Err(e))) => ("error", Value::Null, Value::Str(e.clone())),
        };
        Value::Map(Map::from([
            ("status".into(), Value::Str(status.into())),
            ("data".into(), data),
            ("error".into(), error),
        ]))
    }
}
