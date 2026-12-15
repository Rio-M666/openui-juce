#include <openui_juce/llm_stream_client.h>
#include <openui_juce/reconciler.h>
#include <openui_juce/session.h>
#include <openui_juce/stream_controller.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace {

using namespace openui;
using juce::File;
using juce::JSON;
using juce::String;
using juce::var;

#define CHECK(...) do { if (!(__VA_ARGS__)) throw std::runtime_error( \
    std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #__VA_ARGS__); } while (false)

const File fixtures(OPENUI_FIXTURES_DIR);

String readFile(const File& file) {
    if (!file.existsAsFile())
        throw std::runtime_error("Missing fixture " + file.getFullPathName().toStdString());
    return file.loadFileAsString();
}

var parse(const String& input) {
    var result;
    CHECK(JSON::parse(input, result).wasOk());
    CHECK(result.isObject() || result.isArray());
    return result;
}

const juce::Array<var>& array(const var& value) {
    CHECK(value.isArray());
    return *value.getArray();
}

const juce::NamedValueSet& fields(const var& value) {
    CHECK(value.getDynamicObject() != nullptr);
    return value.getDynamicObject()->getProperties();
}

bool number(const var& value) {
    return value.isInt() || value.isInt64() || value.isDouble();
}

// JUCE var equality can coerce strings and booleans and compare objects by identity.
bool sameJson(const var& a, const var& b) {
    if (number(a) && number(b))
        return static_cast<double>(a) == static_cast<double>(b);
    if (a.isArray()) {
        if (!b.isArray() || a.size() != b.size())
            return false;
        for (int i = 0; i < a.size(); ++i)
            if (!sameJson(a[i], b[i]))
                return false;
        return true;
    }
    if (a.getDynamicObject() != nullptr) {
        if (!b.getDynamicObject() || fields(a).size() != fields(b).size())
            return false;
        for (const auto& field : fields(a))
            if (!b.hasProperty(field.name) || !sameJson(field.value, b[field.name]))
                return false;
        return true;
    }
    return a.equalsWithSameType(b);
}

void expectJson(const var& actual, const var& expected) {
    if (!sameJson(actual, expected))
        throw std::runtime_error("Expected " + JSON::toString(expected, true).toStdString()
                                 + ", got " + JSON::toString(actual, true).toStdString());
}

std::unique_ptr<Session> newSession() {
    static const auto spec = readFile(fixtures.getChildFile("library.json"));
    String error = "stale";
    auto session = Session::create(spec, &error);
    if (!session)
        throw std::runtime_error(error.toStdString());
    CHECK(error.isEmpty() && session->isValid());
    return session;
}

void success(const Snapshot& snapshot) {
    if (!snapshot.ok)
        throw std::runtime_error(snapshot.error.toStdString());
    CHECK(snapshot.schemaVersion == 1 && snapshot.error.isEmpty());
    CHECK(snapshot.decodeMs >= 0 && snapshot.parseMs >= 0);
}

const UiNode& find(const Snapshot& snapshot, const String& id) {
    success(snapshot);
    CHECK(snapshot.root);
    const auto* node = snapshot.root->findById(id);
    CHECK(node != nullptr);
    return *node;
}

void sessionLifetime() {
    for (auto spec : {"{", "{}", "null"}) {
        String error;
        CHECK(!Session::create(spec, &error));
        CHECK(error.isNotEmpty());
    }
    CHECK(!Session::create("[]"));

    auto first = newSession();
    const auto original = first->push("root = Stack([a])\na = Text(\"first\")\n$x = 1", true);
    CHECK(find(original, "stmt:a").getStringProp("text") == "first");
    Session moved(std::move(*first));
    CHECK(!first->isValid() && moved.isValid());
    CHECK(!first->snapshot().ok);
    auto second = newSession();
    *second = std::move(moved);
    CHECK(!moved.isValid() && second->isValid());
    CHECK(find(second->snapshot(), "stmt:a").getStringProp("text") == "first");
    success(second->writeState("x", 2));
    const auto patched = second->applyPatch(String::fromUTF8(u8"a = Text(\"変更\")\n$x = 4"));
    CHECK(find(patched, "stmt:a").getStringProp("text") == String::fromUTF8(u8"変更"));
    expectJson(patched.state["$x"], 2);
    const auto badAction = second->act(12345);
    CHECK(!badAction.ok && badAction.error == "unknown plan_id" && badAction.root);
    CHECK(!second->writeState("$$bad", 1).ok);

    const auto cleared = second->reset();
    success(cleared);
    CHECK(!cleared.root && !cleared.streaming && cleared.problems.empty());
    expectJson(cleared.state, parse("{}"));
    CHECK(second->push("root = Stack([])", true).root);
    for (int i = 0; i < 25; ++i) {
        auto session = newSession();
        success(session->push("root = Stack([Text(\"ok\")])", true));
        success(session->reset());
    }
}

void jsonRoundTrips() {
    auto session = newSession();
    success(session->push("$x = 1\nroot = Stack([])", true));
    const String form = String::fromUTF8(u8"注文");
    const String field = String::fromUTF8(u8"備考");
    const std::vector<var> values{
        String::fromUTF8(u8"\"\\\n\t東京🗼"), 23, -12.75, true, false, var{},
        parse(R"(["a",false,null,42])"), parse(R"({"a":[3,null],"nested":{"ok":true}})")
    };
    for (const auto& value : values) {
        const auto written = session->writeState("$x", value);
        success(written);
        CHECK(written.state.hasProperty("$x"));
        expectJson(written.state["$x"], value);

        const auto updated = session->setField(form, "input", field, value);
        success(updated);
        const auto& saved = updated.state[juce::Identifier(form)][juce::Identifier(field)];
        CHECK(saved.hasProperty("value"));
        expectJson(saved["value"], value);
        expectJson(saved["componentType"], "input");
        const auto read = session->snapshot();
        success(read);
        expectJson(read.state, updated.state);
        CHECK(read.effects.empty());
    }
}

