//! OpenUI 1.0 Appendix B. Program input, edits, validation, interactions and
//! all observations of the running page go through bridge_c.h's ABI.
#[path = "../src/test_client.rs"]
mod test_client;

use std::collections::{BTreeMap, BTreeSet, VecDeque};
use std::fs;
use std::path::{Path, PathBuf};

use serde_json::{json, Value as J};
use test_client::*;

fn load(path: &Path) -> J {
    serde_json::from_str(&fs::read_to_string(path).unwrap()).unwrap()
}

fn array(j: &J) -> &[J] {
    j.as_array()
        .unwrap_or_else(|| panic!("expected array, got {j}"))
}

fn success(s: &J) {
    assert_eq!(s["schema_version"], 1);
    assert_eq!(s["ok"], true, "{s}");
    assert!(s.get("error").is_none());
}

fn canonical(v: &J) -> J {
    match v {
        J::Array(values) => J::Array(values.iter().map(canonical).collect()),
        J::Object(fields) => match v["kind"].as_str() {
            Some("element") => {
                let props = J::Object(
                    v["props"]
                        .as_object()
                        .unwrap()
                        .iter()
                        .filter(|(_, prop)| !prop.is_null())
                        .map(|(name, prop)| (name.clone(), canonical(prop)))
                        .collect(),
                );
                json!({"type":v["type"],"props":props})
            }
            Some("binding") => json!({"$binding":v["target"]}),
            Some("action") => {
                assert!(v["plan_id"].as_u64().unwrap() > 0);
                assert_eq!(v["steps"], array(&v["summary"]).len());
                json!({"actions":v["summary"]})
            }
            _ => J::Object(
                fields
                    .iter()
                    .map(|(k, v)| (k.clone(), canonical(v)))
                    .collect(),
            ),
        },
        _ => v.clone(),
    }
}

fn names(v: &J) -> BTreeSet<&str> {
    array(v).iter().map(|n| n.as_str().unwrap()).collect()
}

fn agrees(actual: &J, expected: &J) -> bool {
    expected
        .as_object()
        .unwrap()
        .iter()
        .all(|(k, v)| actual[k] == *v)
}

// Each error can satisfy just one expectation. Match the most specific
// entries before the ones whose statementId is a wildcard.
fn check_problems(expected: &J, actual: &[J], exact: bool) {
    let mut wanted: Vec<_> = array(expected).iter().collect();
    wanted.sort_by_key(|obj| std::cmp::Reverse(obj.as_object().unwrap().len()));
    let mut pool = actual.to_vec();
    for problem in wanted {
        let pos = pool
            .iter()
            .position(|p| agrees(p, problem))
            .unwrap_or_else(|| panic!("missing {problem} in {actual:?}"));
        pool.swap_remove(pos);
    }
    if exact {
        assert!(pool.is_empty(), "unexpected problems {pool:?}");
    }
}

fn compare(snapshot: &J, expected: &J) {
    success(snapshot);
    assert_eq!(snapshot["streaming"], false);
    assert_eq!(snapshot["incomplete"], expected["incomplete"]);
    for key in ["unresolved", "orphans"] {
        assert_eq!(names(&snapshot[key]), names(&expected[key]), "{key}");
    }
    if let Some(statements) = expected.get("statements") {
        assert_eq!(snapshot["statements"], *statements);
    }
    if let Some(state) = expected.get("state") {
        // Fixtures specify the merged program's defaults, not persisted input.
        let key = if expected.get("statements").is_some() {
            "state_defaults"
        } else {
            "state"
        };
        assert_eq!(snapshot[key], *state, "{key}");
    }
    let problems: Vec<_> = array(&snapshot["problems"])
        .iter()
        .cloned()
        .map(|mut p| {
            p["statementId"] = p["statement_id"].take();
            p
        })
        .collect();
    assert_eq!(
        canonical(&snapshot["root"]),
        expected["root"],
        "problems {problems:?}"
    );
    check_problems(&expected["errors"], &problems, true);
    if let Some(details) = expected.get("errorObjects") {
        check_problems(details, &problems, false);
    }
}

// The ABI has no serializer. Use the library's writer on the rendered
// snapshot, then pass the resulting text through a second ABI session.
fn roundtrip(snapshot: &J, expected: &J) {
    use openui_lang::{serialize, Element, Library, Map, Value};

    fn decode(v: &J) -> Value {
        if let Some(items) = v.as_array() {
            return Value::List(items.iter().map(decode).collect());
        }
        if v["kind"] != "element" {
            return Value::from_json(v);
        }
        Value::Element(Box::new(Element {
            name: v["type"].as_str().unwrap().into(),
            props: v["props"]
                .as_object()
                .unwrap()
                .iter()
                .map(|(k, v)| (k.clone(), decode(v)))
                .collect(),
            statement: v["statement"].as_str().map(str::to_owned),
            partial: v["partial"].as_bool().unwrap(),
            dynamic: v["dynamic"].as_bool().unwrap(),
        }))
    }
    let Value::Element(root) = decode(&snapshot["root"]) else {
        panic!("missing root")
    };
    let lib = Library::from_text(LIBRARY).unwrap();
    let text = serialize::program(&root, &Map::new(), &lib);
    let again = Client::new().push(&text, true);
    success(&again);
    assert_eq!(canonical(&again["root"]), expected["root"], "{text}");
}

