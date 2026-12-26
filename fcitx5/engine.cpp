#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/utf8.h>
#include <fcitx-utils/event.h>

#include <cerrno>
#include <deque>
#include <optional>
#include <cstdlib>
#include <functional>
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

class ChildReaper {
public:
    explicit ChildReaper(fcitx::Instance &instance) : instance_(instance) {
        timer_ = instance.eventLoop().addTimeEvent(CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC), 0,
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
        // During shutdown the event loop can no longer schedule a timer.
        if (child <= 0 || instance_.exiting()) return;
        children_.push_back(child);
        timer_->setNextInterval(100000);
        timer_->setOneShot();
    }

private:
    fcitx::Instance &instance_;
    std::vector<pid_t> children_;
    std::unique_ptr<fcitx::EventSourceTime> timer_;
};

class Session : public fcitx::InputContextProperty {
public:
    explicit Session(ChildReaper &reaper) : reaper_(reaper) {}
    bool direct = false;
    struct Request {
        std::optional<fcitx::Key> key;
        std::string command;
    };
    std::deque<Request> pending;
    std::vector<int> candidates;
    int focus = -1;
    // Only uncommitted commands belong to this context's recovery history.
    std::vector<std::string> history;
    std::string preedit, lastFrame, inFlight;
    size_t replayed = 0;
    uint64_t recoveryDeadline = 0, startupDeadline = 0;
    int lastCursor = 0;
    bool replayable = true, recovering = false, needsReset = false;
    bool retryUsed = false;
    std::unique_ptr<fcitx::EventSourceTime> retry;

    void clearComposition() {
        history.clear();
        preedit.clear();
        lastFrame.clear();
        candidates.clear();
        focus = -1;
        replayable = true;
    }

    void remember(const std::string &text, const std::string &frame, bool safe) {
        preedit = text;
        if (text.empty()) {
            history.clear();
            lastFrame.clear();
            replayable = true;
        } else if (!safe || history.size() >= 128) {
            history.clear();
            lastFrame.clear();
            replayable = false;
        } else if (replayable) {
            history.push_back(inFlight);
            lastFrame = frame;
        }
    }

    bool ready = false;
    bool busy = false;
    std::unique_ptr<fcitx::EventSourceIO> reader;
    std::unique_ptr<fcitx::EventSourceTime> timeout, notice;
    std::string buffer;

    ~Session() override { close(); }

    bool connected() const { return fd_ >= 0; }

    int start() {
        const char *launcher = std::getenv("GIMEX_LAUNCHER");
        if (!launcher || !*launcher) launcher = GIMEX_LAUNCHER;
        // The CLI resolves the prefix, including XDG_DATA_HOME and GIMEX_PREFIX.
        int pair[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0)
            throw std::runtime_error("cannot open gimex session socket");
        posix_spawn_file_actions_t actions;
        int error = posix_spawn_file_actions_init(&actions);
        if (!error) {
            error = posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
            if (!error) error = posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO);
            if (!error) {
                const char *argv[] = {launcher, "session", nullptr};
                error = posix_spawnp(&pid_, launcher, &actions, nullptr,
                                     const_cast<char *const *>(argv), environ);
            }
            posix_spawn_file_actions_destroy(&actions);
        }
        ::close(pair[1]);
        if (error) {
            ::close(pair[0]);
            throw std::runtime_error("gimex を起動できません。インストール先を確認してください");
        }
        fd_ = pair[0];
        return fd_;
    }

    void close() {
        pending.clear();
        clearComposition();
        direct = recovering = retryUsed = false;
        if (retry) retry->setEnabled(false);
        disconnect();
    }

    void disconnect() {
        ready = busy = needsReset = false;
        replayed = 0;
        inFlight.clear();
        buffer.clear();
        if (reader) reader->setEnabled(false);
        if (timeout) timeout->setEnabled(false);
        if (notice) notice->setEnabled(false);
        if (fd_ < 0) return;
        ::close(fd_);
        fd_ = -1;
        reaper_.add(std::exchange(pid_, -1));
    }

    void writeCommand(const std::string &request) {
        const std::string data = request + "\n";
        if (send(fd_, data.data(), data.size(), MSG_NOSIGNAL | MSG_DONTWAIT) !=
            static_cast<ssize_t>(data.size()))
            throw std::runtime_error("変換エンジンに送信できません");
        inFlight = request;
        busy = true;
        const uint64_t deadline = fcitx::now(CLOCK_MONOTONIC) + 3000000;
        timeout->setTime(recovering ? std::min(deadline, recoveryDeadline) : deadline);
        timeout->setOneShot();
    }

