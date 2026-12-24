// Pinscape Pico - PWM Worker USB Vendor Interface
#pragma once

#include <cstdint>
#include <cstddef>

class PWMWorkerUSB
{
public:
    void Init();
    void Task();

    const uint8_t *GetDeviceDescriptor();
    const uint8_t *GetConfigurationDescriptor();
    const uint8_t *GetHIDReportDescriptor(size_t *byteSize = nullptr);
    const uint16_t *GetStringDescriptor(uint8_t index, uint16_t langid);

    // Called by TinyUSB when host sends a 64-byte OUT report
    void OnHidSetReport(uint8_t const *buffer, uint16_t bufsize);

    // Called by WorkerVendorTask to send back a 64-byte response
    bool SendResponse(const void *src, size_t len);

    // Is HID ready to send a response?
    bool IsSendReady();

    // Requested HID polling interval.  We can accept moderate latency
    // on this interface, so set a longish polling interval to minimize
    // resource usage on the host and device.
    static const int HID_POLLING_INVTERVAL_MS = 10;
};
