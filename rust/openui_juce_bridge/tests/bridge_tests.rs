#[path = "../src/test_client.rs"]
mod test_client;

use openui_juce_bridge::*;
use serde_json::{json, Value as J};
use std::ptr::{null, null_mut};
use test_client::*;

fn children(snapshot: &J) -> &J {
    &snapshot["root"]["props"]["children"]
}

fn action(snapshot: &J, i: usize) -> &J {
    &children(snapshot)[i]["props"]["action"]
}

fn plan_id(snapshot: &J, i: usize) -> u64 {
    action(snapshot, i)["plan_id"].as_u64().unwrap()
}

fn effects<'a>(snapshot: &'a J, kind: &str) -> Vec<&'a J> {
    snapshot["effects"]
        .as_array()
        .unwrap()
        .iter()
        .filter(|e| e["type"] == kind)
        .collect()
}

fn assert_error(s: &J) {
    assert_eq!(s["ok"], false, "{s}");
    assert_eq!(s["schema_version"], 1);
    assert!(!s["error"].as_str().unwrap().is_empty());
    assert_eq!(s["effects"], json!([]));
}

#[test]
fn null_handles_and_repeated_releases() {
    let h = null_mut();
    openui_session_destroy(h);
    openui_string_free(null_mut());
    assert!(openui_session_reset(h).is_null());
    assert!(openui_session_snapshot(h).is_null());
    assert!(openui_session_source(h).is_null());
    assert!(openui_session_cancel_patch(h).is_null());
    assert!(openui_session_tick(h, 0).is_null());
    assert!(openui_session_refresh(h).is_null());
    unsafe {
        assert!(openui_session_push(h, null(), 1, false).is_null());
        assert!(openui_session_push_patch(h, null(), 1, false).is_null());
        assert!(openui_session_apply_patch(h, null(), 0).is_null());
        assert!(openui_session_write_state(h, null(), 0, null(), 0).is_null());
        assert!(openui_session_set_field(h, null(), 0, null(), 0, null(), 0, null(), 0).is_null());
        assert!(openui_session_act(h, 0, null(), 0, null(), 0).is_null());
        assert!(openui_session_deliver_tool(h, 1, true, null(), 0, 0).is_null());
        assert!(openui_session_new(null(), 0, null_mut()).is_null());
    }
    let session = Client::new();
    let out = openui_session_snapshot(session.0);
    openui_string_free(out);
    openui_string_free(out);
    openui_session_destroy(session.0);
    let other = Client::new();
    assert_ne!(session.0, other.0);
    openui_session_destroy(session.0);
    assert!(openui_session_snapshot(session.0).is_null());
    assert_eq!(other.snapshot()["ok"], true);
}

#[test]
fn invalid_library_returns_a_freeable_error() {
    for spec in [
        b"".as_slice(),
        b"\xff",
        b"null",
        b"{",
        b"{}",
        b"[]",
        br#"{"schema":{"$defs":{"Text":false}}}"#,
        br#"{"root":"Missing","schema":{"$defs":{"Text":{}}}}"#,
    ] {
        let mut error = null_mut();
        let handle = unsafe { openui_session_new(spec.as_ptr().cast(), spec.len(), &mut error) };
        assert!(handle.is_null(), "{spec:?}");
        assert!(!take(error).is_empty());
    }
    let mut error = null_mut();
    assert!(unsafe { openui_session_new(null(), 20, &mut error) }.is_null());
    assert!(!take(error).is_empty());
}