private:
    ChildReaper &reaper_;
    int fd_ = -1;
    pid_t pid_ = -1;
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
    if (result.find('\0') != std::string::npos || !fcitx::utf8::validate(result))
        throw std::runtime_error("変換結果の文字コードが不正です");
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
        : loop_(instance->eventLoop()), reaper_(*instance),
          factory_([this](fcitx::InputContext &) { return new Session(reaper_); }) {
        instance->inputContextManager().registerProperty("gimexSession", &factory_);
        capabilityChange_ = instance->watchEvent(fcitx::EventType::InputContextCapabilityChanged,
            fcitx::EventWatcherPhase::PreInputMethod, [this](fcitx::Event &event) {
                auto *ic = static_cast<fcitx::CapabilityChangedEvent &>(event).inputContext();
                if (!sensitive(ic)) return;
                auto *session = ic->propertyFor(&factory_);
                if (!session->preedit.empty() || !session->pending.empty()) {
                    ic->inputPanel().reset();
                    update(ic);
                }
                session->close();
            });
    }

    void activate(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) override {
        auto *context = event.inputContext();
        if (sensitive(context)) return;
        try {
            connect(context, context->propertyFor(&factory_));
        } catch (const std::exception &error) {
            showError(context, error.what());
        }
    }

    std::string subMode(const fcitx::InputMethodEntry &, fcitx::InputContext &context) override {
        return context.propertyFor(&factory_)->direct ? "A" : "あ";
    }

    void reset(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) override {
        auto *context = event.inputContext();
        auto *session = context->propertyFor(&factory_);
        // Keep Wine warm. Clear the Converter context before the next key,
        // never reusing a connection with an outstanding response.
        if ((event.type() == fcitx::EventType::InputContextReset ||
             event.type() == fcitx::EventType::InputContextFocusOut) &&
            !sensitive(context) && session->ready && !session->direct &&
            !session->recovering && !session->busy && session->pending.empty()) {
            session->clearComposition();
            session->retryUsed = false;
            session->needsReset = true;
            // Reuse the response timer only when there is no pending command.
            if (event.type() == fcitx::EventType::InputContextFocusOut) {
                session->timeout->setNextInterval(5000000);
                session->timeout->setOneShot();
            }
            session->notice->setEnabled(false);
        } else {
            session->close();
        }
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
        const auto sym = key.sym();
        if (sym != FcitxKey_Zenkaku_Hankaku) {
            if (session->direct && session->pending.empty()) return;
            if (!specialKey(sym) && fcitx::Key::keySymToUnicode(sym) < 32) return;
            // Return navigation to the application immediately outside composition.
            if (session->pending.empty() && session->preedit.empty() && specialKey(sym) &&
                sym != FcitxKey_space && sym != FcitxKey_Henkan && sym != FcitxKey_Muhenkan &&
                sym != FcitxKey_Hiragana && sym != FcitxKey_Hiragana_Katakana) return;
        }
        event.filterAndAccept();
        session->pending.push_back({key, {}});
        if (session->pending.size() > 128) {
            fallback(context, session, "入力待ちが上限に達しました");
            return;
        }
        try {
            connect(context, session);
            if (!session->ready && !session->recovering && session->pending.size() == 1) {
                session->notice->setNextInterval(150000);
                session->notice->setOneShot();
            }
            dispatch(context, session);
        } catch (const std::exception &error) {
            failed(context, session, error.what());
        }
    }

