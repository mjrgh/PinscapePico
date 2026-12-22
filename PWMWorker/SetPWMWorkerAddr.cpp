// Pinscape Pico - Set PWM Worker Address
// Copyright 2024, 2025 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//
// This is a small Windows program that sets the I2C slave address for a
// Pico running the PWMWorker firmware.  To use this, you must place the
// Pico in its native Boot Loader mode:
//
//   - Unplug the Pico from power and USB
//   - Press AND HOLD the BOOTSEL button on top of the Pico
//   - While still pressing the BOOTSEL button, plug the Pico into USB
//   - Release BOOTSEL
//
// The Pico should now appear as a virtual USB thumb drive on your
// Windows desktop, with a drive letter assigned by the system (e.g.,
// K:).  You can now run this program to assign an address:
//
//  SetPWMWorkerAddr 31 [K:]
//
// - Replace 31 with the new I2C slave address, in hexadecimal, that
//   you'd like to assign to the Pico.  The default address is 30 hex.
//
// - Replace K: with the actual drive letter that Windows assigns.  You
//   can omit this if only one Pico in Boot Loader mode is currently
//   attached.
//
// Every I2C device connected to a bus must have a unique address.
// This means that you must change a PWMWorker's address from the default
// if any of the following apply:
//
//   - You have some OTHER device on the same bus that uses address 0x30
//
//   - You're using more than one PWMWorker on the same bus
//
// In either case, simply change the address of each PWMWorker that
// conflicts with an existing device.  You can use any address in the
// range 0x08 to 0x77.

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include "../WinAPI/RP2BootLoaderInterface.h"
#include "../WinAPI/WorkerVendorInterface.h"

static void UsageExit()
{
    printf("Usage: SetPWMWorkerAddr <hex-address> [<hardware-id> | <drive>]\n"
           "       SetPWMWorkerAddr --list\n"
           "\n"
           "Examples:\n"
           "  SetPWMWorkerAddr 3F\n"
           "  SetPWMWorkerAddr 3F 4250304232373210\n"
           "  SetPWMWorkerAddr 3F K:\n"
           "\n"
           "<hex-address> is the new I2C slave address to assign to the Pico, in\n"
           "hexadecimal, using the 7-bit I2C address notation.  Valid addresses\n"
           "are from 08 to 77 inclusive.  Every device sharing an I2C bus must have\n"
           "a unique address not used by any other device on the same bus.\n"
           "\n"
           "If a PWMWorker is running normally over USB, its address is updated\n"
           "directly over HID without needing Boot Loader mode.  If more than one\n"
           "running PWMWorker is connected, specify its 16-character <hardware-id>\n"
           "(run with --list to see connected devices and their current addresses).\n"
           "\n"
           "If the Pico is in Boot Loader mode instead, <drive> is the drive letter\n"
           "(with a colon) that Windows assigns to the Pico Boot Loader drive.  You\n"
           "can omit this if only one target device is connected.\n"
           "\n"
           "To place a Pico in Boot Loader mode, disconnect it from all power and\n"
           "USB, then plug it into a USB port on the PC while HOLDING DOWN the\n"
           "BOOTSEL button on top of the Pico.\n");
    exit(1);
}

