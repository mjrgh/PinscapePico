// Pinscape Pico - PWM Worker Custom HID Interface

#include "WorkerVendorInterface.h"
#include "../USBProtocol/WorkerVendorIfcProtocol.h"
#include <SetupAPI.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <cwctype>
#include <cstdio>

#pragma comment(lib, "setupapi")
#pragma comment(lib, "hid")

namespace PinscapePico
{
    WorkerVendorInterface::WorkerVendorInterface(HANDLE f) : file(f) { }

    WorkerVendorInterface::~WorkerVendorInterface()
    {
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
    }

    HRESULT WorkerVendorInterface::EnumerateDevices(std::list<Desc> &devices)
    {
        devices.clear();

        GUID hidGuid{};
        HidD_GetHidGuid(&hidGuid);

        HDEVINFO set = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr,
            DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE)
            return HRESULT_FROM_WIN32(GetLastError());

        SP_DEVICE_INTERFACE_DATA ifcData{ sizeof(ifcData) };
        for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hidGuid, idx, &ifcData); ++idx)
        {
            DWORD reqSize = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &ifcData, nullptr, 0, &reqSize, nullptr);
            if (reqSize == 0)
                continue;

            std::unique_ptr<uint8_t[]> buf(new uint8_t[reqSize]);
            auto *detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buf.get());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &ifcData, detail, reqSize, nullptr, nullptr))
                continue;

            std::wstring path(detail->DevicePath);
            std::wstring upperPath = path;
            std::transform(upperPath.begin(), upperPath.end(), upperPath.begin(), towupper);
            if (upperPath.find(L"VID_2E8A&PID_000A") == std::wstring::npos)
                continue;

            // Verify vendor-defined HID UsagePage (0xFF00) and Usage (0x01)
            HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr, OPEN_EXISTING, 0, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                PHIDP_PREPARSED_DATA ppData = nullptr;
                if (HidD_GetPreparsedData(h, &ppData))
                {
                    HIDP_CAPS caps{};
                    if (HidP_GetCaps(ppData, &caps) == HIDP_STATUS_SUCCESS
                        && caps.UsagePage == 0xFF00 && caps.Usage == 0x01)
                    {
                        devices.push_back({ path });
                    }
                    HidD_FreePreparsedData(ppData);
                }
                CloseHandle(h);
            }
        }

        SetupDiDestroyDeviceInfoList(set);
        return S_OK;
    }

    HRESULT WorkerVendorInterface::Desc::Open(std::unique_ptr<WorkerVendorInterface> &device) const
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return HRESULT_FROM_WIN32(GetLastError());

        device.reset(new WorkerVendorInterface(file));
        return S_OK;
    }

    HRESULT WorkerVendorInterface::Exchange(uint32_t command, uint32_t arg0, uint32_t arg1,
        uint32_t &status, uint32_t &responseArg0, uint32_t &responseArg1)
    {
        using namespace WorkerVendor;
        Request req{};
        req.token = nextToken++;
        req.command = command;
        req.arg0 = arg0;
        req.arg1 = arg1;

        // 65-byte HID output report: byte 0 = Report ID (0x00), bytes 1..64 = Request payload
        uint8_t outReport[65]{};
        outReport[0] = 0x00;
        memcpy(outReport + 1, &req, sizeof(req));

        OVERLAPPED ovWrite{};
        ovWrite.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD written = 0;
        if (!WriteFile(file, outReport, sizeof(outReport), &written, &ovWrite))
        {
            if (GetLastError() != ERROR_IO_PENDING
                || WaitForSingleObject(ovWrite.hEvent, 1000) != WAIT_OBJECT_0
                || !GetOverlappedResult(file, &ovWrite, &written, FALSE))
            {
                CancelIo(file);
                CloseHandle(ovWrite.hEvent);
                return HRESULT_FROM_WIN32(GetLastError());
            }
        }
        CloseHandle(ovWrite.hEvent);

        // 65-byte HID input report: byte 0 = Report ID (0x00), bytes 1..64 = Response payload
        uint8_t inReport[65]{};
        OVERLAPPED ovRead{};
        ovRead.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD read = 0;
        if (!ReadFile(file, inReport, sizeof(inReport), &read, &ovRead))
        {
            if (GetLastError() != ERROR_IO_PENDING
                || WaitForSingleObject(ovRead.hEvent, 1000) != WAIT_OBJECT_0
                || !GetOverlappedResult(file, &ovRead, &read, FALSE))
            {
                CancelIo(file);
                CloseHandle(ovRead.hEvent);
                return HRESULT_FROM_WIN32(GetLastError());
            }
        }
        CloseHandle(ovRead.hEvent);

        if (read < 1 + sizeof(Response))
            return E_FAIL;

        Response rsp{};
        memcpy(&rsp, inReport + 1, sizeof(rsp));

        if (rsp.token != req.token)
            return E_FAIL;
        status = rsp.status;
        responseArg0 = rsp.arg0;
        responseArg1 = rsp.arg1;
        return status == STATUS_OK ? S_OK : E_FAIL;
    }

    HRESULT WorkerVendorInterface::QueryID(std::string &id)
    {
        uint32_t status = 0, low = 0, high = 0;
        HRESULT hr = Exchange(WorkerVendor::CMD_QUERY_ID, 0, 0, status, low, high);
        if (FAILED(hr)) return hr;
        char buf[33];
        sprintf_s(buf, "%08X%08X", high, low);
        id = buf;
        return S_OK;
    }

    HRESULT WorkerVendorInterface::QueryI2CAddress(uint8_t &address)
    {
        uint32_t status = 0, value = 0, unused = 0;
        HRESULT hr = Exchange(WorkerVendor::CMD_QUERY_ADDRESS, 0, 0, status, value, unused);
        if (FAILED(hr)) return hr;
        if (value < 0x08 || value > 0x77) return E_FAIL;
        address = static_cast<uint8_t>(value);
        return S_OK;
    }

    HRESULT WorkerVendorInterface::SetI2CAddress(uint8_t address)
    {
        if (address < 0x08 || address > 0x77) return E_INVALIDARG;
        uint32_t status, value, unused;
        return Exchange(WorkerVendor::CMD_SET_ADDRESS, address, 0, status, value, unused);
    }

    HRESULT WorkerVendorInterface::SetPWM(uint8_t output, uint8_t percent)
    {
        if (output >= 24 || percent > 100) return E_INVALIDARG;
        uint32_t status, value, unused;
        return Exchange(WorkerVendor::CMD_SET_PWM, output, percent, status, value, unused);
    }

    HRESULT WorkerVendorInterface::SetAllOutputs(bool on)
    {
        uint32_t status, value, unused;
        return Exchange(WorkerVendor::CMD_SET_ALL, on ? 1 : 0, 0, status, value, unused);
    }
}
