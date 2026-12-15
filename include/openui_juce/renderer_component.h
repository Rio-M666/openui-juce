#pragma once

#include <openui_juce/component_registry.h>
#include <openui_juce/reconciler.h>
#include <openui_juce/session.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <memory>

namespace openui {

struct RenderMetrics {
    double parseMs = 0.0;
    double decodeMs = 0.0;
    double reconcileMs = 0.0;
    double layoutMs = 0.0;
    double totalMs = 0.0;
    int created = 0;
    int reused = 0;
    int replaced = 0;
    int removed = 0;
    int reordered = 0;
    int totalNodes = 0;
};

/**
 * Drop-in native JUCE Component that parses, reconciles, and renders OpenUI Lang streams
 * without a WebView.
 *
 * Threading: all methods must be invoked on the JUCE message thread.
 */
class RendererComponent : public juce::Component {
public:
    using ToolDeliverFn = std::function<void(bool ok, const juce::var& resultOrError)>;

    explicit RendererComponent(const juce::String& librarySpecJson = defaultLibrarySpecJson(),
                               ComponentRegistry registry = ComponentRegistry::createDefault());
    ~RendererComponent() override;

    bool isReady() const noexcept { return session_ != nullptr && session_->isValid(); }
    juce::String initError() const { return initError_; }

    /** Re-initialize with a different LibrarySpec (clears live components). */
    bool setLibrarySpec(const juce::String& librarySpecJson, juce::String* errorOut = nullptr);

    ComponentRegistry& registry() noexcept { return registry_; }
    const ComponentRegistry& registry() const noexcept { return registry_; }

    Theme& theme() noexcept { return theme_; }
    const Theme& theme() const noexcept { return theme_; }
    void setTheme(const Theme& newTheme);

    /** Stream an OpenUI Lang chunk and reconcile live native components. */
    Snapshot pushChunk(const juce::String& chunk, bool isFinal = false);

    /** Apply an incremental edit patch (OpenUI spec section 7). */
    Snapshot applyPatch(const juce::String& patch);

    /**
     * Stream an incremental edit patch chunk-by-chunk onto the live UI without
     * resetting existing native components or user edits (ideal for Live LLM morphing).
     */
    Snapshot pushPatchChunk(const juce::String& chunk, bool isFinal = false);

    /** Abort an in-flight streaming patch and restore the pre-patch program cleanly. */
    Snapshot cancelPatchStream();

    /** Current committed OpenUI Lang source (useful as context for follow-up LLM prompts). */
    juce::String currentSource() const;

    /** Reset session and clear all rendered components. */
    Snapshot reset();

    /** Programmatically update a reactive `$var` state value. */
    Snapshot writeState(const juce::String& name, const juce::var& value);

    /** Programmatically update a form field. */
    Snapshot setField(const juce::String& formName,
                      const juce::String& componentType,
                      const juce::String& fieldName,
                      const juce::var& value);

    /** Deliver host tool responses for pending Query/Mutation fetch effects. */
    Snapshot deliverToolResult(uint64_t fetchId, const juce::var& result);
    Snapshot deliverToolError(uint64_t fetchId, const juce::String& errorMessage);
    Snapshot deliverToolNotFound(uint64_t fetchId, const std::vector<juce::String>& availableTools);

    /** Force-refresh all queries. */
    Snapshot refreshQueries();

    const Snapshot& lastSnapshot() const noexcept { return lastSnapshot_; }
    const RenderMetrics& lastMetrics() const noexcept { return lastMetrics_; }
    const Reconciler& reconciler() const noexcept { return reconciler_; }

    /** Lookup a live ComponentAdapter by stable UiNode id (for testing/inspection). */
    ComponentAdapter* findAdapterById(const juce::String& nodeId) const;
    size_t liveAdapterCount() const noexcept { return adapters_.size(); }

    /** Host callbacks (invoked on the JUCE message thread). */
    std::function<void(const HostEvent& event)> onHostEvent;
    std::function<void(const ToolFetch& request)> onToolFetch;
    std::function<void(const RenderMetrics& metrics, const Snapshot& snapshot)> onRenderComplete;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct ContentHost : public juce::Component {
        ComponentAdapter* rootAdapter = nullptr;
        Theme theme;
        void paint(juce::Graphics& g) override;
        void resized() override;
        void relayout(int viewportWidth);
    };

    Snapshot applySnapshot(Snapshot snap);
    RenderContext makeContext(const juce::String& formScope);
    void dispatchEffects(const std::vector<Effect>& effects);
    void updateFormScopes();
    void updateLayout();
    static uint64_t nowMs();

    ComponentRegistry registry_;
    Theme theme_;
    std::unique_ptr<Session> session_;
    juce::String initError_;
    Reconciler reconciler_;

    std::map<juce::String, std::unique_ptr<ComponentAdapter>> adapters_;
    std::map<juce::String, juce::String> formScopes_;
    std::map<juce::String, std::vector<juce::String>> childOrder_;
    juce::String rootId_;

    Snapshot lastSnapshot_;
    RenderMetrics lastMetrics_;

    juce::Viewport viewport_;
    ContentHost contentHost_;
    struct WakeScheduler;
    std::unique_ptr<WakeScheduler> wakeScheduler_;
    bool isApplying_ = false;
    juce::Component::SafePointer<RendererComponent> safeSelf_;
};

/**
 * Promote a plain CLI-launched JUCE binary on macOS to a regular foreground GUI
 * application so native TextEditor controls receive keyboard and IME focus.
 * Safe no-op on non-macOS platforms.
 */
void activateNativeGuiApplication();

} // namespace openui
