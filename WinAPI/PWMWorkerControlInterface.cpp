// Pinscape Pico - PWM Worker Custom HID Interface

#include "PWMWorkerControlInterface.h"
#include "../USBProtocol/PWMWorkerControlProtocol.h"
#include <SetupAPI.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <cwctype>
#include <cstdio>
#include <random>

#pragma comment(lib, "setupapi")
#pragma comment(lib, "hid")

namespace PinscapePico
{

PWMWorkerControlInterface::PWMWorkerControlInterface(HANDLE f) : file(f)
{
    // Initialize the token generator randomly, to reduce the
    // chances of collisions with other processes accessing
    // the same device.
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<uint32_t> dist(0, 0xFFFFFFFF);
    nextToken = dist(gen);
}

PWMWorkerControlInterface::~PWMWorkerControlInterface()
{
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
}

HRESULT PWMWorkerControlInterface::EnumerateDevices(std::list<Desc> &devices)
{
    // clear any old caller data in the device list
    devices.clear();

    // set up a Device Set for all currently connected HID devices
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);
    HDEVINFO hdi = SetupDiGetClassDevsW(&hidGuid, NULL, NULL,
        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hdi == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());

    // enumerate HID interfaces in the device set
    SP_DEVICE_INTERFACE_DATA did{ sizeof(SP_DEVICE_INTERFACE_DATA) };
    for (DWORD memberIndex = 0 ;
         SetupDiEnumDeviceInterfaces(hdi, NULL, &hidGuid, memberIndex, &did) ;
         ++memberIndex)
    {
        // retrieve the required buffer size for device detail
        DWORD diDetailSize = 0;
        DWORD err = 0;
        if (!SetupDiGetDeviceInterfaceDetailW(hdi, &did, NULL, 0, &diDetailSize, NULL)
            && (err = GetLastError()) != ERROR_INSUFFICIENT_BUFFER)
            continue;

        // retrieve the device detail and devinfo data
        std::unique_ptr<SP_DEVICE_INTERFACE_DETAIL_DATA_W> diDetail(
            reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(new BYTE[diDetailSize]));
        diDetail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(hdi, &did, diDetail.get(), diDetailSize, NULL, NULL))
            continue;

        // open the device desc to access the HID
        HANDLE hDevice = CreateFileW(
            diDetail->DevicePath,
            GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL, OPEN_EXISTING, 0, NULL);
        if (hDevice == INVALID_HANDLE_VALUE)
            continue;

        // get the HID attributes (for VID and PID)
        HIDD_ATTRIBUTES attr{ sizeof(HIDD_ATTRIBUTES) };
        if (HidD_GetAttributes(hDevice, &attr))
        {
            // check for a match to the assigned PWMWorker IDs
            if (attr.VendorID == 0x1209 && attr.ProductID == 0xEAEC)
            {
                // It's a match to our IDs.  Get the preparsed data so that we
                // can check the HID capabilities.
                PHIDP_PREPARSED_DATA ppData = nullptr;
                if (HidD_GetPreparsedData(hDevice, &ppData))
                {
                    // retrieve the HID caps
                    HIDP_CAPS caps;
                    if (HidP_GetCaps(ppData, &caps) == HIDP_STATUS_SUCCESS)
                    {
                        // Verify the correct interface usage
                        if (caps.UsagePage == 0xFF00 && caps.Usage == 0x01)
                        {
                            // It's correct.  As a final test, open the device and
                            // query its identification.
                            Desc desc(diDetail->DevicePath);
                            std::unique_ptr<PWMWorkerControlInterface> ifc;
                            DeviceID id;
                            if (SUCCEEDED(desc.Open(ifc)) & SUCCEEDED(ifc->QueryID(id)))
                            {
                                // success - enlist the device descriptor
                                devices.emplace_back(diDetail->DevicePath, id);
                            }
                        }
                    }
                    
                    // release the preparsed data
                    HidD_FreePreparsedData(ppData);
                }
            }
        }

        // done with the device handle
        CloseHandle(hDevice);
    }

    // destroy the device set
    SetupDiDestroyDeviceInfoList(hdi);

    // success
    return S_OK;
}

