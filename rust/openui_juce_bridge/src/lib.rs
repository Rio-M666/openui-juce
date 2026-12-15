//! C ABI for include/openui_juce/bridge_c.h.

mod session;
mod snapshot;

use std::collections::HashMap;
use std::ffi::{c_char, CString};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;
use std::sync::{Arc, LazyLock, Mutex};
use std::time::Instant;

use openui_lang::{ordered::OJ, rules, runtime::Effect, Value};
use serde_json::{json, Value as Json};
use session::Session;

#[repr(C)]
pub struct OpenUiSession {
    _opaque: [u8; 0],
}

type Handle = *mut OpenUiSession;
type Output = *mut c_char;

#[derive(Default)]
struct Sessions {
    last_id: usize,
    live: HashMap<usize, Arc<Mutex<Session>>>,
}

// Handles are unique tokens, never dereferenced. Hold the registry lock only for
// lookup so independent JUCE sessions can evaluate concurrently.
static SESSIONS: LazyLock<Mutex<Sessions>> = LazyLock::new(Mutex::default);
static STRINGS: LazyLock<Mutex<HashMap<usize, Vec<u8>>>> = LazyLock::new(Mutex::default);

fn guard<T: Default>(f: impl FnOnce() -> T) -> T {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(value) => value,
        Err(payload) => {
            // Even a panic payload's destructor could panic across the ABI.
            std::mem::forget(payload);
            T::default()
        }
    }
}

fn output(text: String) -> Output {
    let clean = if text.as_bytes().contains(&0) {
        text.replace('\0', "")
    } else {
        text
    };
    let mut bytes = CString::new(clean)
        .expect("NUL stripped")
        .into_bytes_with_nul();
    let ptr = bytes.as_mut_ptr().cast::<c_char>();
    STRINGS.lock().unwrap().insert(ptr.addr(), bytes);
    ptr
}

#[no_mangle]
pub extern "C" fn openui_string_free(ptr: Output) {
    guard(|| {
        STRINGS.lock().unwrap().remove(&ptr.addr());
    })
}

// As in the C header, a non-null buffer must be readable for len bytes for
// the duration of the call. No NUL terminator is required on input.
unsafe fn text<'a>(ptr: *const c_char, len: usize) -> Result<&'a str, String> {
    if ptr.is_null() {
        return Err("null input".into());
    }
    if len > isize::MAX as usize || ptr.addr().checked_add(len).is_none() {
        return Err("invalid input length".into());
    }
    std::str::from_utf8(std::slice::from_raw_parts(ptr.cast(), len))
        .map_err(|_| "invalid UTF-8".into())
}

unsafe fn form<'a>(ptr: *const c_char, len: usize) -> Result<Option<&'a str>, String> {
    if ptr.is_null() {
        if len == 0 {
            Ok(None)
        } else {
            Err("null input".into())
        }
    } else if len == 0 {
        Ok(None)
    } else {
        text(ptr, len).map(Some)
    }
}

fn value_json(input: &str) -> Result<Value, String> {
    serde_json::from_str(input)
        .map(|v| Value::from_json(&v))
        .map_err(|e| format!("invalid JSON: {e}"))
}

/// # Safety
/// Non-null spec bytes must be readable and a non-null error_out must be writable.
#[no_mangle]
pub unsafe extern "C" fn openui_session_new(
    spec: *const c_char,
    len: usize,
    error_out: *mut Output,
) -> Handle {
    guard(|| {
        if !error_out.is_null() {
            error_out.write(ptr::null_mut());
        }
        let session = match text(spec, len).and_then(Session::new) {
            Ok(s) => s,
            Err(e) => {
                if !error_out.is_null() {
                    error_out.write(output(e));
                }
                return ptr::null_mut();
            }
        };
        let mut sessions = SESSIONS.lock().unwrap();
        let Some(id) = sessions.last_id.checked_add(1) else {
            return ptr::null_mut();
        };
        sessions.last_id = id;
        sessions.live.insert(id, Arc::new(Mutex::new(session)));
        ptr::without_provenance_mut(id)
    })
}

#[no_mangle]
pub extern "C" fn openui_session_destroy(handle: Handle) {
    guard(|| {
        let session = SESSIONS.lock().unwrap().live.remove(&handle.addr());
        drop(session);
    })
}

fn with_session(handle: Handle, f: impl FnOnce(&mut Session) -> Json) -> Output {
    guard(|| {
        let Some(session) = SESSIONS.lock().unwrap().live.get(&handle.addr()).cloned() else {
            return ptr::null_mut();
        };
        let Ok(mut session) = session.lock() else {
            // A previous panic may have interrupted an update.
            return ptr::null_mut();
        };
        output(f(&mut session).to_string())
    })
}

fn call(handle: Handle, op: impl FnOnce(&mut Session) -> Result<Vec<Effect>, String>) -> Output {
    with_session(handle, |session| {
        let start = Instant::now();
        let result = op(session);
        session.snapshot(result, start)
    })
}

#[no_mangle]
pub extern "C" fn openui_session_reset(handle: Handle) -> Output {
    call(handle, |s| {
        s.reset();
        Ok(vec![])
    })
}

/// # Safety
/// A non-null chunk must be readable for len bytes.
#[no_mangle]
pub unsafe extern "C" fn openui_session_push(
    handle: Handle,
    chunk: *const c_char,
    len: usize,
    is_final: bool,
) -> Output {
    call(handle, |s| Ok(s.push(text(chunk, len)?, is_final)))
}

