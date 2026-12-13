#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/event.h>

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <poll.h>
#include <spawn.h>
#include <sstream>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <algorithm>

extern char **environ;

namespace {

using Clock = std::chrono::steady_clock;

class ChildReaper {
public:
    explicit ChildReaper(fcitx::EventLoop &loop) {
        timer_ = loop.addTimeEvent(CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC), 0,
            [this](fcitx::EventSourceTime *source, uint64_t) {
                children_.erase(std::remove_if(children_.begin(), children_.end(), [](pid_t pid) {
                    const auto result = waitpid(pid, nullptr, WNOHANG);
                    return result > 0 || (result < 0 && errno == ECHILD);
                }), children_.end());
                if (!children_.empty()) {
                    source->setNextInterval(100000);
                    source->setOneShot();
                }
                return true;
            });
        timer_->setEnabled(false);
    }

    void add(pid_t child) {
        if (child <= 0) return;
        children_.push_back(child);
        timer_->setNextInterval(100000);
        timer_->setOneShot();
    }

private:
    std::vector<pid_t> children_;
    std::unique_ptr<fcitx::EventSourceTime> timer_;
};

class Session : public fcitx::InputContextProperty {
public:
    explicit Session(ChildReaper &reaper) : reaper_(reaper) {}
    bool direct = false;
    std::vector<fcitx::Key> pending;
    std::unique_ptr<fcitx::EventSourceTime> startup;
    Clock::time_point deadline;

    bool ready() {
        if (ready_) return true;
        char data[16];
        auto n = recv(fd_, data, sizeof(data), MSG_DONTWAIT);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return false;
        if (n <= 0) throw std::runtime_error("Converter disconnected");
        buffer_.append(data, static_cast<size_t>(n));
        if (buffer_.size() > 7) throw std::runtime_error("invalid gimex greeting");
        if (buffer_.back() != '\n') return false;
        if (buffer_ != "ready\n" && buffer_ != "ready\r\n")
            throw std::runtime_error("invalid gimex greeting");
        buffer_.clear();
        ready_ = true;
        return true;
    }

    ~Session() override { close(); }

    void start() {
        if (fd_ >= 0) return;
        const char *launcher = std::getenv("GIMEX_LAUNCHER");
        if (!launcher || !*launcher) launcher = GIMEX_LAUNCHER;
        const char *prefix = std::getenv("GIMEX_PREFIX");
        std::string defaultPrefix;
        if (!prefix || !*prefix) {
            const char *data = std::getenv("XDG_DATA_HOME");
            const char *home = std::getenv("HOME");
            if (data && *data) defaultPrefix = data;
            else if (home && *home) defaultPrefix = std::string(home) + "/.local/share";
            else throw std::runtime_error("GIMEX_PREFIX is required");
            defaultPrefix += "/gimex/wine";
            prefix = defaultPrefix.c_str();
        }
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0)
            throw std::runtime_error("cannot open gimex session socket");
        posix_spawn_file_actions_t actions;
        int error = posix_spawn_file_actions_init(&actions);
        if (!error) {
            error = posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
            if (!error) error = posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO);
            if (!error) {
                const char *argv[] = {launcher, "session", "--prefix", prefix, nullptr};
                error = posix_spawnp(&pid_, launcher, &actions, nullptr,
                                     const_cast<char *const *>(argv), environ);
            }
            posix_spawn_file_actions_destroy(&actions);
        }
        ::close(pair[1]);
        if (error) {
            ::close(pair[0]);
            throw std::runtime_error("cannot start gimex session");
        }
        fd_ = pair[0];
        ready_ = false;
    }

    void close() {
        pending.clear();
        if (startup) startup->setEnabled(false);
        if (fd_ < 0) return;
        ::close(fd_);
        fd_ = -1;
        ready_ = false;
        buffer_.clear();
        direct = false;
        reaper_.add(std::exchange(pid_, -1));
    }

    std::vector<std::string> command(const std::string &request) {
        if (!ready_) throw std::runtime_error("Converter unavailable");
        const auto deadline = Clock::now() + std::chrono::milliseconds(400);
        const std::string data = request + "\n";
        if (send(fd_, data.data(), data.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(data.size()))
            throw std::runtime_error("cannot write to Converter");
        std::vector<std::string> response;
        for (;;) {
            auto row = line(deadline);
            if (row == ".") return response;
            if (response.size() >= 4096) throw std::runtime_error("Converter reply too large");
            response.push_back(std::move(row));
        }
    }

private:
    std::string line(Clock::time_point deadline) {
        for (;;) {
            auto end = buffer_.find('\n');
            if (end != std::string::npos) {
                auto result = buffer_.substr(0, end);
                buffer_.erase(0, end + 1);
                if (!result.empty() && result.back() == '\r') result.pop_back();
                return result;
            }
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - Clock::now()).count();
            pollfd bit{fd_, POLLIN, 0};
            if (remaining <= 0) throw std::runtime_error("Converter timed out");
            int status = poll(&bit, 1, static_cast<int>(remaining));
            if (status < 0 && errno == EINTR) continue;
            if (status <= 0) throw std::runtime_error("Converter timed out");
            char chunk[4096];
            auto size = recv(fd_, chunk, sizeof(chunk), 0);
            if (size < 0 && errno == EINTR) continue;
            if (size <= 0) throw std::runtime_error("Converter disconnected");
            buffer_.append(chunk, static_cast<size_t>(size));
            if (buffer_.size() > 131072) throw std::runtime_error("Converter line too large");
        }
    }

    ChildReaper &reaper_;
    int fd_ = -1;
    pid_t pid_ = -1;
    bool ready_ = false;
    std::string buffer_;
};

