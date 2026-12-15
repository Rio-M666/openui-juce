#include <openui_juce/llm_stream_client.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace openui {
namespace {
using juce::JSON;
using juce::String;
using juce::var;

String errorMessage(const var& json) {
    const auto& error = json["error"];
    return error.isString() ? error.toString() : error["message"].toString();
}

String requestBody(const LlmConfig& config, const String& prompt) {
    const auto message = [](const String& role, const String& text) {
        var entry(new juce::DynamicObject());
        entry.getDynamicObject()->setProperty("role", role);
        entry.getDynamicObject()->setProperty("content", text);
        return entry;
    };
    var body(new juce::DynamicObject());
    auto& fields = *body.getDynamicObject();
    fields.setProperty("model", config.model);
    fields.setProperty("stream", true);
    fields.setProperty("temperature", config.temperature);
    if (config.reasoningEffort.isNotEmpty())
        fields.setProperty("reasoning_effort", config.reasoningEffort);
    fields.setProperty("messages", juce::Array<var>{message("system", config.systemPrompt),
                                                   message("user", prompt)});
    return JSON::toString(body, true);
}

String httpError(int status, juce::InputStream* stream) {
    String error = status > 0 ? "HTTP " + String(status) : "Could not connect to the LLM endpoint. Check OPENAI_BASE_URL.";
    if (stream != nullptr) {
        juce::MemoryOutputStream body;
        body.writeFromInputStream(*stream, 4096);
        const auto text = body.toString().trim();
        const auto detail = errorMessage(JSON::parse(text));
        if (text.isNotEmpty())
            error << " " << (detail.isEmpty() ? text : detail).substring(0, 512);
    }
    return error;
}
} // namespace

LlmConfig LlmConfig::fromEnvironment() {
    LlmConfig config;
    const auto load = [](const char* name, String& field) {
        const auto value = juce::SystemStats::getEnvironmentVariable(name, {}).trim();
        if (value.isNotEmpty())
            field = value;
    };
    load("OPENAI_BASE_URL", config.baseUrl);
    load("OPENAI_API_KEY", config.apiKey);
    load("OPENAI_MODEL", config.model);
    load("OPENAI_REASONING_EFFORT", config.reasoningEffort);
    return config;
}

void SseContentExtractor::reset() {
    *this = {};
}

String SseContentExtractor::stripFenceDelta(const String& rawDelta) {
    fenceBuffer_ += rawDelta;
    if (!sawFirstLine_) {
        const auto first = fenceBuffer_.trimStart();
        if (first.isEmpty() || first == "`" || first == "``")
            return {};
        if (first.startsWith("```")) {
            const auto newline = first.indexOfChar('\n');
            if (newline < 0)
                return {};
            const auto language = first.substring(3, newline).trim();
            if (language.isEmpty() || language.equalsIgnoreCase("openui") || language.equalsIgnoreCase("openui-lang")) {
                insideFence_ = true;
                fenceBuffer_ = first.substring(newline + 1);
            }
        }
        sawFirstLine_ = true;
    }

    // Only withhold a possible closing delimiter. Backticks within the program
    // are released unchanged as soon as more text follows.
    if (insideFence_) {
        const auto trimmed = fenceBuffer_.trimEnd();
        if (trimmed.endsWithChar('`')) {
            const int ticks = trimmed.endsWith("```") ? 3 : trimmed.endsWith("``") ? 2 : 1;
            const int split = trimmed.length() - ticks;
            auto content = fenceBuffer_.substring(0, split);
            fenceBuffer_ = fenceBuffer_.substring(split);
            return content;
        }
    }
    return std::exchange(fenceBuffer_, {});
}

SseContentExtractor::Result SseContentExtractor::feedBytes(const char* data, size_t numBytes) {
    Result result;
    result.done = finished_;
    if (finished_ || !data || !numBytes)
        return result;

    std::string_view input(data, numBytes);
    while (!input.empty()) {
        const auto end = input.find_first_of("\r\n");
        if (end == std::string_view::npos) {
            // The header provides a String, not a byte buffer. Widen each octet
            // losslessly until the entire line is available for UTF-8 decoding.
            for (unsigned char byte : input)
                lineBuffer_ += static_cast<juce::juce_wchar>(byte);
            break;
        }
        auto line = input.substr(0, end);
        input.remove_prefix(end + 1);
        std::string bytes;
        if (lineBuffer_.isNotEmpty()) {
            for (auto byte : lineBuffer_)
                bytes.push_back(static_cast<char>(byte));
            lineBuffer_.clear();
            bytes.append(line);
            line = bytes;
        }
        if (line.empty())
            continue;
        const int size = static_cast<int>(line.size());
        if (!juce::CharPointer_UTF8::isValidString(line.data(), size)) {
            result.error = "Invalid UTF-8 in SSE response";
            break;
        }
        auto payload = String::fromUTF8(line.data(), size).trim();
        if (payload.startsWith("data:"))
            payload = payload.substring(5).trim();
        else if (!payload.startsWithChar('{'))
            continue; // Comments, id, event, retry.
        if (payload.isEmpty())
            continue;
        if (payload == "[DONE]") {
            sawTerminalSignal_ = true;
            const auto tail = finish();
            result.contentDelta += tail.contentDelta;
            result.done = true;
            break;
        }

        var json;
        if (JSON::parse(payload, json).failed() || !json.isObject()) {
            result.error = "Invalid JSON in SSE response";
            break;
        }
        sawAnyEvent_ = true;
        if (auto message = errorMessage(json); message.isNotEmpty()) {
            result.error = message;
            break;
        }
        const auto* choices = json["choices"].getArray();
        if (choices == nullptr || choices->isEmpty())
            continue; // e.g. usage-only events
        const auto& first = choices->getReference(0);
        const auto& finishReason = first["finish_reason"];
        if (finishReason.isString() && finishReason.toString().isNotEmpty()) {
            finishReason_ = finishReason.toString();
            sawTerminalSignal_ = true;
        }
        const auto& reasoning = first["delta"]["reasoning_content"];
        if (reasoning.isString())
            result.reasoningDelta += reasoning.toString();
        const auto& content = first["delta"]["content"];
        const auto& text = content.isString() ? content : first["text"];
        if (text.isString())
            result.contentDelta += stripFenceDelta(text.toString());
    }
    if (result.error.isNotEmpty())
        finished_ = true;
    return result;
}

