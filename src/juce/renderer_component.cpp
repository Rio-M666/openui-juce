#include <openui_juce/renderer_component.h>

#include <deque>
#include <set>
#include <utility>

namespace openui {
namespace {

using juce::String;
using juce::var;

bool onMessageThread() {
    return juce::MessageManager::existsAndIsCurrentThread();
}

Snapshot unavailable(const RendererComponent& renderer) {
    Snapshot result;
    result.error = onMessageThread() ? renderer.initError() : "RendererComponent requires the JUCE message thread";
    return result;
}

void detach(juce::Component& component) {
    if (auto* parent = component.getParentComponent())
        parent->removeChildComponent(&component);
}

// A factory may retain individual functions even after its adapter has gone.
RenderContext scopedContext(RenderContext ctx, uint64_t token) {
    const auto guard = [live = ctx.isLive, token](auto callback) {
        return [live, token, callback = std::move(callback)](const auto&... args) {
            if (live(token))
                callback(args...);
        };
    };
    ctx.writeState = guard(std::move(ctx.writeState));
    ctx.setField = guard(std::move(ctx.setField));
    ctx.triggerAction = guard(std::move(ctx.triggerAction));
    return ctx;
}

// The runtime stores edits to unbound fields separately from their initial props.
var storedField(const UiNode& node, const String& scope, const var& state) {
    const auto name = node.getStringProp("name");
    if (name.isEmpty() || node.getBinding("value") || node.getBinding("checked"))
        return {};
    const auto fields = scope.isEmpty() ? state : state.getProperty(scope, {});
    const auto entry = fields.getProperty(name, {});
    return entry["componentType"].toString() == node.type ? entry["value"] : var{};
}

} // namespace

struct RendererComponent::WakeScheduler final : public juce::Timer {
    explicit WakeScheduler(RendererComponent& owner) : owner_(owner) {}

    void scheduleAt(uint64_t targetMs) {
        const auto now = RendererComponent::nowMs();
        const int delayMs = targetMs > now
            ? static_cast<int>(juce::jmin<uint64_t>(targetMs - now, 600000ULL))
            : 1;
        startTimer(juce::jmax(1, delayMs));
    }

    void timerCallback() override {
        stopTimer();
        if (owner_.isReady())
            owner_.applySnapshot(owner_.session_->tick(RendererComponent::nowMs()));
    }

private:
    RendererComponent& owner_;
};

RendererComponent::RendererComponent(const String& spec, ComponentRegistry registry)
    : registry_(std::move(registry)),
      wakeScheduler_(std::make_unique<WakeScheduler>(*this)),
      safeSelf_(this) {
    jassert(onMessageThread());
    session_ = Session::create(spec, &initError_);
    setOpaque(true);
    contentHost_.setOpaque(true);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setScrollBarThickness(10);
    viewport_.setViewedComponent(&contentHost_, false);
    addAndMakeVisible(viewport_);
}

RendererComponent::~RendererComponent() {
    jassert(onMessageThread());
    if (wakeScheduler_)
        wakeScheduler_->stopTimer();
    reconciler_.clear({});
    contentHost_.rootAdapter = nullptr;
    viewport_.setViewedComponent(nullptr, false);
    contentHost_.removeAllChildren();
    adapters_.clear();
}

bool RendererComponent::setLibrarySpec(const String& spec, String* errorOut) {
    if (!onMessageThread()) {
        if (errorOut)
            *errorOut = unavailable(*this).error;
        return false;
    }

    String error;
    auto next = Session::create(spec, &error);
    if (errorOut)
        *errorOut = error;
    if (!next) {
        if (!isReady())
            initError_ = error;
        return false;
    }

    if (wakeScheduler_)
        wakeScheduler_->stopTimer();
    session_ = std::move(next);
    initError_.clear();
    applySnapshot(session_->snapshot());
    return true;
}

void RendererComponent::setTheme(const Theme& theme) {
    if (!onMessageThread())
        return;
    theme_ = theme;
    repaint();
    if (isReady())
        applySnapshot(session_->snapshot());
}

Snapshot RendererComponent::pushChunk(const String& chunk, bool isFinal) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->push(chunk, isFinal));
}

Snapshot RendererComponent::applyPatch(const String& patch) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->applyPatch(patch));
}

Snapshot RendererComponent::pushPatchChunk(const String& chunk, bool isFinal) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->pushPatch(chunk, isFinal));
}

Snapshot RendererComponent::cancelPatchStream() {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->cancelPatch());
}

String RendererComponent::currentSource() const {
    if (!onMessageThread() || !isReady())
        return {};
    return session_->currentSource();
}

Snapshot RendererComponent::reset() {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    if (wakeScheduler_)
        wakeScheduler_->stopTimer();
    return applySnapshot(session_->reset());
}

Snapshot RendererComponent::writeState(const String& name, const var& value) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->writeState(name, value));
}

Snapshot RendererComponent::setField(const String& formName, const String& componentType,
                                     const String& fieldName, const var& value) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->setField(formName, componentType, fieldName, value));
}

