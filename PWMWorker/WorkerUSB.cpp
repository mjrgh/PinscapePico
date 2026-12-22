// Pinscape Pico - PWM Worker Custom USB HID Interface
#include <pico/stdlib.h>
#include <tusb.h>
#include <string.h>
#include "WorkerUSB.h"
#include <bsp/board.h>

static const tusb_desc_device_t DEVICE_DESCRIPTOR =
{
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0x00, // Defined at interface level (HID = 0x03)
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = 0x2E8A,
    .idProduct          = 0x000A,
    .bcdDevice          = 0x0400, // Bumped so Windows binds hidusb.sys cleanly
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x00,
    .bNumConfigurations = 0x01
};

// Vendor-defined HID Report Descriptor: 64-byte IN + 64-byte OUT (Report ID 0)
static const uint8_t HID_REPORT_DESCRIPTOR[] =
{
    HID_USAGE_PAGE_N(0xFF00, 2),
    HID_USAGE(0x01),
    HID_COLLECTION(HID_COLLECTION_APPLICATION),
        // 64-byte Input report (Device -> Host)
        HID_USAGE(0x02),
        HID_LOGICAL_MIN(0x00),
        HID_LOGICAL_MAX_N(0x00FF, 2),
        HID_REPORT_SIZE(8),
        HID_REPORT_COUNT(64),
        HID_INPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),

        // 64-byte Output report (Host -> Device)
        HID_USAGE(0x03),
        HID_LOGICAL_MIN(0x00),
        HID_LOGICAL_MAX_N(0x00FF, 2),
        HID_REPORT_SIZE(8),
        HID_REPORT_COUNT(64),
        HID_OUTPUT(HID_DATA | HID_VARIABLE | HID_ABSOLUTE),
    HID_COLLECTION_END
};

static const uint8_t CONFIG_DESCRIPTOR[] =
{
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN,
        TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_INOUT_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_NONE,
        sizeof(HID_REPORT_DESCRIPTOR), 0x01, 0x81, 64, 1)
};

static const uint16_t LANG_ID[] = { 0x0304, 0x0409 };
static const uint16_t MANUFACTURER[] =
{
    0x031C, 'P','i','n','s','c','a','p','e',' ','L','a','b','s'
};
static const uint16_t PRODUCT[] =
{
    0x031C, 'P','W','M','W','o','r','k','e','r',' ','H','I','D'
};

static PWMWorkerUSB *gUsbInstance = nullptr;

void PWMWorkerUSB::Init()
{
    gUsbInstance = this;
    board_init();
    tusb_init();
}

void PWMWorkerUSB::Task()
{
    tud_task();
}

const uint8_t *PWMWorkerUSB::GetDeviceDescriptor()
{
    return reinterpret_cast<const uint8_t*>(&DEVICE_DESCRIPTOR);
}

const uint8_t *PWMWorkerUSB::GetConfigurationDescriptor()
{
    return CONFIG_DESCRIPTOR;
}

const uint8_t *PWMWorkerUSB::GetHIDReportDescriptor(size_t *byteSize)
{
    if (byteSize != nullptr)
        *byteSize = sizeof(HID_REPORT_DESCRIPTOR);
    return HID_REPORT_DESCRIPTOR;
}

const uint16_t *PWMWorkerUSB::GetStringDescriptor(uint8_t index, uint16_t)
{
    switch (index)
    {
    case 0: return LANG_ID;
    case 1: return MANUFACTURER;
    case 2: return PRODUCT;
    default: return nullptr;
    }
}

void PWMWorkerUSB::OnHidSetReport(uint8_t const *buffer, uint16_t bufsize)
{
    if (bufsize >= sizeof(rxBuf))
    {
        memcpy(rxBuf, buffer, sizeof(rxBuf));
        rxPending = true;
    }
}

bool PWMWorkerUSB::ReadRequest(void *dst, size_t len)
{
    if (!rxPending || len > sizeof(rxBuf))
        return false;
    memcpy(dst, rxBuf, len);
    rxPending = false;
    return true;
}

bool PWMWorkerUSB::SendResponse(const void *src, size_t len)
{
    if (len > 64 || !tud_hid_ready())
        return false;
    uint8_t txBuf[64]{};
    memcpy(txBuf, src, len);
    return tud_hid_report(0, txBuf, sizeof(txBuf));
}

// Store instance pointer in Init or via helper if needed; using global pointer:
extern "C" const uint8_t *tud_descriptor_device_cb(void)
{
    static PWMWorkerUSB dummy;
    return (gUsbInstance ? gUsbInstance : &dummy)->GetDeviceDescriptor();
}

extern "C" const uint8_t *tud_descriptor_configuration_cb(uint8_t)
{
    static PWMWorkerUSB dummy;
    return (gUsbInstance ? gUsbInstance : &dummy)->GetConfigurationDescriptor();
}

extern "C" const uint8_t *tud_hid_descriptor_report_cb(uint8_t)
{
    static PWMWorkerUSB dummy;
    return (gUsbInstance ? gUsbInstance : &dummy)->GetHIDReportDescriptor();
}

extern "C" const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    static PWMWorkerUSB dummy;
    return (gUsbInstance ? gUsbInstance : &dummy)->GetStringDescriptor(index, langid);
}

extern "C" uint16_t tud_hid_get_report_cb(uint8_t, uint8_t, hid_report_type_t, uint8_t*, uint16_t)
{
    return 0;
}

extern "C" void tud_hid_set_report_cb(uint8_t, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize)
{
    if (gUsbInstance != nullptr && (report_type == HID_REPORT_TYPE_OUTPUT || report_type == HID_REPORT_TYPE_INVALID) && report_id == 0)
        gUsbInstance->OnHidSetReport(buffer, bufsize);
}