void snapshotFields() {
    const auto page = decodeSnapshotJson(R"({
        "schema_version":1, "ok":true, "streaming":true, "incomplete":true, "parse_ms":0.5,
        "root":{"kind":"element","type":"Stack","statement":"root","dynamic":true,"partial":true,
          "props":{"name":"ignored","width":2.5,"enabled":true,"empty":null,
            "children":[
                {"kind":"element","type":"Input","props":{"name":"q",
                    "value":{"kind":"binding","target":"$q","value":"text"}}},
                {"kind":"element","type":"Button","props":{"id":"first","key":"second","name":"third",
                    "action":{"kind":"action","plan_id":4294967297,"steps":1,
                              "summary":[{"action":"Set","args":["$q",2]}]}}},
                {"kind":"element","type":"Text","props":{"id":12,"key":"","name":false}}
            ],
            "footer":{"kind":"element","type":"Text","statement":"end","props":{}},
            "slots":[{"content":{"kind":"element","type":"Card","props":{"key":"extra"}}}]
          }},
        "state":{"$q":"text"}, "unresolved":["a","b"], "orphans":["other"],
        "problems":[{"source":"parser","code":"invalid","message":"oops","statement_id":"end",
                     "component":"Text","path":"props.text","line":3}],
        "effects":[{"type":"redraw"},{"type":"wake","at_ms":9876543210},
                   {"type":"event","kind":"eventKind","message":"go","form_name":"form",
                    "params":{"k":7},"form_state":{"form":{}}},
                   {"type":"fetch","id":9,"tool":"send","statement":"save","args":[42],"mutation":true}]
    })");
    const auto& root = find(page, "stmt:root");
    CHECK(page.incomplete && page.streaming && page.parseMs == 0.5);
    CHECK(root.dynamic && root.partial && root.children.size() == 5);
    CHECK(root.getStringProp("name") == "ignored" && root.getStringProp("other", "no") == "no");
    CHECK(root.getDoubleProp("width") == 2.5 && root.getDoubleProp("missing", 1) == 1);
    CHECK(root.getBoolProp("enabled") && root.getBoolProp("missing", true));
    CHECK(root.hasProp("empty") && root.getProp("empty").isVoid() && !root.hasProp("nothing"));
    CHECK(!root.getAction("missing") && !root.getBinding("missing") && !root.findById("missing"));
    CHECK(root.children[0].id == "stmt:root/key:q");
    CHECK(root.children[1].id == "stmt:root/key:first");
    CHECK(root.children[2].id == "stmt:root/Text[2]");
    CHECK(root.children[3].id == "stmt:end" && root.children[4].id == "stmt:root/key:extra");
    const auto* binding = root.children[0].getBinding("value");
    CHECK(binding && binding->target == "$q");
    expectJson(binding->value, page.state["$q"]);
    const auto* action = root.children[1].getAction("action");
    CHECK(action && action->steps == 1 && action->planId == 4294967297ULL);
    expectJson(action->summary, parse(R"([{"action":"Set","args":["$q",2]}])"));
    CHECK(page.unresolved == std::vector<String>{"a","b"} && page.orphans == std::vector<String>{"other"});
    CHECK(page.problems.size() == 1);
    const auto& p = page.problems.front();
    CHECK(p.source == "parser" && p.code == "invalid" && p.message == "oops" && p.statementId == "end");
    CHECK(p.component == "Text" && p.path == "props.text" && p.line == 3);
    CHECK(page.effects.size() == 4 && page.effects[0].type == Effect::Type::Redraw);
    CHECK(page.effects[1].type == Effect::Type::Wake && page.effects[1].wakeAtMs == 9876543210ULL);
    const auto& event = page.effects[2].event;
    CHECK(page.effects[2].type == Effect::Type::Event && event.kind == "eventKind");
    CHECK(event.message == "go" && event.formName == "form");
    expectJson(event.params, parse(R"({"k":7})"));
    expectJson(event.formState, parse(R"({"form":{}})"));
    const auto& fetch = page.effects[3].fetch;
    CHECK(page.effects[3].type == Effect::Type::Fetch && fetch.id == 9 && fetch.mutation);
    CHECK(fetch.tool == "send" && fetch.statement == "save");
    expectJson(fetch.args, parse("[42]"));
}

void malformedInput() {
    for (auto input : {"", "{", "{}", "null", "[]", R"({"schema_version":1,"ok":true})",
                       R"({"schema_version":2,"ok":true,"root":null})",
                       R"({"schema_version":1,"ok":true,"root":null} trailing)",
                       R"({"schema_version":1,"ok":true,"root":null}])",
                       R"({"schema_version":1,"ok":true,"root":null},)",
                       R"({"schema_version":1,"ok":true,"root":{"kind":"element","props":[]}})",
                       R"({"schema_version":1,"ok":true,"root":null,"state":[]})",
                       R"({"schema_version":1,"ok":true,"root":null,"problems":[null]})",
                       R"({"schema_version":1,"ok":true,"root":null,"effects":[{"type":"unknown"}]})",
                       R"({"schema_version":1,"ok":true,"root":null,"orphans":false})"}) {
        const auto page = decodeSnapshotJson(input);
        CHECK(!page.ok && page.error.isNotEmpty() && !page.root && page.decodeMs >= 0);
    }
    auto session = newSession();
    Reconciler reconciler;
    const auto empty = session->push({}, true);
    success(empty);
    CHECK(reconciler.reconcile(empty.root, {}).totalNodes == 0);
    const auto broken = session->push("root = Stack([chart])\nchart = Metric(\"missing\")", true);
    success(broken);
    CHECK(!broken.problems.empty() && broken.problems.front().code == "missing-required");
    CHECK(broken.problems.front().line == 2);
    CHECK(reconciler.reconcile(broken.root, {}).totalNodes > 0);
    const auto old = reconciler.tokenForId("stmt:root").value();
    CHECK(reconciler.reconcile(decodeSnapshotJson("{").root, {}).totalNodes == 0);
    CHECK(!reconciler.isLive(old));
    const auto valid = session->push("root = Stack([Text(\"ok\")])", true);
    success(valid);
    CHECK(reconciler.reconcile(valid.root, {}).created == 2);
    CHECK(reconciler.tokenForId("stmt:root").value() != old);
}

void sameProgram(const Snapshot& a, const Snapshot& b) {
    success(a);
    success(b);
    CHECK(!a.streaming && !b.streaming && a.incomplete == b.incomplete);
    CHECK(a.root && b.root);
    CHECK(a.root->id == b.root->id && a.root->type == b.root->type && a.root->statement == b.root->statement);
    CHECK(a.root->partial == b.root->partial && a.root->dynamic == b.root->dynamic);
    // Raw props include the complete recursive elements, binding values, and action summaries.
    expectJson(a.root->props, b.root->props);
    expectJson(a.state, b.state);
    CHECK(a.unresolved == b.unresolved && a.orphans == b.orphans);
    CHECK(a.problems.size() == b.problems.size());
    for (size_t i = 0; i < a.problems.size(); ++i) {
        const auto& x = a.problems[i];
        const auto& y = b.problems[i];
        CHECK(x.source == y.source && x.code == y.code && x.message == y.message);
        CHECK(x.statementId == y.statementId && x.component == y.component && x.path == y.path && x.line == y.line);
    }
}

void streaming() {
    const auto source = String::fromUTF8(u8R"($query = "東京🗼"
root = Stack([search, Text("探す " + $query), go, bad])
search = Input("search", null, $query)
go = Button("OK", @ToAssistant("送信"))
bad = Metric("missing"))");
    const auto batch = newSession()->push(source, true);
    success(batch);
    CHECK(batch.problems.size() == 1);
    expectJson(batch.state["$query"], String::fromUTF8(u8"東京🗼"));

    StreamController stream;
    stream.loadProgram(source);
    for (auto mode : {ChunkMode::SingleChar, ChunkMode::Random}) {
        stream.setMode(mode, 17, 1, 8);
        CHECK(stream.progress() == 0 && stream.mode() == mode);
        if (mode == ChunkMode::SingleChar)
            CHECK(stream.totalChunks() == static_cast<size_t>(source.length()));
        auto session = newSession();
        Snapshot page;
        String joined;
        std::vector<String> chunks;
        while (!stream.isFinished()) {
            const auto i = stream.currentIndex();
            if (i == 1) {
                stream.pause();
                CHECK(!stream.nextStep() && stream.currentIndex() == i);
            }
            const auto step = stream.isPaused() ? stream.stepOnce() : stream.nextStep();
            CHECK(step && step->chunkIndex == i && step->totalChunks == stream.totalChunks());
            CHECK(step->isFinal == (i + 1 == stream.totalChunks()));
            CHECK(stream.progress() == static_cast<double>(i + 1) / stream.totalChunks());
            if (i == 1) {
                CHECK(stream.isPaused() && !stream.nextStep());
                stream.resume();
            }
            CHECK(juce::CharPointer_UTF8::isValidString(step->chunk.toRawUTF8(),
                                                        static_cast<int>(step->chunk.getNumBytesAsUTF8())));
            if (mode == ChunkMode::SingleChar)
                CHECK(step->chunk.length() == 1);
            else
                CHECK(step->chunk.isNotEmpty() && step->chunk.getNumBytesAsUTF8() <= 8);
            chunks.push_back(step->chunk);
            joined += step->chunk;
            page = session->push(step->chunk, step->isFinal);
            success(page);
            CHECK(page.streaming != step->isFinal);
        }
        CHECK(joined == source && !stream.nextStep() && stream.progress() == 1);
        sameProgram(batch, page);

        stream.pause();
        stream.reset();
        CHECK(!stream.isPaused() && stream.currentIndex() == 0 && !stream.isFinished());
        CHECK(stream.nextStep().value().chunk == chunks.front());
        stream.setMode(mode, 17, 1, 8);
        for (const auto& expected : chunks)
            CHECK(stream.nextStep().value().chunk == expected);
        CHECK(!stream.nextStep());
        if (mode == ChunkMode::Random) {
            CHECK(chunks.size() < static_cast<size_t>(source.length()));
            stream.setMode(mode, 18, 1, 8);
            std::vector<String> other;
            while (const auto step = stream.nextStep())
                other.push_back(step->chunk);
            CHECK(chunks != other);
        }
    }
}

