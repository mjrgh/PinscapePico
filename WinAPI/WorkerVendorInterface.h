// Pinscape Pico - PWM Worker Custom HID Interface
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
#pragma once

#include <Windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <list>

namespace PinscapePico
{
    class WorkerVendorInterface
    {
    public:
        struct Desc
        {
            std::wstring path;
            HRESULT Open(std::unique_ptr<WorkerVendorInterface> &device) const;
        };

        ~WorkerVendorInterface();
        WorkerVendorInterface(const WorkerVendorInterface&) = delete;
        WorkerVendorInterface& operator=(const WorkerVendorInterface&) = delete;

        static HRESULT EnumerateDevices(std::list<Desc> &devices);

        HRESULT QueryID(std::string &id);
        HRESULT QueryI2CAddress(uint8_t &address);
        HRESULT SetI2CAddress(uint8_t address);
        HRESULT SetPWM(uint8_t output, uint8_t percent);
        HRESULT SetAllOutputs(bool on);

    private:
        explicit WorkerVendorInterface(HANDLE file);
        HRESULT Exchange(uint32_t command, uint32_t arg0, uint32_t arg1,
            uint32_t &status, uint32_t &responseArg0, uint32_t &responseArg1);

        HANDLE file = INVALID_HANDLE_VALUE;
        uint32_t nextToken = 1;
    };
}

