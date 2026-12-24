// Pinscape Pico - PWM Worker Control Interface
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
#pragma once

#include <Windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <list>
#include <functional>

namespace PinscapePico
{

class PWMWorkerControlInterface
{
public:
    // Device ID
    struct DeviceID
    {
        // software version number - minor, major, patch, encoded as bytes
        uint8_t softwareVersion[3]{ 0 };

        // I2C register file version
        uint8_t registerFileVersion = 0;

        // I2C address
        uint8_t i2cAddr = 0;

        // Pico hardware ID, in the raw 64-bit format embedded in the hardware
        uint8_t hwid[8]{ 0 };

        // Pico hardware ID in string format
        std::string hwidStr;
    };

    // Enumeation descriptor
    struct Desc
    {
        Desc() { }
        Desc(const WCHAR *path) : path(path) { }
        Desc(const WCHAR *path, const DeviceID &id) : path(path), id(id) { }

        // device ID infgormation
        DeviceID id;

        // open a Windows file handle to access the device
        HRESULT Open(std::unique_ptr<PWMWorkerControlInterface> &device) const;

        // file system path to HID interface
        std::wstring path;
    };

    // Enumerate active devices
    static HRESULT EnumerateDevices(std::list<Desc> &devices);

    // Retrieve the device ID information
    HRESULT QueryID(DeviceID &id);

    // Set the I2C address
    HRESULT SetI2CAddress(uint8_t address);

    // Set a single output port's PWM level.  The port number is in
    // 0..23.  The level is the duty cycle expressed as a fraction
    // of 255.
    HRESULT SetPWM(uint8_t port, uint8_t level);

    // Set the PWM output level on all ports.  The level is the duty
    // cycle to set, expressed as a fraction of 255.
    HRESULT SetAllOutputs(uint8_t level);

    // Enable outputs.  This enables or disables all outputs.
    HRESULT EnableOutputs(bool enable);

    // Reboot the device to Boot Loader mode
    HRESULT BootLoaderMode();

    // Read log text
    HRESULT ReadLog(std::string &text, uint16_t &sequence, DWORD timeout_ms);

    // constructors are private - create through enumeration
    PWMWorkerControlInterface(const PWMWorkerControlInterface&) = delete;
    PWMWorkerControlInterface& operator=(const PWMWorkerControlInterface&) = delete;

    // destructor
    ~PWMWorkerControlInterface();

private:
    // private constructor - create through enumeration
    explicit PWMWorkerControlInterface(HANDLE file);

    // low-level USB command handler
    HRESULT Exchange(
        uint8_t command, uint8_t &statusOut, DWORD timout = INFINITE,
        const uint8_t *args = nullptr, size_t argLen = 0,
        uint8_t *replyArgs = nullptr, size_t replyLen = 0);

    // Read an input report.  The buffer must be 65 bytes, which includes
    // the HID report prefix byte (always zero).
    HRESULT ReadInputReport(
        uint8_t *buf,
        DWORD timeout = INFINITE,
        std::function<bool(const uint8_t*)> match = [](const uint8_t*){ return true; });

    // device file handle
    HANDLE file;

    // Next token.  We initialize this randomly, to minimize the
    // chances of collisions with other processes or threads
    // accessing the same device.  Once initialized, we simply
    // increment it for each request.
    uint32_t nextToken;
};


} // end namespace