void streamBoundaries() {
    StreamController stream;
    stream.loadProgram({});
    CHECK(stream.isFinished() && !stream.nextStep());
    const auto final = stream.stepOnce();
    CHECK(final && final->isFinal && final->chunk.isEmpty());
    stream.loadProgram("a\r\n\nb\rc");
    for (auto line : {"a\r\n", "\n", "b\r", "c"})
        CHECK(stream.nextStep().value().chunk == line);
    CHECK(stream.isFinished());

    stream.loadProgram("abc", {"ab", "c", ""});
    CHECK(stream.totalChunks() == 3 && stream.nextStep().value().chunk == "ab");
    CHECK(!stream.nextStep().value().isFinal);
    CHECK(stream.nextStep().value().isFinal && !stream.nextStep());

    stream.setMode(ChunkMode::Random, 2, 1, 1);
    stream.loadProgram(String::fromUTF8(u8"é日🗼a"));
    for (auto unit : {u8"é", u8"日", u8"🗼", "a"})
        CHECK(stream.nextStep().value().chunk == String::fromUTF8(unit));
    CHECK(stream.isFinished());
}

void editWhileStreaming() {
    auto session = newSession();
    const auto first = session->push("root = Stack([Input(\"q\", null, $q), Text($q)])\n$q = \"de");
    success(first);
    CHECK(first.streaming && first.incomplete);
    const auto edit = String::fromUTF8(u8"編集中🌸");
    const auto written = session->writeState("q", edit);
    success(written);
    CHECK(written.streaming);
    const auto last = session->push("fault\"", true);
    success(last);
    CHECK(!last.streaming && !last.incomplete);
    expectJson(last.state["$q"], edit);
    const auto* binding = find(last, "stmt:root/key:q").getBinding("value");
    CHECK(binding && binding->target == "$q");
    expectJson(binding->value, edit);
    CHECK(find(last, "stmt:root/Text[1]").getStringProp("text") == edit);
}

UiNode node(const String& id, std::vector<UiNode> children = {}, const String& type = "Stack") {
    UiNode result;
    result.id = id;
    result.type = type;
    result.children = std::move(children);
    return result;
}

void reconcileLifecycle() {
    Reconciler tree;
    using Ids = std::vector<String>;
    Ids events;
    std::map<String, Ids> orders;
    ReconcileCallbacks callbacks;
    callbacks.onCreate = [&](const UiNode& n, uint64_t token) {
        CHECK(tree.isLive(token) && tree.tokenForId(n.id) == token);
        events.push_back("+" + n.id);
    };
    callbacks.onUpdate = [&](const UiNode& n, uint64_t token) {
        CHECK(tree.isLive(token) && tree.tokenForId(n.id) == token);
        events.push_back("=" + n.id);
    };
    callbacks.onRemove = [&](const String& id, uint64_t token) {
        CHECK(!tree.isLive(token) && !tree.tokenForId(id));
        events.push_back("-" + id);
    };
    callbacks.onReorder = [&](const String& parent, const Ids& children) {
        CHECK(tree.tokenForId(parent));
        for (const auto& child : children)
            CHECK(tree.tokenForId(child));
        CHECK(orders.emplace(parent, children).second);
    };
    const auto apply = [&](const UiNode& root) {
        orders.clear();
        events.clear();
        const auto metrics = tree.reconcile(root, callbacks);
        CHECK(metrics.reconcileMs >= 0 && metrics.totalNodes == static_cast<int>(tree.liveCount()));
        CHECK(metrics.created + metrics.replaced + metrics.reused == metrics.totalNodes);
        CHECK(metrics.reordered == static_cast<int>(orders.size()));
        CHECK(tree.rootId() == root.id);
        return metrics;
    };

    const auto subtree = node("a", {node("leaf")});
    auto metrics = apply(node("root", {subtree}));
    CHECK(events == Ids{"+root", "+a", "+leaf"});
    CHECK(metrics.created == 3 && metrics.reused == 0);
    const auto root = tree.tokenForId("root").value();
    const auto group = tree.tokenForId("a").value();
    const auto leaf = tree.tokenForId("leaf").value();

    metrics = apply(node("root", {subtree, node("b")}));
    CHECK(events == Ids{"=root", "=a", "=leaf", "+b"});
    CHECK(metrics.created == 1 && metrics.reused == 3 && metrics.removed == 0);
    CHECK(tree.tokenForId("a") == group && tree.tokenForId("leaf") == leaf);
    const auto b = tree.tokenForId("b").value();

    metrics = apply(node("root", {node("b"), subtree}));
    CHECK(metrics.created == 0 && metrics.replaced == 0 && metrics.removed == 0 && metrics.reused == 4);
    CHECK(metrics.reordered == 1 && orders.at("root") == Ids{"b", "a"});
    CHECK(events == Ids{"=root", "=b", "=a", "=leaf"});
    CHECK(tree.tokenForId("root") == root && tree.tokenForId("b") == b);
    CHECK(tree.tokenForId("a") == group && tree.tokenForId("leaf") == leaf);

    metrics = apply(node("root", {node("b", {node("leaf")}), node("a")}));
    CHECK(metrics.reused == 4 && metrics.reordered == 2 && metrics.removed == 0);
    CHECK(orders.at("b") == Ids{"leaf"} && orders.at("a").empty());
    CHECK(tree.tokenForId("leaf") == leaf);

    const auto changed = node("root", {node("b", {node("leaf")}, "Card"), node("a")});
    metrics = apply(changed);
    CHECK(metrics.replaced == 1 && metrics.created == 0 && metrics.removed == 0 && metrics.reused == 3);
    CHECK(events == Ids{"-b", "=root", "+b", "=leaf", "=a"});
    const auto replacement = tree.tokenForId("b").value();
    CHECK(!tree.isLive(b) && tree.isLive(replacement) && tree.tokenForId("leaf") == leaf);
    CHECK(orders.at("b") == Ids{"leaf"});
    metrics = apply(changed);
    CHECK(metrics.reordered == 0 && metrics.reused == 4);

    metrics = apply(node("root", {node("a")}));
    CHECK(metrics.removed == 2 && metrics.reused == 2);
    CHECK(events == Ids{"-leaf", "-b", "=root", "=a"});
    CHECK(!tree.isLive(leaf) && !tree.isLive(replacement));
    CHECK(tree.tokenForId("root") == root && tree.tokenForId("a") == group);
    events.clear();
    tree.clear(callbacks);
    CHECK(events == Ids{"-a", "-root"} && tree.liveCount() == 0);
    CHECK(tree.rootId().isEmpty() && !tree.isLive(root) && !tree.isLive(group));
    CHECK(tree.reconcile(std::nullopt, callbacks).removed == 0);
    CHECK(apply(changed).created == 4 && tree.tokenForId("root").value() != root);
    events.clear();
    CHECK(tree.reconcile(std::nullopt, callbacks).removed == 4);
    CHECK(events == Ids{"-leaf", "-b", "-a", "-root"});
}