// Open the device
HRESULT PWMWorkerControlInterface::Desc::Open(std::unique_ptr<PWMWorkerControlInterface> &device) const
{
    // try opening the file system path
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);

    // make sure we got a valid handle
    if (file == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());
    
    // hand a new interface back to the caller
    device.reset(new PWMWorkerControlInterface(file));
    return S_OK;
}

HRESULT PWMWorkerControlInterface::Exchange(
    uint8_t cmd, uint8_t &status, DWORD timeout, const uint8_t *args, size_t argLen, uint8_t *reply, size_t replyLen)
{
    // set up the HID request data
    uint8_t req[65];
    uint8_t *p = req;

    // start with the HID report ID (0)
    *p++ = 0;

    // command code and token
    *p++ = cmd;
    *p++ = static_cast<uint8_t>((nextToken >> 0) & 0xFF);
    *p++ = static_cast<uint8_t>((nextToken >> 8) & 0xFF);
    *p++ = static_cast<uint8_t>((nextToken >> 16) & 0xFF);
    *p++ = static_cast<uint8_t>((nextToken >> 24) & 0xFF);

    // add the arguments
    if (args != nullptr)
    {
        size_t copyLen = argLen < 59 ? argLen : 59;
        memcpy(p, args, copyLen);
        p += copyLen;
    }

    // fill the remainder of the buffer with zeroes
    if (size_t used = p - req; used < 65)
        memset(p, 0, 65 - used);

    // figure the ending time in absolute clock ticks
    UINT64 endTime = UINT64_MAX;
    if (timeout != INFINITE)
        endTime = GetTickCount64() + timeout;

    // send the request
    OVERLAPPED ovWrite{ 0 };
    ovWrite.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    DWORD written = 0;
    if (!WriteFile(file, req, sizeof(req), &written, &ovWrite))
    {
        if (GetLastError() != ERROR_IO_PENDING
            || WaitForSingleObject(ovWrite.hEvent, timeout) != WAIT_OBJECT_0
            || !GetOverlappedResult(file, &ovWrite, &written, FALSE))
        {
            CancelIo(file);
            CloseHandle(ovWrite.hEvent);
            return HRESULT_FROM_WIN32(GetLastError());
        }
    }
    CloseHandle(ovWrite.hEvent);

    // figure the time still remaining against the timeout
    DWORD readTimeout = INFINITE;
    if (timeout != INFINITE)
    {
        UINT64 now = GetTickCount64();
        readTimeout = now < endTime ? static_cast<DWORD>(endTime - now) : 0;
    }

    // read the reply; filter for a match to the command code and token
    uint8_t inRpt[65];
    HRESULT hr = ReadInputReport(inRpt, readTimeout, [req](const uint8_t *buf) {
        return memcmp(&buf[1], &req[1], 5) == 0; });
        
    // consume the token
    nextToken += 1;

    // fail if the read failed
    if (!SUCCEEDED(hr))
        return hr;

    // pass back the status code
    status = inRpt[6];

    // pass back the requested reply argument bytes
    if (reply != nullptr && replyLen != 0)
        memcpy(reply, &inRpt[7], replyLen < 58 ? replyLen : 58);

    // return success if the status code said OK, generic failure otherwise
    return status == PWMWorkerReply::STATUS_OK ? S_OK : E_FAIL;
}

HRESULT PWMWorkerControlInterface::ReadInputReport(
    uint8_t *buf, DWORD timeout, std::function<bool(const uint8_t*)> match)
{
    // figure the maximum wait time
    UINT64 endTime = timeout == INFINITE ? UINT64_MAX : GetTickCount64() + timeout;

    // continue until we reach the timeout
    for (;;)
    {
        // figure the remaining time
        DWORD curTimeout = INFINITE;
        if (timeout != INFINITE)
        {
            UINT64 now = GetTickCount64();
            if (now > endTime)
                return HRESULT_FROM_WIN32(ERROR_TIMEOUT);

            curTimeout = static_cast<DWORD>(endTime - now);
        }

        // do an overlapped read into the caller's buffer
        OVERLAPPED ovRead{ 0 };
        ovRead.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD actual = 0;
        if (!ReadFile(file, buf, 65, &actual, &ovRead))
        {
            // wait for the I/O to complete
            if (GetLastError() != ERROR_IO_PENDING
                || WaitForSingleObject(ovRead.hEvent, curTimeout) != WAIT_OBJECT_0
                || !GetOverlappedResult(file, &ovRead, &actual, FALSE))
            {
                // failed
                CancelIo(file);
                CloseHandle(ovRead.hEvent);
                return HRESULT_FROM_WIN32(GetLastError());
            }

            // verify the length
            if (actual != 65)
                return HRESULT_FROM_WIN32(ERROR_BAD_LENGTH);
        }
        CloseHandle(ovRead.hEvent);

        // successfully read - if it passes the caller's filter test,
        // return it, otherwise discard it and keep reading input
        if (match(buf))
            return S_OK;
    }
}


