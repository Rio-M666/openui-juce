//! Shared by the two integration tests only. All calls use the C ABI.
use std::ffi::{c_char, CStr};
use std::ptr;

use openui_juce_bridge::*;
use serde_json::Value as J;

pub const LIBRARY: &str = include_str!("../../../tests/fixtures/openui-1.0/library.json");

pub fn take(ptr: *mut c_char) -> String {
    assert!(!ptr.is_null(), "unexpected NULL from bridge");
    let text = unsafe { CStr::from_ptr(ptr) }.to_str().unwrap().to_owned();
    openui_string_free(ptr);
    text
}

pub fn read(ptr: *mut c_char) -> J {
    serde_json::from_str(&take(ptr)).unwrap()
}

pub fn valid(value: &str, rules: &str) -> J {
    read(unsafe {
        openui_validate_rules(
            value.as_ptr().cast(),
            value.len(),
            rules.as_ptr().cast(),
            rules.len(),
        )
    })
}

pub struct Client(pub *mut OpenUiSession);

impl Drop for Client {
    fn drop(&mut self) {
        openui_session_destroy(self.0);
    }
}

impl Client {
    pub fn new() -> Self {
        let mut err = ptr::null_mut();
        let handle =
            unsafe { openui_session_new(LIBRARY.as_ptr().cast(), LIBRARY.len(), &mut err) };
        assert!(err.is_null(), "{}", take(err));
        assert!(!handle.is_null());
        Self(handle)
    }

    pub fn push(&self, source: &str, end: bool) -> J {
        read(unsafe { openui_session_push(self.0, source.as_ptr().cast(), source.len(), end) })
    }

    pub fn patch(&self, patch: &str) -> J {
        read(unsafe { openui_session_apply_patch(self.0, patch.as_ptr().cast(), patch.len()) })
    }

    pub fn write(&self, name: &str, value: &str) -> J {
        read(unsafe {
            openui_session_write_state(
                self.0,
                name.as_ptr().cast(),
                name.len(),
                value.as_ptr().cast(),
                value.len(),
            )
        })
    }

    pub fn field(&self, form: Option<&str>, name: &str, value: &str) -> J {
        let (form, len) = form_parts(form);
        read(unsafe {
            openui_session_set_field(
                self.0,
                form,
                len,
                c"input".as_ptr(),
                5,
                name.as_ptr().cast(),
                name.len(),
                value.as_ptr().cast(),
                value.len(),
            )
        })
    }

    pub fn act(&self, id: u64, label: &str, form: Option<&str>) -> J {
        let (form, len) = form_parts(form);
        read(unsafe {
            openui_session_act(self.0, id, label.as_ptr().cast(), label.len(), form, len)
        })
    }

    pub fn deliver(&self, id: u64, ok: bool, payload: &str, now: u64) -> J {
        read(unsafe {
            openui_session_deliver_tool(self.0, id, ok, payload.as_ptr().cast(), payload.len(), now)
        })
    }

    pub fn snapshot(&self) -> J {
        read(openui_session_snapshot(self.0))
    }
}

fn form_parts(form: Option<&str>) -> (*const c_char, usize) {
    form.map_or((ptr::null(), 0), |s| (s.as_ptr().cast(), s.len()))
}