void keyedIds() {
    const auto keyed = [](const String& keys) {
        String children;
        for (const auto& key : juce::StringArray::fromTokens(keys, ",", "")) {
            if (children.isNotEmpty())
                children += ",";
            children += R"({"kind":"element","type":"Text","props":{"key":")" + key + R"("}})";
        }
        const auto page = decodeSnapshotJson(
            R"({"schema_version":1,"ok":true,"root":{"kind":"element","type":"Stack","statement":"root",
                "props":{"children":[{"kind":"element","type":"Card","statement":"a","props":{"children":[)"
            + children + R"(]}},{"kind":"element","type":"Card","statement":"b","props":{"children":[
                {"kind":"element","type":"Text","props":{"key":"x"}}]}}]}}})");
        success(page);
        return page;
    };
    Reconciler tree;
    auto page = keyed("x,y");
    CHECK(tree.reconcile(page.root, {}).created == 6);
    const auto x = tree.tokenForId("stmt:a/key:x").value();
    const auto y = tree.tokenForId("stmt:a/key:y").value();
    CHECK(tree.tokenForId("stmt:b/key:x").value() != x);
    page = keyed("y,x");
    CHECK(find(page, "stmt:a").children.at(0).id == "stmt:a/key:y");
    const auto moved = tree.reconcile(page.root, {});
    CHECK(moved.reused == 6 && moved.reordered == 1 && !moved.created);
    CHECK(tree.tokenForId("stmt:a/key:x") == x && tree.tokenForId("stmt:a/key:y") == y);

    const auto duplicate = keyed("x,x,x,x#2");
    const auto& group = find(duplicate, "stmt:a");
    CHECK(group.children.at(1).id == "stmt:a/key:x#2");
    CHECK(group.children.at(2).id == "stmt:a/key:x#3");
    CHECK(group.children.at(3).id == "stmt:a/key:x#2#2");
    CHECK(tree.reconcile(duplicate.root, {}).totalNodes == 8);
    CHECK(tree.reconcile(keyed("x,x,x,x#2").root, {}).reused == 8);
    CHECK(!tree.isLive(y) && tree.tokenForId("stmt:a/key:x") == x);

    const auto manual = node("a", {node("a"), node("a")});
    CHECK(tree.reconcile(manual, {}).created == 3);
    CHECK(tree.tokenForId("a#2").value() != tree.tokenForId("a#3").value());
    CHECK(tree.reconcile(manual, {}).reused == 3);
    CHECK(manual.children.front().id == "a");
    tree.clear({});
    CHECK(tree.liveCount() == 0);
}

Effect effectOf(const Snapshot& snapshot, Effect::Type type) {
    success(snapshot);
    const auto it = std::find_if(snapshot.effects.begin(), snapshot.effects.end(),
                                 [type](const auto& effect) { return effect.type == type; });
    CHECK(it != snapshot.effects.end());
    return *it;
}

void queryLifecycle() {
    auto session = newSession();
    const auto pending = session->push(R"(root = Stack([Metric("Total", q.total), again])
again = Button("Again", @Run(q))
q = Query("count", {}, {total:0}, 2))");
    success(pending);
    for (const auto& effect : pending.effects)
        CHECK(effect.type != Effect::Type::Fetch);
    const auto request = effectOf(session->push({}, true), Effect::Type::Fetch).fetch;
    CHECK(request.tool == "count" && request.statement == "q" && !request.mutation);
    const auto result = session->deliverToolResult(request.id, parse(R"({"total":42})"), 250);
    CHECK(find(result, "stmt:root/Metric[0]").getDoubleProp("value") == 42);
    CHECK(effectOf(result, Effect::Type::Wake).wakeAtMs == 2250);
    CHECK(!session->deliverToolResult(request.id, {}, 250).ok);
    CHECK(effectOf(session->tick(2249), Effect::Type::Wake).wakeAtMs == 2250);
    const auto due = effectOf(session->tick(2250), Effect::Type::Fetch).fetch;
    const auto forced = effectOf(session->refresh(), Effect::Type::Fetch).fetch;
    CHECK(due.id != forced.id);
    CHECK(!session->deliverToolError(due.id, "stale", 2300).ok);
    const auto missing = session->deliverToolNotFound(forced.id, {"other", "quoted\"name"}, 2400);
    success(missing);
    CHECK(missing.problems.at(0).source == "query" && missing.problems.at(0).code == "tool-not-found");
    const auto* action = find(missing, "stmt:again").getAction("action");
    CHECK(action && action->steps == 1);
    const auto again = effectOf(session->act(action->planId), Effect::Type::Fetch).fetch;
    const auto message = String::fromUTF8(u8"通信エラー");
    const auto failed = session->deliverToolError(again.id, message, 2500);
    success(failed);
    CHECK(failed.problems.at(0).code == "tool-error" && failed.problems.at(0).message == message);
    const auto fallback = effectOf(session->act(0, message), Effect::Type::Event).event;
    CHECK(fallback.kind == "continue_conversation" && fallback.message == message);
}

// OpenUI 1.0 Appendix B. Compare typed nodes with the fixture's compact tree format.
var object(std::initializer_list<juce::NamedValueSet::NamedValue> properties) {
    var result(new juce::DynamicObject());
    for (const auto& field : properties)
        result.getDynamicObject()->setProperty(field.name, field.value);
    return result;
}

var canonical(const UiNode& node) {
    size_t childIndex = 0;
    const auto convert = [&](auto& self, const var& data) -> var {
        if (data.isArray()) {
            juce::Array<var> items;
            for (const auto& item : array(data))
                items.add(self(self, item));
            return items;
        }
        if (!data.getDynamicObject())
            return data;
        const auto kind = data["kind"].toString();
        if (kind == "element")
            return canonical(node.children.at(childIndex++));
        if (kind == "action")
            return object({{"actions", data["summary"]}});
        if (kind == "binding")
            return object({{"$binding", data["target"]}});
        auto result = object({});
        for (const auto& item : fields(data))
            result.getDynamicObject()->setProperty(item.name, self(self, item.value));
        return result;
    };
    auto props = object({});
    for (const auto& prop : fields(node.props)) {
        if (prop.value.isVoid())
            continue;
        const auto& name = prop.name.toString();
        if (prop.value["kind"].toString() == "action") {
            const auto* action = node.getAction(name);
            CHECK(action && action->planId != 0 && action->steps == action->summary.size());
            expectJson(action->summary, prop.value["summary"]);
        } else if (prop.value["kind"].toString() == "binding") {
            const auto* binding = node.getBinding(name);
            CHECK(binding && binding->target == prop.value["target"].toString());
            expectJson(binding->value, prop.value["value"]);
        }
        props.getDynamicObject()->setProperty(prop.name, convert(convert, prop.value));
    }
    CHECK(childIndex == node.children.size());
    return object({{"type", node.type}, {"props", props}});
}

