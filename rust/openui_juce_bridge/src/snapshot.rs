use std::collections::HashMap;
use std::time::Instant;

use openui_lang::{runtime::Effect, source, Element, Eval, Host, Plan, Problem, Step, Value};
use serde_json::{json, Value as Json};

use crate::session::Session;

impl Session {
    pub fn snapshot(&mut self, result: Result<Vec<Effect>, String>, start: Instant) -> Json {
        let (effects, error) = match result {
            Ok(effects) => (effects, None),
            Err(e) => (vec![], Some(e)),
        };
        self.snapshot_with(effects, error, start)
    }

    pub fn snapshot_with(
        &mut self,
        effects: Vec<Effect>,
        error: Option<String>,
        start: Instant,
    ) -> Json {
        self.track_mutations(&effects);

        // Rebuild in tree order, even for reads and error responses. A plan
        // id is an index into this frame, not a persistent statement id.
        let mut plans = std::mem::take(&mut self.plans);
        plans.clear();
        let root = self.runtime.tree().0.map(|element| {
            Tree {
                session: self,
                plans: &mut plans,
            }
            .element(&element)
        });
        self.plans = plans;

        let parsed = self.runtime.parsed();
        let problems = self.runtime.problems();
        let lines = if problems.is_empty() {
            HashMap::new()
        } else {
            statement_lines(&self.source_buf)
        };
        let problems: Vec<_> = problems
            .into_iter()
            .map(|p| problem_json(p, &lines))
            .collect();
        let effects: Vec<_> = effects.into_iter().map(effect_json).collect();
        let mut snapshot = json!({
            "schema_version": 1, "ok": error.is_none(),
            "streaming": self.streaming, "incomplete": parsed.incomplete,
            "root": root, "state": Value::Map(self.runtime.store().snapshot()).to_json(),
            "unresolved": parsed.unresolved, "orphans": parsed.orphans,
            "problems": problems, "effects": effects,
        });
        if let Some(error) = error {
            snapshot["error"] = Json::String(error);
        }
        snapshot["parse_ms"] = Json::from(start.elapsed().as_secs_f64() * 1000.0);
        snapshot
    }
}

struct Tree<'a> {
    session: &'a Session,
    plans: &'a mut HashMap<u64, Plan>,
}

impl Tree<'_> {
    fn element(&mut self, el: &Element) -> Json {
        let props = Json::Object(
            el.props
                .iter()
                .map(|(k, v)| (k.clone(), self.value(v)))
                .collect(),
        );
        json!({
            "kind":"element", "type":el.name, "statement":el.statement,
            "partial":el.partial, "dynamic":el.dynamic, "props":props,
        })
    }

    fn value(&mut self, v: &Value) -> Json {
        match v {
            Value::Element(el) => self.element(el),
            Value::Bind(target) => json!({
                "kind":"binding", "target":target, "value":self.session.state(target).to_json()
            }),
            Value::Plan(plan) => {
                let id = self.plans.len() as u64 + 1;
                self.plans.insert(id, plan.clone());
                json!({
                    "kind":"action", "plan_id":id, "steps":plan.steps.len(),
                    "summary":self.summary(plan),
                })
            }
            Value::List(items) => Json::Array(items.iter().map(|v| self.value(v)).collect()),
            Value::Map(map) => Json::Object(
                map.iter()
                    .map(|(k, v)| (k.clone(), self.value(v)))
                    .collect(),
            ),
            _ => v.to_json(),
        }
    }

    // Values inside Appendix B args are canonical data. They aren't
    // interactive controls and must not take ids from the rendered tree.
    fn argument(&self, v: &Value) -> Json {
        match v {
            Value::List(items) => Json::Array(items.iter().map(|v| self.argument(v)).collect()),
            Value::Map(map) => Json::Object(
                map.iter()
                    .map(|(k, v)| (k.clone(), self.argument(v)))
                    .collect(),
            ),
            Value::Element(el) => {
                let props = Json::Object(
                    el.props
                        .iter()
                        .map(|(k, v)| (k.clone(), self.argument(v)))
                        .filter(|(_, v)| !v.is_null())
                        .collect(),
                );
                json!({"type": el.name, "props": props})
            }
            Value::Plan(p) => json!({"actions": self.summary(p)}),
            _ => v.to_json(),
        }
    }

    fn summary(&self, plan: &Plan) -> Vec<Json> {
        let lib = self.session.runtime.library();
        let ev = Eval::new(lib, self.session);
        plan.steps
            .iter()
            .map(|step| {
                let (action, args) = match step {
                    Step::ToAssistant { message, context } => {
                        let mut args = vec![Json::from(message.as_str())];
                        if let Some(v) = context {
                            args.push(self.argument(v));
                        }
                        ("ToAssistant", args)
                    }
                    Step::OpenUrl { url } => ("OpenUrl", vec![json!(url)]),
                    Step::Run { statement, .. } => ("Run", vec![json!(statement)]),
                    Step::Reset { targets } => {
                        ("Reset", targets.iter().map(|t| json!(t)).collect())
                    }
                    Step::Set { target, value } => (
                        "Set",
                        vec![json!(target), self.argument(&ev.eval(value, false))],
                    ),
                    Step::Custom { name, params } => {
                        let args = match lib.action(name) {
                            Some(def) => def
                                .params
                                .iter()
                                .map(|p| {
                                    params.get(&p.name).map_or(Json::Null, |v| self.argument(v))
                                })
                                .collect(),
                            None => params.values().map(|v| self.argument(v)).collect(),
                        };
                        (name.as_str(), args)
                    }
                };
                json!({"action":action, "args":args})
            })
            .collect()
    }
}

fn statement_lines(source: &str) -> HashMap<&str, usize> {
    // Problem in 0.1.1 has no source location. Use the last declaration of
    // this statement, or null if no source line can be identified.
    source
        .lines()
        .enumerate()
        .filter_map(|(i, line)| {
            let (lhs, _) = line.split_once('=')?;
            source::starts_statement(line).then_some((lhs.trim(), i + 1))
        })
        .collect()
}

fn problem_json(p: Problem, lines: &HashMap<&str, usize>) -> Json {
    let line = p.statement_id.as_deref().and_then(|id| lines.get(id));
    let mut out = json!({
        "source":p.source, "code":p.code, "message":p.message,
        "statement_id":p.statement_id, "line":line,
    });
    if let Some(component) = p.component {
        out["component"] = component.into();
    }
    if let Some(path) = p.path {
        out["path"] = path.into();
    }
    out
}

fn effect_json(effect: Effect) -> Json {
    match effect {
        Effect::Redraw => json!({"type":"redraw"}),
        Effect::Event(ev) => json!({
            "type":"event", "kind":ev.kind, "message":ev.message,
            "params":Value::Map(ev.params).to_json(), "form_state":ev.form_state.to_json(),
            "form_name":ev.form_name,
        }),
        Effect::Fetch {
            id,
            statement,
            tool,
            args,
            mutation,
        } => json!({
            "type":"fetch", "id":id, "statement":statement, "tool":tool,
            "args":args.to_json(), "mutation":mutation,
        }),
        Effect::Wake { at_ms } => json!({"type":"wake", "at_ms":at_ms}),
    }
}