HRESULT PWMWorkerControlInterface::QueryID(DeviceID &id)
{
    // send the command, retrieving the version data
    uint8_t status = 0;
    uint8_t reply[58];
    HRESULT hr = Exchange(PWMWorkerRequest::REQ_QUERY_ID, status, 100, nullptr, 0, reply, 58);
    if (FAILED(hr))
        return hr;

    // decode the reply
    id.i2cAddr = reply[0];
    id.registerFileVersion = reply[1];
    memcpy(id.softwareVersion, &reply[2], 3);
    memcpy(id.hwid, &reply[5], 8);

    // format the hardware ID into a string
    char buf[32];
    snprintf(buf, sizeof(buf), "%02X%02X%02X%02X%02X%02X%02X%02X",
             id.hwid[0], id.hwid[1], id.hwid[2], id.hwid[3], id.hwid[4], id.hwid[5], id.hwid[6], id.hwid[7]);
    id.hwidStr = buf;

    // success
    return S_OK;
}

HRESULT PWMWorkerControlInterface::SetI2CAddress(uint8_t address)
{
    // send the request, with the I2C address in the first argument byte
    uint8_t status;
    uint8_t args[]{ address };
    return Exchange(PWMWorkerRequest::REQ_SET_I2C_ADDRESS, status, 100, args, sizeof(args));
}

HRESULT PWMWorkerControlInterface::SetPWM(uint8_t port, uint8_t level)
{
    // send the request, with the port number and level in the argument bytes
    uint8_t status;
    uint8_t args[]{ port, level };
    return Exchange(PWMWorkerRequest::REQ_SET_PWM, status, 100, args, sizeof(args));
}

HRESULT PWMWorkerControlInterface::SetAllOutputs(uint8_t level)
{
    // send the request, with the level in the first argument bytes
    uint8_t status;
    uint8_t args[]{ level };
    return Exchange(PWMWorkerRequest::REQ_SET_ALL_PWM, status, 100, args, sizeof(args));
}

HRESULT PWMWorkerControlInterface::EnableOutputs(bool enable)
{
    // send the request, with the enable status (0=disable, 1=enable) in the first argument byte
    uint8_t status;
    uint8_t args[]{ static_cast<uint8_t>(enable ? 1 : 0) };
    return Exchange(PWMWorkerRequest::REQ_ENABLE_OUTPUTS, status, 100, args, sizeof(args));
}

HRESULT PWMWorkerControlInterface::BootLoaderMode()
{
    // send the request
    uint8_t status;
    return Exchange(PWMWorkerRequest::REQ_BOOT_LOADER_MODE, status, 100);
}

HRESULT PWMWorkerControlInterface::ReadLog(std::string &text, uint16_t &sequence, DWORD timeout_ms)
{
    // read until timeout, filtering for log messages
    uint8_t buf[65];
    HRESULT hr = ReadInputReport(buf, timeout_ms, [](const uint8_t *buf){ return buf[1] == PWMWorkerReport::RPT_LOG; });
    if (SUCCEEDED(hr))
    {
        // got one - populate the out params
        const char *s = reinterpret_cast<const char*>(&buf[4]);
        text.assign(s, strnlen(s, 61));
        sequence = buf[2] | (static_cast<uint16_t>(buf[3]) << 8);
    }
    return hr;
}


} // namespace PinscapePico