void checkProgram(const Snapshot& frame, const var& expected) {
    success(frame);
    CHECK(frame.root && !frame.streaming);
    expectJson(frame.incomplete, expected["incomplete"]);
    expectJson(canonical(*frame.root), expected["root"]);
    if (expected.hasProperty("state"))
        expectJson(frame.state, expected["state"]);
    // All programs in streaming, actions and state are expected to have no diagnostics.
    CHECK(array(expected["errors"]).isEmpty() && frame.problems.empty());
    CHECK(array(expected["unresolved"]).isEmpty() && frame.unresolved.empty());
    CHECK(array(expected["orphans"]).isEmpty() && frame.orphans.empty());
}

struct FixturePage {
    std::unique_ptr<Session> session = newSession();
    Reconciler tree;
    Snapshot frame;
    using Tokens = std::map<String, std::pair<String, uint64_t>>;
    Tokens previous;

    void mount(Snapshot next) {
        success(next);
        const auto metrics = tree.reconcile(next.root, {});
        Tokens current;
        int reused = 0;
        const auto visit = [&](auto& self, const UiNode& n) -> void {
            const auto token = tree.tokenForId(n.id).value();
            CHECK(tree.isLive(token));
            CHECK(current.emplace(n.id, std::make_pair(n.type, token)).second);
            const auto old = previous.find(n.id);
            if (old != previous.end() && old->second.first == n.type) {
                CHECK(old->second.second == token);
                ++reused;
            }
            for (const auto& child : n.children)
                self(self, child);
        };
        if (next.root)
            visit(visit, *next.root);
        CHECK(current.size() == tree.liveCount() && reused == metrics.reused);
        previous = std::move(current);
        frame = std::move(next);
    }
};

String enclosingForm(const UiNode& node, const String& id) {
    if (node.type == "Form" && node.findById(id))
        return node.getStringProp("name");
    for (const auto& child : node.children) {
        const auto form = enclosingForm(child, id);
        if (form.isNotEmpty())
            return form;
    }
    return {};
}

void expectFields(const var& actual, const var& expected) {
    for (const auto& field : fields(expected)) {
        CHECK(actual.hasProperty(field.name));
        expectJson(actual[field.name], field.value);
    }
}

struct FixtureHost {
    std::map<String, var> tools;
    juce::Array<var> events;
    juce::Array<var> calls;

    void drain(FixturePage& page) {
        auto pending = page.frame.effects;
        for (size_t i = 0; i < pending.size(); ++i) {
            const auto& effect = pending[i];
            if (effect.type == Effect::Type::Event) {
                const auto& e = effect.event;
                events.add(object({{"type", e.kind}, {"humanFriendlyMessage", e.message},
                                   {"params", e.params}, {"formState", e.formState},
                                   {"formName", e.formName.isEmpty() ? var{} : var(e.formName)}}));
            } else if (effect.type == Effect::Type::Fetch) {
                const auto& fetch = effect.fetch;
                const auto tool = tools.find(fetch.tool);
                if (tool == tools.end()) {
                    std::vector<String> names;
                    for (const auto& entry : tools)
                        names.push_back(entry.first);
                    page.mount(page.session->deliverToolNotFound(fetch.id, names, 0));
                    if (fetch.mutation) {
                        CHECK(page.frame.effects.size() == 1 && page.frame.effects[0].type == Effect::Type::Redraw);
                    } else {
                        CHECK(page.frame.problems.at(0).code == "tool-not-found");
                    }
                } else {
                    const auto call = object({{"tool", fetch.tool}, {"args", fetch.args}});
                    if (calls.isEmpty() || !sameJson(calls.getLast(), call))
                        calls.add(call);
                    page.mount(page.session->deliverToolResult(fetch.id, tool->second, 0));
                }
                pending.insert(pending.end(), page.frame.effects.begin(), page.frame.effects.end());
            }
        }
    }

    void replay(FixturePage& page, const var& script) {
        const auto& steps = array(script["interactions"]);
        int i = 0;
        for (; i < steps.size() && steps[i].hasProperty("tool"); ++i)
            tools[steps[i]["tool"].toString()] = steps[i]["result"];
        drain(page);
        for (; i < steps.size(); ++i) {
            const auto& step = steps[i];
            if (step.hasProperty("tool")) {
                tools[step["tool"].toString()] = step["result"];
                continue;
            }
            const bool click = step.hasProperty("click");
            const auto id = "stmt:" + (click ? step["click"] : step["type"][0]).toString();
            const auto& control = find(page.frame, id);
            const auto form = enclosingForm(*page.frame.root, id);
            if (click) {
                const auto* action = control.getAction("action");
                CHECK(control.type == "Button" && action);
                page.mount(page.session->act(action->planId, control.getStringProp("label"), form));
            } else {
                CHECK(control.type == "Input");
                const auto& value = step["type"][1];
                if (const auto* binding = control.getBinding("value"))
                    page.mount(page.session->writeState(binding->target, value));
                else
                    page.mount(page.session->setField(form, "input", control.getStringProp("name"), value));
            }
            drain(page);
        }
        const auto& expected = script["expected"];
        const auto& expectedEvents = array(expected["events"]);
        CHECK(events.size() == expectedEvents.size());
        for (int index = 0; index < events.size(); ++index)
            expectFields(events[index], expectedEvents[index]);
        if (expected.hasProperty("state"))
            expectFields(page.frame.state, expected["state"]);
        if (expected.hasProperty("toolCalls"))
            expectJson(calls, expected["toolCalls"]);
    }
};

void conformance(const File& folder) {
    const auto validation = folder.getChildFile("validation.json");
    if (validation.existsAsFile()) {
        const auto spec = parse(readFile(validation));
        CHECK(!array(spec["cases"]).isEmpty());
        for (const auto& item : array(spec["cases"])) {
            const auto result = Session::validateRules(item["value"], item["rules"]);
            expectJson(result.valid, item["valid"]);
            CHECK(result.error.isEmpty() == result.valid);
        }
        CHECK(!Session::validateRules(1, parse("[]")).valid);
        return;
    }

    const auto expected = parse(readFile(folder.getChildFile("expected.json")));
    FixturePage page;
    const auto chunkFile = folder.getChildFile("chunks.json");
    if (chunkFile.existsAsFile()) {
        const auto chunks = parse(readFile(chunkFile));
        String source;
        std::vector<String> parts;
        for (const auto& chunk : array(chunks)) {
            CHECK(chunk.isString());
            parts.push_back(chunk.toString());
            source += parts.back();
        }
        StreamController stream;
        stream.loadProgram(source, parts);
        while (const auto step = stream.nextStep())
            page.mount(page.session->push(step->chunk, step->isFinal));

        FixturePage batch;
        batch.mount(batch.session->push(source, true));
        checkProgram(batch.frame, expected);
        sameProgram(page.frame, batch.frame);
    } else {
        page.mount(page.session->push(readFile(folder.getChildFile("input.oui")), true));
    }
    checkProgram(page.frame, expected);
    const auto interactions = folder.getChildFile("interactions.json");
    if (interactions.existsAsFile())
        FixtureHost{}.replay(page, parse(readFile(interactions)));

    const auto last = page.session->snapshot();
    sameProgram(last, page.frame);
    page.mount(last);
}

