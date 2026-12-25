// SPDX-License-Identifier: Apache-2.0
// USB descriptors of the probe: a vendor interface whose name holds "CMSIS-DAP", which is how debuggers find a
// CMSIS-DAP v2 probe, a serial port for the target's UART and another for the probe's own commands. A Microsoft OS 2.0
// descriptor gives the vendor interface Windows' generic driver without an install.
#include <string.h>
#include "tusb.h"
#include "dap.h"

// Raspberry Pi's vendor and the product ID of its CMSIS-DAP probe firmware for the RP2040: debuggers that list known
// probes by ID know this one, and the interface name says what it is to the rest.
#define VID 0x2E8A
#define PID 0x000C
#define VENDOR_REQ_MS_OS_20 1

// The device version is 2.20: probe-rs turns a probe of this USB ID away when its version is below that (an old
// firmware of Raspberry Pi's own probe had a fault there). The firmware's own version is DAP Info 0x09.
static const tusb_desc_device_t device = {
    .bLength = sizeof(tusb_desc_device_t), .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0210,
    .bDeviceClass = TUSB_CLASS_MISC, .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE, .idVendor = VID, .idProduct = PID, .bcdDevice = 0x0220,
    .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
};

uint8_t const *tud_descriptor_device_cb(void) { return (uint8_t const *)&device; }

enum { ITF_DAP, ITF_UART, ITF_UART_DATA, ITF_CONTROL, ITF_CONTROL_DATA, ITF_COUNT };
#define CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_VENDOR_DESC_LEN + 2 * TUD_CDC_DESC_LEN)
static const uint8_t configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CONFIG_LEN, 0, 500),
    TUD_VENDOR_DESCRIPTOR(ITF_DAP, 4, 0x01, 0x81, 64),
    TUD_CDC_DESCRIPTOR(ITF_UART, 5, 0x82, 8, 0x03, 0x83, 64),
    TUD_CDC_DESCRIPTOR(ITF_CONTROL, 6, 0x84, 8, 0x05, 0x85, 64),
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) { return configuration; }

// Microsoft OS 2.0: the set header, the vendor interface as the one function meant, WINUSB as the compatible ID and the interface GUID CMSIS-DAP v2 probes register
#define MS_SET_LEN (10 + 8 + 8 + 20 + 132)
static const uint8_t bos[] = {
    TUD_BOS_DESCRIPTOR(TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_SET_LEN, VENDOR_REQ_MS_OS_20),
};

uint8_t const *tud_descriptor_bos_cb(void) { return bos; }

static uint8_t ms_set[MS_SET_LEN];

static uint8_t *put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; return p + 2; }
static uint8_t *put_wide(uint8_t *p, const char *s, int chars) {
    for (int i = 0; i < chars; i++) p = put16(p, i < (int)strlen(s) ? (uint8_t)s[i] : 0);
    return p;
}

static void ms_set_build(void) {
    uint8_t *p = ms_set;
    p = put16(p, 10); p = put16(p, 0x00);                          // set header
    *p++ = 0x00; *p++ = 0x00; *p++ = 0x03; *p++ = 0x06;            // Windows 8.1 and later
    p = put16(p, MS_SET_LEN);
    p = put16(p, 8); p = put16(p, 0x01);                           // configuration subset: the first configuration
    *p++ = 0; *p++ = 0; p = put16(p, MS_SET_LEN - 10);
    p = put16(p, 8); p = put16(p, 0x02);                           // function subset
    *p++ = ITF_DAP; *p++ = 0; p = put16(p, MS_SET_LEN - 18);
    p = put16(p, 20); p = put16(p, 0x03);                          // compatible ID
    memcpy(p, "WINUSB\0\0", 8); p += 8;
    memset(p, 0, 8); p += 8;
    p = put16(p, 132); p = put16(p, 0x04); p = put16(p, 0x0007);  // registry property, REG_MULTI_SZ
    p = put16(p, 42); p = put_wide(p, "DeviceInterfaceGUIDs", 21);
    p = put16(p, 80); p = put_wide(p, "{CDB3B5AD-293B-4663-AA36-1AAE46463776}", 40);
}

bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *request) {
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR && request->bRequest == VENDOR_REQ_MS_OS_20 &&
        request->wIndex == 7) {
        if (!ms_set[0]) ms_set_build();
        return tud_control_xfer(rhport, request, ms_set, MS_SET_LEN);
    }
    return false;
}

static uint16_t string[40];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    const char *s;
    switch (index) {
    case 0: string[1] = 0x0409; string[0] = (TUSB_DESC_STRING << 8) | 4; return string;
    case 1: s = "Hardcraft"; break;
    case 2: s = PROBE_PRODUCT; break;
    case 3: s = dap_serial(); break;
    case 4: s = "CMSIS-DAP v2"; break;
    case 5: s = "ProbeCraft UART"; break;
    case 6: s = "ProbeCraft control"; break;
    default: return NULL;
    }
    size_t n = strlen(s);
    if (n > 39) n = 39;
    for (size_t i = 0; i < n; i++) string[1 + i] = s[i];
    string[0] = (TUSB_DESC_STRING << 8) | (2 * n + 2);
    return string;
}
