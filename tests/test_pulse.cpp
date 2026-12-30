#include "../src/config.hpp"
#include "../src/pulse.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <unistd.h>

int main() {
    // Port of Tests/Pulse.swift
    Pulse pulse;
    auto edge = [&](bool pressed, int64_t time, uint32_t usage = 0xe9, uint32_t page = 12,
                    int64_t lag = 0) {
        return pulse.receive(page, usage, pressed, time, time + lag);
    };

    assert(edge(true, 0, 0xe9, 7) == Pulse::Edge::None);
    assert(edge(true, 1, 0xe2) == Pulse::Edge::None);
    assert(edge(false, 2) == Pulse::Edge::None);
    assert(edge(true, 10) == Pulse::Edge::Down);
    assert(edge(true, 10, 0xea) == Pulse::Edge::None);
    assert(edge(true, 12) == Pulse::Edge::None);
    assert(edge(false, 20) == Pulse::Edge::None);
    assert(edge(false, 21, 0xea) == Pulse::Edge::Tap);
    assert(edge(false, 25) == Pulse::Edge::None);

    for (int64_t t : {30, 100, 200, 339}) {
        assert(edge(true, t) == Pulse::Edge::None);
        assert(edge(false, t + 1) == Pulse::Edge::None);
    }
    assert(edge(true, 341) == Pulse::Edge::Down);
    assert(edge(false, 1040) == Pulse::Edge::Tap);
    assert(edge(true, 1400) == Pulse::Edge::Down);
    assert(edge(false, 2100) == Pulse::Edge::None);

    assert(edge(true, 2600) == Pulse::Edge::Down);
    pulse.reset(2601);
    assert(edge(false, 2602) == Pulse::Edge::None);
    assert(edge(true, 3000) == Pulse::Edge::None);
    assert(edge(false, 3050) == Pulse::Edge::None);
    assert(edge(true, 3430) == Pulse::Edge::Down);
    assert(edge(false, 3450, 0xe9, 12, 170) == Pulse::Edge::None);
    assert(edge(true, 4100) == Pulse::Edge::Down);
    assert(edge(false, 4099) == Pulse::Edge::None);
    assert(edge(true, 4600, 0xe9, 12, -2) == Pulse::Edge::None);
    assert(edge(false, 4601) == Pulse::Edge::None);
    assert(edge(true, 5100, 0xea) == Pulse::Edge::Down);
    assert(edge(false, 5101, 0xea) == Pulse::Edge::Tap);

    // Config parser test
    std::string tmpCfg = "/tmp/vibe-mic-3-test-cfg-" + std::to_string(getpid());
    {
        std::ofstream out(tmpCfg);
        out << "# comment\n"
            << "START_PAUSED = 0\n"
            << "ENABLE_LINK=true\n"
            << "ENABLE_POWER_TAP=false\n"
            << "ENABLE_POWER_DOUBLE=1\n"
            << "LINK_CMD=\"omarchy-dictation toggle\"\n"
            << "POWER_TAP_CMD='wtype -k Return'\n"
            << "POWER_DOUBLE_CMD=wtype -M ctrl -k z -m ctrl\n"
            << "NOTIFY=no\n";
    }
    bool found = false;
    Config cfg = Config::load(tmpCfg, &found);
    unlink(tmpCfg.c_str());
    assert(found);
    assert(!cfg.startPaused);
    assert(cfg.enableLink);
    assert(!cfg.enablePowerTap);
    assert(cfg.enablePowerDouble);
    assert(!cfg.notify);
    assert(cfg.linkCmd == "omarchy-dictation toggle");
    assert(cfg.powerTapCmd == "wtype -k Return");
    assert(cfg.powerDoubleCmd == "wtype -M ctrl -k z -m ctrl");

    // StateSnapshot / Waybar JSON test
    StateSnapshot st;
    st.running = true;
    st.linkStatus = "connected";
    st.powerStatus = "connected";
    st.lastEvent = "link_tap";
    assert(st.statusLabel() == "connected");
    assert(st.toJson().find("\"link_status\":\"connected\"") != std::string::npos);
    assert(st.waybarJson().find("\"class\":\"connected\"") != std::string::npos);

    st.powerStatus = "unsafe_settings";
    assert(st.statusLabel() == "warning");
    st.running = false;
    st.powerStatus = "restore_failed";
    assert(st.statusLabel() == "error");

    puts("PASS pulse debounce, config parser, and state/waybar JSON tests");
    return 0;
}