void mutationPlan() {
    for (bool available : {true, false}) {
        auto session = newSession();
        const auto program = session->push(R"($saved = 0
root = Stack([save, status, detail, clear])
create = Mutation("createTicket", {title:"Bug"})
save = Button("Save", Action([@Run(create), @Set($saved, create.data.id), @ToAssistant("done")]))
status = Text(create.status)
detail = Text(create.error == null ? "" : create.error)
clear = Button("Reset", @Reset($saved)))", true);
        const auto* action = find(program, "stmt:save").getAction("action");
        CHECK(action && action->steps == 3);
        const auto loading = session->act(action->planId, "Save", "ticket");
        CHECK(loading.effects.size() == 1);
        const auto fetch = effectOf(loading, Effect::Type::Fetch).fetch;
        CHECK(fetch.mutation && fetch.tool == "createTicket" && fetch.statement == "create");
        expectJson(fetch.args, parse(R"({"title":"Bug"})"));
        CHECK(find(loading, "stmt:status").getStringProp("text") == "loading");
        expectJson(loading.state["$saved"], 0);
        if (available) {
            const auto done = session->deliverToolResult(fetch.id, parse(R"({"id":7})"), 10);
            CHECK(find(done, "stmt:status").getStringProp("text") == "success");
            expectJson(done.state["$saved"], 7);
            const auto event = effectOf(done, Effect::Type::Event).event;
            CHECK(event.message == "done" && event.formName == "ticket");
            const auto* clear = find(done, "stmt:clear").getAction("action");
            CHECK(clear);
            const auto reset = session->act(clear->planId);
            success(reset);
            expectJson(reset.state["$saved"], 0);
        } else {
            const auto failure = session->deliverToolNotFound(fetch.id, {"other"}, 10);
            CHECK(find(failure, "stmt:status").getStringProp("text") == "error");
            CHECK(find(failure, "stmt:detail").getStringProp("text") == "No data tool \"createTicket\"");
            expectJson(failure.state["$saved"], 0);
            CHECK(failure.effects.size() == 1 && failure.effects.front().type == Effect::Type::Redraw);
        }
    }
}

