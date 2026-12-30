#include "api.h"
#include "usb.hpp"
#include <cstdlib>
#include <random>

namespace {
using namespace std::chrono_literals;
using TX = dji::TransmitterState;
using Packet = std::array<uint8_t,22>;
#ifdef MIC3_TEST_CLOCK
using Clock = MIC3_TEST_CLOCK;
using WallClock = MIC3_TEST_CLOCK;
#else
using Clock = std::chrono::steady_clock;
using WallClock = std::chrono::system_clock;
#endif

enum class Edge { Idle, Record, Noise, Reject };

inline uint16_t randomSeq() {
    std::random_device rd;
    return static_cast<uint16_t>(rd() & 0xffffu);
}

bool safe(const TX& t) {
    return t.settings.at("record_button") && t.settings.at("noise_button") &&
           !t.settings.at("auto_record") && !t.settings.at("low_power_record") &&
           !t.settings.at("loop_record") && t.noise!="unknown";
}

int eligibility(const TX& t) {
    if (t.recording) return Busy;
    if (!safe(t)) return Unsafe;
    return t.remaining>0 ? Ready : NoSpace;
}

Edge edge(const TX& base, const TX& now) {
    if (base.recording || base.serial!=now.serial || base.index!=now.index || !safe(now))
        return Edge::Reject;
    if (now.recording) return now.noise==base.noise ? Edge::Record : Edge::Reject;
    if (base.noise==now.noise) return Edge::Idle;
    return (base.noise=="none")!=(now.noise=="none") ? Edge::Noise : Edge::Reject;
}

// The only possible writes are stop (always zero) and restore noise to its baseline.
Packet restorePacket(const TX& base, Edge action, uint16_t seq) {
    unsigned mask=dji::txWireTarget(base.index);
    if (!mask || eligibility(base)!=Ready || (action!=Edge::Record && action!=Edge::Noise))
        throw std::runtime_error("No safe restoration");
    Packet p{0x55,22,4,0,2,0x5a,uint8_t(seq),uint8_t(seq>>8),0x40,0x5b,1,2,
             uint8_t(mask),0,0,0,0,0,1,0};
    p[3]=dji::crc8(p.data(),3);
    p[16]=action==Edge::Record ? 0x02 : 0x38;
    p[19]=action==Edge::Noise && base.noise!="none";
    auto crc=dji::crc16(p.data(),20);
    p[20]=uint8_t(crc);
    p[21]=uint8_t(crc>>8);
    return p;
}

struct Session {
    Receiver link;
    dji::IdentityParser parser;
    dji::TelemetryParser data;
    std::string rx;
    TX base;
    Edge pending=Edge::Idle;
    uint16_t seq=randomSeq();
    bool ack=false;
    Clock::time_point lastTX=Clock::now(), lastRX=lastTX, checked=lastTX, lastAction=lastTX-2s;

