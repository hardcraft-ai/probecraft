// SPDX-License-Identifier: Apache-2.0
// TinyUSB for the probe: CMSIS-DAP v2 on a vendor interface, and two serial ports
#pragma once

#define CFG_TUSB_RHPORT0_MODE   (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)
#define CFG_TUSB_OS             OPT_OS_PICO
#define CFG_TUD_ENDPOINT0_SIZE  64

#define CFG_TUD_CDC     2       // 0: the target's UART, 1: commands
#define CFG_TUD_MSC     0
#define CFG_TUD_HID     0
#define CFG_TUD_MIDI    0
#define CFG_TUD_VENDOR  1

#define CFG_TUD_CDC_EP_BUFSIZE     64
#define CFG_TUD_CDC_RX_BUFSIZE     1024
#define CFG_TUD_CDC_TX_BUFSIZE     4096

// Room for several commands queued by the host (DAP_PACKET_COUNT of DAP_PACKET_SIZE)
#define CFG_TUD_VENDOR_EPSIZE      64
#define CFG_TUD_VENDOR_RX_BUFSIZE  512
#define CFG_TUD_VENDOR_TX_BUFSIZE  512