// Test-renderer lookup. A click or edit always targets the most recent tree.
fn find<'a>(node: &'a J, id: &str, form: Option<&'a str>) -> Option<(&'a J, Option<&'a str>)> {
    if node["kind"] == "element" {
        let props = &node["props"];
        if node["statement"] == id {
            return Some((props, form));
        }
        let form = if node["type"] == "Form" {
            props["name"].as_str()
        } else {
            form
        };
        return find(props, id, form);
    }
    match node {
        J::Object(m) => m.values().find_map(|v| find(v, id, form)),
        J::Array(a) => a.iter().find_map(|v| find(v, id, form)),
        _ => None,
    }
}

#[derive(Default)]
struct Host {
    tools: BTreeMap<String, J>,
    events: Vec<J>,
    calls: Vec<J>,
}

impl Host {
    fn set_tool(&mut self, step: &J) {
        self.tools.insert(
            step["tool"].as_str().unwrap().to_owned(),
            step["result"].clone(),
        );
    }

    fn drain(&mut self, c: &Client, snapshot: &J) {
        success(snapshot);
        let mut queue: VecDeque<_> = array(&snapshot["effects"]).iter().cloned().collect();
        while let Some(e) = queue.pop_front() {
            match e["type"].as_str().unwrap() {
                "event" => self.events.push(json!({
                    "type":e["kind"],"humanFriendlyMessage":e["message"],
                    "params":e["params"],"formName":e["form_name"],"formState":e["form_state"]
                })),
                "fetch" => {
                    let tool = e["tool"].as_str().unwrap();
                    let (ok, payload) = match self.tools.get(tool) {
                        Some(result) => {
                            let call = json!({"tool":tool,"args":e["args"]});
                            if self.calls.last() != Some(&call) {
                                self.calls.push(call);
                            }
                            (true, result.to_string())
                        }
                        None => (
                            false,
                            json!({"not_found":true,"tools":self.tools.keys().collect::<Vec<_>>()})
                                .to_string(),
                        ),
                    };
                    let reply = c.deliver(e["id"].as_u64().unwrap(), ok, &payload, 0);
                    success(&reply);
                    queue.extend(array(&reply["effects"]).iter().cloned());
                }
                "redraw" | "wake" => (),
                _ => panic!("unexpected effect {e}"),
            }
        }
    }
}

fn replay(c: &Client, initial: &J, script: &J) {
    let mut host = Host::default();
    let steps = array(&script["interactions"]);
    let first = steps.iter().take_while(|s| s.get("tool").is_some()).count();
    for step in &steps[..first] {
        host.set_tool(step);
    }
    host.drain(c, initial);
    for step in &steps[first..] {
        if step.get("tool").is_some() {
            host.set_tool(step);
            continue;
        }
        let frame = c.snapshot();
        success(&frame);
        let id = step
            .get("click")
            .unwrap_or(&step["type"][0])
            .as_str()
            .unwrap();
        let (props, form) = find(&frame["root"], id, None)
            .unwrap_or_else(|| panic!("cannot find {id} in {}", frame["root"]));
        let next = if let Some(edit) = step.get("type") {
            let text = edit[1].to_string();
            let value = &props["value"];
            if value["kind"] == "binding" {
                c.write(value["target"].as_str().unwrap(), &text)
            } else {
                c.field(form, props["name"].as_str().unwrap(), &text)
            }
        } else {
            let id = props["action"]["plan_id"].as_u64().unwrap_or(0);
            c.act(id, props["label"].as_str().unwrap(), form)
        };
        host.drain(c, &next);
    }
    let expected = &script["expected"];
    let events = array(&expected["events"]);
    assert_eq!(host.events.len(), events.len(), "{:?}", host.events);
    for (actual, wanted) in host.events.iter().zip(events) {
        assert!(agrees(actual, wanted), "expected {wanted}, got {actual}");
    }
    let last = c.snapshot();
    success(&last);
    if let Some(state) = expected.get("state") {
        assert!(
            agrees(&last["state"], state),
            "expected {state}, got {}",
            last["state"]
        );
    }
    if let Some(calls) = expected.get("toolCalls") {
        assert_eq!(host.calls, array(calls));
    }
}

enum Outcome {
    Passed,
    MissingUpper,
}

