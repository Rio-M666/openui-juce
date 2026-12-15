#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace openui {

struct LlmConfig {
    juce::String baseUrl = "https://api.openai.com/v1";
    juce::String apiKey;
    juce::String model = "gpt-4o-mini";
    juce::String systemPrompt;
    juce::String reasoningEffort;
    double temperature = 0.2;
    int timeoutMs = 60000;
    size_t maxResponseBytes = 512 * 1024;

    /** Load defaults from OPENAI_BASE_URL, OPENAI_API_KEY, and OPENAI_MODEL. */
    static LlmConfig fromEnvironment();
};

/**
 * Pure SSE frame parser for OpenAI-compatible Chat Completions streams
 * (`data: {"choices":[{"delta":{"content":"..."}}]}` and `data: [DONE]`).
 * Strips optional markdown ```openui / ``` fences incrementally so chunks can
 * be pushed directly to openui::RendererComponent::pushChunk().
 */
class SseContentExtractor {
public:
    struct Result {
        juce::String contentDelta;
        juce::String reasoningDelta;
        bool done = false;
        juce::String error;
    };

    void reset();
    Result feedBytes(const char* data, size_t numBytes);
    Result finish();
    bool sawTerminalSignal() const noexcept { return sawTerminalSignal_; }
    bool sawAnyEvent() const noexcept { return sawAnyEvent_; }
    const juce::String& finishReason() const noexcept { return finishReason_; }

private:
    juce::String stripFenceDelta(const juce::String& rawDelta);

    juce::String lineBuffer_;
    juce::String fenceBuffer_;
    juce::String finishReason_;
    bool sawFirstLine_ = false;
    bool insideFence_ = false;
    bool finished_ = false;
    bool sawTerminalSignal_ = false;
    bool sawAnyEvent_ = false;
};

/**
 * Build a concise OpenUI Lang system prompt from a LibrarySpec JSON and optional
 * domain-specific rules so an LLM outputs valid declarative OpenUI Lang directly.
 */
juce::String buildOpenUiSystemPrompt(const juce::String& librarySpecJson,
                                     const juce::String& domainInstructions = {});

/**
 * Asynchronous OpenAI-compatible SSE streaming client using JUCE's native
 * networking stack (zero extra dependencies on macOS; optional libcurl on Linux).
 *
 * Callbacks are invoked on the background worker thread; UI hosts should hop
 * to the JUCE message thread (e.g. juce::MessageManager::callAsync) before
 * calling RendererComponent::pushChunk().
 */
class LlmStreamClient {
public:
    using Dispatcher = std::function<void(std::function<void()>)>;

    struct Callbacks {
        std::function<void(const juce::String& chunk)> onChunk;
        std::function<void()> onComplete;
        std::function<void(const juce::String& errorMessage)> onError;
        std::function<void(const juce::String& reasoningChunk)> onReasoning;
        /**
         * Optional thread marshaler (e.g., `openui::messageThreadDispatcher()`).
         * When set, `LlmStreamClient` isolates chunks in a per-request buffer,
         * coalesces rapid SSE bursts onto the target thread, and suppresses all
         * stale callbacks immediately on `cancel()` or restart.
         */
        Dispatcher dispatch;
    };

    LlmStreamClient();
    ~LlmStreamClient();

    LlmStreamClient(const LlmStreamClient&) = delete;
    LlmStreamClient& operator=(const LlmStreamClient&) = delete;

    /** Start streaming a completion for `userPrompt`. Cancels any in-flight request. */
    bool start(const LlmConfig& config,
               const juce::String& userPrompt,
               Callbacks callbacks);

    /**
     * Cancel any active stream, invalidate its per-request state and generation
     * token immediately, and avoid stalling the calling thread if a socket is slow.
     */
    void cancel();

    /** Monotonic token incremented on every start() and cancel() to reject stale async events. */
    uint64_t currentGeneration() const noexcept { return activeGeneration_->load(std::memory_order_acquire); }

    bool isStreaming() const noexcept { return streaming_->load(std::memory_order_acquire); }

private:
    struct RequestState;
    class WorkerThread;
    void pruneRetiredWorkers();

    std::unique_ptr<WorkerThread> worker_;
    std::vector<std::unique_ptr<WorkerThread>> retiredWorkers_;
    std::shared_ptr<RequestState> activeRequest_;
    std::shared_ptr<std::atomic<uint64_t>> activeGeneration_;
    std::shared_ptr<std::atomic<bool>> streaming_;
};

} // namespace openui
