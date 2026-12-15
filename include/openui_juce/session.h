#pragma once

#include <openui_juce/bridge_c.h>
#include <openui_juce/types.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace openui {

/**
 * RAII wrapper around the single-threaded Rust OpenUI Lang session handle.
 *
 * Threading: use from a single thread (e.g., JUCE message thread). Never call from
 * a real-time audio callback thread.
 */
class Session {
public:
    static std::unique_ptr<Session> create(const juce::String& librarySpecJson,
                                           juce::String* errorOut = nullptr);

    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&& other) noexcept;
    Session& operator=(Session&& other) noexcept;

    bool isValid() const noexcept { return handle_ != nullptr; }

    Snapshot reset();
    Snapshot push(const juce::String& chunk, bool isFinal = false);
    Snapshot applyPatch(const juce::String& patch);
    Snapshot pushPatch(const juce::String& chunk, bool isFinal = false);
    Snapshot cancelPatch();
    juce::String currentSource() const;
    Snapshot writeState(const juce::String& name, const juce::var& value);
    Snapshot setField(const juce::String& formName,
                      const juce::String& componentType,
                      const juce::String& fieldName,
                      const juce::var& value);
    Snapshot act(uint64_t planId,
                 const juce::String& label = {},
                 const juce::String& formName = {});
    Snapshot deliverToolResult(uint64_t fetchId, const juce::var& result, uint64_t nowMs);
    Snapshot deliverToolError(uint64_t fetchId, const juce::String& errorMessage, uint64_t nowMs);
    Snapshot deliverToolNotFound(uint64_t fetchId,
                                 const std::vector<juce::String>& availableTools,
                                 uint64_t nowMs);
    Snapshot tick(uint64_t nowMs);
    Snapshot refresh();
    Snapshot snapshot() const;

    static ValidationResult validateRules(const juce::var& value, const juce::var& rules);

private:
    explicit Session(OpenUiSession* handle) noexcept;
    Snapshot consumeJsonOutput(char* rawJson) const;

    OpenUiSession* handle_ = nullptr;
};

} // namespace openui
