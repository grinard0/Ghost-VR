/* The Mac has no FreeBSD USB headers: what ps4/payload/wheel_usb.c uses of them, for test_dc128_wheel.c. */
#pragma once
#include <stdint.h>
typedef uint8_t uWord[2];
#define UGETW(w) ((uint16_t)((w)[0] | (w)[1] << 8))
struct usb_device_descriptor {
  uint8_t bLength, bDescriptorType;
  uWord bcdUSB;
  uint8_t bDeviceClass, bDeviceSubClass, bDeviceProtocol, bMaxPacketSize;
  uWord idVendor, idProduct, bcdDevice;
  uint8_t iManufacturer, iProduct, iSerialNumber, bNumConfigurations;
};
#define USB_UNCONFIG_INDEX 0xff
