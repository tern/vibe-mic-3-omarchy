#pragma once
#include "pulse.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

#ifdef __linux__
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

inline int64_t monotonicNowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL + ts.tv_nsec / 1000000LL;
}

inline int countDjiReceiversSysfs() {
    DIR* dir = opendir("/sys/bus/usb/devices");
    if (!dir) return -1;
    int count = 0;
    struct dirent* ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        std::string base = std::string("/sys/bus/usb/devices/") + ent->d_name;
        std::ifstream vf(base + "/idVendor");
        std::ifstream pf(base + "/idProduct");
        if (!vf || !pf) continue;
        std::string vid, pid;
        vf >> vid;
        pf >> pid;
        for (char& c : vid) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (char& c : pid) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (vid == "2ca3" && pid == "4015") {
            ++count;
        }
    }
    closedir(dir);
    return count;
}

class LinkMonitor {
public:
    using StatusFn = std::function<void(const std::string&)>;
    using TapFn = std::function<void()>;

    LinkMonitor(StatusFn onStatus, TapFn onTap)
        : onStatus_(std::move(onStatus)), onTap_(std::move(onTap)) {}

    ~LinkMonitor() { stop(); }

    void start() {
        stop();
        stopFlag_.store(false);
        worker_ = std::thread([this] { run(); });
    }

    void stop() {
        stopFlag_.store(true);
        if (worker_.joinable()) worker_.join();
    }

private:
    static bool testBit(const unsigned char* bits, int bit) {
        return (bits[bit / 8] & (1u << (bit % 8))) != 0;
    }

    static int openReceiverEventNode(bool& monotonicClock, bool& permissionDenied) {
        permissionDenied = false;
        DIR* dir = opendir("/dev/input");
        if (!dir) return -1;
        int chosen = -1;
        struct dirent* ent = nullptr;
        while ((ent = readdir(dir)) != nullptr) {
            if (std::strncmp(ent->d_name, "event", 5) != 0) continue;
            std::string path = std::string("/dev/input/") + ent->d_name;
            int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                if (errno == EACCES || errno == EPERM) permissionDenied = true;
                continue;
            }
            struct input_id id{};
            if (ioctl(fd, EVIOCGID, &id) != 0 || id.vendor != 0x2ca3 || id.product != 0x4015) {
                close(fd);
                continue;
            }
            unsigned char keyBits[(KEY_MAX + 7) / 8 + 1]{};
            if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0 ||
                (!testBit(keyBits, KEY_VOLUMEUP) && !testBit(keyBits, KEY_VOLUMEDOWN))) {
                close(fd);
                continue;
            }
            int clk = CLOCK_MONOTONIC;
            monotonicClock = (ioctl(fd, EVIOCSCLOCKID, &clk) == 0);
            if (ioctl(fd, EVIOCGRAB, 1) != 0) {
                close(fd);
                continue;
            }
            chosen = fd;
            break;
        }
        closedir(dir);
        return chosen;
    }

    void report(const std::string& status) {
        if (status != lastStatus_) {
            lastStatus_ = status;
            onStatus_(status);
        }
    }

    void sleepInterruptible(int totalMs) {
        for (int elapsed = 0; elapsed < totalMs && !stopFlag_.load(); elapsed += 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    void run() {
        lastStatus_.clear();
        Pulse pulse;
        while (!stopFlag_.load()) {
            int receivers = countDjiReceiversSysfs();
            if (receivers == 0) {
                report("waiting_for_receiver");
                sleepInterruptible(800);
                continue;
            }
            if (receivers > 1) {
                report("multiple_receivers");
                sleepInterruptible(1000);
                continue;
            }

            bool monotonicClock = false;
            bool permissionDenied = false;
            int fd = openReceiverEventNode(monotonicClock, permissionDenied);
            if (fd < 0) {
                report(permissionDenied ? "permission_denied" : "waiting_for_receiver");
                sleepInterruptible(1000);
                continue;
            }

            pulse.reset(monotonicNowMs());
            report("connected");

            struct pollfd pfd{};
            pfd.fd = fd;
            pfd.events = POLLIN;

            while (!stopFlag_.load()) {
                int rc = poll(&pfd, 1, 150);
                if (rc < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (rc == 0) {
                    if (countDjiReceiversSysfs() != 1) break;
                    continue;
                }
                if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
                if (!(pfd.revents & POLLIN)) continue;

                struct input_event events[32];
                ssize_t bytes = read(fd, events, sizeof(events));
                if (bytes < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
                    break;
                }
                if (bytes == 0) break;

                size_t count = static_cast<size_t>(bytes) / sizeof(struct input_event);
                int64_t now = monotonicNowMs();
                for (size_t i = 0; i < count; ++i) {
                    const auto& ev = events[i];
                    if (ev.type != EV_KEY || ev.value == 2) continue;
                    uint32_t usage = 0;
                    if (ev.code == KEY_VOLUMEUP) usage = 0xe9;
                    else if (ev.code == KEY_VOLUMEDOWN) usage = 0xea;
                    else continue;

                    int64_t evMs = monotonicClock
                        ? (static_cast<int64_t>(ev.time.tv_sec) * 1000LL + ev.time.tv_usec / 1000LL)
                        : now;
                    if (pulse.receive(12, usage, ev.value != 0, evMs, now) == Pulse::Edge::Tap) {
                        if (countDjiReceiversSysfs() == 1) {
                            onTap_();
                        }
                    }
                }
            }

            close(fd); // releases EVIOCGRAB
        }
    }

    StatusFn onStatus_;
    TapFn onTap_;
    std::atomic<bool> stopFlag_{true};
    std::thread worker_;
    std::string lastStatus_;
};
#else
inline int64_t monotonicNowMs() {
    auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

class LinkMonitor {
public:
    using StatusFn = std::function<void(const std::string&)>;
    using TapFn = std::function<void()>;

    LinkMonitor(StatusFn onStatus, TapFn) : onStatus_(std::move(onStatus)) {}
    void start() { onStatus_("unsupported_platform"); }
    void stop() {}

private:
    StatusFn onStatus_;
};
#endif
