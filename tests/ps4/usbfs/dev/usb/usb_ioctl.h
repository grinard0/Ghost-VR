/* As usb.h beside this one: the usbfs calls wheel_usb.c makes. */
#pragma once
#include "usb.h"
struct usb_gen_descriptor {
  void *ugd_data;
  uint16_t ugd_lang_id, ugd_maxlen, ugd_actlen, ugd_offset;
  uint8_t ugd_config_index, ugd_string_index, ugd_iface_index, ugd_altif_index, ugd_endpt_index, ugd_report_type, reserved[8];
};
struct usb_fs_endpoint {
  void **ppBuffer;
  uint32_t *pLength;
  uint32_t nFrames, aFrames;
  uint16_t flags, timeout, isoc_time_complete;
  int status;
};
#define USB_FS_FLAG_SINGLE_SHORT_OK 1
struct usb_fs_start { uint8_t ep_index; };
struct usb_fs_stop { uint8_t ep_index; };
struct usb_fs_complete { uint8_t ep_index; };
struct usb_fs_init { struct usb_fs_endpoint *pEndpoints; uint8_t ep_index_max; };
struct usb_fs_uninit { uint8_t dummy; };
struct usb_fs_open {
  uint32_t max_bufsize, max_frames;
  uint16_t max_packet_length;
  uint8_t dev_index, ep_index, ep_no;
};
enum { USB_GET_DEVICE_DESC = 1, USB_GET_FULL_DESC, USB_FS_START, USB_FS_STOP, USB_FS_COMPLETE, USB_FS_INIT, USB_FS_UNINIT, USB_FS_OPEN };
