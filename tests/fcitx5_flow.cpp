#include <gio/gio.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
constexpr auto service = "org.fcitx.Fcitx5";
constexpr auto iface = "org.fcitx.Fcitx.InputContext1";

void require(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}

struct Signals {
    std::vector<std::string> commits, preedits;
    std::vector<unsigned> forwarded;
    bool prediction = false;
    unsigned japaneseKey = 0, emojiKey = 0;
};

void signal(GDBusConnection *, const char *, const char *, const char *, const char *member,
            GVariant *args, gpointer data) {
    auto &events = *static_cast<Signals *>(data);
    std::string name(member);
    if (name == "CommitString") {
        const char *text;
        g_variant_get_child(args, 0, "&s", &text);
        events.commits.emplace_back(text);
    } else if (name == "ForwardKey") {
        unsigned key;
        g_variant_get_child(args, 0, "u", &key);
        events.forwarded.push_back(key);
    } else if (name == "UpdateFormattedPreedit") {
        Variant parts(g_variant_get_child_value(args, 0), g_variant_unref);
        std::string text;
        for (size_t i = 0; i < g_variant_n_children(parts.get()); ++i) {
            const char *part;
            int flags;
            g_variant_get_child(parts.get(), i, "(&si)", &part, &flags);
            text += part;
        }
        events.preedits.push_back(text);
    } else if (name == "UpdateClientSideUI") {
        int layout;
        g_variant_get_child(args, 6, "i", &layout);
        Variant candidates(g_variant_get_child_value(args, 4), g_variant_unref);
        auto count = g_variant_n_children(candidates.get());
        if (layout == 2 && count) events.prediction = true; // horizontal
        if (layout != 1) return; // vertical conversion list
        events.japaneseKey = 0;
        for (size_t i = 0; i < count && i < 9; ++i) {
            const char *label, *text;
            g_variant_get_child(candidates.get(), i, "(&s&s)", &label, &text);
            if (std::string(text) == "絵文字") events.emojiKey = '1' + i;
            if (std::string(text) == "日本語") events.japaneseKey = '1' + i;
        }
    }
}

template<class Predicate> void waitFor(Predicate done, const char *message) {
    auto end = Clock::now() + 20s;
    while (!done()) {
        require(Clock::now() < end, message);
        g_main_context_iteration(nullptr, false);
        g_usleep(1000);
    }
}