#[test]
fn invalid_bytes_json_and_ids_do_not_change_the_page() {
    let c = Client::new();
    let before = c.push("root = Stack([Text(\"ok\")])", true);
    let bad = [0xffu8];
    unsafe {
        for p in [null(), bad.as_ptr().cast()] {
            assert_error(&read(openui_session_push(c.0, p, 1, false)));
            assert_error(&read(openui_session_apply_patch(c.0, p, 1)));
            assert_error(&read(openui_session_write_state(
                c.0,
                p,
                1,
                c"1".as_ptr(),
                1,
            )));
            assert_error(&read(openui_session_write_state(
                c.0,
                c"x".as_ptr(),
                1,
                p,
                1,
            )));
            assert_error(&read(openui_session_set_field(
                c.0,
                null(),
                0,
                p,
                1,
                c"x".as_ptr(),
                1,
                c"1".as_ptr(),
                1,
            )));
            assert_error(&read(openui_session_act(c.0, 0, p, 1, null(), 0)));
            assert_error(&read(openui_session_deliver_tool(c.0, 1, true, p, 1, 0)));
            assert_eq!(
                read(openui_validate_rules(p, 1, c"{}".as_ptr(), 2))["valid"],
                false
            );
            assert_eq!(
                read(openui_validate_rules(c"1".as_ptr(), 1, p, 1))["valid"],
                false
            );
        }
        assert_error(&read(openui_session_act(
            c.0,
            0,
            c"a".as_ptr(),
            1,
            bad.as_ptr().cast(),
            1,
        )));
    }
    assert_error(&c.write("x", "not JSON"));
    assert_error(&c.write("$", "1"));
    assert_error(&c.field(Some("form"), "x", "{"));
    let missing = c.act(123, "go", None);
    assert_error(&missing);
    assert_eq!(missing["error"], "unknown plan_id");
    assert_error(&c.deliver(u64::MAX, true, "null", 0));
    assert_error(&c.deliver(1, false, "oops", 0));
    let after = c.snapshot();
    assert_eq!(after["root"], before["root"]);
    assert_eq!(after["state"], json!({}));
    assert_eq!(after["effects"], json!([]));
}

#[test]
fn envelope_and_diagnostics() {
    let c = Client::new();
    let s = c.push(
        "root = Stack([Text(\"a\"), chart])\nchart = Metric(\"Revenue\")",
        true,
    );
    assert_eq!(s["schema_version"], 1);
    assert_eq!(s["ok"], true);
    assert!(s.get("error").is_none());
    assert!(s["parse_ms"].as_f64().unwrap() >= 0.);
    assert_eq!(s["streaming"], false);
    assert_eq!(s["incomplete"], false);
    assert_eq!(s["root"]["kind"], "element");
    assert_eq!(s["root"]["type"], "Stack");
    assert_eq!(s["root"]["statement"], "root");
    assert!(s["root"]["dynamic"].is_boolean());
    assert_eq!(s["root"]["partial"], false);
    let p = &s["problems"][0];
    assert_eq!(p["source"], "parser");
    assert_eq!(p["code"], "missing-required");
    assert_eq!(p["statement_id"], "chart");
    assert_eq!(p["line"], 2);
    assert!(p["message"].is_string());
    assert_eq!(s["effects"], json!([{"type":"redraw"},{"type":"redraw"}]));
    assert_eq!(c.snapshot()["effects"], json!([]));
}

#[test]
fn streaming_one_character_matches_a_single_push() {
    let source = r#"$query = "東京🗼"
root = Stack([search, Text("探す " + $query), go, bad])
search = Input("search", null, $query)
go = Button("OK", @ToAssistant("送信"))
bad = Metric("missing")"#;
    let batch = Client::new().push(source, true);
    let c = Client::new();
    let mut streamed = J::Null;
    for (i, ch) in source.char_indices() {
        let end = i + ch.len_utf8() == source.len();
        streamed = c.push(&ch.to_string(), end);
        assert_eq!(streamed["ok"], true);
        assert_eq!(streamed["streaming"], !end);
    }
    for key in [
        "root",
        "state",
        "problems",
        "unresolved",
        "orphans",
        "incomplete",
    ] {
        assert_eq!(streamed[key], batch[key], "{key}");
    }
    assert_eq!(streamed["state"], json!({"$query":"東京🗼"}));
    assert_eq!(streamed["problems"][0]["code"], "missing-required");
}