    unsigned slot() const {
        return dji::txChannel(data.state.connectedMask);
    }
    const TX& current() const { return data.state.transmitters.at(slot()); }
    uint64_t revision() { return data.txRevisions[slot()]; }
    bool identified() const {
        return slot() && data.state.transmitters.size()==1 &&
               dji::validSerial(parser.identity.serial) && dji::completeTelemetry(data.state);
    }
    void checkFresh() const {
        auto now=Clock::now();
        if (now-lastTX>=2800ms || now-lastRX>=2800ms)
            throw std::runtime_error("Telemetry expired");
    }
    void frame(const uint8_t* f,size_t n) {
        if (pending!=Edge::Idle && n==14 && f[4]==0x5a && f[5]==2 && (f[8]&128) &&
            f[9]==0x5b && f[10]==1 && (f[6]+256*f[7])==seq) {
            if (f[11]!=0) throw std::runtime_error("Command rejected");
            ack=true;
        }
        auto prevSlot=slot();
        auto before=revision(), rxBefore=data.rxRevision;
        data.frame(f,n);
        if (data.rxRevision!=rxBefore) lastRX=Clock::now();
        if (data.state.connectedMask>0 && !slot()) throw DeviceMismatch{};
        if (slot() && (prevSlot!=slot() || revision()!=before)) lastTX=Clock::now();
        if (rx.empty()) return;
        if (!identified() || slot()!=base.index || rx!=parser.identity.serial ||
            current().serial!=base.serial) throw DeviceMismatch{};
        if (pending!=Edge::Idle && !safe(current())) throw std::runtime_error("Unsafe settings");
    }
    void read(unsigned timeout=180) {
        checkFresh();
        auto start=WallClock::now();
        link.read(parser,timeout);
        if (WallClock::now()-start>=800ms || parser.rejectedFrames)
            throw std::runtime_error("Delayed or invalid report");
        checkFresh();
        if (Clock::now()-checked>=1s) {
            link.verifyUnique();
            checked=Clock::now();
        }
    }
    int prepare() {
        link.open();
        parser.onFrame=[this](const uint8_t* f,size_t n){ frame(f,n); };
        auto start=Clock::now();
        while (Clock::now()-start<4500ms) {
            read();
            if (identified() && Clock::now()-start>=1400ms && revision()>=2) break;
        }
        if (!identified() || revision()<2) return Interrupted;
        rx=parser.identity.serial;
        base=current();
        if (eligibility(base)!=Ready) return eligibility(base);
        auto before=revision();
        while (revision()==before) read();
        if (eligibility(current())!=Ready) return eligibility(current());
        if (edge(base,current())!=Edge::Idle) return Interrupted;
        link.verifyUnique();
        return Ready;
    }
    int poll() {
        if (pending!=Edge::Idle) return Interrupted;
        auto before=revision();
        read();
        if (revision()==before) return Waiting;
        const auto& t=current();
        if (!safe(t)) return Unsafe;
        auto e=edge(base,t);
        if (e==Edge::Reject) return Interrupted;
        if (e==Edge::Idle) return t.remaining>0 ? Waiting : NoSpace;
        pending=e;
        return e==Edge::Record ? ReturnKey : UndoKey;
    }
    uint64_t send(unsigned timeout) {
        link.verifyUnique();
        if (Clock::now()-lastTX>=1800ms || Clock::now()-lastRX>=1800ms ||
            edge(base,current())!=pending) throw std::runtime_error("Stale or changed state");
        ack=false;
        link.send(restorePacket(base,pending,++seq), timeout);
        return revision();
    }
    int restore() {
        if (pending==Edge::Idle) return Interrupted;
        // The host can delay its decision. Check for a queued disconnect, slot
        // change or new telemetry before taking ownership of the native edge.
        if (Clock::now()-lastTX>=1800ms) return Interrupted;
        read(5);
        if (edge(base,current())!=pending) return Interrupted;
        bool repeat=Clock::now()-lastAction<450ms;
        lastAction=Clock::now();
        auto before=send(500);
        bool retried=false;
        while (Clock::now()-lastAction<2100ms) {
            read();
            auto state=edge(base,current());
            if (state==Edge::Idle && ack && revision()>before) {
                pending=Edge::Idle;
                if (eligibility(current())!=Ready) return Interrupted;
                return repeat ? Waiting : Ready;
            }
            if (state!=pending && state!=Edge::Idle) return HardwareError;
            if (!ack && !retried && Clock::now()-lastAction>175ms && state==pending) {
                before=send(350);
                retried=true;
            }
        }
        return HardwareError;
    }
};

std::unique_ptr<Session> active;
template<class F>
int run(F work, int failure=Interrupted) {
    int result=failure;
    try { result=work(); }
    catch (const DeviceMismatch&) { result=WrongDevice; }
    catch (...) { result=failure; }
    if (result!=Ready && result!=Waiting && result!=ReturnKey && result!=UndoKey)
        active.reset();
    return result;
}
}

extern "C" int connectMic() {
    active.reset();
    return run([]{ active=std::make_unique<Session>(); return active->prepare(); });
}
extern "C" int nextPower() {
    return run([]{ return active ? active->poll() : Interrupted; });
}
extern "C" int restoreMic() {
    return run([]{ return active ? active->restore() : Interrupted; },HardwareError);
}
extern "C" void disconnectMic() { active.reset(); }
extern "C" int resetMicInterface() {
    active.reset();
    try { return Receiver::resetInterface(); }
    catch (const DeviceMismatch&) { return WrongDevice; }
    catch (...) { return Interrupted; }
}
