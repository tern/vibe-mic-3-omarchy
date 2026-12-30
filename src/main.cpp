#include "api.h"
#include "config.hpp"
#include "link_linux.hpp"

#include <atomic>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace {

std::atomic<bool> g_shutdown{false};

void handleSignal(int) {
    g_shutdown.store(true);
}

std::string runtimeDir() {
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg) {
        return std::string(xdg) + "/vibe-mic-3";
    }
    return "/tmp/vibe-mic-3-" + std::to_string(getuid());
}

void ensureDir(const std::string& path) {
    mkdir(path.c_str(), 0700);
}

void spawnShell(const std::string& cmd) {
    if (cmd.empty()) return;
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        // Double-fork so init reaps the grandchild and no zombies accumulate.
        pid_t grand = fork();
        if (grand < 0) _exit(127);
        if (grand > 0) _exit(0);
        setsid();
        int devNull = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            close(devNull);
        }
        execl("/bin/sh", "sh", "-c", cmd.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

#ifdef __linux__
std::string shellSingleQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}
#endif

void sendNotify(const Config& cfg, const std::string& title, const std::string& body) {
    if (!cfg.notify) return;
#ifdef __linux__
    spawnShell("command -v notify-send >/dev/null 2>&1 && notify-send " +
               shellSingleQuote(title) + " " + shellSingleQuote(body));
#else
    (void)title;
    (void)body;
#endif
}

std::string powerStatusName(int state) {
    switch (state) {
        case Ready: return "connected";
        case Busy: return "recording";
        case Unsafe: return "unsafe_settings";
        case NoSpace: return "full";
        case WrongDevice: return "wrong_device";
        case HardwareError: return "restore_failed";
        default: return "waiting_for_transmitter";
    }
}

void writeFileAtomic(const std::string& path, const std::string& content) {
    std::string tmp = path + ".tmp." + std::to_string(getpid());
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return;
    size_t offset = 0;
    while (offset < content.size()) {
        ssize_t n = write(fd, content.data() + offset, content.size() - offset);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            unlink(tmp.c_str());
            return;
        }
        offset += static_cast<size_t>(n);
    }
    close(fd);
    rename(tmp.c_str(), path.c_str());
}

std::string readFileText(const std::string& path) {
    std::ifstream in(path);
    if (!in) return "";
    std::ostringstream os;
    os << in.rdbuf();
    return os.str();
}

int sendControlCommand(const std::string& sockPath, const std::string& cmd, std::string& reply) {
    if (sockPath.size() >= sizeof(sockaddr_un::sun_path)) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);
    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    std::string msg = cmd + "\n";
    ssize_t wrote = write(fd, msg.data(), msg.size());
    (void)wrote;
    char buf[1024];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n > 0) {
        buf[n] = '\0';
        reply = buf;
    }
    return 0;
}

class Daemon {
public:
    Daemon(Config cfg, std::string dir, bool initialListen)
        : cfg_(std::move(cfg)), dir_(std::move(dir)), statePath_(dir_ + "/state.json"),
          linkMonitor_(
              [this](const std::string& s) { onLinkStatus(s); },
              [this]() { onLinkTap(); }) {
        if (initialListen) {
            startListening();
        } else {
            snapshot_.running = false;
            snapshot_.linkStatus = "paused";
            snapshot_.powerStatus = "paused";
            snapshot_.lastEvent = "paused";
            persistState();
        }
    }

    ~Daemon() {
        stopAll();
    }

    bool anyPowerEnabled() const {
        return cfg_.enablePowerTap || cfg_.enablePowerDouble;
    }

    void startListening() {
        std::lock_guard<std::mutex> lk(mu_);
        if (snapshot_.running) return;
        if (!cfg_.enableLink && !anyPowerEnabled()) {
            snapshot_.lastEvent = "no_action_enabled";
            persistStateLocked();
            return;
        }
        snapshot_.running = true;
        snapshot_.linkStatus = cfg_.enableLink ? "waiting_for_receiver" : "disabled";
        snapshot_.powerStatus = anyPowerEnabled() ? "waiting_for_transmitter" : "disabled";
        snapshot_.lastEvent = "listening";
        uint64_t ticket = ++generation_;
        persistStateLocked();
        stopThreadsLocked();
        if (cfg_.enableLink) linkMonitor_.start();
        if (anyPowerEnabled()) {
            powerThread_ = std::thread([this, ticket]() { powerLoop(ticket); });
        }
    }