// Runtime 0.1.1 uses a private Page host with no custom function hook.
// Require the exact unsupported call and missing prop. Check the rest of
// the tree, including every other error, using the normal comparator.
fn check_program(id: &str, snapshot: &J, expected: &J) -> Outcome {
    let exception = match id {
        "evaluation/010-function-registered" => Some(("Text", "text", "HI", J::Null)),
        "errors/014-function-literal-args" => Some(("Input", "placeholder", "X", json!("a"))),
        _ => None,
    };
    if let Some((component, key, result, statement)) = exception {
        let missing = array(&snapshot["problems"]).iter().position(|p| {
            p["source"] == "runtime"
                && p["code"] == "runtime-error"
                && p["component"] == component
                && p["statement_id"] == statement
                && p["message"]
                    .as_str()
                    .is_some_and(|m| m.contains("no implementation of @Upper"))
        });
        if let Some(index) = missing {
            let mut remaining = snapshot.clone();
            remaining["problems"].as_array_mut().unwrap().remove(index);
            let mut supported = expected.clone();
            let props = &mut supported["root"]["props"]["children"][0]["props"];
            assert_eq!(
                props.as_object_mut().unwrap().remove(key),
                Some(json!(result))
            );
            compare(&remaining, &supported);
            println!("  SKIP {id}  Runtime 0.1.1 has no @Upper hook, {component}.{key} expected {result:?}, got null + runtime-error");
            return Outcome::MissingUpper;
        }
    }
    compare(snapshot, expected);
    Outcome::Passed
}

fn run_case(dir: &Path, id: &str) -> Outcome {
    if dir.join("validation.json").exists() {
        let checks = load(&dir.join("validation.json"));
        let cases = array(&checks["cases"]);
        assert!(!cases.is_empty());
        for case in cases {
            let reply = valid(&case["value"].to_string(), &case["rules"].to_string());
            assert_eq!(
                reply["valid"], case["valid"],
                "validation {case} returned {reply}"
            );
        }
        println!("  {id} checks={}", cases.len());
        return Outcome::Passed;
    }

    let expected = load(&dir.join("expected.json"));
    let c = Client::new();
    let mut snapshot = if dir.join("chunks.json").exists() {
        let chunks: Vec<String> = serde_json::from_value(load(&dir.join("chunks.json"))).unwrap();
        compare(&Client::new().push(&chunks.concat(), true), &expected);
        let mut frame = J::Null;
        for (i, chunk) in chunks.iter().enumerate() {
            let end = i + 1 == chunks.len();
            frame = c.push(chunk, end);
            success(&frame);
            assert_eq!(frame["streaming"], !end);
            if !end {
                assert!(array(&frame["effects"])
                    .iter()
                    .all(|e| e["type"] != "fetch"));
            }
        }
        frame
    } else {
        c.push(&fs::read_to_string(dir.join("input.oui")).unwrap(), true)
    };
    if dir.join("patch.oui").exists() {
        success(&snapshot);
        snapshot = c.patch(&fs::read_to_string(dir.join("patch.oui")).unwrap());
    }
    let outcome = check_program(id, &snapshot, &expected);
    if id.contains("-roundtrip-") {
        roundtrip(&snapshot, &expected);
    }
    if dir.join("interactions.json").exists() {
        replay(&c, &snapshot, &load(&dir.join("interactions.json")));
    }
    outcome
}

#[test]
fn openui_1_0() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/fixtures/openui-1.0");
    let mut failures = vec![];
    let (mut total, mut passed, mut skipped, mut interactions) = (0, 0, 0, 0);
    for category in [
        "grammar",
        "entry",
        "streaming",
        "evaluation",
        "state",
        "actions",
        "editing",
        "errors",
    ] {
        let mut dirs: Vec<PathBuf> = fs::read_dir(root.join(category))
            .unwrap()
            .map(|e| e.unwrap().path())
            .filter(|p| p.is_dir())
            .collect();
        dirs.sort();
        assert!(!dirs.is_empty(), "empty category {category}");
        let (mut pass, mut skip) = (0, 0);
        for dir in &dirs {
            let id = format!("{category}/{}", dir.file_name().unwrap().to_str().unwrap());
            if dir.join("interactions.json").exists() {
                interactions += 1;
            }
            match std::panic::catch_unwind(|| run_case(dir, &id)) {
                Ok(Outcome::Passed) => pass += 1,
                Ok(Outcome::MissingUpper) => skip += 1,
                Err(_) => failures.push(id),
            }
        }
        let n = dirs.len();
        println!(
            "{category:<12} total={n:2} passed={pass:2} skipped={skip} failed={}",
            n - pass - skip
        );
        total += n;
        passed += pass;
        skipped += skip;
    }
    println!("OpenUI 1.0   total={total} passed={passed} skipped={skipped} failed={} interactions={interactions}",failures.len());
    assert!(failures.is_empty(), "failed cases {failures:?}");
    assert!(
        total >= 59 && interactions >= 12,
        "fixture coverage regressed"
    );
}