int main() try {
    auto *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    require(bus, "session bus unavailable");
    auto call = [bus](const char *path, const char *interface, const char *method, GVariant *args) {
        GError *error = nullptr;
        Variant result(g_dbus_connection_call_sync(bus, service, path, interface, method, args,
            nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error), g_variant_unref);
        if (error) throw std::runtime_error(error->message);
        return result;
    };
    Variant args(g_variant_parse(nullptr, "([('program', 'gimex-test')],)", nullptr, nullptr,
                                 nullptr), g_variant_unref);
    auto created = call("/org/freedesktop/portal/inputmethod", "org.fcitx.Fcitx.InputMethod1",
                        "CreateInputContext", args.get());
    const char *path;
    g_variant_get_child(created.get(), 0, "&o", &path);
    Signals events;
    auto subscription = g_dbus_connection_signal_subscribe(bus, nullptr, iface, nullptr, path,
        nullptr, G_DBUS_SIGNAL_FLAGS_NONE, signal, &events, nullptr);
    auto action = [&](const char *method, GVariant *parameters = nullptr) {
        return call(path, iface, method, parameters);
    };
    auto press = [&](unsigned key) {
        auto result = action("ProcessKeyEvent", g_variant_new("(uuubu)", key, 0, 0, false, 0));
        gboolean accepted;
        g_variant_get(result.get(), "(b)", &accepted);
        return bool(accepted);
    };
    auto type = [&](const std::string &text) {
        for (auto c : text) require(press(c), "unexpected unhandled key");
    };
    auto capabilities = [&](uint64_t flags) {
        action("SetCapability", g_variant_new("(t)", flags));
    };
    constexpr uint64_t normal = 18 | (1ULL << 39); // formatted preedit and client-side panel
    action("SetSupportedCapability", g_variant_new("(t)", normal | 8));
    capabilities(normal);
    action("FocusIn");
    require(std::system("fcitx5-remote -s gimex") == 0, "cannot activate gimex");
    type("a");
    action("FocusOut");
    action("FocusIn");
    auto start = Clock::now();
    type("nihongo");
    require(press(0xffc4) && press(0xff0d), "F7 or Return rejected");
    require(Clock::now() - start < 900ms, "blocked on launcher");
    waitFor([&] { return !events.commits.empty(); }, "no commit");
    require(events.commits.front() == "ニホンゴ", "F7 conversion failed");
    auto seen = [&](auto value) {
        return std::find(events.preedits.begin(), events.preedits.end(), value) != events.preedits.end();
    };
    require(seen("にほんご") && !seen("あ"), "incorrect preedit after focus change");
    events.japaneseKey = 0;
    type("nihongo ");
    waitFor([&] { return events.japaneseKey && events.prediction; }, "candidate panel missing");
    require(press(events.japaneseKey), "candidate shortcut rejected");
    waitFor([&] { return events.commits.size() == 2; }, "number selection failed");
    require(events.commits.back() == "日本語", "wrong candidate committed");
    events.japaneseKey = 0;
    type("nihongo ");
    waitFor([&] { return events.japaneseKey; }, "no candidate for keypad");
    require(press(0xffb0 + events.japaneseKey - '0'), "keypad shortcut rejected");
    waitFor([&] { return events.commits.size() == 3; }, "keypad selection failed");
    require(events.commits.back() == "日本語", "wrong keypad candidate");
    type("emoji ");
    waitFor([&] { return events.emojiKey; }, "large emoji conversion list missing");
    require(press(events.emojiKey), "emoji conversion selection rejected");
    waitFor([&] { return events.commits.size() == 4; }, "emoji conversion failed");
    require(events.commits.back() == "絵文字", "wrong emoji candidate committed");
    std::string launcher = std::getenv("GIMEX_LAUNCHER");
    std::ofstream(launcher + ".fail").close();
    action("Reset");
    type("u");
    require(press(0xff0d), "Return rejected after reset");
    waitFor([&] { return events.commits.back() == "う"; }, "reset relaunched Wine");
    capabilities(8);
    require(!press('a'), "password key intercepted");
    capabilities(normal);

    type("a x");
    waitFor([&] { return events.forwarded.size() >= 3; }, "key lost after failed start");
    require(events.forwarded == std::vector<unsigned>{'a',' ','x'}, "fallback lost spacing");
    std::filesystem::remove(launcher + ".fail");
    std::ofstream(launcher + ".once").close();
    type("i");
    require(press(0xff0d), "Return rejected");
    waitFor([&] { return events.commits.back() == "い"; }, "reconnect failed");

    require(std::filesystem::exists(launcher + ".retried"), "startup failure not exercised");
    type("a");
    require(press(0xff2a), "direct toggle rejected");
    waitFor([&] { return events.commits.back() == "あ"; }, "toggle lost text");
    require(!press('x'), "direct mode intercepted text");
    require(press(0xff2a), "hiragana toggle rejected");
    type("u");
    require(press(0xff0d), "Return rejected after toggle");
    waitFor([&] { return events.commits.back() == "う"; }, "hiragana mode not restored");

    auto disconnect = [&] {
        capabilities(8);
        require(!press('x'), "password key intercepted during recovery");
        capabilities(normal);
    };
    std::ofstream(launcher + ".drop").close();
    disconnect();
    auto count = events.commits.size();
    type("ai");
    require(press(0xff0d), "queued Return rejected");
    waitFor([&] { return events.commits.size() > count; }, "dropped session did not recover");
    require(events.commits.back() == "あい" && events.commits.size() == count + 1 &&
            events.forwarded.size() == 3, "replay lost or duplicated input");

    std::filesystem::remove(launcher + ".retry");
    disconnect();
    events.preedits.clear();
    type("a");
    waitFor([&] { return seen("あ"); }, "missing preedit before second disconnect");
    std::ofstream(launcher + ".fail").close();
    require(press(0xff0d), "Return rejected before second disconnect");
    waitFor([&] { return events.commits.back() == "あ"; }, "preedit lost on failed recovery");
    std::filesystem::remove(launcher + ".fail");
    for (unsigned key : {0xff1b, 0xff08}) { // Escape, BackSpace
        disconnect();
        std::filesystem::remove(launcher + ".retry");
        events.preedits.clear();
        type("a");
        waitFor([&] { return seen("あ"); }, "missing preedit before edit key");
        std::ofstream(launcher + ".fail").close();
        auto before = events.commits.size();
        require(press(key), "edit key rejected");
        type("z"); // A printable key signals that fallback has finished.
        waitFor([&] { return events.forwarded.back() == 'z'; }, "fallback lost printable key");
        require(events.forwarded.size() == 4, "edit key escaped to application");
        require(events.commits.size() == before + (key == 0xff08), "unexpected fallback commit");
        events.forwarded.pop_back();
        std::filesystem::remove(launcher + ".fail");
    }
    count = events.commits.size();
    std::filesystem::remove(launcher + ".drop");
    std::ofstream(launcher + ".delay").close();
    disconnect();
    type("x");
    g_usleep(150000);
    start = Clock::now();
    action("SetCursorRect", g_variant_new("(iiii)", 1, 1, 1, 1));
    require(Clock::now() - start < 200ms, "slow reply blocked Fcitx");
    waitFor([&] { return events.commits.back() == "x"; }, "delayed reply lost");
    require(events.commits.size() == count + 1 && events.forwarded.size() == 3,
            "duplicate commit or unexpected forwarded key");
    std::filesystem::remove(launcher + ".delay");
    disconnect();
    std::ofstream(launcher + ".broken").close();
    type("b");
    waitFor([&] { return events.forwarded.back() == 'b'; }, "malformed segment swallowed key");
    std::filesystem::remove(launcher + ".broken");
    disconnect();
    std::ofstream(launcher + ".idle").close();
    type("c");
    waitFor([&] { return events.commits.back() == "c"; }, "idle test not ready");
    std::ofstream(launcher + ".expired").close();
    waitFor([&] { return std::filesystem::exists(launcher + ".restored"); },
            "idle failure was not handled before the next key");
    const auto beforeResume = events.commits.size();
    type("d");
    waitFor([&] { return events.commits.back() == "d"; }, "first key after idle lost");
    require(events.commits.size() == beforeResume + 1, "duplicate commit after idle");
    action("FocusOut");
    waitFor([&] { return std::filesystem::exists(launcher + ".closed"); },
            "client stayed open after focus out");
    action("DestroyIC");
    g_dbus_connection_signal_unsubscribe(bus, subscription);
    g_object_unref(bus);
    std::cout << "Fcitx5 flow passed\n";
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