SseContentExtractor::Result SseContentExtractor::finish() {
    Result result;
    if (!finished_ && lineBuffer_.isNotEmpty())
        result = feedBytes("\n", 1);
    if (!finished_ && !(insideFence_ && fenceBuffer_.trimEnd() == "```"))
        result.contentDelta += fenceBuffer_;
    fenceBuffer_.clear();
    finished_ = result.done = true;
    return result;
}

String buildOpenUiSystemPrompt(const String& librarySpecJson, const String& domainInstructions) {
    const auto spec = JSON::parse(librarySpecJson);
    String prompt = R"(Output raw OpenUI Lang only. No Markdown, code fences, comments or explanation.
Start with root = Stack([heading, controls]) or another suitable root. One declaration per line.
Use name = Component(positional arguments) with double-quoted strings and arrays of child references.
Forward references are allowed. Define every reference once. Use stable, unique statement names.
Declare state like $score = 80 or $ready = false. Pass the unquoted $var to a $binding argument.
Use @Set($score, 90), @Reset($score), @ToAssistant("Submit") or Action([@Set($ready, true), @Set($score, 100)]) for button actions.
Use only the following component signatures, in argument order. A ? marks an optional argument.
)";
    const auto signatures = [&](const var& entries, const String& prefix) {
        if (auto* object = entries.getDynamicObject()) {
            for (const auto& entry : object->getProperties()) {
                const auto name = entry.name.toString();
                auto signature = entry.value["signature"].toString();
                if (!signature.startsWith(name))
                    signature = name + signature;
                prompt << prefix << signature << "\n";
            }
        }
    };
    signatures(spec["components"], {});
    if (spec["actions"].isObject()) {
        prompt << "Additional actions:\n";
        signatures(spec["actions"], "@");
    }
    if (domainInstructions.isNotEmpty())
        prompt << domainInstructions << "\n";
    return prompt;
}

class LlmStreamClient::WorkerThread final : public juce::Thread {
public:
    WorkerThread(LlmConfig config, String prompt, Callbacks callbacks,
                 uint64_t generation,
                 std::shared_ptr<std::atomic<uint64_t>> activeGeneration,
                 std::shared_ptr<std::atomic<bool>> streaming)
        : Thread("OpenUI LLM"), config_(std::move(config)), prompt_(std::move(prompt)),
          callbacks_(std::move(callbacks)), generation_(generation),
          activeGeneration_(std::move(activeGeneration)), streaming_(std::move(streaming)) {}

    bool isStale() const noexcept {
        return threadShouldExit()
            || activeGeneration_->load(std::memory_order_acquire) != generation_;
    }

    void interrupt() {
        signalThreadShouldExit();
        const std::lock_guard<std::mutex> lock(streamMutex_);
        if (activeStream_)
            activeStream_->cancel(); // Unblock read even when the peer is idle.
    }

