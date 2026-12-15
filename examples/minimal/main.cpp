#include <openui_juce/openui_juce.h>
#include <iostream>

class Greeting final : public openui::RendererComponent, private juce::Timer {
    const juce::String chunks[3] {
        R"($name = "World"
root = Card([Header("Welcome"), input, greeting, send])
)",
        R"(input = TextInput("name", "Name", "Your name", $name)
greeting = Text("Hello, " + $name)
)",
        R"(send = Button("Send", @ToAssistant("Hello, " + $name)))"
    };
    size_t next = 0;
    openui::HostEvent lastEvent;

    bool pushNext() {
        const auto& chunk = chunks[next++];
        const bool final = next == std::size(chunks);
        const auto frame = pushChunk(chunk, final);
        return frame.ok && frame.problems.empty() && frame.streaming != final;
    }

    void timerCallback() override {
        if (!pushNext() || next == std::size(chunks))
            stopTimer();
    }

    static juce::TextButton* findButton(juce::Component& component) {
        if (auto* button = dynamic_cast<juce::TextButton*>(&component))
            return button;
        for (auto* child : component.getChildren())
            if (auto* button = findButton(*child))
                return button;
        return nullptr;
    }

public:
    Greeting() {
        setSize(460, 320);
        onHostEvent = [this](const openui::HostEvent& event) {
            std::cout << event.kind << "  " << event.message << std::endl;
            lastEvent = event;
        };
    }
    void play() { startTimer(450); }

    bool selfTest() {
        while (next < std::size(chunks))
            if (!pushNext())
                return false;
        const auto frame = writeState("$name", "Ada");
        const auto* greeting = frame.root ? frame.root->findById("stmt:greeting") : nullptr;
        auto* send = findButton(*this);
        if (!frame.ok || !frame.problems.empty() || frame.state["$name"].toString() != "Ada"
            || !greeting || greeting->getStringProp("text") != "Hello, Ada" || !send || !send->onClick)
            return false;
        send->onClick(); // JUCE のクリック処理を同期で呼び出す。
        return lastSnapshot().ok && lastSnapshot().problems.empty()
            && lastEvent.kind == "continue_conversation" && lastEvent.message == "Hello, Ada";
    }
};

class MinimalApp final : public juce::JUCEApplication {
    struct Window : juce::DocumentWindow {
        Window() : DocumentWindow("OpenUI Minimal", openui::Theme{}.background, closeButton) {}
        void closeButtonPressed() override { juce::JUCEApplication::quit(); }
    };
    std::unique_ptr<Window> window;
public:
    const juce::String getApplicationName() override { return "OpenUI Minimal"; }
    const juce::String getApplicationVersion() override { return "1.0"; }
    void initialise(const juce::String& args) override {
        if (args == "--self-test") {
            const bool passed = Greeting{}.selfTest();
            std::cout << (passed ? "PASS" : "FAIL") << " minimal self-test\n";
            setApplicationReturnValue(passed ? 0 : 1);
            return quit();
        }
        if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
            openui::activateNativeGuiApplication();
        window = std::make_unique<Window>();
        auto* greeting = new Greeting();
        window->setContentOwned(greeting, true);
        window->centreWithSize(window->getWidth(), window->getHeight());
        window->setVisible(true);
        if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr) {
            juce::Component::SafePointer<Window> safeWin(window.get());
            juce::MessageManager::callAsync([safeWin] {
                openui::activateNativeGuiApplication();
                if (safeWin != nullptr)
                    safeWin->toFront(true);
            });
        }
        greeting->play();
    }
    void shutdown() override { window.reset(); }
};

START_JUCE_APPLICATION(MinimalApp)
