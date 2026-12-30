// Compile offline without linking real libusb. All USB calls below use an
// in-memory receiver. Adapted from JosssphZhou/dji-vibe-mic Tests/Bridge.cpp (MIT).
#include <chrono>
struct TestClock {
    using time_point=std::chrono::steady_clock::time_point;
    inline static time_point tick{};
    static time_point now() { return tick; }
};
#define MIC3_TEST_CLOCK TestClock
#include "../src/power.cpp"
#include <cassert>
#include <cstring>

using Bytes=std::vector<uint8_t>;

struct Fixture {
    unsigned receivers=1;
    uint8_t mask=1, txMarker='A', rxMarker='B';
    bool recording=false, noise=false, loop=false, reject=false, loseFirst=false;
    bool corrupt=false, invalidEndpoint=false;
    int alt=0;
    unsigned writes=0;
    Packet command{};
    Bytes reply;
} fake;

static void seal(Bytes& b) {
    const auto n=b.size()+2;
    b[1]=n&255;
    b[2]=4|(n>>8);
    b[3]=dji::crc8(b.data(),3);
    auto crc=dji::crc16(b.data(),b.size());
    b.push_back(crc&255);
    b.push_back(crc>>8);
}

static Bytes status() {
    Bytes b{0x55,0,0,0,0x5a,2,0,0,0,0x5b,3,3,0,0};
    auto add=[&](uint8_t type,uint8_t index,const Bytes& value){
        b.insert(b.end(),{type,index,0,0,0,uint8_t(value.size())});
        b.insert(b.end(),value.begin(),value.end());
    };
    Bytes receiver(32), tx(26);
    receiver[24]=fake.mask;
    tx[0]=0x80;
    tx[1]=fake.noise;
    tx[3]=fake.recording?0x10:0;
    tx[5]=fake.loop?0x28:0x20;
    tx[10]=42;
    add(1,0,Bytes(12,fake.rxMarker));
    add(3,0,receiver);
    add(1,fake.mask,Bytes(12,fake.txMarker));
    add(2,fake.mask,tx);
    b[12]=b.size()-14;
    seal(b);
    if (fake.corrupt) b.back()^=1;
    return b;
}

struct libusb_context {} ctx;
struct libusb_device {} first,second;
struct libusb_device_handle {} handle;
int libusb_init(libusb_context** c){ *c=&ctx;return 0; }
void libusb_exit(libusb_context*){}
ssize_t libusb_get_device_list(libusb_context*,libusb_device*** list){
    static libusb_device* devices[]{&first,&second,nullptr};
    *list=devices;
    return fake.receivers;
}
void libusb_free_device_list(libusb_device**,int){}
libusb_device* libusb_ref_device(libusb_device* device){ return device; }
void libusb_unref_device(libusb_device*){}
int libusb_get_device_descriptor(libusb_device*,libusb_device_descriptor* d){
    d->idVendor=0x2ca3; d->idProduct=0x4015;
    return 0;
}
int libusb_get_active_config_descriptor(libusb_device*,libusb_config_descriptor** cfg){
    static libusb_endpoint_descriptor ep[2]{};
    ep[0].bmAttributes=ep[1].bmAttributes=2;
    ep[0].bEndpointAddress=0x81;
    ep[1].bEndpointAddress=fake.invalidEndpoint?2:1;
    static libusb_interface_descriptor d{};
    d.bInterfaceNumber=4; d.bAlternateSetting=1; d.bInterfaceClass=255;
    d.bInterfaceSubClass=240; d.bInterfaceProtocol=1; d.bNumEndpoints=2;
    d.endpoint=ep;
    static libusb_interface iface{&d,1};
    static libusb_config_descriptor config{};
    config.bNumInterfaces=1; config.interface=&iface; *cfg=&config;
    return 0;
}
void libusb_free_config_descriptor(libusb_config_descriptor*){}
int libusb_open(libusb_device*,libusb_device_handle** h){ *h=&handle;return 0; }
void libusb_close(libusb_device_handle*){}
int libusb_set_auto_detach_kernel_driver(libusb_device_handle*, int){ return 0; }
int libusb_claim_interface(libusb_device_handle*,int index){ assert(index==4);return 0; }
int libusb_release_interface(libusb_device_handle*,int index){ assert(index==4);return 0; }
int libusb_set_interface_alt_setting(libusb_device_handle*,int index,int alt){
    assert(index==4); fake.alt=alt; return 0;
}
int libusb_control_transfer(libusb_device_handle*,uint8_t type,uint8_t request,uint16_t,
                            uint16_t index,unsigned char* data,uint16_t length,unsigned){
    assert(type==0x81 && request==LIBUSB_REQUEST_GET_INTERFACE && index==4 && length==1);
    *data=fake.alt;
    return 1;
}
int libusb_bulk_transfer(libusb_device_handle*,unsigned char endpoint,unsigned char* data,
                        int length,int* transferred,unsigned timeout){
    assert(fake.alt==1);
    if (endpoint==0x81) {
        TestClock::tick+=std::chrono::milliseconds(std::min(timeout,25u));
        Bytes report=status();
        report.insert(report.end(),fake.reply.begin(),fake.reply.end());
        fake.reply.clear();
        assert(int(report.size())<=length);
        std::memcpy(data,report.data(),report.size());
        *transferred=int(report.size());
        return 0;
    }
    assert(endpoint==1 && length==22);
    std::memcpy(fake.command.data(),data,22);
    assert(data[12]==fake.mask && !data[13] && !data[14] && !data[15]);
    assert(data[3]==dji::crc8(data,3) && dji::crc16(data,22)==0);
    *transferred=length;
    if (++fake.writes==1 && fake.loseFirst) return 0;
    if (!fake.reject) {
        if (data[16]==2) fake.recording=false;
        if (data[16]==0x38) fake.noise=data[19];
    }
    Bytes reply{0x55,0,0,0,0x5a,2,data[6],data[7],128,0x5b,1,uint8_t(fake.reject)};
    seal(reply);
    fake.reply=reply;
    return 0;
}