    void pauseListening(const std::string& reasonPower = "paused",
                        const std::string& event = "paused") {
        std::lock_guard<std::mutex> lk(mu_);
        ++generation_;
        snapshot_.running = false;
        snapshot_.linkStatus = "paused";
        snapshot_.powerStatus = reasonPower;
        snapshot_.lastEvent = event;
        persistStateLocked();
        stopThreadsLocked();
    }

    void toggleListening() {
        bool running = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            running = snapshot_.running;
        }
        if (running) pauseListening();
        else startListening();
    }

    void stopAll() {
        std::lock_guard<std::mutex> lk(mu_);
        ++generation_;
        stopThreadsLocked();
    }

    std::string statusJson() {
        std::lock_guard<std::mutex> lk(mu_);
        return snapshot_.toJson();
    }

private:
    void stopThreadsLocked() {
        mu_.unlock();
        linkMonitor_.stop();
        if (powerThread_.joinable()) powerThread_.join();
        mu_.lock();
    }

    void persistState() {
        std::lock_guard<std::mutex> lk(mu_);
        persistStateLocked();
    }

    void persistStateLocked() {
        writeFileAtomic(statePath_, snapshot_.toJson());
    }

    void onLinkStatus(const std::string& s) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!snapshot_.running) return;
        if (snapshot_.linkStatus != s) {
            snapshot_.linkStatus = s;
            persistStateLocked();
        }
    }

    void onLinkTap() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!snapshot_.running || !cfg_.enableLink) return;
            snapshot_.lastEvent = "link_tap";
            persistStateLocked();
        }
        spawnShell(cfg_.linkCmd);
    }

    bool ticketValid(uint64_t ticket) {
        if (g_shutdown.load()) return false;
        std::lock_guard<std::mutex> lk(mu_);
        return generation_.load() == ticket && snapshot_.running;
    }

    void sleepInterruptible(uint64_t ticket, int totalMs) {
        for (int elapsed = 0; elapsed < totalMs && ticketValid(ticket); elapsed += 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    void reportPower(uint64_t ticket, int state) {
        std::lock_guard<std::mutex> lk(mu_);
        if (generation_.load() != ticket || !snapshot_.running) return;
        std::string name = powerStatusName(state);
        if (snapshot_.powerStatus != name) {
            snapshot_.powerStatus = name;
            persistStateLocked();
        }
    }

    void powerLoop(uint64_t ticket) {
        while (ticketValid(ticket)) {
            int state = connectMic();
            reportPower(ticket, state);
            while (state == Ready && ticketValid(ticket)) {
                int event = nextPower();
                if (event == Waiting) continue;
                if (event != ReturnKey && event != UndoKey) {
                    state = event;
                    break;
                }
                bool isTap = (event == ReturnKey);
                bool enabled = isTap ? cfg_.enablePowerTap : cfg_.enablePowerDouble;
                // Disabled power gestures belong to the physical microphone.
                // Reconnect with a fresh baseline instead of undoing native action.
                if (!enabled) {
                    state = Interrupted;
                    break;
                }
                int64_t stamp = monotonicNowMs();
                int result = restoreMic();
                int64_t elapsed = monotonicNowMs() - stamp;
                if (result == HardwareError) {
                    state = HardwareError;
                    break;
                }
                if (ticketValid(ticket) && result == Ready && elapsed >= 0 && elapsed < 650) {
                    const std::string& cmd = isTap ? cfg_.powerTapCmd : cfg_.powerDoubleCmd;
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        if (generation_.load() == ticket && snapshot_.running) {
                            snapshot_.lastEvent = isTap ? "power_tap" : "power_double";
                            persistStateLocked();
                        }
                    }
                    spawnShell(cmd);
                } else if (ticketValid(ticket)) {
                    std::lock_guard<std::mutex> lk(mu_);
                    if (generation_.load() == ticket && snapshot_.running) {
                        snapshot_.lastEvent = "skipped_unconfirmed";
                        persistStateLocked();
                    }
                }
                if (result > Ready) {
                    state = result;
                    break;
                }
            }
            disconnectMic();
            if (state == HardwareError) {
                bool shouldNotify = false;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    if (generation_.load() == ticket) {
                        ++generation_;
                        snapshot_.running = false;
                        snapshot_.linkStatus = "paused";
                        snapshot_.powerStatus = "restore_failed";
                        snapshot_.lastEvent = "check_transmitter";
                        persistStateLocked();
                        shouldNotify = true;
                    }
                }
                if (shouldNotify) {
                    linkMonitor_.stop();
                    sendNotify(cfg_, "Vibe Mic 3",
                               "Restore failed. Check recording light and noise cancellation.");
                }
                return;
            }
            reportPower(ticket, state);
            sleepInterruptible(ticket, 2000);
        }
        disconnectMic();
    }

    Config cfg_;
    std::string dir_;
    std::string statePath_;
    std::mutex mu_;
    std::atomic<uint64_t> generation_{0};
    StateSnapshot snapshot_;
    LinkMonitor linkMonitor_;
    std::thread powerThread_;
};