uint64_t RendererComponent::nowMs() {
    return static_cast<uint64_t>(juce::Time::getMillisecondCounterHiRes());
}

Snapshot RendererComponent::deliverToolResult(uint64_t id, const var& result) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->deliverToolResult(id, result, nowMs()));
}

Snapshot RendererComponent::deliverToolError(uint64_t id, const String& message) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->deliverToolError(id, message, nowMs()));
}

Snapshot RendererComponent::deliverToolNotFound(uint64_t id, const std::vector<String>& tools) {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->deliverToolNotFound(id, tools, nowMs()));
}

Snapshot RendererComponent::refreshQueries() {
    if (!onMessageThread() || !isReady())
        return unavailable(*this);
    return applySnapshot(session_->refresh());
}

ComponentAdapter* RendererComponent::findAdapterById(const String& id) const {
    const auto it = adapters_.find(id);
    return it == adapters_.end() ? nullptr : it->second.get();
}

RenderContext RendererComponent::makeContext(const String& scope) {
    RenderContext ctx;
    ctx.theme = theme_;
    ctx.activeFormName = scope;
    const auto safe = safeSelf_;
    ctx.isLive = [safe](uint64_t token) {
        return onMessageThread() && safe != nullptr && safe->reconciler_.isLive(token);
    };
    ctx.writeState = [safe](const String& name, const var& value) {
        if (safe != nullptr)
            safe->writeState(name, value);
    };
    ctx.setField = [safe](const String& form, const String& type, const String& name, const var& value) {
        if (safe != nullptr)
            safe->setField(form, type, name, value);
    };
    ctx.triggerAction = [safe](uint64_t plan, const String& label, const String& form) {
        if (safe != nullptr && safe->isReady())
            safe->applySnapshot(safe->session_->act(plan, label, form));
    };
    return ctx;
}

void RendererComponent::updateFormScopes() {
    // Seed parent links. Reconciler visits parents first, so we can replace each
    // link with the actual inherited scope as soon as its parent has updated.
    formScopes_.clear();
    const auto visit = [&](auto& self, const UiNode& node) -> void {
        for (const auto& child : node.children) {
            formScopes_[child.id] = node.id;
            self(self, child);
        }
    };
    if (lastSnapshot_.root)
        visit(visit, *lastSnapshot_.root);
}

Snapshot RendererComponent::applySnapshot(Snapshot snap) {
    jassert(onMessageThread());
    // A host may deliver a tool result synchronously. Keep a FIFO for each
    // active renderer only for the duration of its outermost call.
    static thread_local std::map<RendererComponent*, std::deque<Snapshot>> pending;
    if (isApplying_) {
        pending[this].push_back(snap);
        return snap;
    }

    const auto safe = safeSelf_;
    isApplying_ = true;
    const juce::ScopeGuard finish { [this, safe] {
        pending.erase(this);
        if (safe != nullptr)
            safe->isApplying_ = false;
    } };

    // Keep callback arguments alive independently of the renderer. Appending
    // to a deque preserves references to frames already being dispatched.
    const Snapshot* frame = &snap;
    for (;;) {
        lastSnapshot_ = *frame;
        const auto start = juce::Time::getMillisecondCounterHiRes();
        updateFormScopes();

        std::set<String> reconnect;
        ReconcileCallbacks callbacks;
        callbacks.onRemove = [&](const String& id, uint64_t) {
            if (auto it = adapters_.find(id); it != adapters_.end()) {
                auto retired = std::move(it->second);
                adapters_.erase(it);
                if (contentHost_.rootAdapter == retired.get())
                    contentHost_.rootAdapter = nullptr;
                retired->component().setVisible(false);
                detach(retired->component());
                // Defer deletion past the active JUCE event stack so a control
                // whose own onClick/onValueChange triggered removal never hits UAF.
                auto shared = std::shared_ptr<ComponentAdapter>(std::move(retired));
                juce::MessageManager::callAsync([shared]() mutable { shared.reset(); });
            }
            childOrder_.erase(id);
        };

        const auto mount = [&](const UiNode& node, uint64_t token, bool create) {
            const auto parentId = formScopes_[node.id];
            auto* parent = findAdapterById(parentId);
            auto& scope = formScopes_[node.id];
            scope = parent ? parent->formScopeName() : String{};
            if (parent && scope.isEmpty())
                scope = formScopes_[parentId];

            const auto ctx = scopedContext(makeContext(scope), token);
            const auto field = storedField(node, scope, lastSnapshot_.state);
            const UiNode* view = &node;
            UiNode edited;
            if (!field.isVoid() && node.props.getDynamicObject()) {
                edited = node;
                edited.props = node.props.clone();
                edited.props.getDynamicObject()->setProperty("value", field);
                view = &edited;
            }

            if (create) {
                adapters_[node.id] = registry_.create(*view, token, ctx);
                // A type replacement keeps its ID, so onReorder may not fire.
                if (parent)
                    reconnect.insert(parentId);
            } else {
                auto& adapter = *adapters_.at(node.id);
                auto* expected = parent ? &parent->component() : &contentHost_;
                if (adapter.component().getParentComponent() != expected)
                    detach(adapter.component());
                adapter.update(*view, ctx);
            }
        };
        callbacks.onCreate = [&](const UiNode& n, uint64_t t) { mount(n, t, true); };
        callbacks.onUpdate = [&](const UiNode& n, uint64_t t) { mount(n, t, false); };

        const auto connect = [&](const String& id, const std::vector<String>& order) {
            std::vector<ComponentAdapter*> children;
            children.reserve(order.size());
            for (const auto& child : order)
                if (auto* adapter = findAdapterById(child))
                    children.push_back(adapter);
            if (auto* adapter = findAdapterById(id))
                adapter->setChildren(children);
        };
        callbacks.onReorder = [&](const String& id, const std::vector<String>& order) {
            childOrder_[id] = order;
            connect(id, order);
            reconnect.erase(id);
        };

        const auto diff = reconciler_.reconcile(lastSnapshot_.root, callbacks);
        for (const auto& parent : reconnect)
            connect(parent, childOrder_.at(parent));

        const auto layoutStart = juce::Time::getMillisecondCounterHiRes();
        rootId_ = reconciler_.rootId();
        contentHost_.rootAdapter = findAdapterById(rootId_);
        if (auto* root = contentHost_.rootAdapter) {
            auto& component = root->component();
            if (component.getParentComponent() != &contentHost_)
                contentHost_.addAndMakeVisible(component);
        }
        updateLayout();
        const auto end = juce::Time::getMillisecondCounterHiRes();
        const auto parse = lastSnapshot_.parseMs;
        const auto decode = lastSnapshot_.decodeMs;
        const RenderMetrics metrics {parse, decode, diff.reconcileMs, end - layoutStart,
                                     parse + decode + (end - start), diff.created, diff.reused,
                                     diff.replaced, diff.removed, diff.reordered, diff.totalNodes};
        lastMetrics_ = metrics;

        // Host code can even destroy the renderer from inside a callback.
        dispatchEffects(frame->effects);
        if (safe == nullptr)
            break;
        if (auto complete = onRenderComplete)
            complete(metrics, *frame);
        if (safe == nullptr)
            break;

        const auto it = pending.find(this);
        if (it == pending.end())
            break;
        auto& queue = it->second;
        if (frame != &snap)
            queue.pop_front();
        if (queue.empty())
            break;
        frame = &queue.front();
    }
    return snap;
}

