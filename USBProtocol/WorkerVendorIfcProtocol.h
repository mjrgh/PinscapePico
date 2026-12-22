// Pinscape Pico - PWM Worker USB Vendor Interface Protocol
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
#pragma once

#include <stdint.h>

namespace PinscapePico
{
    namespace WorkerVendor
    {
        enum Command : uint32_t
        {
            CMD_NULL = 0,
            CMD_PING = 1,
            CMD_QUERY_ID = 2,
            CMD_QUERY_ADDRESS = 3,
            CMD_SET_ADDRESS = 4,
            CMD_SET_PWM = 5,
            CMD_SET_ALL = 6,
        };

        enum Status : uint32_t
        {
            STATUS_OK = 0,
            STATUS_ERROR = 1,
            STATUS_INVALID = 2,
        };

#pragma pack(push, 1)
        struct Request
        {
            uint32_t token;
            uint32_t command;
            uint32_t arg0;
            uint32_t arg1;
        };

        struct Response
        {
            uint32_t token;
            uint32_t status;
            uint32_t arg0;
            uint32_t arg1;
        };
#pragma pack(pop)

        constexpr uint16_t VENDOR_REQUEST_WINUSB = 1;
    }
}
