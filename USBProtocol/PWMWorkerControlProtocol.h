// Pinscape Pico - PWM Worker USB Control Interface Protocol
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//
// This file defines the protocol for the PWM Worker Control HID Interface.
//
// The Control HID interface is a custom HID that provides access to device
// control and configuration functions.  This is implemented as a HID interface
// because all major operating systems provide built-in class drivers for HID,
// making application access to HID devices completely transparent to the user,
// with no need for manual device driver installation or configuration.
//
// Our HID report format uses 64-byte IN and OUT packets, as an opaque byte
// array.  We use this to pack our own structures, defined here.  IN and OUT
// packets both start with a type identifier byte; the rest of the packet
// contains argument bytes that vary by type.
//
// REQUESTS (host-to-device)
//
//   <type:BYTE> <token:UINT32> <data:BYTE[59]>
//
// All requests use a common header format, starting with a request type code in
// the first byte, and a UINT32 "token" in the next four bytes.  Depending on
// the request type code, additional arguments may be packed into the remaining
// 59 bytes of the packet.
//
// The token is an arbitrary value set by the caller to associate the request
// with a corresponding response from the device.  It's best to use some kind of
// randomness when selecting tokens, to reduce the chances of false matches to
// replies the device generates for requests sent by other host processes
// accessing the same interface concurrently.
//
// All bytes of the 'data' section that aren't used are considered reserved for
// future use, and MUST be set to zero.  This helps ensure forward and backward
// compatiblity with future additions to the argument data section by using a
// predictable default value for argument byte positions that aren't currently
// used.  If a byte that's currently reserved is given a new meaning in a future
// revision, it will always be defined in such a way that passing 0 in that byte
// yields the same behavior as previous versions where the byte was reserved.
//
//
// REPLIES (device-to-host)
//
//   <type:BYTE> <token:UINT32> <status:BYTE> <data:BYTE[58]>
//
// Every request from the host has a corresponding reply.
//
// Each reply starts with the same five-byte header as the request, echoing back
// the request code and token sent by the host, to help the host associate
// responses with replies.
//
// The next (sixth) byte is a status code (one of the STATUS_xxx) constants
// defined below).
//
// Depending on the request type, additional data bytes are packed into the
// remaining bytes of the HID report packet.  As with requests, data bytes that
// aren't currently defined are reserved for future use, and will always be set
// to zero.
//
//
// STATUS REPORTS (device-to-host)
//
//   <type:BYTE> <data:BYTE[63]>
//
// In addition to replies (which are always sent in response to requests), the
// device can also generate unsolicited device-to-host reports that contain
// status and event information.  Like replies, the first byte is a type code.
// Status report type codes are in the range 0xC0 to 0xFF, to distinguish them
// from request replies.  The remaining bytes contain type-dependent data.
// 
//
// NOTES
//
// - Structures are packed in the exact byte order shown, with no hidden
//   padding.  Do not assume WORD or DWORD alignment when accessing fields.
//    
//
// - Multibyte integer types are in little-endian format.
//
#pragma once

#include <stdint.h>
#include <initializer_list>
#include "CompilerSpecific.h"

namespace PinscapePico
{
    //
    // Request
    //
    struct __PackedBegin PWMWorkerRequest
    {
        PWMWorkerRequest() { }
        PWMWorkerRequest(uint8_t type, uint32_t token) : type(type) { memcpy(&this->token, &token, sizeof(token)); memset(args, 0, sizeof(args)); }
        PWMWorkerRequest(uint8_t type, uint32_t token, const std::initializer_list<uint8_t> argsList) : type(type) {
            memcpy(&this->token, &token, sizeof(token));
            size_t copySize = argsList.size();
            memcpy(args, data(argsList), copySize < sizeof(args) ? copySize : sizeof(args));
            if (copySize < sizeof(args))
                memset(&args[copySize], 0, sizeof(args) - copySize);
        }
        
        // Request type code
        uint8_t type;

        // Token - this is an arbitrary 32-bit value set by the client to
        // identify the request.  The same token value will be passed back
        // in the response to this request.
        uint32_t token;

        // additional arguments; varies by response type
        uint8_t args[63];

        //
        // Request codes
        //
        
        // INVALID/EMPTY REQUEST
        // <0x00:BYTE>
        static const uint8_t REQ_NULL = 0;

        // PING
        //   <0x01:BYTE> <token:UINT32>
        //
        // The device replies with a RPT_PING, echoing back the same token.
        // This can be used to test that the connection is working.
        static const uint8_t REQ_PING = 1;

        // QUERY DEVICE IDENTIFICATION
        //   <0x02:BYTE>
        //   <token:UINT32>
        //
        // The reply contains device information, in the following format:
        //
        //   <0x02:BYTE>
        //   <token:UINT32>
        //   <i2c_addr:BYTE>
        //   <model_vsn:BYTE>
        //   <firmware_vsn:BYTE[3]>
        //   <pico_unique_id:BYTE[8]>
        //
        // i2c_addr is the device's currently configured I2C address, using the
        // 7-bit address notation convention (that is, the 7 bits of the main
        // address, EXCLUDING the R/W bit, are right-justified in the byte).
        //
        // model_vsn represents the I2C register model version, which is the
        // same value reported by the I2C VERSION register (0x1E).
        //
        // firmware_vsn represents the nominal software version, as a three-byte
        // value, giving the major, minor, and patch version numbers encoded in
        // bytes: 0x01 0x02 0x03 represents version 1.2.3.
        //
        // pico_unique_id is the Pico's 64-bit hardware ID, in the native byte
        // order used in the hardware.
        //
        static const uint8_t REQ_QUERY_ID = 2;

