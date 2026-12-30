#pragma once
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

struct Config {
    bool startPaused = true;
    bool enableLink = true;
    bool enablePowerTap = true;
    bool enablePowerDouble = true;
    bool notify = true;
    std::string linkCmd =
        "if command -v omarchy-dictation >/dev/null 2>&1; then omarchy-dictation toggle; "
        "elif command -v voxtype >/dev/null 2>&1; then voxtype record toggle; fi";
    std::string powerTapCmd = "wtype -k Return";
    std::string powerDoubleCmd = "wtype -M ctrl -k z -m ctrl";

    static std::string trim(const std::string& s) {
        size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return "";
        size_t b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    }

    static std::string unquote(const std::string& s) {
        if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') ||
                              (s.front() == '\'' && s.back() == '\''))) {
            return s.substr(1, s.size() - 2);
        }
        return s;
    }

    static bool parseBool(const std::string& v, bool fallback) {
        std::string s = trim(unquote(v));
        if (s == "1" || s == "true" || s == "TRUE" || s == "yes" || s == "on") return true;
        if (s == "0" || s == "false" || s == "FALSE" || s == "no" || s == "off") return false;
        return fallback;
    }

    static std::string defaultPath() {
        if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
            return std::string(xdg) + "/vibe-mic-3/config";
        }
        if (const char* home = std::getenv("HOME"); home && *home) {
            return std::string(home) + "/.config/vibe-mic-3/config";
        }
        return "config";
    }

    static Config load(const std::string& path, bool* foundOut = nullptr) {
        Config cfg;
        std::ifstream in(path);
        if (!in) {
            if (foundOut) *foundOut = false;
            return cfg;
        }
        if (foundOut) *foundOut = true;
        std::string line;
        while (std::getline(in, line)) {
            std::string trimmed = trim(line);
            if (trimmed.empty() || trimmed.front() == '#') continue;
            size_t eq = trimmed.find('=');
            if (eq == std::string::npos) continue;
            std::string key = trim(trimmed.substr(0, eq));
            std::string val = unquote(trim(trimmed.substr(eq + 1)));
            if (key == "START_PAUSED") cfg.startPaused = parseBool(val, cfg.startPaused);
            else if (key == "ENABLE_LINK") cfg.enableLink = parseBool(val, cfg.enableLink);
            else if (key == "ENABLE_POWER_TAP") cfg.enablePowerTap = parseBool(val, cfg.enablePowerTap);
            else if (key == "ENABLE_POWER_DOUBLE") cfg.enablePowerDouble = parseBool(val, cfg.enablePowerDouble);
            else if (key == "NOTIFY") cfg.notify = parseBool(val, cfg.notify);
            else if (key == "LINK_CMD") cfg.linkCmd = val;
            else if (key == "POWER_TAP_CMD") cfg.powerTapCmd = val;
            else if (key == "POWER_DOUBLE_CMD") cfg.powerDoubleCmd = val;
        }
        return cfg;
    }
};

inline std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    static const char hex[] = "0123456789abcdef";
                    out += "\\u00";
                    out += hex[(c >> 4) & 0xf];
                    out += hex[c & 0xf];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

struct StateSnapshot {
    bool running = false;
    std::string linkStatus = "paused";
    std::string powerStatus = "paused";
    std::string lastEvent = "";

    std::string toJson() const {
        std::ostringstream os;
        os << "{\"running\":" << (running ? "true" : "false")
           << ",\"link_status\":\"" << jsonEscape(linkStatus) << "\""
           << ",\"power_status\":\"" << jsonEscape(powerStatus) << "\""
           << ",\"last_event\":\"" << jsonEscape(lastEvent) << "\"}\n";
        return os.str();
    }

    std::string statusLabel() const {
        if (!running) {
            if (powerStatus == "restore_failed") return "error";
            return "paused";
        }
        bool linkOk = (linkStatus == "connected" || linkStatus == "disabled");
        bool powerOk = (powerStatus == "connected" || powerStatus == "disabled");
        if (linkOk && powerOk) return "connected";
        if (powerStatus == "unsafe_settings" || powerStatus == "full" ||
            powerStatus == "wrong_device" || linkStatus == "multiple_receivers" ||
            powerStatus == "restore_failed") {
            return "warning";
        }
        return "waiting";
    }

    std::string waybarJson() const {
        std::string cls = statusLabel();
        std::string text;
        if (cls == "paused") text = "󰍭";
        else if (cls == "connected") text = "󰍬";
        else if (cls == "warning" || cls == "error") text = "󰍮";
        else text = "󰍯";

        std::string tooltip = "Vibe Mic 3 (" + cls + ")\n"
                              "Link: " + linkStatus + "\n"
                              "Power: " + powerStatus;
        if (!lastEvent.empty()) tooltip += "\nLast: " + lastEvent;

        std::ostringstream os;
        os << "{\"text\":\"" << jsonEscape(text) << "\""
           << ",\"tooltip\":\"" << jsonEscape(tooltip) << "\""
           << ",\"class\":\"" << jsonEscape(cls) << "\""
           << ",\"alt\":\"" << jsonEscape(cls) << "\"}\n";
        return os.str();
    }
};