private:
    static void fallback(fcitx::InputContext *context, Session *session, const char *reason) {
        auto pending = std::move(session->pending);
        auto text = std::move(session->preedit);
        session->close();
        if (sensitive(context) || !context->hasFocus()) return;
        showError(context, reason);
        // Escape cancels the visible composition. Never send editing or
        // navigation commands to the application after a failed replay.
        bool cancel = !pending.empty() && pending.front().key &&
                      pending.front().key->sym() == FcitxKey_Escape;
        if (!cancel && !text.empty()) context->commitString(text);
        for (const auto &request : pending) {
            if (sensitive(context) || !context->hasFocus()) break;
            if (request.key && (!specialKey(request.key->sym()) || request.key->sym() == FcitxKey_space) &&
                fcitx::Key::keySymToUnicode(request.key->sym()) >= 32)
                context->forwardKey(*request.key);
        }
    }

    void failed(fcitx::InputContext *context, Session *session, const char *reason,
                bool idleFailure = false) {
        const bool silent = session->pending.empty() && session->preedit.empty();
        if (!context->hasFocus() || sensitive(context) ||
            (silent && (!idleFailure || session->retryUsed || session->direct))) {
            session->close();
            return;
        }
        if (session->retryUsed || !session->replayable || session->direct) {
            fallback(context, session, reason);
            return;
        }
        // Before ready no command has been sent. Keep the original startup
        // deadline so a failed launch cannot double the wait.
        const bool starting = !session->ready;
        const auto now = fcitx::now(CLOCK_MONOTONIC);
        if (starting && session->startupDeadline <= now + 50000) {
            fallback(context, session, reason);
            return;
        }
        session->disconnect();
        session->recovering = session->retryUsed = true;
        session->recoveryDeadline = starting ? session->startupDeadline : now + 5000000;
        if (!silent) {
            context->inputPanel().setAuxDown(fcitx::Text("再接続中…"));
            update(context);
        }
        // Leave the failing reader/timeout callback before replacing it.
        session->retry = loop_.addTimeEvent(CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + 50000,
            1000, [this, context, session](auto *source, uint64_t) {
                source->setEnabled(false);
                if (!context->hasFocus() || sensitive(context)) {
                    session->close();
                    return true;
                }
                try {
                    connect(context, session);
                } catch (const std::exception &error) {
                    fallback(context, session, error.what());
                }
                return true;
            });
    }

    void connect(fcitx::InputContext *context, Session *session) {
        if (session->connected()) {
            if (session->needsReset && !session->busy) session->timeout->setEnabled(false);
            return;
        }
        if (session->retry && session->retry->isEnabled()) return;
        if (!session->recovering)
            session->startupDeadline = fcitx::now(CLOCK_MONOTONIC) + 15000000;
        int fd = session->start();
        session->timeout = loop_.addTimeEvent(CLOCK_MONOTONIC,
            session->recovering ? session->recoveryDeadline : session->startupDeadline, 1000,
            [this, context, session](auto *, uint64_t) {
                if (session->needsReset && !session->busy) {
                    if (!context->hasFocus()) session->close();
                } else {
                    failed(context, session, "変換エンジンが応答しません");
                }
                return true;
            });
        session->notice = loop_.addTimeEvent(CLOCK_MONOTONIC, 0, 1000,
            [context, session](auto *, uint64_t) {
                if (context->hasFocus() && !sensitive(context)) {
                    context->inputPanel().setAuxDown(
                        session->ready ? fcitx::Text() : fcitx::Text("日本語入力を起動中…"));
                    update(context);
                }
                return true;
            });
        session->notice->setEnabled(false);
        session->reader = loop_.addIOEvent(fd, fcitx::IOEventFlag::In,
            [this, context, session](auto *, int fd, auto) {
                if (!context->hasFocus() || sensitive(context)) {
                    session->close();
                    context->inputPanel().reset();
                    update(context);
                    return true;
                }
                try {
                    receive(context, session, fd);
                } catch (const std::exception &error) {
                    failed(context, session, error.what());
                }
                return true;
            });
    }

    // One request in flight per context. A Windows pipe read can split a row
    // anywhere, including between CR and LF. Only publish complete frames.
    void receive(fcitx::InputContext *context, Session *session, int fd) {
        char chunk[16384];
        auto n = recv(fd, chunk, sizeof(chunk), MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
        if (n <= 0) throw std::runtime_error("接続が切れました。gimex setup で確認してください");
        auto &buffer = session->buffer;
        buffer.append(chunk, static_cast<size_t>(n));
        if (buffer.size() > 4 * 1024 * 1024) throw std::runtime_error("変換結果が大きすぎます");
        if (buffer.back() != '\n') return;
        if (session->ready && (buffer == "offline\n" || buffer == "offline\r\n")) {
            if (session->direct && session->pending.empty()) {
                session->disconnect(); // preserve direct mode until the next toggle
                return;
            }
            failed(context, session, "待機中に接続が切れました", true);
            return;
        }
        if (!session->ready) {
            if (buffer != "ready\n" && buffer != "ready\r\n")
                throw std::runtime_error("起動応答が不正です");
            session->ready = true;
            session->timeout->setEnabled(false);
            session->notice->setEnabled(false);
            if (session->history.empty()) {
                if (session->pending.empty()) session->recovering = false;
                context->inputPanel().reset();
                update(context);
            }
        } else {
            if (!session->busy)
                throw std::runtime_error("予期しない変換応答です");
            const bool crlf = buffer.size() >= 2 && buffer[buffer.size() - 2] == '\r';
            const auto end = buffer.size() - (crlf ? 2 : 1);
            if (end < 2 || buffer[end - 1] != '.' || buffer[end - 2] != '\n') return;
            session->timeout->setEnabled(false);
            session->busy = false;
            session->notice->setEnabled(false);
            if (session->needsReset) {
                if (!buffer.starts_with("state ") || buffer.find("segment ") != std::string::npos ||
                    buffer.find("commit ") != std::string::npos)
                    throw std::runtime_error("変換状態を初期化できません");
                session->needsReset = false;
            } else if (session->recovering && session->replayed < session->history.size()) {
                // Never publish intermediate replies or replay a commit. If the
                // selected candidate changed, keep the original visible text.
                if (!buffer.starts_with("state 1 ") || buffer.find("commit ") != std::string::npos)
                    throw std::runtime_error("未確定文字を復元できません");
                if (++session->replayed == session->history.size()) {
                    show(context, session, buffer, true);
                    session->inFlight.clear();
                    if (session->pending.empty()) session->recovering = false;
                    // Keep the retry guard until a new key succeeds, even
                    // if the replacement exits just after the last frame.
                }
            } else {
                if (session->pending.empty()) throw std::runtime_error("予期しない変換応答です");
                complete(context, session, buffer);
            }
        }
        buffer.clear();
        dispatch(context, session);
    }

    void complete(fcitx::InputContext *context, Session *session, const std::string &buffer) {
        const auto request = session->pending.front();
        bool consumed = show(context, session, buffer);
        if (session->pending.empty()) return; // reset during commit
        session->pending.pop_front();
        session->recovering = session->retryUsed = false;
        session->inFlight.clear();
        if (request.key && request.key->sym() == FcitxKey_Zenkaku_Hankaku) {
            session->direct = !session->direct;
            session->notice->setNextInterval(1000000);
            session->notice->setOneShot();
            context->inputPanel().setAuxDown(fcitx::Text(session->direct ? "A　直接入力" : "あ　ひらがな"));
            update(context);
        } else if (request.key && !consumed) {
            context->forwardKey(*request.key);
        }
    }

    void dispatch(fcitx::InputContext *context, Session *session) {
        if (!session->ready || session->busy) return;
        if (session->needsReset) {
            session->writeCommand("reset");
            return;
        }
        if (session->recovering && session->replayed < session->history.size()) {
            session->writeCommand(session->history[session->replayed]);
            return;
        }
        while (!session->pending.empty()) {
            const auto &request = session->pending.front();
            if (!request.key) {
                session->writeCommand(request.command);
                return;
            }
            auto key = *request.key;
            if (key.sym() == FcitxKey_Zenkaku_Hankaku) {
                session->writeCommand(session->direct ? "mode 1" : "mode 0");
                return;
            }
            if (session->direct) {
                session->pending.pop_front();
                context->forwardKey(key);
                continue;
            }
            const unsigned special = specialKey(key.sym());
            const unsigned code = special ? special : fcitx::Key::keySymToUnicode(key.sym());
            const unsigned modifiers = key.states().test(fcitx::KeyState::Shift) ? 4 : 0;
            // Resolve against the previous reply, even when Space and a digit
            // arrived together before Wine finished starting.
            const bool keypad = key.sym() >= FcitxKey_KP_1 && key.sym() <= FcitxKey_KP_9;
            if (!modifiers && session->focus >= 0 && (keypad ||
                (key.sym() >= FcitxKey_1 && key.sym() <= FcitxKey_9))) {
                size_t index = session->focus / 9 * 9 + key.sym() -
                               (keypad ? FcitxKey_KP_1 : FcitxKey_1);
                if (index < session->candidates.size()) {
                    session->writeCommand("select " + std::to_string(session->candidates[index]));
                    return;
                }
            }
            session->writeCommand(std::string("key ") + (special ? "3 " : "1 ") +
                                  std::to_string(code) + " " + std::to_string(modifiers));
            return;
        }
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

    bool show(fcitx::InputContext *context, Session *session, const std::string &frame,
              bool restoring = false) {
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
        session->candidates.clear();
        std::istringstream rows(frame);
        std::string row;
        bool hasState = false;
        while (std::getline(rows, row)) {
            std::istringstream tokens(row);
            std::string kind, value;
            int id;
            tokens >> kind;
            if (kind == ".") break;
            if (!hasState && kind != "state") throw std::runtime_error("変換状態がありません");
            if (kind == "state" && !hasState) {
                if (!(tokens >> consumed >> cursor >> focus >> category) || cursor < 0 || focus < -1)
                    throw std::runtime_error("変換状態が不正です");
                hasState = true;
            }
            else if (kind == "commit" && committed.empty() && tokens >> value) committed = decode(value);
            else if (kind == "segment" && tokens >> id >> value) {
                auto segment = decode(value);
                text += segment;
                const auto format = id == 2 ? fcitx::TextFormatFlag::HighLight :
                                    id == 1 ? fcitx::TextFormatFlag::Underline :
                                              fcitx::TextFormatFlag::NoFlag;
                preedit.append(std::move(segment), format);
            } else if (kind == "candidate" && tokens >> id >> value) {
                session->candidates.push_back(id);
                list->append<Candidate>(decode(value), id, [this](auto *ic, int candidate) {
                    auto *active = ic->propertyFor(&factory_);
                    if (!ic->hasFocus() || sensitive(ic)) return;
                    if (!active->ready || active->busy || !active->pending.empty()) {
                        ic->inputPanel().setAuxDown(fcitx::Text("変換処理中です。候補を選び直してください"));
                        update(ic);
                        return;
                    }
                    active->pending.push_back({std::nullopt, "select " + std::to_string(candidate)});
                    try {
                        dispatch(ic, active);
                    } catch (const std::exception &error) {
                        failed(ic, active, error.what());
                    }
                });
            } else {
                throw std::runtime_error("変換結果の行が不正です");
            }
            if (tokens >> value) throw std::runtime_error("変換結果に余分なデータがあります");
        }

        if (!hasState) throw std::runtime_error("変換状態が不正です");
        if (restoring) {
            // Predictions vary with prior context. They may refresh as long as
            // the composition matches and no selection depends on their IDs.
            const bool selection = focus >= 0 || session->focus >= 0 ||
                (!session->pending.empty() && !session->pending.front().key);
            if (!committed.empty() || text != session->preedit || cursor != session->lastCursor ||
                (selection && frame != session->lastFrame))
                throw std::runtime_error("再接続後に変換結果が変わりました");
            session->lastFrame = frame;
        } else {
            session->remember(text, frame, consumed && committed.empty());
        }
        session->lastCursor = cursor;
        session->focus = focus;
        if (!committed.empty()) {
            context->commitString(committed);
            if (!session->connected()) return true;
        }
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
                list->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
                const std::string label = category == 1 ? "予測  " : "変換  ";
                panel.setAuxDown(fcitx::Text(label + std::to_string(focus + 1) +
                    " / " + std::to_string(list->totalSize()) + "　↑↓ 選択　Enter 確定"));
                list->setPage(focus / 9);
                list->setGlobalCursorIndex(focus);
            } else {
                list->setLabels({});
                list->setLayoutHint(fcitx::CandidateLayoutHint::Horizontal);
                panel.setAuxDown(fcitx::Text("予測　Tab で選択"));
            }
            panel.setCandidateList(std::move(list));
        }
        update(context);
        return consumed || !committed.empty();
    }

    fcitx::EventLoop &loop_;
    ChildReaper reaper_;
    fcitx::FactoryFor<Session> factory_;
    std::unique_ptr<fcitx::HandlerTableEntry<fcitx::EventHandler>> capabilityChange_;
};

class Factory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override {
        return new Engine(manager->instance());
    }
};

} // namespace

FCITX_ADDON_FACTORY(Factory)
