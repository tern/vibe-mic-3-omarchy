#pragma once
#include <cstddef>
#include <cstdint>
#include <sys/types.h>

struct libusb_context;
struct libusb_device;
struct libusb_device_handle;

struct libusb_device_descriptor {
    uint16_t idVendor;
    uint16_t idProduct;
};

struct libusb_endpoint_descriptor {
    uint8_t bEndpointAddress;
    uint8_t bmAttributes;
};

struct libusb_interface_descriptor {
    uint8_t bInterfaceNumber;
    uint8_t bAlternateSetting;
    uint8_t bNumEndpoints;
    uint8_t bInterfaceClass;
    uint8_t bInterfaceSubClass;
    uint8_t bInterfaceProtocol;
    const libusb_endpoint_descriptor* endpoint;
};

struct libusb_interface {
    const libusb_interface_descriptor* altsetting;
    int num_altsetting;
};

struct libusb_config_descriptor {
    uint8_t bNumInterfaces;
    const libusb_interface* interface;
};

enum {
    LIBUSB_ERROR_TIMEOUT = -7,
    LIBUSB_ERROR_NOT_SUPPORTED = -12,
    LIBUSB_REQUEST_GET_INTERFACE = 0x0A,
};

int libusb_init(libusb_context** ctx);
void libusb_exit(libusb_context* ctx);
ssize_t libusb_get_device_list(libusb_context* ctx, libusb_device*** list);
void libusb_free_device_list(libusb_device** list, int unref_devices);
libusb_device* libusb_ref_device(libusb_device* dev);
void libusb_unref_device(libusb_device* dev);
int libusb_get_device_descriptor(libusb_device* dev, libusb_device_descriptor* desc);
int libusb_get_active_config_descriptor(libusb_device* dev, libusb_config_descriptor** config);
void libusb_free_config_descriptor(libusb_config_descriptor* config);
int libusb_open(libusb_device* dev, libusb_device_handle** dev_handle);
void libusb_close(libusb_device_handle* dev_handle);
int libusb_set_auto_detach_kernel_driver(libusb_device_handle* dev_handle, int enable);
int libusb_claim_interface(libusb_device_handle* dev_handle, int interface_number);
int libusb_release_interface(libusb_device_handle* dev_handle, int interface_number);
int libusb_set_interface_alt_setting(libusb_device_handle* dev_handle, int interface_number, int alternate_setting);
int libusb_control_transfer(libusb_device_handle* dev_handle, uint8_t bmRequestType, uint8_t bRequest,
                            uint16_t wValue, uint16_t wIndex, unsigned char* data, uint16_t wLength,
                            unsigned int timeout);
int libusb_bulk_transfer(libusb_device_handle* dev_handle, unsigned char endpoint, unsigned char* data,
                         int length, int* actual_length, unsigned int timeout);