    void run() override {
        auto error = request();
        if (activeGeneration_->load(std::memory_order_acquire) == generation_)
            streaming_->store(false, std::memory_order_release);
        if (isStale())
            return;
        if (error.isNotEmpty()) {
            if (callbacks_.onError)
                callbacks_.onError(error);
        } else if (callbacks_.onComplete) {
            callbacks_.onComplete();
        }
    }

private:
    String request() {
        auto endpoint = config_.baseUrl.trim().trimCharactersAtEnd("/");
        if (!endpoint.endsWith("/chat/completions"))
            endpoint += "/chat/completions";
        if (!endpoint.startsWithIgnoreCase("http://") && !endpoint.startsWithIgnoreCase("https://"))
            return "OPENAI_BASE_URL must be an HTTP or HTTPS URL";
        String headers = "Content-Type: application/json\r\nAccept: text/event-stream\r\n";
        if (config_.apiKey.isNotEmpty())
            headers << "Authorization: Bearer " << config_.apiKey << "\r\n";

        int status = 0;
        const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inPostData)
            .withExtraHeaders(headers)
            .withConnectionTimeoutMs(config_.timeoutMs)
            .withStatusCode(&status)
            .withHttpRequestCmd("POST")
            .withProgressCallback([this](int, int) { return !isStale(); });
        const auto url = juce::URL(endpoint).withPOSTData(requestBody(config_, prompt_));
        if (isStale())
            return {};
        auto stream = url.createInputStream(options);
        {
            const std::lock_guard<std::mutex> lock(streamMutex_);
            if (isStale())
                return {};
            activeStream_ = dynamic_cast<juce::WebInputStream*>(stream.get());
        }
        const auto error = !stream || status >= 400 || status <= 0
                         ? httpError(status, stream.get()) : receive(*stream);
        {
            const std::lock_guard<std::mutex> lock(streamMutex_);
            activeStream_ = nullptr;
        }
        return error;
    }

    String receive(juce::InputStream& stream) {
        SseContentExtractor extractor;
        char buffer[512];
        size_t totalBytes = 0;
        const size_t maxBytes = config_.maxResponseBytes > 0 ? config_.maxResponseBytes : (512 * 1024);
        while (!isStale()) {
            // JUCE on macOS waits for the requested byte count. Never wait for
            // bytes from the NEXT event before publishing the current one.
            size_t size = 0;
            while (size < sizeof(buffer) && !isStale() && stream.read(buffer + size, 1) > 0) {
                const char c = buffer[size++];
                if (c == '\n' || c == '\r')
                    break;
            }
            if (isStale())
                break;
            totalBytes += size;
            if (totalBytes > maxBytes)
                return "LLM response exceeded maximum allowed size (" + String(maxBytes) + " bytes)";
            const auto result = size ? extractor.feedBytes(buffer, size) : extractor.finish();
            if (result.reasoningDelta.isNotEmpty() && callbacks_.onReasoning && !isStale())
                callbacks_.onReasoning(result.reasoningDelta);
            if (result.contentDelta.isNotEmpty() && callbacks_.onChunk && !isStale())
                callbacks_.onChunk(result.contentDelta);
            if (result.error.isNotEmpty())
                return result.error;
            if (result.done) {
                const auto& reason = extractor.finishReason();
                if (reason.equalsIgnoreCase("length"))
                    return "LLM output truncated (finish_reason=length)";
                if (reason.equalsIgnoreCase("content_filter"))
                    return "LLM output blocked (finish_reason=content_filter)";
                if (!extractor.sawTerminalSignal())
                    return "LLM stream disconnected before completion";
                return {};
            }
        }
        return {};
    }

    const LlmConfig config_;
    const String prompt_;
    const Callbacks callbacks_;
    const uint64_t generation_;
    std::shared_ptr<std::atomic<uint64_t>> activeGeneration_;
    std::shared_ptr<std::atomic<bool>> streaming_;
    std::mutex streamMutex_;
    juce::WebInputStream* activeStream_ = nullptr;
};

LlmStreamClient::LlmStreamClient()
    : activeGeneration_(std::make_shared<std::atomic<uint64_t>>(0)),
      streaming_(std::make_shared<std::atomic<bool>>(false)) {}

LlmStreamClient::~LlmStreamClient() {
    cancel();
    if (worker_ && juce::Thread::getCurrentThread() != worker_.get()) {
        worker_->waitForThreadToExit(-1);
        worker_.reset();
    }
    for (auto& retired : retiredWorkers_) {
        if (retired && juce::Thread::getCurrentThread() != retired.get()) {
            retired->interrupt();
            retired->waitForThreadToExit(-1);
        }
    }
    retiredWorkers_.clear();
}

void LlmStreamClient::pruneRetiredWorkers() {
    retiredWorkers_.erase(
        std::remove_if(retiredWorkers_.begin(), retiredWorkers_.end(),
                       [](const std::unique_ptr<WorkerThread>& w) {
                           return !w || !w->isThreadRunning();
                       }),
        retiredWorkers_.end());
}

bool LlmStreamClient::start(const LlmConfig& config, const String& userPrompt, Callbacks callbacks) {
    cancel();
    pruneRetiredWorkers();
    if (worker_) // Cannot join and replace a worker from its own callback.
        return false;
    const uint64_t gen = activeGeneration_->fetch_add(1, std::memory_order_acq_rel) + 1;
    worker_ = std::make_unique<WorkerThread>(config, userPrompt, std::move(callbacks),
                                             gen, activeGeneration_, streaming_);
    streaming_->store(true, std::memory_order_release);
    if (worker_->startThread())
        return true;
    streaming_->store(false, std::memory_order_release);
    worker_.reset();
    return false;
}

void LlmStreamClient::cancel() {
    activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
    streaming_->store(false, std::memory_order_release);
    pruneRetiredWorkers();
    if (!worker_)
        return;
    worker_->interrupt();
    if (juce::Thread::getCurrentThread() != worker_.get()) {
        if (!worker_->waitForThreadToExit(150))
            retiredWorkers_.push_back(std::move(worker_));
        else
            worker_.reset();
    }
}

} // namespace openui