/// # Safety
/// A non-null patch chunk must be readable for len bytes.
#[no_mangle]
pub unsafe extern "C" fn openui_session_push_patch(
    handle: Handle,
    chunk: *const c_char,
    len: usize,
    is_final: bool,
) -> Output {
    with_session(handle, |s| {
        let start = Instant::now();
        match text(chunk, len) {
            Ok(input) => {
                let (effects, error) = s.push_patch(input, is_final);
                s.snapshot_with(effects, error, start)
            }
            Err(err) => s.snapshot(Err(err), start),
        }
    })
}

#[no_mangle]
pub extern "C" fn openui_session_cancel_patch(handle: Handle) -> Output {
    call(handle, |s| Ok(s.cancel_patch()))
}

#[no_mangle]
pub extern "C" fn openui_session_source(handle: Handle) -> Output {
    guard(|| {
        let Some(session) = SESSIONS.lock().unwrap().live.get(&handle.addr()).cloned() else {
            return ptr::null_mut();
        };
        let Ok(session) = session.lock() else {
            return ptr::null_mut();
        };
        output(session.source().to_string())
    })
}

/// # Safety
/// A non-null patch must be readable for len bytes.
#[no_mangle]
pub unsafe extern "C" fn openui_session_apply_patch(
    handle: Handle,
    patch: *const c_char,
    len: usize,
) -> Output {
    with_session(handle, |s| {
        let start = Instant::now();
        let result = text(patch, len).map(|p| s.patch(p));
        let mut snapshot = s.snapshot(result, start);
        // An edit changes the program's defaults, while the live Store keeps
        // user edits and even keys no longer declared by the new program.
        if snapshot["ok"] == true {
            let parsed = s.runtime.parsed();
            snapshot["statements"] = Json::from_iter(parsed.statements.keys().cloned());
            snapshot["state_defaults"] = Value::Map(parsed.state.clone()).to_json();
        }
        snapshot
    })
}

/// # Safety
/// Non-null inputs must be readable for their specified lengths.
#[no_mangle]
pub unsafe extern "C" fn openui_session_write_state(
    handle: Handle,
    name: *const c_char,
    name_len: usize,
    value: *const c_char,
    value_len: usize,
) -> Output {
    call(handle, |s| {
        let raw = text(name, name_len)?;
        let name = raw.strip_prefix('$').unwrap_or(raw);
        if name.is_empty() || name.starts_with('$') {
            return Err("invalid state name".into());
        }
        let value = value_json(text(value, value_len)?)?;
        Ok(s.runtime.write(&format!("${name}"), value))
    })
}

/// # Safety
/// Non-null inputs must be readable for their specified lengths.
#[no_mangle]
pub unsafe extern "C" fn openui_session_set_field(
    handle: Handle,
    form_name: *const c_char,
    form_len: usize,
    component: *const c_char,
    component_len: usize,
    field: *const c_char,
    field_len: usize,
    value: *const c_char,
    value_len: usize,
) -> Output {
    call(handle, |s| {
        Ok(s.runtime.set_field(
            form(form_name, form_len)?,
            text(component, component_len)?,
            text(field, field_len)?,
            value_json(text(value, value_len)?)?,
        ))
    })
}

/// # Safety
/// Non-null inputs must be readable for their specified lengths.
#[no_mangle]
pub unsafe extern "C" fn openui_session_act(
    handle: Handle,
    plan_id: u64,
    label: *const c_char,
    label_len: usize,
    form_name: *const c_char,
    form_len: usize,
) -> Output {
    call(handle, |s| {
        let plan = if plan_id == 0 {
            None
        } else {
            Some(s.plans.get(&plan_id).ok_or("unknown plan_id")?.clone())
        };
        Ok(s.runtime.act(
            text(label, label_len)?,
            form(form_name, form_len)?,
            plan.as_ref(),
        ))
    })
}

/// # Safety
/// A non-null payload must be readable for len bytes.
#[no_mangle]
pub unsafe extern "C" fn openui_session_deliver_tool(
    handle: Handle,
    fetch_id: u64,
    ok: bool,
    payload: *const c_char,
    len: usize,
    now_ms: u64,
) -> Output {
    call(handle, |s| {
        s.deliver(fetch_id, ok, text(payload, len)?, now_ms)
    })
}

#[no_mangle]
pub extern "C" fn openui_session_tick(handle: Handle, now_ms: u64) -> Output {
    call(handle, |s| Ok(s.runtime.tick(now_ms)))
}

#[no_mangle]
pub extern "C" fn openui_session_refresh(handle: Handle) -> Output {
    call(handle, |s| Ok(s.runtime.refresh()))
}

#[no_mangle]
pub extern "C" fn openui_session_snapshot(handle: Handle) -> Output {
    call(handle, |_| Ok(vec![]))
}

/// # Safety
/// Non-null inputs must be readable for their specified lengths.
#[no_mangle]
pub unsafe extern "C" fn openui_validate_rules(
    value: *const c_char,
    value_len: usize,
    rules: *const c_char,
    rules_len: usize,
) -> Output {
    guard(|| {
        let validate = || -> Result<(), String> {
            let v = value_json(text(value, value_len)?)?;
            // The first failing rule wins. serde_json's default object
            // representation would reorder the rules alphabetically.
            let ordered =
                OJ::parse(text(rules, rules_len)?).map_err(|e| format!("invalid JSON: {e}"))?;
            let OJ::Obj(fields) = ordered else {
                return Err("rules must be an object".into());
            };
            let r = Value::Map(
                fields
                    .into_iter()
                    .map(|(k, v)| (k, Value::from_json(&v.to_json())))
                    .collect(),
            );
            match rules::check(&v, &rules::parse(&r)) {
                None => Ok(()),
                Some(error) => Err(error),
            }
        };
        let reply = match validate() {
            Ok(()) => json!({"valid":true}),
            Err(error) => json!({"valid":false, "error":error}),
        };
        output(reply.to_string())
    })
}
