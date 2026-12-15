#pragma once

#include <openui_juce/bridge_c.h>
#include <openui_juce/component_registry.h>
#include <openui_juce/llm_stream_client.h>
#include <openui_juce/reconciler.h>
#include <openui_juce/renderer_component.h>
#include <openui_juce/session.h>
#include <openui_juce/stream_controller.h>
#include <openui_juce/types.h>

namespace openui {

/**
 * Ready-to-use `LlmStreamClient::Callbacks::dispatch` marshaler that delivers
 * coalesced per-request chunks and terminal events safely on the JUCE message thread.
 */
inline LlmStreamClient::Dispatcher messageThreadDispatcher() {
    return [](std::function<void()> task) {
        juce::MessageManager::callAsync(std::move(task));
    };
}

} // namespace openui