void sseExtractorAndPrompt() {
    SseContentExtractor extractor;
    // Multi-byte UTF-8 and code fence split across arbitrary byte boundaries.
    const std::string raw =
        ": keep-alive\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"```openui\\nroot = Stack([t])\\n\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"t = Text(\\\"\xE9\x9F\xB3\xE6\xA5\xBD\\\")\\n\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"```\"}}]}\n\n"
        "data: [DONE]\n\n";
    String collected;
    bool done = false;
    for (size_t i = 0; i < raw.size(); i += 7) {
        const auto chunkLen = std::min<size_t>(7, raw.size() - i);
        const auto res = extractor.feedBytes(raw.data() + i, chunkLen);
        CHECK(res.error.isEmpty());
        collected += res.contentDelta;
        if (res.done)
            done = true;
    }
    CHECK(done);
    const auto expected = String("root = Stack([t])\nt = Text(\"") + String::fromUTF8("\xE9\x9F\xB3\xE6\xA5\xBD") + "\")\n";
    CHECK(collected == expected);

    // Preamble prose before a markdown fence is stripped cleanly.
    extractor.reset();
    const std::string preambleSse =
        "data: {\"choices\":[{\"delta\":{\"content\":\"Sure! Here is your updated UI:\\n```openui\\n\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"root = Stack([a])\\na = Text(\\\"ok\\\")\\n```\\n\"}}]}\n\n"
        "data: [DONE]\n\n";
    const auto preRes = extractor.feedBytes(preambleSse.data(), preambleSse.size());
    CHECK(preRes.done && preRes.error.isEmpty());
    CHECK(preRes.contentDelta == "root = Stack([a])\na = Text(\"ok\")\n");

    // Error payload extraction.
    extractor.reset();
    const std::string errLine = "data: {\"error\":{\"message\":\"rate limit exceeded\"}}\n";
    const auto errRes = extractor.feedBytes(errLine.data(), errLine.size());
    CHECK(errRes.error == "rate limit exceeded");

    // System prompt generation includes component signatures and domain instructions.
    const auto prompt = buildOpenUiSystemPrompt(
        R"spec({"components":{"Stack":{"signature":"Stack(children: any[])"},"Knob":{"signature":"Knob(name: string, value?: $binding<number>)"}},"actions":{"Copy":{"signature":"Copy(text: string)"}}})spec",
        "Always include Knob(\"gain\").");
    CHECK(prompt.contains("Stack(children: any[])"));
    CHECK(prompt.contains("Knob(name: string, value?: $binding<number>)"));
    CHECK(prompt.contains("@Copy(text: string)"));
    CHECK(prompt.contains("Always include Knob(\"gain\")."));
}

void llmStreamEndToEndMock() {
    juce::StreamingSocket listener;
    int port = 0;
    for (int candidate = 19120; candidate < 19200; ++candidate) {
        if (listener.createListener(candidate, "127.0.0.1")) {
            port = candidate;
            break;
        }
    }
    CHECK(port != 0);

    std::atomic<bool> stopServer{false};
    std::atomic<int> requestCount{0};
    std::atomic<bool> reasoningOmittedTemp{false};
    std::thread server([&] {
        while (!stopServer.load() && requestCount.load() < 7) {
            if (listener.waitUntilReady(true, 100) <= 0)
                continue;
            std::unique_ptr<juce::StreamingSocket> client(listener.waitForNextConnection());
            if (!client)
                continue;
            std::string reqBytes;
            char reqBuf[4096];
            int contentLength = -1;
            size_t headerEnd = std::string::npos;
            const auto readDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            while (std::chrono::steady_clock::now() < readDeadline) {
                if (client->waitUntilReady(true, 50) <= 0)
                    break;
                const int got = client->read(reqBuf, sizeof(reqBuf), false);
                if (got <= 0)
                    break;
                reqBytes.append(reqBuf, static_cast<size_t>(got));
                if (headerEnd == std::string::npos) {
                    const auto pos = reqBytes.find("\r\n\r\n");
                    if (pos != std::string::npos) {
                        headerEnd = pos + 4;
                        const auto hdr = String::fromUTF8(reqBytes.data(), static_cast<int>(pos));
                        for (const auto& line : juce::StringArray::fromLines(hdr)) {
                            if (line.startsWithIgnoreCase("Content-Length:"))
                                contentLength = line.fromFirstOccurrenceOf(":", false, false).trim().getIntValue();
                        }
                    }
                }
                if (headerEnd != std::string::npos && contentLength >= 0
                    && reqBytes.size() >= headerEnd + static_cast<size_t>(contentLength))
                    break;
            }
            const String reqText = String::fromUTF8(reqBytes.data(), static_cast<int>(reqBytes.size()));
            const int n = ++requestCount;
            if (n == 1) {
                const std::string hdr =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n"
                    "Cache-Control: no-cache\r\n"
                    "Connection: close\r\n\r\n";
                client->write(hdr.data(), static_cast<int>(hdr.size()));
                const char* events[] = {
                    "data: {\"choices\":[{\"delta\":{\"content\":\"root = Stack([a, b])\\n\"}}]}\n\n",
                    "data: {\"choices\":[{\"delta\":{\"content\":\"a = Text(\\\"Live\\\")\\n\"}}]}\n\n",
                    "data: {\"choices\":[{\"delta\":{\"content\":\"b = Text(\\\"Stream\\\")\\n\"}}]}\n\n",
                    "data: [DONE]\n\n"
                };
                for (const auto* ev : events) {
                    client->write(ev, static_cast<int>(std::strlen(ev)));
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
            } else if (n == 2) {
                const std::string errResp =
                    "HTTP/1.1 500 Internal Server Error\r\n"
                    "Content-Type: application/json\r\n"
                    "Connection: close\r\n\r\n"
                    "{\"error\":{\"message\":\"mock upstream failure\"}}";
                client->write(errResp.data(), static_cast<int>(errResp.size()));
            } else if (n == 3) {
                const std::string truncResp =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n"
                    "Connection: close\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"content\":\"root = Stack([a])\\n\"}}]}\n\n";
                client->write(truncResp.data(), static_cast<int>(truncResp.size()));
            } else if (n == 4) {
                const std::string bigResp =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n"
                    "Connection: close\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"content\":\"01234567890123456789012345678901234567890123456789\"}}]}\n\n"
                    "data: [DONE]\n\n";
                client->write(bigResp.data(), static_cast<int>(bigResp.size()));
            } else if (n == 5) {
                const std::string lengthResp =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n"
                    "Connection: close\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"content\":\"root = Stack([a])\\n\"},\"finish_reason\":\"length\"}]}\n\n"
                    "data: [DONE]\n\n";
                client->write(lengthResp.data(), static_cast<int>(lengthResp.size()));
            } else if (n == 6) {
                // Slow stream intended to be cancelled mid-flight and superseded by request #7.
                const std::string hdr =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n"
                    "Connection: close\r\n\r\n";
                client->write(hdr.data(), static_cast<int>(hdr.size()));
                const char* ev1 = "data: {\"choices\":[{\"delta\":{\"content\":\"a = \\\"STALE_A\\\"\\n\"}}]}\n\n";
                client->write(ev1, static_cast<int>(std::strlen(ev1)));
                for (int i = 0; i < 30 && !stopServer.load(); ++i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                const char* ev2 = "data: {\"choices\":[{\"delta\":{\"content\":\"b = \\\"STALE_LATE\\\"\\n\"}}]}\n\n";
                client->write(ev2, static_cast<int>(std::strlen(ev2)));
            } else {
                if (reqText.contains("\"reasoning_effort\"") && !reqText.contains("\"temperature\""))
                    reasoningOmittedTemp.store(true);
                const std::string freshResp =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream\r\n"
                    "Connection: close\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"content\":\"b = \\\"FRESH_B\\\"\\n\"},\"finish_reason\":\"stop\"}]}\n\n"
                    "data: [DONE]\n\n";
                client->write(freshResp.data(), static_cast<int>(freshResp.size()));
            }
            client->close();
        }
    });
    const juce::ScopeGuard joinServer { [&] {
        stopServer.store(true);
        listener.close();
        if (server.joinable())
            server.join();
    } };

    const auto spec = R"({
      "id":"mock","version":"1.0.0","root":"Stack",
      "schema":{
        "properties":{"Stack":{"$ref":"#/$defs/Stack"},"Text":{"$ref":"#/$defs/Text"}},
        "$defs":{
          "Stack":{"type":"object","properties":{"children":{"type":"array","items":{}}},"required":["children"]},
          "Text":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}
        }
      }
    })";
    auto session = Session::create(spec);
    CHECK(session != nullptr);
    Reconciler reconciler;
    std::mutex mu;
    int chunkCallbacks = 0;
    std::atomic<bool> done{false};
    String err;

    LlmConfig cfg;
    cfg.baseUrl = "http://127.0.0.1:" + String(port) + "/v1";
    cfg.model = "mock-model";
    cfg.systemPrompt = "Output OpenUI Lang";
    cfg.timeoutMs = 5000;

    LlmStreamClient client;
    CHECK(client.start(cfg, "hello", {
        [&](const String& chunk) {
            const std::lock_guard<std::mutex> lock(mu);
            ++chunkCallbacks;
            const auto snap = session->push(chunk, false);
            CHECK(snap.ok);
            reconciler.reconcile(snap.root, {});
        },
        [&] {
            const std::lock_guard<std::mutex> lock(mu);
            const auto snap = session->push({}, true);
            CHECK(snap.ok && snap.problems.empty());
            reconciler.reconcile(snap.root, {});
            done.store(true);
        },
        [&](const String& msg) {
            const std::lock_guard<std::mutex> lock(mu);
            err = msg;
            done.store(true);
        }
    }));

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    client.cancel();
    CHECK(done.load() && err.isEmpty());
    CHECK(chunkCallbacks >= 2); // Incremental delivery, not batched at EOF.
    const auto finalSnap = session->snapshot();
    CHECK(finalSnap.root.has_value());
    CHECK(finalSnap.root->children.size() == 2);
    CHECK(finalSnap.root->children[0].getStringProp("text") == "Live");
    CHECK(finalSnap.root->children[1].getStringProp("text") == "Stream");

    // Verify HTTP 500 error propagation.
    done.store(false);
    err.clear();
    CHECK(client.start(cfg, "fail", {
        nullptr,
        [&] { done.store(true); },
        [&](const String& msg) { err = msg; done.store(true); }
    }));
    const auto deadline2 = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < deadline2)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    client.cancel();
    CHECK(done.load() && err.contains("500"));

    // Verify unexpected mid-stream disconnect (no [DONE] / no finish_reason) reports an error.
    done.store(false);
    err.clear();
    CHECK(client.start(cfg, "truncated", {
        nullptr,
        [&] { done.store(true); },
        [&](const String& msg) { err = msg; done.store(true); }
    }));
    const auto deadline3 = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < deadline3)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    client.cancel();
    CHECK(done.load() && err.containsIgnoreCase("disconnected"));

    // Verify maxResponseBytes cap prevents runaway memory usage.
    done.store(false);
    err.clear();
    auto capped = cfg;
    capped.maxResponseBytes = 40;
    CHECK(client.start(capped, "oversize", {
        nullptr,
        [&] { done.store(true); },
        [&](const String& msg) { err = msg; done.store(true); }
    }));
    const auto deadline4 = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < deadline4)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const auto genBeforeCancel = client.currentGeneration();
    client.cancel();
    CHECK(client.currentGeneration() > genBeforeCancel);
    CHECK(done.load() && err.containsIgnoreCase("maximum allowed size"));

    // Verify finish_reason=length is reported as truncation error, not silent success.
    done.store(false);
    err.clear();
    CHECK(client.start(cfg, "length", {
        nullptr,
        [&] { done.store(true); },
        [&](const String& msg) { err = msg; done.store(true); }
    }));
    const auto deadline5 = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done.load() && std::chrono::steady_clock::now() < deadline5)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    client.cancel();
    CHECK(done.load() && err.containsIgnoreCase("finish_reason=length"));

    // Verify rapid cancel & restart isolates per-request buffers without stale contamination.
    {
        std::atomic<bool> sawFirstA{false};
        std::atomic<bool> staleAfterCancel{false};
        std::atomic<bool> doneB{false};
        String receivedB;
        std::mutex bMu;
        std::mutex qMu;
        std::vector<std::function<void()>> queued;
        auto enqueue = [&](std::function<void()> fn) {
            const std::lock_guard<std::mutex> lock(qMu);
            queued.push_back(std::move(fn));
        };
        auto drain = [&] {
            std::vector<std::function<void()>> tasks;
            {
                const std::lock_guard<std::mutex> lock(qMu);
                tasks.swap(queued);
            }
            for (auto& fn : tasks)
                fn();
        };
        CHECK(client.start(cfg, "slowA", {
            [&](const String& c) {
                if (c.contains("STALE_A")) sawFirstA.store(true);
                if (c.contains("STALE_LATE")) staleAfterCancel.store(true);
            },
            nullptr,
            nullptr,
            nullptr,
            enqueue
        }));
        const auto waitA = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!sawFirstA.load() && std::chrono::steady_clock::now() < waitA) {
            drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        CHECK(sawFirstA.load());

        // Immediately supersede slowA with freshB; any stale queued tasks from A are dropped by LlmStreamClient.
        LlmConfig cfgB = cfg;
        cfgB.reasoningEffort = "low"; // Verifies reasoning_effort request omits temperature without failing.
        CHECK(client.start(cfgB, "freshB", {
            [&](const String& c) {
                const std::lock_guard<std::mutex> lock(bMu);
                receivedB += c;
            },
            [&] { doneB.store(true); },
            [&](const String& msg) { err = msg; doneB.store(true); },
            nullptr,
            enqueue
        }));
        const auto waitB = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!doneB.load() && std::chrono::steady_clock::now() < waitB) {
            drain();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        drain();
        client.cancel();
        CHECK(doneB.load());
        CHECK(!staleAfterCancel.load());
        CHECK(receivedB == "b = \"FRESH_B\"\n");
        CHECK(reasoningOmittedTemp.load());
    }
}