int main() {
    TX base, next;
    base.index=next.index=1; base.serial=next.serial="AAAAAAAAAAAA";
    base.noise=next.noise="none"; base.remaining=next.remaining=42;
    base.settings=next.settings={{"record_button",1},{"noise_button",1},
                                  {"auto_record",0},{"low_power_record",0},{"loop_record",0}};
    next.noise="basic";
    assert(edge(base,next)==Edge::Noise);
    next.noise="strong";
    assert(edge(base,next)==Edge::Noise);
    base.noise="basic";
    assert(edge(base,next)==Edge::Reject);

    fake.receivers=0;
    assert(connectMic()==Interrupted);
    fake.receivers=2;
    assert(connectMic()==WrongDevice);
    fake=Fixture{}; fake.mask=5;
    assert(connectMic()==WrongDevice);
    fake=Fixture{}; fake.invalidEndpoint=true;
    assert(connectMic()==Interrupted);
    fake=Fixture{}; fake.corrupt=true;
    assert(connectMic()==Interrupted);
    fake=Fixture{}; fake.recording=true;
    assert(connectMic()==Busy && !fake.writes && fake.recording);
    assert(restoreMic()==Interrupted);
    fake.recording=false; fake.loop=true;
    assert(connectMic()==Unsafe && !fake.writes);

    // Explicit interface reset clears stuck alt=1 back to alt=0.
    fake=Fixture{}; fake.alt=1;
    assert(connectMic()==Interrupted);
    assert(resetMicInterface()==0 && fake.alt==0);
    assert(connectMic()==Ready);
    disconnectMic();

    for (uint8_t wire:{1,2,4,8}) {
        fake=Fixture{}; fake.mask=wire; fake.noise=wire==4;
        assert(connectMic()==Ready && nextPower()==Waiting);
        fake.loseFirst=wire==8;
        fake.recording=true;
        assert(nextPower()==ReturnKey && fake.writes==0);
        assert(restoreMic()==Ready && !fake.recording);
        assert(fake.writes==(wire==8?2u:1u) && fake.command[16]==2 && !fake.command[19]);
        fake.noise=!fake.noise;
        assert(nextPower()==UndoKey);
        assert(restoreMic()==Waiting);
        assert(fake.noise==(wire==4) && fake.command[16]==0x38);
        TestClock::tick+=std::chrono::milliseconds(450);
        fake.noise=!fake.noise;
        assert(nextPower()==UndoKey);
        assert(restoreMic()==Ready);
        fake.recording=true;
        assert(nextPower()==ReturnKey);
        auto writes=fake.writes;
        disconnectMic();
        assert(fake.writes==writes && fake.recording && !fake.alt);
    }
    fake=Fixture{};
    assert(connectMic()==Ready);
    fake.noise=true;
    assert(nextPower()==UndoKey);
    disconnectMic();
    assert(fake.noise && !fake.writes && !fake.alt);
    assert(connectMic()==Ready && nextPower()==Waiting);
    fake.txMarker='C';
    assert(nextPower()==WrongDevice && !fake.writes);
    assert(connectMic()==Ready);
    fake.rxMarker='D';
    assert(nextPower()==WrongDevice && !fake.writes);
    assert(connectMic()==Ready);
    fake.mask=2;
    assert(nextPower()==WrongDevice && !fake.writes);
    assert(connectMic()==Ready);
    fake.loop=true; fake.recording=true;
    assert(nextPower()==Unsafe && !fake.writes);
    fake=Fixture{};
    assert(connectMic()==Ready);
    fake.recording=true;
    assert(nextPower()==ReturnKey);
    fake.receivers=2;
    assert(restoreMic()==WrongDevice && fake.recording && !fake.writes);
    fake=Fixture{};
    assert(connectMic()==Ready);
    fake.recording=true;
    assert(nextPower()==ReturnKey);
    fake.txMarker='C';
    assert(restoreMic()==WrongDevice && fake.recording && !fake.writes);
    fake=Fixture{};
    assert(connectMic()==Ready);
    fake.recording=true; fake.reject=true;
    assert(nextPower()==ReturnKey && restoreMic()==HardwareError);
    assert(fake.writes==1 && fake.recording && !fake.alt);
    puts("PASS offline USB discovery, all four TX slots, reset-usb, native behavior, retry and safety checks");
}