std::string decode(const std::string &hex) {
    if (hex.size() % 2) throw std::runtime_error("invalid Converter text");
    std::string result;
    for (size_t i = 0; i < hex.size(); i += 2) {
        auto digit = [](char ch) -> int {
            if (ch >= '0' && ch <= '9') return ch - '0';
            if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
            throw std::runtime_error("invalid Converter text");
        };
        result.push_back(static_cast<char>(digit(hex[i]) * 16 + digit(hex[i + 1])));
    }
    return result;
}

class Candidate : public fcitx::CandidateWord {
public:
    Candidate(std::string text, int id, std::function<void(fcitx::InputContext *, int)> callback)
        : CandidateWord(fcitx::Text(std::move(text))), id_(id), callback_(std::move(callback)) {}
    void select(fcitx::InputContext *context) const override {
        auto callback = callback_;
        callback(context, id_);
    }
private:
    int id_;
    std::function<void(fcitx::InputContext *, int)> callback_;
};

unsigned specialKey(fcitx::KeySym sym) {
    switch (sym) {
    case FcitxKey_space: return 4;
    case FcitxKey_Return: case FcitxKey_KP_Enter: return 5;
    case FcitxKey_Left: return 6;
    case FcitxKey_Right: return 7;
    case FcitxKey_Up: return 8;
    case FcitxKey_Down: return 9;
    case FcitxKey_Escape: return 10;
    case FcitxKey_Delete: return 11;
    case FcitxKey_BackSpace: return 12;
    case FcitxKey_Henkan: return 13;
    case FcitxKey_Muhenkan: return 14;
    case FcitxKey_Hiragana: case FcitxKey_Hiragana_Katakana: return 15;
    case FcitxKey_Home: return 16;
    case FcitxKey_End: return 17;
    case FcitxKey_Tab: case FcitxKey_ISO_Left_Tab: return 18;
    case FcitxKey_Page_Up: return 31;
    case FcitxKey_Page_Down: return 32;
    case FcitxKey_Insert: return 33;
    default:
        if (sym >= FcitxKey_F1 && sym <= FcitxKey_F12) return 19 + sym - FcitxKey_F1;
        return 0;
    }
}

class Engine : public fcitx::InputMethodEngine {
public:
    explicit Engine(fcitx::Instance *instance)
        : loop_(instance->eventLoop()), reaper_(loop_),
          factory_([this](fcitx::InputContext &) { return new Session(reaper_); }) {
        instance->inputContextManager().registerProperty("gimexSession", &factory_);
    }

    void activate(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) override {
        auto *context = event.inputContext();
        if (sensitive(context)) return;
        try {
            context->propertyFor(&factory_)->start();
        } catch (const std::exception &error) {
            showError(context, error.what());
        }
    }

