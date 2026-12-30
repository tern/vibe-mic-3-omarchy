#pragma once
#include <libusb.h>
#include <memory>
#include <stdexcept>
#include <array>
#include "bridge/MicTelemetry.hpp"

struct DeviceMismatch {};

struct Receiver {
    libusb_context* context=nullptr;
    libusb_device* selected=nullptr;
    libusb_device_handle* h=nullptr;
    bool claimed=false, active=false;
    void require(bool ok,const char* msg) { if(!ok)throw std::runtime_error(msg); }
    Receiver() = default;
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;

    void verifyUnique() {
        libusb_device** list=nullptr;
        auto count=libusb_get_device_list(context,&list);
        require(count>=0,"USB enumeration failed");
        auto release=[](libusb_device** devices){ libusb_free_device_list(devices,1); };
        std::unique_ptr<libusb_device*,decltype(release)> hold(list,release);
        libusb_device* found=nullptr;
        for(ssize_t i=0;i<count;++i){
            libusb_device_descriptor desc{};
            require(!libusb_get_device_descriptor(list[i],&desc),"Unreadable USB descriptor");
            if(desc.idVendor!=0x2ca3||desc.idProduct!=0x4015)continue;
            if(found||(selected&&selected!=list[i]))throw DeviceMismatch{};
            found=list[i];
        }
        require(found,"Receiver not connected");
        if(!selected)selected=libusb_ref_device(found);
    }
    void open() {
        require(libusb_init(&context)==0,"USB init failed");
        verifyUnique();
        libusb_config_descriptor* cfg=nullptr;
        require(!libusb_get_active_config_descriptor(selected,&cfg),"USB descriptor missing");
        int in=0,out=0;
        for(int i=0;i<cfg->bNumInterfaces;++i)for(int a=0;a<cfg->interface[i].num_altsetting;++a){
            const auto& d=cfg->interface[i].altsetting[a];
            if(d.bInterfaceNumber!=4||d.bAlternateSetting!=1||d.bInterfaceClass!=255||
               d.bInterfaceSubClass!=240||d.bInterfaceProtocol!=1)continue;
            for(int e=0;e<d.bNumEndpoints;++e){
                auto& ep=d.endpoint[e];
                if((ep.bmAttributes&3)!=2) continue;
                in+=ep.bEndpointAddress==0x81;
                out+=ep.bEndpointAddress==1;
            }
        }
        libusb_free_config_descriptor(cfg);
        require(in==1&&out==1,"Unexpected endpoints");
        require(!libusb_open(selected,&h),"USB open failed");
#if defined(__linux__)
        int detachRc = libusb_set_auto_detach_kernel_driver(h, 1);
        require(detachRc == 0 || detachRc == LIBUSB_ERROR_NOT_SUPPORTED,
                "Cannot configure kernel driver auto-detach");
#endif
        require(!libusb_claim_interface(h,4),"Control interface busy");
        claimed=true;
        uint8_t alt=255;
        require(libusb_control_transfer(h,0x81,LIBUSB_REQUEST_GET_INTERFACE,0,4,&alt,1,500)==1&&alt==0,"Interface not idle");
        require(!libusb_set_interface_alt_setting(h,4,1),"Cannot access status interface");
        active=true;
    }
    static int resetInterface() {
        Receiver r;
        r.require(libusb_init(&r.context)==0,"USB init failed");
        r.verifyUnique();
        r.require(!libusb_open(r.selected,&r.h),"USB open failed");
#if defined(__linux__)
        int detachRc = libusb_set_auto_detach_kernel_driver(r.h, 1);
        r.require(detachRc == 0 || detachRc == LIBUSB_ERROR_NOT_SUPPORTED,
                  "Cannot configure kernel driver auto-detach");
#endif
        r.require(!libusb_claim_interface(r.h,4),"Control interface busy");
        r.claimed=true;
        r.require(!libusb_set_interface_alt_setting(r.h,4,0),"Cannot reset interface");
        return 0;
    }
    ~Receiver(){
        if(active)libusb_set_interface_alt_setting(h,4,0);
        if(claimed)libusb_release_interface(h,4);
        if(h)libusb_close(h);
        if(selected)libusb_unref_device(selected);
        if(context)libusb_exit(context);
    }
    void send(std::array<uint8_t,22> packet,unsigned timeout) {
        int sent=0;
        auto rc=libusb_bulk_transfer(h,1,packet.data(),int(packet.size()),&sent,timeout);
        require(rc==0&&sent==int(packet.size()),"USB write failed");
    }
    void read(dji::IdentityParser& parser,unsigned timeout){
        uint8_t b[4096]; int got=0;
        auto rc=libusb_bulk_transfer(h,0x81,b,sizeof b,&got,timeout);
        require(!rc||rc==LIBUSB_ERROR_TIMEOUT,"USB read failed");
        if(got>0)parser.append(b,got);
    }
};
