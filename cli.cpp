#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
namespace {
using Args = std::vector<std::string>;
using File = std::unique_ptr<FILE, int (*)(FILE *)>;

constexpr char help[] = R"(gimex )" GIMEX_VERSION R"( — Fcitx5 用 Google 日本語入力
  gimex setup [--installer FILE]      初回は公式 MSI を自動取得、導入済みなら接続確認
              [--repair]              同じ Wine 環境に再インストール
  gimex warmup                        Converter を事前起動
  gimex convert nihongo               ローマ字を変換
  gimex session                       Fcitx5 用の対話セッション
  gimex install --installer FILE [--converter-only]
  gimex diagnose                      Windows TSF の診断
  gimex run -- PROGRAM [ARG...]

共通オプション  --prefix DIR   専用の Wine 環境 (GIMEX_PREFIX)
Wine 実行ファイルは GIMEX_WINE で指定できます。
)";

std::string env(const char *key, std::string fallback = {}) {
    const char *value = std::getenv(key);
    return value && *value ? value : fallback;
}

[[noreturn]] void fail(const std::string &what) {
    throw std::system_error(errno, std::generic_category(), what);
}

// No shell interpretation. Keep stdout exclusive to the session protocol.
int run(const Args &args, int output = STDOUT_FILENO, int error = STDERR_FILENO,
        int input = STDIN_FILENO) {
    std::vector<char *> argv;
    for (auto &arg : args) argv.push_back(const_cast<char *>(arg.c_str()));
    argv.push_back(nullptr);
    pid_t child = fork();
    if (child < 0) fail("fork");
    if (child == 0) {
        if (dup2(input, STDIN_FILENO) < 0 || dup2(output, STDOUT_FILENO) < 0 ||
            dup2(error, STDERR_FILENO) < 0) _exit(126);
        execvp(argv[0], argv.data());
        perror(argv[0]);
        _exit(127);
    }
    int status;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) fail("waitpid");
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

std::string capture(const Args &args, int log) {
    File file(tmpfile(), fclose);
    if (!file) fail("tmpfile");
    if (run(args, fileno(file.get()), log))
        throw std::runtime_error(args[0] + " の実行に失敗しました。ログを確認してください");
    rewind(file.get());
    char line[16384];
    if (!fgets(line, sizeof(line), file.get())) throw std::runtime_error("出力が空です");
    std::string result(line);
    return result.substr(0, result.find_first_of("\r\n"));
}

struct Options {
    std::string command;
    fs::path prefix, installer;
    Args positional;
    bool repair = false, converterOnly = false, select = false;
};

Options parse(int argc, char **argv) {
    Options opt;
    opt.command = argv[1];
    const bool installing = opt.command == "install" || opt.command == "setup";
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--prefix" && i + 1 < argc) opt.prefix = argv[++i];
        else if (arg == "--repair" && opt.command == "setup") opt.repair = true;
        else if (arg == "--installer" && installing && i + 1 < argc) opt.installer = argv[++i];
        else if (arg == "--converter-only" && installing) opt.converterOnly = true;
        else if (opt.command == "run") {
            if (arg == "--") ++i;
            opt.positional.assign(argv + i, argv + argc);
            break;
        } else if (opt.command == "convert" && arg == "--select") opt.select = true;
        else if (opt.command == "convert") opt.positional.push_back(arg);
        else throw std::runtime_error("引数を確認してください。gimex --help");
    }
    if (opt.command == "convert" &&
        (opt.positional.size() != 1 || opt.positional[0].empty() || opt.positional[0].size() > 64 ||
         opt.positional[0].find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos))
        throw std::runtime_error("変換には半角英小文字を1〜64文字指定してください");
    if (opt.command == "run" && opt.positional.empty())
        throw std::runtime_error("gimex run -- PROGRAM [ARG...]");
    if (opt.command == "install" && opt.installer.empty())
        throw std::runtime_error("--installer で公式 MSI を指定してください");
    if (!installing && opt.command != "run" && opt.command != "session" &&
        opt.command != "convert" && opt.command != "warmup" && opt.command != "diagnose")
        throw std::runtime_error("コマンドを確認してください。gimex --help");

    const auto home = env("HOME");
    if (home.empty()) throw std::runtime_error("HOME が必要です");
    if (opt.prefix.empty())
        opt.prefix = env("GIMEX_PREFIX", env("XDG_DATA_HOME", home + "/.local/share") + "/gimex/wine");
    opt.prefix = fs::weakly_canonical(fs::absolute(opt.prefix));
    if (opt.prefix == fs::weakly_canonical(fs::path(home) / ".wine") ||
        opt.prefix == fs::canonical(home) || opt.prefix == opt.prefix.root_path())
        throw std::runtime_error("gimex 専用の Wine prefix を指定してください");
    return opt;
}