int runSelfTest() {
    Pulse pulse;
    assert(pulse.receive(12, 0xe9, true, 1000, 1000) == Pulse::Edge::Down);
    assert(pulse.receive(12, 0xe9, false, 1050, 1050) == Pulse::Edge::Tap);
    assert(pulse.receive(12, 0xe9, true, 1200, 1200) == Pulse::Edge::None);

    StateSnapshot s;
    s.running = false;
    s.linkStatus = "paused";
    s.powerStatus = "paused";
    assert(s.statusLabel() == "paused");
    assert(s.toJson().find("\"running\":false") != std::string::npos);
    assert(s.waybarJson().find("\"class\":\"paused\"") != std::string::npos);
    assert(powerStatusName(Ready) == "connected");
    assert(powerStatusName(Unsafe) == "unsafe_settings");
    assert(powerStatusName(Busy) == "recording");
    assert(powerStatusName(HardwareError) == "restore_failed");

    std::cout << "PASS self-test (Pulse, StateSnapshot, Waybar JSON, status names)\n";
    return 0;
}

void printHelp() {
    std::cout <<
        "Usage: vibe-mic-3 <command> [options]\n"
        "\n"
        "Commands:\n"
        "  run [--listen | --paused] [--config PATH]  Run daemon in foreground\n"
        "  pause                                      Pause listening\n"
        "  resume                                     Start/resume listening\n"
        "  toggle                                     Toggle pause/listening\n"
        "  status                                     Print daemon state JSON\n"
        "  waybar                                     Print Waybar JSON status\n"
        "  reset-usb                                  Reset DJI Mic 3 USB interface 4 to alt=0\n"
        "  self-test                                  Run offline self-test\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string cmd = (argc > 1) ? argv[1] : "run";
    if (cmd == "-h" || cmd == "--help" || cmd == "help") {
        printHelp();
        return 0;
    }
    if (cmd == "self-test") {
        return runSelfTest();
    }
    if (cmd == "reset-usb") {
        int rc = resetMicInterface();
        if (rc == 0) {
            std::cout << "OK: reset DJI Mic 3 USB interface 4 to alt=0\n";
            return 0;
        }
        std::cerr << "ERROR: failed to reset interface (code=" << rc << ")\n";
        return 1;
    }

    std::string dir = runtimeDir();
    std::string sockPath = dir + "/control.sock";
    std::string statePath = dir + "/state.json";

    if (cmd == "pause" || cmd == "resume" || cmd == "toggle") {
        std::string reply;
        if (sendControlCommand(sockPath, cmd, reply) != 0) {
            std::cerr << "ERROR: vibe-mic-3 daemon is not running (" << sockPath << ")\n";
            return 1;
        }
        std::cout << reply;
        return 0;
    }
    if (cmd == "status") {
        std::string reply;
        if (sendControlCommand(sockPath, "status", reply) == 0) {
            std::cout << reply;
            return 0;
        }
        std::string text = readFileText(statePath);
        if (!text.empty()) {
            std::cout << text;
            return 0;
        }
        std::cout << StateSnapshot{}.toJson();
        return 0;
    }
    if (cmd == "waybar") {
        std::string text = readFileText(statePath);
        if (text.empty()) {
            std::cout << StateSnapshot{}.waybarJson();
            return 0;
        }
        StateSnapshot snap;
        snap.running = text.find("\"running\":true") != std::string::npos;
        auto extract = [&](const char* key, const std::string& fallback) {
            std::string needle = std::string("\"") + key + "\":\"";
            size_t pos = text.find(needle);
            if (pos == std::string::npos) return fallback;
            pos += needle.size();
            size_t end = text.find('"', pos);
            return (end == std::string::npos) ? fallback : text.substr(pos, end - pos);
        };
        snap.linkStatus = extract("link_status", snap.running ? "waiting" : "paused");
        snap.powerStatus = extract("power_status", snap.running ? "waiting" : "paused");
        snap.lastEvent = extract("last_event", "");
        std::cout << snap.waybarJson();
        return 0;
    }

    // Parse run flags (also allow invoking directly with --listen / --paused).
    int argStart = (cmd == "run") ? 2 : 1;
    std::string configPath = Config::defaultPath();
    int listenOverride = -1; // -1 = use config, 0 = paused, 1 = listen
    for (int i = argStart; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--listen") listenOverride = 1;
        else if (arg == "--paused") listenOverride = 0;
        else if (arg == "--config" && i + 1 < argc) configPath = argv[++i];
        else {
            std::cerr << "Unknown option: " << arg << "\n";
            printHelp();
            return 1;
        }
    }

    ensureDir(dir);
    std::string lockPath = dir + "/instance.lock";
    int lockFd = open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lockFd < 0 || flock(lockFd, LOCK_EX | LOCK_NB) != 0) {
        std::cerr << "ERROR: another vibe-mic-3 instance is already running\n";
        if (lockFd >= 0) close(lockFd);
        return 1;
    }

    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);
    std::signal(SIGPIPE, SIG_IGN);

    Config cfg = Config::load(configPath);
    bool initialListen = (listenOverride >= 0) ? (listenOverride == 1) : !cfg.startPaused;

    if (sockPath.size() >= sizeof(sockaddr_un::sun_path)) {
        std::cerr << "ERROR: control socket path too long: " << sockPath << "\n";
        close(lockFd);
        return 1;
    }
    unlink(sockPath.c_str());
    int serverFd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (serverFd < 0) {
        std::cerr << "ERROR: failed to create control socket\n";
        close(lockFd);
        return 1;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, sockPath.c_str(), sizeof(addr.sun_path) - 1);
    if (bind(serverFd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(serverFd, 4) != 0) {
        std::cerr << "ERROR: failed to bind control socket: " << sockPath << "\n";
        close(serverFd);
        unlink(sockPath.c_str());
        close(lockFd);
        return 1;
    }
    chmod(sockPath.c_str(), 0600);

    {
        Daemon daemon(cfg, dir, initialListen);
        struct pollfd pfd{};
        pfd.fd = serverFd;
        pfd.events = POLLIN;

        while (!g_shutdown.load()) {
            int rc = poll(&pfd, 1, 100);
            if (rc <= 0) continue;
            if (!(pfd.revents & POLLIN)) continue;
            int client = accept(serverFd, nullptr, nullptr);
            if (client < 0) continue;
            char buf[128]{};
            ssize_t n = read(client, buf, sizeof(buf) - 1);
            if (n > 0) {
                std::string req = Config::trim(std::string(buf, static_cast<size_t>(n)));
                if (req == "pause") daemon.pauseListening();
                else if (req == "resume") daemon.startListening();
                else if (req == "toggle") daemon.toggleListening();
                std::string resp = daemon.statusJson();
                ssize_t w = write(client, resp.data(), resp.size());
                (void)w;
            }
            close(client);
        }
        daemon.stopAll();
    }

    close(serverFd);
    unlink(sockPath.c_str());
    unlink(statePath.c_str());
    close(lockFd);
    return 0;
}