void RendererComponent::dispatchEffects(const std::vector<Effect>& effects) {
    const auto safe = safeSelf_;
    for (const auto& effect : effects) {
        if (effect.type == Effect::Type::Event) {
            if (auto event = onHostEvent)
                event(effect.event);
        } else if (effect.type == Effect::Type::Fetch) {
            if (auto fetch = onToolFetch)
                fetch(effect.fetch);
        } else if (effect.type == Effect::Type::Wake) {
            if (wakeScheduler_)
                wakeScheduler_->scheduleAt(effect.wakeAtMs);
        }
        if (safe == nullptr)
            return;
    }
}

void RendererComponent::paint(juce::Graphics& g) {
    g.fillAll(theme_.background);
}

void RendererComponent::resized() {
    viewport_.setBounds(getLocalBounds());
    updateLayout();
}

void RendererComponent::updateLayout() {
    contentHost_.theme = theme_;
    viewport_.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, theme_.border);
    const int fullWidth = juce::jmax(1, viewport_.getWidth());
    const int slimWidth = juce::jmax(1, fullWidth - viewport_.getScrollBarThickness());
    int width = fullWidth;
    if (auto* root = contentHost_.rootAdapter) {
        // Check slimWidth first when already overflowing so child text caches
        // do not ping-pong between fullWidth and slimWidth every frame.
        if (contentHost_.getHeight() > viewport_.getHeight()) {
            width = root->preferredHeight(slimWidth) > viewport_.getHeight() ? slimWidth : fullWidth;
        } else if (root->preferredHeight(fullWidth) > viewport_.getHeight()) {
            width = slimWidth;
        }
    }
    contentHost_.relayout(width);
    contentHost_.repaint();
}

void RendererComponent::ContentHost::paint(juce::Graphics& g) {
    g.fillAll(theme.background);
}

void RendererComponent::ContentHost::relayout(int width) {
    width = juce::jmax(1, width);
    const int height = rootAdapter ? juce::jmax(1, rootAdapter->preferredHeight(width)) : 0;
    if (getWidth() == width && getHeight() == height)
        resized();
    else
        setSize(width, height);
}

void RendererComponent::ContentHost::resized() {
    if (rootAdapter) {
        auto& component = rootAdapter->component();
        if (component.getBounds() != getLocalBounds())
            component.setBounds(getLocalBounds());
        else if (rootAdapter->isContainer())
            component.resized();
    }
}

#if !JUCE_MAC
void activateNativeGuiApplication() {}
#endif

} // namespace openui