const std::string wine = env("GIMEX_WINE", "wine");

fs::path helper(const char *name) {
    auto root = fs::canonical("/proc/self/exe").parent_path().parent_path();
    auto path = root / "libexec/gimex" / name;
    if (!fs::is_regular_file(path)) throw std::runtime_error(path.string() + " がありません");
    return path;
}

fs::path findBroker(const fs::path &prefix) {
    for (auto dir : {"Program Files (x86)", "Program Files"}) {
        auto path = prefix / "drive_c" / dir / "Google/Google Japanese Input/GoogleIMEJaBroker.exe";
        if (fs::is_regular_file(path) &&
            fs::is_regular_file(path.parent_path() / "GoogleIMEJaConverter.exe")) return path;
    }
    return {};
}

void checkWine() {
    const auto version = capture({wine, "--version"}, STDERR_FILENO);
    unsigned major = 0;
    if (version.starts_with("wine-")) {
        const char *end = version.data() + version.size();
        auto [next, error] = std::from_chars(version.data() + 5, end, major);
        if (error == std::errc{} && major >= 11 &&
            (next == end || *next == '.' || *next == '-' || *next == ' ')) return;
    }
    throw std::runtime_error("Wine 11 以降の新 WoW64 が必要です。検出した版 " + version);
}