        // SET I2C ADDRESS
        //   <0x03:BYTE>
        //   <token:UINT32>
        //   <addr:BYTE>
        //
        // Sets the device's I2C address.  Stores the update persistently in
        // flash memory on the device.  The address must be in the valid 7-bit
        // address range, 0x08 to 0x77.
        static const uint8_t REQ_SET_I2C_ADDRESS = 3;

        // ENABLE OUTPUTS
        //   <0x04:BYTE>
        //   <token:UINT32>
        //   <enable:BYTE>
        //
        // Enable or disable PWM outputs.  'enable' is 1 to enable outputs,
        // 0 to disable outputs; other values are reserved.
        static const uint8_t REQ_ENABLE_OUTPUTS = 4;
        
        // SET PWM
        //   <0x05:BYTE>
        //   <token:UINT32>
        //   <port:BYTE>
        //   <level:BYTE>
        //
        // Set the PWM output level on a single port.  'port' is a port number,
        // 0 to 23.  'level' is the duty cycle to set, expressed as a fraction
        // of 255, 0 to 255 (255 represents 100% duty cycle).
        static const uint8_t REQ_SET_PWM = 5;

        // SET ALL PWM
        //   <0x06:BYTE>
        //   <token:UINT32>
        //   <level:BYTE>
        //
        // Set the PWM level on all output ports.  'level' is the duty cycle to
        // set, expressed as a fraction of 255 (255 represents 100% duty cycle).
        static const uint8_t REQ_SET_ALL_PWM = 6;

        // BOOT LOADER MODE
        //   <0x07:BYTE>
        //   <token:UINT32>
        //
        // Reboots the device into Boot Loader mode.  The device delays the
        // reboot long enough to allow the caller to receive a response.
        static const uint8_t REQ_BOOT_LOADER_MODE = 7;

    } __PackedEnd;

    //
    // Command replies  
    //
    struct __PackedBegin PWMWorkerReply
    {
        PWMWorkerReply() { }
        PWMWorkerReply(uint8_t type, uint32_t token) : type(type) { memcpy(&this->token, &token, sizeof(token)); memset(args, 0, sizeof(args)); }
        PWMWorkerReply(uint8_t type, uint32_t token, const std::initializer_list<uint8_t> argsList) : type(type) {
            memcpy(&this->token, &token, sizeof(token));
            size_t copySize = argsList.size();
            memcpy(args, data(argsList), copySize < sizeof(args) ? copySize : sizeof(args));
            if (copySize < sizeof(args))
                memset(&args[copySize], 0, sizeof(args) - copySize);
        }

        // reply type - same as the request type code
        uint8_t type;

        // token - same as the token passed in the request
        uint32_t token;

        // status code
        uint8_t status;

        // additional arguments; varies by response type
        uint8_t args[58];

        //
        // Status codes
        //
        static const uint8_t STATUS_OK = 0;              // success
        static const uint8_t STATUS_FAILED = 1;          // operation failed
        static const uint8_t STATUS_BAD_CMD = 2;         // bad command code
        static const uint8_t STATUS_BAD_PARAMS = 3;      // bad parameter values

    } __PackedEnd;

    //
    // Status reports (unsolicited device-to-host reports)
    //
    struct __PackedBegin PWMWorkerReport
    {
        PWMWorkerReport() { }
        PWMWorkerReport(uint8_t type) : type(type) { memset(args, 0, sizeof(args)); }
        PWMWorkerReport(uint8_t type, const std::initializer_list<uint8_t> argsList) : type(type) {
            size_t copySize = argsList.size();
            memcpy(args, data(argsList), copySize < sizeof(args) ? copySize : sizeof(args));
            if (copySize < sizeof(args))
                memset(&args[copySize], 0, sizeof(args) - copySize);
        }

        // report type
        uint8_t type;

        // additional arguments; varies by report type
        uint8_t args[63];


        //
        // Report types
        //

        // LOG REPORT
        //   <0xC0:BYTE>
        //   <sequence:UINT16>
        //   <text:BYTE[61]>
        //
        // Relays a debug log message to the host.  If the firmware is compiled
        // with debug logging enabled, the device records debugging messages in
        // an internal buffer, and relays them to the host through this report.
        // Because of the limited message size, log messages are delivered in
        // fragments of the 'text' array size.  The device divides the text into
        // segments at arbitrary boundaries within the text buffer - no attempt
        // is made to divide the messages at lexically meaningful boundaries
        // such as word breaks, newlines, etc.
        //
        // The sequence number is an arbitrary 32-bit value assigned by the
        // device.  This number is incremented on each report, and rolls over to
        // zero after reaching 0xFFFF.  The host can use this to assemble the
        // message fragments in the correct order.
        //
        // The device only generates these reports when the host has recently
        // sent a request, to avoid unnecessary USB traffic when no host program
        // is actively monitoring the device.  At other times, the device simply
        // collects log messages in an internal buffer, discarding old messages
        // when the buffer exceeds a threshold.  This makes it unnecessary for
        // the host to monitor the log during normal operations; it's purely an
        // aid to development and debugging.
        static const uint8_t RPT_LOG = 0xC0;

    } __PackedEnd;
        
}
