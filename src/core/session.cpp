#include <openui_juce/session.h>

#include <utility>

namespace openui {
namespace {

using BridgeString = std::unique_ptr<char, decltype(&openui_string_free)>;

} // namespace

Session::Session(OpenUiSession* handle) noexcept : handle_(handle) {}

std::unique_ptr<Session> Session::create(const juce::String& librarySpecJson, juce::String* errorOut) {
    char* rawError = nullptr;
    auto session = std::unique_ptr<Session>(new Session(nullptr));
    session->handle_ = openui_session_new(librarySpecJson.toRawUTF8(),
                                          librarySpecJson.getNumBytesAsUTF8(), &rawError);
    const BridgeString error(rawError, openui_string_free);
    if (!session->isValid()) {
        if (errorOut != nullptr)
            *errorOut = error ? juce::String::fromUTF8(error.get()) : "Could not create OpenUI session";
        return nullptr;
    }
    if (errorOut != nullptr)
        errorOut->clear();
    return session;
}

Session::~Session() {
    openui_session_destroy(handle_);
}

Session::Session(Session&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {}

Session& Session::operator=(Session&& other) noexcept {
    if (this != &other) {
        openui_session_destroy(handle_);
        handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
}

Snapshot Session::consumeJsonOutput(char* rawJson) const {
    const BridgeString json(rawJson, openui_string_free);
    if (!json) {
        Snapshot failure;
        failure.error = "OpenUI bridge returned no snapshot";
        return failure;
    }
    return decodeSnapshotJson(juce::String::fromUTF8(json.get()));
}

Snapshot Session::reset() {
    return consumeJsonOutput(openui_session_reset(handle_));
}

Snapshot Session::push(const juce::String& chunk, bool isFinal) {
    return consumeJsonOutput(openui_session_push(handle_, chunk.toRawUTF8(),
                                                  chunk.getNumBytesAsUTF8(), isFinal));
}

Snapshot Session::applyPatch(const juce::String& patch) {
    return consumeJsonOutput(openui_session_apply_patch(handle_, patch.toRawUTF8(), patch.getNumBytesAsUTF8()));
}

Snapshot Session::pushPatch(const juce::String& chunk, bool isFinal) {
    return consumeJsonOutput(openui_session_push_patch(handle_, chunk.toRawUTF8(),
                                                       chunk.getNumBytesAsUTF8(), isFinal));
}

Snapshot Session::cancelPatch() {
    return consumeJsonOutput(openui_session_cancel_patch(handle_));
}

juce::String Session::currentSource() const {
    const BridgeString raw(openui_session_source(handle_), openui_string_free);
    return raw ? juce::String::fromUTF8(raw.get()) : juce::String{};
}

Snapshot Session::writeState(const juce::String& name, const juce::var& value) {
    const auto json = juce::JSON::toString(value, true);
    return consumeJsonOutput(openui_session_write_state(handle_, name.toRawUTF8(), name.getNumBytesAsUTF8(),
                                                         json.toRawUTF8(), json.getNumBytesAsUTF8()));
}

Snapshot Session::setField(const juce::String& formName, const juce::String& componentType,
                           const juce::String& fieldName, const juce::var& value) {
    const auto json = juce::JSON::toString(value, true);
    return consumeJsonOutput(openui_session_set_field(handle_,
                                                       formName.toRawUTF8(), formName.getNumBytesAsUTF8(),
                                                       componentType.toRawUTF8(), componentType.getNumBytesAsUTF8(),
                                                       fieldName.toRawUTF8(), fieldName.getNumBytesAsUTF8(),
                                                       json.toRawUTF8(), json.getNumBytesAsUTF8()));
}

Snapshot Session::act(uint64_t planId, const juce::String& label, const juce::String& formName) {
    return consumeJsonOutput(openui_session_act(handle_, planId, label.toRawUTF8(), label.getNumBytesAsUTF8(),
                                                 formName.toRawUTF8(), formName.getNumBytesAsUTF8()));
}

Snapshot Session::deliverToolResult(uint64_t fetchId, const juce::var& result, uint64_t nowMs) {
    const auto json = juce::JSON::toString(result, true);
    return consumeJsonOutput(openui_session_deliver_tool(handle_, fetchId, true, json.toRawUTF8(),
                                                          json.getNumBytesAsUTF8(), nowMs));
}

Snapshot Session::deliverToolError(uint64_t fetchId, const juce::String& errorMessage, uint64_t nowMs) {
    return consumeJsonOutput(openui_session_deliver_tool(handle_, fetchId, false, errorMessage.toRawUTF8(),
                                                          errorMessage.getNumBytesAsUTF8(), nowMs));
}

Snapshot Session::deliverToolNotFound(uint64_t fetchId, const std::vector<juce::String>& availableTools,
                                      uint64_t nowMs) {
    juce::Array<juce::var> tools;
    for (const auto& name : availableTools)
        tools.add(name);
    juce::var payload(new juce::DynamicObject());
    payload.getDynamicObject()->setProperty("not_found", true);
    payload.getDynamicObject()->setProperty("tools", tools);
    return deliverToolError(fetchId, juce::JSON::toString(payload, true), nowMs);
}

Snapshot Session::tick(uint64_t nowMs) {
    return consumeJsonOutput(openui_session_tick(handle_, nowMs));
}

Snapshot Session::refresh() {
    return consumeJsonOutput(openui_session_refresh(handle_));
}

Snapshot Session::snapshot() const {
    return consumeJsonOutput(openui_session_snapshot(handle_));
}

ValidationResult Session::validateRules(const juce::var& value, const juce::var& rules) {
    const auto input = juce::JSON::toString(value, true);
    const auto spec = juce::JSON::toString(rules, true);
    const BridgeString output(openui_validate_rules(input.toRawUTF8(), input.getNumBytesAsUTF8(),
                                                    spec.toRawUTF8(), spec.getNumBytesAsUTF8()),
                              openui_string_free);
    if (!output)
        return {false, "OpenUI bridge returned no validation result"};

    const auto reply = juce::JSON::parse(juce::String::fromUTF8(output.get()));
    if (!reply["valid"].isBool())
        return {false, "Invalid validation result"};
    return {static_cast<bool>(reply["valid"]), reply["error"].toString()};
}

} // namespace openui