void stableIdVsAnonymousPrepend() {
    const auto spec = R"({
      "id":"ids","version":"1.0.0","root":"Stack",
      "schema":{
        "properties":{"Stack":{"$ref":"#/$defs/Stack"},"Text":{"$ref":"#/$defs/Text"},"Item":{"$ref":"#/$defs/Item"}},
        "$defs":{
          "Stack":{"type":"object","properties":{"children":{"type":"array","items":{}}},"required":["children"]},
          "Text":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]},
          "Item":{"type":"object","properties":{"key":{"type":"string"},"label":{"type":"string"}},"required":["key","label"]}
        }
      }
    })";

    // Case A: Explicit keys preserve exact instance tokens when prepending a new sibling.
    {
        auto session = Session::create(spec);
        CHECK(session != nullptr);
        Reconciler rec;
        const auto s1 = session->push("root = Stack([Item(\"a\", \"A\"), Item(\"b\", \"B\")])\n", true);
        CHECK(s1.ok && s1.root.has_value());
        rec.reconcile(s1.root, {});
        const auto tokenA = rec.tokenForId("stmt:root/key:a");
        const auto tokenB = rec.tokenForId("stmt:root/key:b");
        CHECK(tokenA.has_value() && tokenB.has_value());

        const auto s2 = session->push("root = Stack([Item(\"c\", \"C\"), Item(\"a\", \"A\"), Item(\"b\", \"B\")])\n", true);
        CHECK(s2.ok && s2.root.has_value());
        const auto diff = rec.reconcile(s2.root, {});
        CHECK(diff.created == 1 && diff.reused == 3 && diff.removed == 0);
        CHECK(rec.tokenForId("stmt:root/key:a") == tokenA);
        CHECK(rec.tokenForId("stmt:root/key:b") == tokenB);
    }

    // Case B: Anonymous nodes (no statement, no id/key/name) fall back to structural path index.
    // Prepending shifts positional IDs deterministically without crashing or duplicating IDs.
    {
        auto session = Session::create(spec);
        CHECK(session != nullptr);
        Reconciler rec;
        const auto s1 = session->push("root = Stack([Text(\"A\"), Text(\"B\")])\n", true);
        CHECK(s1.ok && s1.root.has_value());
        CHECK(s1.root->children[0].id == "stmt:root/Text[0]");
        CHECK(s1.root->children[1].id == "stmt:root/Text[1]");
        rec.reconcile(s1.root, {});
        const auto slot0 = rec.tokenForId("stmt:root/Text[0]");

        const auto s2 = session->push("root = Stack([Text(\"C\"), Text(\"A\"), Text(\"B\")])\n", true);
        CHECK(s2.ok && s2.root.has_value());
        CHECK(s2.root->children[0].id == "stmt:root/Text[0]");
        CHECK(s2.root->children[0].getStringProp("text") == "C");
        CHECK(s2.root->children[2].id == "stmt:root/Text[2]");
        const auto diff = rec.reconcile(s2.root, {});
        // Positional fallback reuses slot0 for the new element at index 0 and appends slot2.
        CHECK(rec.tokenForId("stmt:root/Text[0]") == slot0);
        CHECK(diff.created == 1 && diff.reused == 3 && diff.removed == 0);
    }
}

void streamingPatchSession() {
    auto session = newSession();
    success(session->push("root = Stack([a])\n$gain = 0.3\na = Text($gain)\n", true));
    success(session->writeState("$gain", 0.8));

    // Partial chunk without newline keeps existing root intact.
    const auto p1 = session->pushPatch("$extra = \"hi", false);
    success(p1);
    CHECK(p1.streaming && p1.root && p1.root->children.size() == 1);
    expectJson(p1.state["$gain"], 0.8);

    // Complete lines merge incrementally without resetting $gain.
    const auto p2 = session->pushPatch("\"\nb = Text($extra)\nroot = Stack([a, b])\n", false);
    success(p2);
    CHECK(p2.root && p2.root->children.size() == 2);
    expectJson(p2.state["$gain"], 0.8);

    // Cancel restores pre-patch structure while preserving user state.
    const auto cancelled = session->cancelPatch();
    success(cancelled);
    CHECK(!cancelled.streaming && cancelled.root && cancelled.root->children.size() == 1);
    expectJson(cancelled.state["$gain"], 0.8);

    // Finalized streaming patch commits source and keeps user-edited $gain.
    success(session->pushPatch("$gain = 0.1\nb = Text(\"added\")\n", false));
    const auto fin = session->pushPatch("root = Stack([a, b])\n", true);
    success(fin);
    CHECK(!fin.streaming && fin.root && fin.root->children.size() == 2);
    expectJson(fin.state["$gain"], 0.8);
    CHECK(session->currentSource().contains("b = Text(\"added\")"));
}

struct Suite {
    int passed = 0;
    int failed = 0;

    template <typename Test>
    void run(const String& name, Test test) {
        try {
            test();
            ++passed;
            std::cout << "[PASS] " << name << '\n';
        } catch (const std::exception& error) {
            ++failed;
            std::cerr << "[FAIL] " << name << "  " << error.what() << '\n';
        }
    }
};

} // namespace

int main() {
    Suite tests;
    tests.run("Session lifetime, move, patch and reset", sessionLifetime);
    tests.run("JSON writeState and setField", jsonRoundTrips);
    tests.run("Mutation success, missing tool and reset", mutationPlan);
    tests.run("Reconcile lifecycle and callback ordering", reconcileLifecycle);
    tests.run("Keys, reordering and collisions", keyedIds);
    tests.run("Query, wake, refresh and tool errors", queryLifecycle);
    tests.run("Snapshot fields and nested elements", snapshotFields);
    tests.run("Malformed and empty input", malformedInput);
    tests.run("SingleChar and Random streaming vs batch", streaming);
    tests.run("UTF-8, lines and predefined chunks", streamBoundaries);
    tests.run("Binding edited during streaming", editWhileStreaming);
    tests.run("SSE extractor and OpenUI system prompt", sseExtractorAndPrompt);
    tests.run("LlmStreamClient mock HTTP SSE end-to-end", llmStreamEndToEndMock);
    tests.run("Streaming incremental patch session & rollback", streamingPatchSession);
    tests.run("Stable ID vs anonymous prepend boundary", stableIdVsAnonymousPrepend);
    for (auto area : {"streaming", "actions", "state"}) {
        auto cases = fixtures.getChildFile(area).findChildFiles(File::findDirectories, false, "0*");
        if (cases.isEmpty())
            tests.run(area, [] { throw std::runtime_error("Missing conformance fixtures"); });
        cases.sort();
        for (const auto& folder : cases)
            tests.run(String(area) + "/" + folder.getFileName(), [&] { conformance(folder); });
    }
    std::cout << tests.passed << " passed, " << tests.failed << " failed\n";
    return tests.failed == 0 ? 0 : 1;
}