File lockPrefix(const fs::path &prefix, bool exclusive) {
    // Lock the directory itself so every spelling of the prefix shares the lock.
    File lock(fopen(prefix.c_str(), "re"), fclose);
    if (!lock) fail("Wine prefix");
    if (flock(fileno(lock.get()), (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        if (errno != EWOULDBLOCK) fail("flock");
        throw std::runtime_error("Wine 環境を使用中です。入力やセットアップの終了後に再試行してください");
    }
    return lock;
}

void install(const fs::path &prefix, const fs::path &source) {
    fs::path package;
    if (!source.empty()) {
        package = fs::canonical(source);
        auto suffix = package.extension().string();
        std::transform(suffix.begin(), suffix.end(), suffix.begin(),
                       [](unsigned char ch) { return std::tolower(ch); });
        if (!fs::is_regular_file(package) || suffix != ".msi")
            throw std::runtime_error("公式 MSI を指定してください");
    }

    // A Broker started by warmup or an older gimex may outlive its launcher.
    if (fs::exists(prefix / "drive_c") &&
        run({"timeout", "3", env("WINESERVER", "wineserver"), "-w"}))
        throw std::runtime_error("Wine の停止を確認できません。専用環境のアプリを閉じて再試行してください");

    std::string pattern = (prefix / "gimex-install-XXXXXX").string();
    if (!mkdtemp(pattern.data())) fail("mkdtemp");
    fs::path logs(pattern);
    std::cerr << "ログ " << logs << '\n';
    File file(fopen((logs / "wine.log").c_str(), "we"), fclose);
    if (!file) fail("wine.log");
    int log = fileno(file.get());
    struct Download {
        fs::path path;
        ~Download() {
            std::error_code ignored;
            if (!path.empty()) fs::remove(path, ignored);
        }
    } download;
    if (source.empty()) {
        download.path = package = logs / "google.msi";
        if (run({"/bin/sh", helper("download.sh"), package}))
            throw std::runtime_error("公式 MSI の取得または検証に失敗しました");
    }
    auto digest = capture({"sha256sum", "--", package}, log);
    dprintf(log, "Installer: %s\nSHA-256: %s\n", package.filename().c_str(),
            digest.substr(digest.front() == '\\' ? 1 : 0, 64).c_str());
    auto stage = [log](const char *label, const Args &args) {
        std::cerr << label << "…\n";
        int status = run(args, log, log);
        dprintf(log, "%s exit status: %d\n", label, status);
        if (status) throw std::runtime_error(std::string(label) + "に失敗しました。wine.log を確認してください");
    };
    stage("Wine の確認", {wine, "--version"});
    stage("専用環境の初期化", {wine, "wineboot", "-u"});
    stage("Windows 10 の設定", {wine, "winecfg", "-v", "win10"});
    auto winPath = [log](const fs::path &p) { return capture({wine, "winepath", "-w", p}, log); };
    stage("Google 日本語入力のインストール",
          {wine, "msiexec", "/i", winPath(package), "/qn", "REINSTALLMODE=amus", "/l*v", winPath(logs / "installer.log")});
}

int converter(const Options &opt) {
    auto broker = findBroker(opt.prefix);
    if (broker.empty())
        throw std::runtime_error("Google 日本語入力が見つかりません。gimex setup --installer FILE を実行してください");
    auto client = helper("gimex-converter.exe");
    const bool session = opt.command == "session";
    const bool warm = opt.command == "warmup" || opt.command == "setup";
    File null(fopen("/dev/null", "r+e"), fclose);
    if (!null) fail("/dev/null");
    const auto connect = [&]() {
        if (warm)
            return run({"timeout", "-k", "2", "15", wine, client, "--session"},
                       fileno(null.get()), STDERR_FILENO, fileno(null.get()));
        return run({wine, client, "--session"});
    };
    // Exit 2 is reserved for failure before the greeting. Never replay a key.
    if (session || warm) {
        int status = connect();
        if (status != 2) return status;
    }
    int status = run({"timeout", "-k", "2", "30", wine, broker, "--mode=prelaunch_processes"},
                     STDERR_FILENO, STDERR_FILENO, fileno(null.get()));
    if (status) throw std::runtime_error("Broker を起動できません。Wine と DISPLAY を確認してください");
    if (session || warm) {
        for (unsigned delay : {0, 100, 300, 600}) {
            if (delay) usleep(delay * 1000);
            status = connect();
            if (status != 2) return status;
        }
        throw std::runtime_error("Converter が応答しません。gimex setup で確認してください");
    }
    Args args{wine, client, opt.command == "convert" ? opt.positional.front() : "nihongo"};
    if (opt.select) args.push_back("--select");
    return run(args);
}
} // namespace

int main(int argc, char **argv) try {
    if (argc == 1 || std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h") {
        std::cout << help;
        return 0;
    }
    if (std::string(argv[1]) == "--version") {
        std::cout << "gimex " GIMEX_VERSION "\n";
        return 0;
    }
    auto opt = parse(argc, argv);
    if (setenv("WINEPREFIX", opt.prefix.c_str(), 1) || setenv("WINEARCH", "wow64", 0) ||
        setenv("XMODIFIERS", "@im=none", 1) || unsetenv("WAYLAND_DISPLAY"))
        fail("Wine environment");

    const bool setup = opt.command == "setup";
    const bool installing = opt.command == "install" || opt.repair;
    if (setup || installing || opt.command == "warmup") checkWine();
    if (setup || installing) fs::create_directories(opt.prefix);
    if (!fs::is_directory(opt.prefix))
        throw std::runtime_error("Wine 環境が未初期化です。gimex setup を実行してください");
    auto incomplete = [&] {
        return !fs::is_regular_file(opt.prefix / "system.reg") || findBroker(opt.prefix).empty();
    };
    const bool exclusive = installing || (setup && incomplete());
    auto lock = lockPrefix(opt.prefix, exclusive);
    if (installing || (setup && exclusive && incomplete())) {
        install(opt.prefix, opt.installer);
        // A new prefix can finish msiexec before Wine flushes the registry.
        for (int i = 0; i < 100 && !fs::is_regular_file(opt.prefix / "system.reg"); ++i)
            usleep(100000);
    }
    if (!fs::is_regular_file(opt.prefix / "system.reg"))
        throw std::runtime_error("Wine 環境が未初期化です。gimex setup を実行してください");
    if (opt.command == "diagnose" || (opt.command == "install" && !opt.converterOnly))
        return run({wine, helper("gimex-probe.exe")});
    if (opt.command == "run") {
        Args args{wine};
        args.insert(args.end(), opt.positional.begin(), opt.positional.end());
        return run(args);
    }
    int status = converter(opt);
    if (status != 0 && (setup || opt.command == "warmup"))
        std::cerr << "接続失敗。Wine 11 以降の新 WoW64、DISPLAY、GIMEX_PREFIX を確認してください。\n";
    if (setup && status == 0)
        std::cout << "接続成功。Fcitx5 の設定で「Google 日本語入力 (gimex)」を追加してください。\n";
    return status;
} catch (const std::exception &error) {
    std::cerr << "gimex: " << error.what() << '\n';
    return 1;
}
