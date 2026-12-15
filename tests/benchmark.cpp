#include <openui_juce/openui_juce.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <thread>
#include <vector>

namespace {

using juce::String;
using Clock = std::chrono::steady_clock;

struct Stats {
    double p50 = 0.0;
    double p95 = 0.0;
    double p99 = 0.0;
    double max = 0.0;
};

Stats computeStats(std::vector<double> values) {
    if (values.empty())
        return {};
    std::sort(values.begin(), values.end());
    const auto pct = [&](double p) {
        const size_t idx = std::min(values.size() - 1,
                                    static_cast<size_t>(std::ceil(p * static_cast<double>(values.size()))) - 1);
        return values[idx];
    };
    return {pct(0.50), pct(0.95), pct(0.99), values.back()};
}

String makeScaledProgram(int targetNodes, int version) {
    // Root Stack + (targetNodes - 1) child widgets (mix of Text, Badge, Slider)
    const int childCount = std::max(1, targetNodes - 1);
    String out;
    out.preallocateBytes(static_cast<size_t>(childCount) * 72);
    out << "$ver = " << version << "\n";
    out << "root = Stack([";
    for (int i = 0; i < childCount; ++i) {
        if (i > 0)
            out << ", ";
        out << "n" << i;
    }
    out << "])\n";
    for (int i = 0; i < childCount; ++i) {
        if (i % 5 == 0) {
            out << "n" << i << " = Slider(\"s" << i << "\", \"Param " << i << "\", "
                << String(0.1 + 0.0005 * ((i + version) % 1000), 4) << ", 0, 1, 0.01)\n";
        } else if (i % 5 == 1) {
            out << "n" << i << " = Badge(\"Item " << i << " v" << version << "\", \"accent\")\n";
        } else if (i == 2) {
            out << "n" << i << " = Text(\"Live status update #\" + $ver)\n";
        } else {
            out << "n" << i << " = Text(\"Static telemetry row " << i << "\")\n";
        }
    }
    return out;
}

void runScaleBenchmark(int targetNodes, int iterations) {
    openui::RendererComponent renderer;
    renderer.setBounds(0, 0, 900, 700);

    // Warmup & initial render
    const auto initialSnap = renderer.pushChunk(makeScaledProgram(targetNodes, 0), true);
    if (!initialSnap.ok || !initialSnap.problems.empty()) {
        std::cerr << "Scale benchmark failed at " << targetNodes << " nodes: " << initialSnap.error << "\n";
        std::exit(1);
    }
    const auto initialMetrics = renderer.lastMetrics();

    std::vector<double> parseTimes, decodeTimes, reconcileTimes, layoutTimes, totalTimes;
    parseTimes.reserve(static_cast<size_t>(iterations));
    decodeTimes.reserve(static_cast<size_t>(iterations));
    reconcileTimes.reserve(static_cast<size_t>(iterations));
    layoutTimes.reserve(static_cast<size_t>(iterations));
    totalTimes.reserve(static_cast<size_t>(iterations));

    int lastReused = 0, lastCreated = 0;
    for (int iter = 1; iter <= iterations; ++iter) {
        // Measure reactive state update through full pipeline (Rust eval + decode + reconcile + layout)
        const auto snap = renderer.writeState("$ver", iter);
        if (!snap.ok) {
            std::cerr << "writeState failed at iter " << iter << "\n";
            std::exit(1);
        }
        const auto m = renderer.lastMetrics();
        parseTimes.push_back(m.parseMs);
        decodeTimes.push_back(m.decodeMs);
        reconcileTimes.push_back(m.reconcileMs);
        layoutTimes.push_back(m.layoutMs);
        totalTimes.push_back(m.totalMs);
        lastReused = m.reused;
        lastCreated = m.created;
    }

    const auto p = computeStats(parseTimes);
    const auto d = computeStats(decodeTimes);
    const auto r = computeStats(reconcileTimes);
    const auto l = computeStats(layoutTimes);
    const auto t = computeStats(totalTimes);

    std::cout << std::fixed << std::setprecision(3)
              << "| " << std::setw(5) << initialMetrics.totalNodes
              << " | " << std::setw(7) << initialMetrics.totalMs
              << " | " << std::setw(6) << t.p50
              << " | " << std::setw(6) << t.p95
              << " | " << std::setw(6) << t.p99
              << " | " << std::setw(6) << t.max
              << " | " << std::setw(6) << p.p50
              << " | " << std::setw(6) << d.p50
              << " | " << std::setw(6) << r.p50
              << " | " << std::setw(6) << l.p50
              << " | " << lastReused << "/" << lastCreated
              << " |\n";
}

void runContinuousSoak(int durationSeconds) {
    openui::RendererComponent renderer;
    renderer.setBounds(0, 0, 900, 700);

    std::atomic<bool> stopAudio{false};
    std::atomic<uint64_t> audioBlocks{0};
    std::atomic<uint64_t> missedDeadlines{0};
    std::atomic<float> gain{0.3f};

    std::thread audioThread([&] {
        double phase = 0.0;
        const double step = juce::MathConstants<double>::twoPi * 220.0 / 48000.0;
        float buf[256];
        auto next = Clock::now();
        while (!stopAudio.load(std::memory_order_relaxed)) {
            const float g = gain.load(std::memory_order_relaxed);
            for (int i = 0; i < 256; ++i) {
                buf[i] = 0.04f * g * std::sin(static_cast<float>(phase));
                phase += step;
                if (phase >= juce::MathConstants<double>::twoPi)
                    phase -= juce::MathConstants<double>::twoPi;
            }
            (void) buf[0];
            audioBlocks.fetch_add(1, std::memory_order_relaxed);
            next += std::chrono::nanoseconds(5333333);
            const auto now = Clock::now();
            if (now > next + std::chrono::milliseconds(5)) {
                missedDeadlines.fetch_add(1, std::memory_order_relaxed);
                next = now;
            }
            std::this_thread::sleep_until(next);
        }
    });

    const auto prog = makeScaledProgram(24, 0);
    openui::StreamController sc;
    sc.loadProgram(prog);
    sc.setMode(openui::ChunkMode::Random, 123, 16, 48);

    std::vector<double> updateTimes;
    uint64_t frames = 0;
    const auto endAt = Clock::now() + std::chrono::seconds(durationSeconds);
    while (Clock::now() < endAt) {
        if (sc.isFinished()) {
            sc.reset();
            renderer.reset();
        }
        if (const auto step = sc.nextStep()) {
            const auto snap = renderer.pushChunk(step->chunk, step->isFinal);
            if (!snap.ok) {
                stopAudio.store(true);
                audioThread.join();
                std::cerr << "Soak pushChunk failed: " << snap.error << "\n";
                std::exit(1);
            }
            updateTimes.push_back(renderer.lastMetrics().totalMs);
            gain.store(0.2f + 0.5f * static_cast<float>((frames % 100) / 100.0f), std::memory_order_relaxed);
            ++frames;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    stopAudio.store(true);
    audioThread.join();

    const auto stats = computeStats(updateTimes);
    std::cout << std::fixed << std::setprecision(3)
              << "\nContinuous Streaming Soak (" << durationSeconds << "s, simulated 48kHz/256 audio thread):\n"
              << "  ui_frames=" << frames
              << "  p50_ms=" << stats.p50
              << "  p95_ms=" << stats.p95
              << "  p99_ms=" << stats.p99
              << "  max_ms=" << stats.max
              << "  audio_blocks=" << audioBlocks.load()
              << "  sim_late_callbacks=" << missedDeadlines.load()
              << "\n";
}

} // namespace

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI init;
    int soakSeconds = 10;
    for (int i = 1; i < argc; ++i) {
        const String arg(argv[i]);
        if (arg.startsWith("--soak="))
            soakSeconds = juce::jlimit(1, 120, arg.substring(7).getIntValue());
    }

    std::cout << "# openui-juce Scalability Benchmark (Parse + Decode + Reconcile + Layout, excl. GPU raster)\n\n"
              << "| Nodes | Init ms | P50 ms | P95 ms | P99 ms | Max ms | Parse P50 | Decode P50 | Reconcile P50 | Layout P50 | Reused/Created |\n"
              << "|------:|--------:|-------:|-------:|-------:|-------:|----------:|-----------:|--------------:|-----------:|---------------:|\n";
    for (int n : {20, 100, 500, 1000})
        runScaleBenchmark(n, n <= 100 ? 40 : 20);

    runContinuousSoak(soakSeconds);
    return 0;
}