int main(int argc, char **argv)
{
    auto drives = PinscapePico::RP2BootDevice::EnumerateRP2BootDrives();
    std::list<PinscapePico::WorkerVendorInterface::Desc> hidWorkers;
    PinscapePico::WorkerVendorInterface::EnumerateDevices(hidWorkers);

    // --list mode: show both normal-mode HID workers and BOOTSEL drives
    if (argc == 2 && strcmp(argv[1], "--list") == 0)
    {
        if (hidWorkers.empty() && drives.empty())
        {
            printf("No PWMWorker devices or Pico boards in Boot Loader mode found\n");
            return 0;
        }

        if (!hidWorkers.empty())
        {
            printf("Running PWMWorker HID Devices:\n");
            printf("Hardware ID        I2C Addr\n");
            printf("----------------   --------\n");
            for (const auto &desc : hidWorkers)
            {
                std::unique_ptr<PinscapePico::WorkerVendorInterface> worker;
                if (SUCCEEDED(desc.Open(worker)))
                {
                    std::string id = "Unknown";
                    uint8_t curAddr = 0;
                    worker->QueryID(id);
                    if (SUCCEEDED(worker->QueryI2CAddress(curAddr)))
                        printf("%-16.16s   0x%02X\n", id.c_str(), curAddr);
                    else
                        printf("%-16.16s   Unknown\n", id.c_str());
                }
            }
            if (!drives.empty())
                printf("\n");
        }

        if (!drives.empty())
        {
            printf("Boot Loader Mode Devices:\n");
            printf("Path   Board ID           Boot Loader   Model\n");
            printf("----   ----------------   -----------   -------------------------\n");
            for (auto &drive : drives)
            {
                auto boardID = drive.tags.find("board-id");
                auto model = drive.tags.find("model");
                printf("%-4.4s   %-16.16s   %-11.11s   %s\n",
                    drive.path.c_str(),
                    boardID != drive.tags.end() ? boardID->second.c_str() : "",
                    drive.bootloaderVersion.c_str(),
                    model != drive.tags.end() ? model->second.c_str() : "");
            }
        }

        return 0;
    }

    // check arguments
    if (argc < 2)
        UsageExit();

    // Parse the hex address (allows plain hex, "0x", or "$")
    int argi = 1;
    const char *p = argv[argi++];
    if (*p == '$')
        ++p;
    else if (p[0] == '0' && tolower(p[1]) == 'x')
        p += 2;
    int addr = static_cast<int>(strtol(p, nullptr, 16));
    if (addr < 0x08 || addr > 0x77)
    {
        printf("Invalid address - must be a hex number from 08 to 77\n");
        return 1;
    }

    // Get optional drive letter (for BOOTSEL mode) or optional Hardware ID (for normal HID mode)
    std::string targetArg;
    if (argi < argc)
        targetArg = argv[argi++];

    if (argi < argc)
        UsageExit();

    // 1. Check if a running PWMWorker is connected in normal Custom HID mode
    //    (skip if the user explicitly passed a drive letter like "E:")
    bool isDriveLetter = (targetArg.size() == 2 && targetArg[1] == ':');
    if (!isDriveLetter && !hidWorkers.empty())
    {
        if (hidWorkers.size() > 1 && targetArg.empty())
        {
            printf("Multiple running PWMWorker devices found - please specify the Hardware ID\n"
                   "for the one you'd like to program (run with --list to see IDs).\n");
            return 1;
        }

        for (const auto &desc : hidWorkers)
        {
            std::unique_ptr<PinscapePico::WorkerVendorInterface> worker;
            if (FAILED(desc.Open(worker)))
                continue;

            std::string id;
            if (FAILED(worker->QueryID(id)))
                continue;

            if (!targetArg.empty() && _stricmp(id.c_str(), targetArg.c_str()) != 0)
                continue;

            if (SUCCEEDED(worker->SetI2CAddress(static_cast<uint8_t>(addr))))
            {
                printf("Successfully updated running PWMWorker (%s) I2C address to 0x%02X\n",
                    id.c_str(), addr);
                return 0;
            }
            else
            {
                printf("Error setting I2C address on running PWMWorker (%s)\n", id.c_str());
                return 1;
            }
        }

        if (!targetArg.empty())
        {
            printf("Running PWMWorker with Hardware ID \"%s\" not found.\n", targetArg.c_str());
            return 1;
        }
    }

    // 2. Otherwise fall back to RP2040 BOOTSEL mass-storage mode
    std::string drive = targetArg;
    if (!drive.empty())
    {
        if (drive.back() != ':')
        {
            printf("Invalid drive letter - use the format X:\n");
            return 1;
        }
        drive.append("\\");
    }

    PinscapePico::RP2BootDevice *device = nullptr;
    if (drives.empty())
    {
        printf("No running PWMWorker devices or Picos in Boot Loader mode detected.\n");
        return 1;
    }
    else if (drives.size() == 1)
    {
        device = &drives.front();
        if (!drive.empty() && _stricmp(device->path.c_str(), drive.c_str()) != 0)
        {
            printf("Drive %s not found or does not appear to be a Pico in Boot Loader mode\n", drive.c_str());
            return 1;
        }
    }
    else if (drive.empty())
    {
        printf("Multiple Boot Loader devices found - please specify the drive letter for\n"
               "the one you'd like to program (see the program usage instructions).\n");
        return 1;
    }
    else
    {
        for (auto &d : drives)
        {
            if (_stricmp(d.path.c_str(), drive.c_str()) == 0)
            {
                device = &d;
                break;
            }
        }

        if (device == nullptr)
        {
            printf("Drive %s not found or does not appear to be a Pico in Boot Loader mode\n", drive.c_str());
            return 1;
        }
    }

    static const uint32_t TOP_OF_FLASH = 0x10000000 + 2*1024*1024;
    static const uint32_t SECTOR_SIZE = 4096;
    static const uint32_t BLOCK_SIZE = 256;
    if (device->WriteUF2(TOP_OF_FLASH - SECTOR_SIZE, 1, [addr](uint8_t *buf, uint32_t blockNum)
    {
        memset(buf, 0, BLOCK_SIZE);
        sprintf_s(reinterpret_cast<char*>(buf), BLOCK_SIZE, "PinscapePicoPWMWorker I2C Addr [%02X] \032", addr);
    }))
    {
        printf("Successfully updated device I2C address on %s to 0x%02X\n", device->path.c_str(), addr);
    }
    else
    {
        printf("Error updating I2C address\n");
        return 1;
    }

    return 0;
}