    std::string subMode(const fcitx::InputMethodEntry &, fcitx::InputContext &context) override {
        return context.propertyFor(&factory_)->direct ? "A" : "あ";
    }

    void reset(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) override {
        auto *context = event.inputContext();
        context->propertyFor(&factory_)->close();
        context->inputPanel().reset();
        update(context);
    }

    void keyEvent(const fcitx::InputMethodEntry &, fcitx::KeyEvent &event) override {
        auto *context = event.inputContext();
        if (event.isRelease()) return;
        if (sensitive(context)) {
            context->propertyFor(&factory_)->close();
            return;
        }
        auto key = event.rawKey();
        if (key.states().test(fcitx::KeyState::Alt) || key.states().test(fcitx::KeyState::Ctrl) ||
            key.states().test(fcitx::KeyState::Super) || key.states().test(fcitx::KeyState::Meta) ||
            key.states().test(fcitx::KeyState::Hyper)) return;

        auto *session = context->propertyFor(&factory_);
        if (session->direct && key.sym() != FcitxKey_Zenkaku_Hankaku) return;
        if (key.sym() != FcitxKey_Zenkaku_Hankaku && !specialKey(key.sym()) &&
            fcitx::Key::keySymToUnicode(key.sym()) < 32) return;
        try {
            session->start();
            if (!session->pending.empty() || !session->ready()) {
                if (session->pending.size() >= 128)
                    throw std::runtime_error("Converter startup queue full");
                session->pending.push_back(key);
                if (session->pending.size() == 1) waitForStartup(context, session);
                event.filterAndAccept();
                return;
            }
        } catch (const std::exception &error) {
            startupFailed(context, session, error.what());
            return;
        }
        dispatch(context, session, event);
    }

private:
    void startupFailed(fcitx::InputContext *context, Session *session, const char *reason) {
        auto pending = std::move(session->pending);
        session->close();
        showError(context, reason);
        for (const auto &key : pending) context->forwardKey(key);
    }

    void waitForStartup(fcitx::InputContext *context, Session *session) {
        context->inputPanel().setAuxDown(fcitx::Text("日本語入力を起動中…"));
        update(context);
        session->deadline = Clock::now() + std::chrono::seconds(15);
        // The input context owns the session and its timer. Reset cancels both.
        session->startup = loop_.addTimeEvent(CLOCK_MONOTONIC,
            fcitx::now(CLOCK_MONOTONIC) + 10000, 1000,
            [this, context, session](fcitx::EventSourceTime *source, uint64_t) {
                source->setEnabled(false);
                if (sensitive(context) || !context->hasFocus()) {
                    session->close();
                    context->inputPanel().reset();
                    update(context);
                    return true;
                }
                try {
                    if (!session->ready()) {
                        if (Clock::now() >= session->deadline)
                            throw std::runtime_error("Converter startup timed out");
                        source->setNextInterval(10000);
                        source->setOneShot();
                        return true;
                    }
                } catch (const std::exception &error) {
                    startupFailed(context, session, error.what());
                    return true;
                }
                context->inputPanel().reset();
                update(context);
                auto pending = std::exchange(session->pending, {});
                for (auto &key : pending) {
                    fcitx::KeyEvent event(context, key);
                    dispatch(context, session, event);
                    if (!event.accepted()) context->forwardKey(key);
                }
                return true;
            });
    }

    void dispatch(fcitx::InputContext *context, Session *session, fcitx::KeyEvent &event) {
        auto key = event.rawKey();
        if (key.sym() == FcitxKey_Zenkaku_Hankaku) {
            const bool direct = !session->direct;
            if (send(context, direct ? "mode 0" : "mode 1")) session->direct = direct;
            event.filterAndAccept();
            return;
        }
        if (session->direct) return;

        const unsigned special = specialKey(key.sym());
        const unsigned code = special ? special : fcitx::Key::keySymToUnicode(key.sym());
        if (!code || (!special && code < 32)) return;
        const unsigned modifiers = key.states().test(fcitx::KeyState::Shift) ? 4 : 0;
        if (!modifiers && key.sym() >= FcitxKey_1 && key.sym() <= FcitxKey_9) {
            auto list = context->inputPanel().candidateList();
            // Number keys select from a conversion list. During prediction the keys
            // still go to the composition.
            if (list && list->cursorIndex() >= 0) {
                const int index = key.sym() - FcitxKey_1;
                if (index < list->size()) {
                    list->candidate(index).select(context);
                    event.filterAndAccept();
                    return;
                }
            }
        }
        const auto request = std::string("key ") + (special ? "3 " : "1 ") +
                             std::to_string(code) + " " + std::to_string(modifiers);
        if (send(context, request)) event.filterAndAccept();
    }