#[test]
fn binding_preserves_user_input_and_normalizes_dollar() {
    let c = Client::new();
    let part = c.push(
        "root = Stack([Input(\"q\", null, $q), Text($q)])\n$q = \"de",
        false,
    );
    assert_eq!(part["incomplete"], true);
    let update = c.write("q", r#""user""#);
    assert_eq!(update["streaming"], true);
    let final_page = c.push("fault\"", true);
    assert_eq!(final_page["state"], json!({"$q":"user"}));
    assert_eq!(
        children(&final_page)[0]["props"]["value"],
        json!({"kind":"binding","target":"$q","value":"user"})
    );
    assert_eq!(children(&final_page)[1]["props"]["text"], "user");
    let update = c.write("$q", r#""new""#);
    assert_eq!(update["state"], json!({"$q":"new"}));
    assert_eq!(c.write("q", r#""new""#)["effects"], json!([]));
}

#[test]
fn stream_restart_patch_and_reset_use_the_latest_program() {
    let c = Client::new();
    c.push("root = Stack([old])\nold = Text(\"old\")", true);
    let s = c.push(
        "root = Stack([a, b])\na = Text(\"A\")\nb = Button(\"go\", @Set($x, 5))\n$x = 1",
        true,
    );
    assert_eq!(s["orphans"], json!([]));
    let id = plan_id(&s, 1);
    c.write("x", "2");
    let s = c.patch("a = Text(\"new\")\n$x = 4");
    assert_eq!(children(&s)[0]["props"]["text"], "new");
    assert_eq!(s["state"]["$x"], 2);
    assert_eq!(s["state_defaults"]["$x"], 4);
    let s = c.patch("root = Stack([a])\nb = null");
    assert_eq!(s["statements"], json!(["root", "a", "$x"]));
    assert_eq!(children(&s)[0]["props"]["text"], "new");
    assert_error(&c.act(id, "gone", None));
    c.push(
        "root = Stack([Button(\"go\", @ToAssistant(\"hi\"))])\nq = Query(\"t\", {}, {})",
        true,
    );
    let reset = read(openui_session_reset(c.0));
    assert!(reset["root"].is_null());
    assert_eq!(reset["state"], json!({}));
    assert_eq!(reset["problems"], json!([]));
    assert_error(&c.act(1, "gone", None));
    assert_error(&c.deliver(1, true, "{}", 0));
    assert_eq!(read(openui_session_refresh(c.0))["effects"], json!([]));
    let fresh = c.push("root = Stack([Text(\"again\")])", true);
    assert_eq!(children(&fresh)[0]["props"]["text"], "again");
}

#[test]
fn queries_wait_for_final_then_deliver_wake_tick_and_refresh() {
    let c = Client::new();
    let s = c.push(r#"$filter = "all"
root = Stack([Metric("total", q.total), Button("again", @Run(q)), Button("copy", @Set($n, q.total))])
q = Query("count", {filter:$filter}, {total:0}, 2)"#, false);
    assert_eq!(s["streaming"], true);
    assert!(effects(&s, "fetch").is_empty());
    assert!(effects(&c.write("filter", r#""new""#), "fetch").is_empty());
    assert!(effects(&read(openui_session_refresh(c.0)), "fetch").is_empty());
    let s = c.push("", true);
    assert_eq!(s["streaming"], false);
    assert_eq!(
        s["effects"],
        json!([
            {"type":"redraw"},
            {"type":"fetch","id":1,"statement":"q","tool":"count","args":{"filter":"new"},"mutation":false},
            {"type":"redraw"}
        ])
    );
    assert_eq!(action(&s, 2)["summary"][0]["args"], json!(["$n", 0]));
    assert_error(&c.deliver(1, true, "[", 200));
    let s = c.deliver(1, true, r#"{"total":42}"#, 250);
    assert_eq!(children(&s)[0]["props"]["value"], 42);
    assert_eq!(action(&s, 2)["summary"][0]["args"], json!(["$n", 42]));
    assert_eq!(
        s["effects"],
        json!([{"type":"redraw"},{"type":"wake","at_ms":2250}])
    );
    assert_error(&c.deliver(1, true, r#"{"total":0}"#, 300));
    let early = read(openui_session_tick(c.0, 2249));
    assert_eq!(early["effects"], json!([{"type":"wake","at_ms":2250}]));
    let due = read(openui_session_tick(c.0, 2250));
    assert_eq!(effects(&due, "fetch")[0]["id"], 2);
    let forced = read(openui_session_refresh(c.0));
    assert_eq!(effects(&forced, "fetch")[0]["id"], 3);
    assert_error(&c.deliver(2, true, "null", 2300));
    let s = c.deliver(3, false, r#"{"not_found":true,"tools":["other"]}"#, 2400);
    assert_eq!(s["problems"][0]["source"], "query");
    assert_eq!(s["problems"][0]["statement_id"], "q");
    assert_eq!(s["problems"][0]["code"], "tool-not-found");
    let s = c.act(plan_id(&s, 1), "again", None);
    assert_eq!(effects(&s, "fetch")[0]["id"], 4);
    let s = c.deliver(4, false, "unavailable", 2600);
    assert_eq!(s["problems"][0]["code"], "tool-error");
    assert_eq!(s["problems"][0]["message"], "unavailable");
    let s = read(openui_session_refresh(c.0));
    assert_eq!(s["problems"], json!([]));
}

#[test]
fn plans_in_lists_are_registered_and_use_current_state() {
    let c = Client::new();
    let s = c.push(r#"$n = 1
$m = 2
root = Stack([Button("add", @Set($n, $n + 1)), Button("more", [@Reset($m,$n), @ToAssistant("OK")])])"#, true);
    let add = action(&s, 0);
    assert_eq!(
        *add,
        json!({"kind":"action","plan_id":1,"steps":1,"summary":[{"action":"Set","args":["$n",2]}]})
    );
    assert_eq!(action(&s, 1)[0]["plan_id"], 2);
    assert_eq!(action(&s, 1)[1]["plan_id"], 3);
    assert_eq!(
        action(&s, 1)[0]["summary"],
        json!([{"action":"Reset","args":["$m","$n"]}])
    );
    let s = c.act(1, "add", None);
    assert_eq!(s["state"]["$n"], 2);
    assert_eq!(action(&s, 0)["summary"][0]["args"], json!(["$n", 3]));
    c.write("m", "99");
    assert_eq!(c.act(2, "", None)["state"], json!({"$n":1,"$m":2}));
    assert_eq!(c.act(3, "", None)["effects"][0]["message"], "OK");
}

#[test]
fn plans_nested_in_map_data_are_clickable() {
    let c = Client::new();
    let s = c.push(
        r#"root = Stack([Table([Col("actions", [{items:[@ToAssistant("nested")]}])])])"#,
        true,
    );
    let plan = &children(&s)[0]["props"]["columns"][0]["props"]["data"][0]["items"][0];
    assert_eq!(plan["kind"], "action", "{s}");
    let next = c.act(plan["plan_id"].as_u64().unwrap(), "", None);
    assert_eq!(next["effects"][0]["message"], "nested");
}

#[test]
fn multi_step_events_and_form_scope() {
    let c = Client::new();
    let s = c.push(r#"$n = 1
root = Stack([Button("send", Action([@Set($n, 5), @ToAssistant("sent", {id:1}), @OpenUrl("https://example.org"), @CopyToClipboard("copy")]))])"#, true);
    assert_eq!(action(&s, 0)["steps"], 4);
    assert_eq!(
        action(&s, 0)["summary"],
        json!([
            {"action":"Set","args":["$n",5]},
            {"action":"ToAssistant","args":["sent",{"id":1}]},
            {"action":"OpenUrl","args":["https://example.org"]},
            {"action":"CopyToClipboard","args":["copy"]}
        ])
    );
    c.field(None, "note", r#""test""#);
    c.field(Some(""), "phone", "123");
    let s = c.field(Some("order"), "item", r#""tea""#);
    let form = json!({"order":{"item":{"componentType":"input","value":"tea"}}});
    assert_eq!(s["state"]["order"], form["order"]);
    let s = c.act(plan_id(&s, 0), "send", Some("order"));
    assert_eq!(s["state"]["$n"], 5);
    let events = effects(&s, "event");
    assert_eq!(events.len(), 3);
    assert_eq!(
        *events[0],
        json!({"type":"event","kind":"continue_conversation","message":"sent",
        "params":{"context":{"id":1}},"form_name":"order","form_state":form})
    );
    assert_eq!(events[1]["kind"], "open_url");
    assert_eq!(events[1]["params"], json!({"url":"https://example.org"}));
    assert_eq!(events[2]["kind"], "CopyToClipboard");
    assert_eq!(events[2]["params"], json!({"text":"copy"}));
    let s = c.act(0, "fallback", Some(""));
    assert_eq!(s["effects"][0]["message"], "fallback");
    assert_eq!(s["effects"][0]["kind"], "continue_conversation");
    assert!(s["effects"][0]["form_name"].is_null());
    assert_eq!(s["effects"][0]["form_state"], s["state"]);
    assert_eq!(s["state"]["note"]["value"], "test");
    assert_eq!(s["state"]["phone"]["value"], 123);
}

#[test]
fn mutation_continues_only_after_success() {
    for ok in [false, true] {
        let c = Client::new();
        let s = c.push(
            r#"$saved = 0
root = Stack([go, Text(save.status)])
save = Mutation("create", {title:"Bug"})
go = Button("save", Action([@Run(save), @Set($saved, save.data.id), @ToAssistant("done")]))"#,
            true,
        );
        assert!(effects(&s, "fetch").is_empty());
        assert_eq!(
            action(&s, 0)["summary"][0],
            json!({"action":"Run","args":["save"]})
        );
        let s = c.act(plan_id(&s, 0), "save", Some("form"));
        assert_eq!(
            s["effects"],
            json!([{"type":"fetch","mutation":true,"id":1,
            "statement":"save","tool":"create","args":{"title":"Bug"}}])
        );
        assert_eq!(children(&s)[1]["props"]["text"], "loading");
        assert_eq!(s["state"]["$saved"], 0);
        assert_eq!(c.act(1, "save", None)["effects"], json!([]));
        let s = c.deliver(1, ok, if ok { r#"{"id":7}"# } else { "failed" }, 10);
        assert_eq!(s["ok"], true);
        if ok {
            assert_eq!(children(&s)[1]["props"]["text"], "success");
            assert_eq!(s["state"]["$saved"], 7);
            assert_eq!(action(&s, 0)["summary"][1]["args"], json!(["$saved", 7]));
            let events = effects(&s, "event");
            assert_eq!(events.len(), 1);
            assert_eq!(events[0]["message"], "done");
            assert_eq!(events[0]["form_name"], "form");
        } else {
            assert_eq!(children(&s)[1]["props"]["text"], "error");
            assert_eq!(s["state"]["$saved"], 0);
            assert!(effects(&s, "event").is_empty());
        }
        assert_error(&c.deliver(1, true, "null", 20));
    }
}

#[test]
fn rules_report_only_the_first_failure_and_handle_bad_json() {
    for (rules, good, bad) in [
        (json!({"required":true}), json!(false), json!([])),
        (json!({"email":true}), json!("a@b.co"), json!("no")),
        (json!({"min":2}), json!(2), json!(1)),
        (json!({"max":5}), json!(5), json!(6)),
        (json!({"minLength":2}), json!("😀"), json!("a")),
        (json!({"maxLength":2}), json!("ab"), json!("abc")),
        (json!({"pattern":"^[A-Z]+$"}), json!("ABC"), json!("abc")),
    ] {
        let rules = rules.to_string();
        assert_eq!(valid(&good.to_string(), &rules), json!({"valid":true}));
        let failed = valid(&bad.to_string(), &rules);
        assert_eq!(failed["valid"], false, "{rules}");
        assert!(!failed["error"].as_str().unwrap().is_empty());
    }
    for (value, rules) in [("null", "{"), ("[", "{}"), ("1", "[]")] {
        assert_eq!(valid(value, rules)["valid"], false);
    }
    let first = valid(r#""x""#, r#"{"minLength":2,"email":true}"#);
    assert_eq!(first, valid(r#""x""#, r#"{"minLength":2}"#));
    assert_ne!(first, valid(r#""x""#, r#"{"email":true,"minLength":2}"#));
}

#[test]
fn streaming_patch_preserves_state_and_cancels_cleanly() {
    let c = Client::new();
    let base = "root = Stack([a])\n$gain = 0.25\na = Text($gain)\n";
    let init = c.push(base, true);
    assert_eq!(init["ok"], true);
    assert_eq!(c.write("gain", "0.75")["state"]["$gain"], 0.75);

    let push_patch = |chunk: &str, is_final: bool| {
        read(unsafe {
            openui_session_push_patch(c.0, chunk.as_ptr().cast(), chunk.len(), is_final)
        })
    };

    // Partial line without newline keeps existing root untouched.
    let s1 = push_patch("$tone = 0.8", false);
    assert_eq!(s1["ok"], true);
    assert_eq!(s1["streaming"], true);
    assert_eq!(children(&s1).as_array().unwrap().len(), 1);
    assert_eq!(s1["state"]["$gain"], 0.75);

    // Complete lines merge incrementally while preserving user-edited $gain.
    let s2 = push_patch("\nb = Text($tone)\nroot = Stack([a, b])\n", false);
    assert_eq!(s2["ok"], true);
    assert_eq!(children(&s2).as_array().unwrap().len(), 2);
    assert_eq!(s2["state"]["$gain"], 0.75);
    assert_eq!(s2["state"]["$tone"], 0.8);

    // Cancel rolls back structure to base while keeping user state intact.
    let cancelled = read(openui_session_cancel_patch(c.0));
    assert_eq!(cancelled["ok"], true);
    assert_eq!(cancelled["streaming"], false);
    assert_eq!(children(&cancelled).as_array().unwrap().len(), 1);
    assert_eq!(cancelled["state"]["$gain"], 0.75);

    // Finalized streaming patch commits source and preserves user-edited $gain even if patch declares $gain default.
    let _ = push_patch("$gain = 0.1\n$sub = 0.5\n", false);
    let fin = push_patch("b = Text($sub)\nroot = Stack([a, b])\n", true);
    assert_eq!(fin["ok"], true);
    assert_eq!(fin["streaming"], false);
    assert_eq!(children(&fin).as_array().unwrap().len(), 2);
    assert_eq!(fin["state"]["$gain"], 0.75);
    assert_eq!(fin["state"]["$sub"], 0.5);

    let committed = take(openui_session_source(c.0));
    assert!(committed.contains("b = Text($sub)"), "{committed}");

    // Finalized patch with truncated/unclosed syntax restores previous committed program and returns ok=false.
    let bad_fin = push_patch("c = Text(\"unclosed", true);
    assert_eq!(bad_fin["ok"], false);
    assert_eq!(bad_fin["streaming"], false);
    assert_eq!(children(&bad_fin).as_array().unwrap().len(), 2);
    assert_eq!(bad_fin["state"]["$gain"], 0.75);
    let after_bad = take(openui_session_source(c.0));
    assert_eq!(after_bad, committed);
}