    static bool sensitive(fcitx::InputContext *context) {
        return context->capabilityFlags().testAny(fcitx::CapabilityFlag::PasswordOrSensitive);
    }

    static void update(fcitx::InputContext *context) {
        context->updatePreedit();
        context->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    }

    static void showError(fcitx::InputContext *context, const char *error) {
        context->inputPanel().reset();
        context->inputPanel().setAuxDown(fcitx::Text(std::string("gimex: ") + error));
        update(context);
    }

    bool send(fcitx::InputContext *context, const std::string &request) {
        auto *session = context->propertyFor(&factory_);
        try {
            const auto rows = session->command(request);
            const bool consumed = show(context, rows);
            return consumed || request.rfind("mode ", 0) == 0;
        } catch (const std::exception &error) {
            session->close();
            showError(context, error.what());
            return false;
        }
    }

    bool show(fcitx::InputContext *context, const std::vector<std::string> &rows) {
        bool consumed = false;
        int cursor = 0, focus = -1, category = 0;
        std::string text, committed;
        fcitx::Text preedit;
        auto list = std::make_unique<fcitx::CommonCandidateList>();
        list->setPageSize(9);
        list->setSelectionKey({fcitx::Key(FcitxKey_1), fcitx::Key(FcitxKey_2),
                               fcitx::Key(FcitxKey_3), fcitx::Key(FcitxKey_4),
                               fcitx::Key(FcitxKey_5), fcitx::Key(FcitxKey_6),
                               fcitx::Key(FcitxKey_7), fcitx::Key(FcitxKey_8),
                               fcitx::Key(FcitxKey_9)});
        for (const auto &row : rows) {
            std::istringstream tokens(row);
            std::string kind, value;
            int id;
            tokens >> kind;
            if (kind == "state") tokens >> consumed >> cursor >> focus >> category;
            else if (kind == "commit" && tokens >> value) committed = decode(value);
            else if (kind == "segment" && tokens >> id >> value) {
                auto segment = decode(value);
                text += segment;
                const auto format = id == 2 ? fcitx::TextFormatFlag::HighLight :
                                    id == 1 ? fcitx::TextFormatFlag::Underline :
                                              fcitx::TextFormatFlag::NoFlag;
                preedit.append(std::move(segment), format);
            } else if (kind == "candidate" && tokens >> id >> value) {
                list->append<Candidate>(decode(value), id, [this](auto *ic, int candidate) {
                    send(ic, "select " + std::to_string(candidate));
                });
            }
        }

        if (!consumed && committed.empty() && text.empty() && !list->totalSize())
            return false;
        if (!committed.empty()) context->commitString(committed);
        size_t byte = 0;
        while (byte < text.size() && cursor > 0) {
            ++byte;
            while (byte < text.size() && (static_cast<unsigned char>(text[byte]) & 0xc0) == 0x80)
                ++byte;
            --cursor;
        }
        preedit.setCursor(static_cast<int>(byte));
        auto &panel = context->inputPanel();
        panel.reset();
        if (context->capabilityFlags().test(fcitx::CapabilityFlag::Preedit))
            panel.setClientPreedit(preedit);
        else
            panel.setPreedit(preedit);
        if (list->totalSize()) {
            if (focus >= 0 && focus < list->totalSize()) {
                list->setPage(focus / 9);
                list->setGlobalCursorIndex(focus);
            }
            panel.setCandidateList(std::move(list));
        }
        update(context);
        return consumed;
    }

    fcitx::EventLoop &loop_;
    ChildReaper reaper_;
    fcitx::FactoryFor<Session> factory_;
};

class Factory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override {
        return new Engine(manager->instance());
    }
};

} // namespace

FCITX_ADDON_FACTORY(Factory)
