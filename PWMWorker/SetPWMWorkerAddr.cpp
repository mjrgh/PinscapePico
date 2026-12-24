// Pinscape Pico - Set PWM Worker Address
// Copyright 2024, 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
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
#include <shlwapi.h>
#include "../WinAPI/RP2BootLoaderInterface.h"
#include "../WinAPI/PWMWorkerControlInterface.h"

#pragma comment(lib, "Shlwapi.lib")

static void UsageExit()
{
    printf("Usage: SetPWMWorkerAddr <hex-address> [<hardware-id> | <drive>:]\n"
           "       SetPWMWorkerAddr --list\n"
           "\n"
           "Examples:\n"
           "  SetPWMWorkerAddr 3F\n"
           "  SetPWMWorkerAddr 3F 7A3F210\n"
           "  SetPWMWorkerAddr 3F K:\n"
           "\n"
           "<hex-address> is the new I2C slave address to assign to the Pico, in\n"
           "hexadecimal, using the 7-bit I2C address notation.  Valid addresses\n"
           "are from 08 to 77 inclusive.  Every device sharing an I2C bus must have\n"
           "a unique address not used by any other device on the same bus.\n"
           "\n"
           "<hardware-id> is the Pico hardware ID of the target unit, as a 16-digit\n"
           "hex string, or any unique fragment.  This can be used if the Pico is\n"
           "connected to USB and running newer firmware.  Use --list to show a list\n"
           "of available units.\n"
           "\n"
           "<drive> is the drive letter, with a colon, of the Pico's virtual thumb\n"
           "drive; use this if the Pico is currently in Boot Loade rmode.  This can\n"
           "be used with all versions of the firmware.\n"
           "\n"
           "You can omit the identifiers (hardware ID and drive letter) if there's\n"
           "only one PWMWorker Pico currently connected.\n"
           "\n"
           "To place a Pico in Boot Loader mode, disconnect it from all power and\n"
           "USB, then plug it into a USB port on the PC while HOLDING DOWN the\n"
           "BOOTSEL button on top of the Pico.\n");
    exit(1);
}

int main(int argc, char **argv)
{
    // get a list of the Boot Loader mode devices
    auto drives = PinscapePico::RP2BootDevice::EnumerateRP2BootDrives();

    // enumerate PWMWorker HID control interfaces
    std::list<PinscapePico::PWMWorkerControlInterface::Desc> hidWorkers;
    PinscapePico::PWMWorkerControlInterface::EnumerateDevices(hidWorkers);

    // --list mode: show both normal-mode HID workers and BOOTSEL drives
    if (argc == 2 && strcmp(argv[1], "--list") == 0)
    {
        // check for both types empty
        if (hidWorkers.size() == 0 && drives.size() == 0)
        {
            printf("No PWMWorker devices or Pico boards in Boot Loader mode found\n");
            return 0;
        }

        // show HID devices
        if (hidWorkers.size() != 0)
        {
            printf("Active PWMWorker HID Devices:\n");
            printf("Hardware ID        I2C Addr\n");
            printf("----------------   --------\n");
            for (const auto &desc : hidWorkers)
                printf("%-16.16s   %02X\n", desc.id.hwidStr.c_str(), desc.id.i2cAddr);

            // if there's more to come, add a blank line
            if (drives.size() != 0)
                printf("\n");
        }

        // show boot drives
        if (drives.size() != 0)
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

    // Parse the hex address - allow plain hex, C-style "0x" prefix,
    // or assembler-style "$" prefix.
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

    // check for extraneous extra arguments
    if (argi < argc)
        UsageExit();

    // If there's no target device identifier argument, and we have both
    // types of device interfaces (HID and Boot Loader) available, require
    // an identifier to resolve the ambiguity.
    if (targetArg.size() == 0 && drives.size() != 0 && hidWorkers.size() != 0)
    {
        printf("Multiple devices found - please identify the device you wish to update "
               "(use --list to see available devices)\n");
    }

    // Check if the argument looks like a drive letter, ending in ":"
    bool isDriveLetter = (targetArg.size() == 2 && targetArg[1] == ':');

    // If it's not explicitly a drive letter, and we have HID units, take the
    // identifier to be a Pico hardware identifier.
    if (!isDriveLetter && hidWorkers.size() != 0)
    {
        // require an identifier if we have more than one unit
        if (hidWorkers.size() > 1 && targetArg.size() == 0)
        {
            printf("Multiple running PWMWorker devices found - please specify the Hardware ID "
                   "for the one you'd like to program (use --list to see available devices)\n");
            return 1;
        }

        // find matches
        PinscapePico::PWMWorkerControlInterface::Desc *match = nullptr;
        for (auto &desc : hidWorkers)
        {
            // check for a fragment match to the ID
            if (StrStrIA(desc.id.hwidStr.c_str(), targetArg.c_str()) != nullptr)
            {
                // if we already have another fragment match, this is ambiguous
                if (match != nullptr)
                {
                    printf("More than one device matched this hardware ID fragment (%s) - use a longer "
                           "fragment that uniquely identifies a single device\n", targetArg.c_str());
                    return 1;
                }
                
                // remember the match
                match = &desc;
            }
        }

        // Fail if we didn't find a match
        if (match == nullptr)
        {
            printf("Hardware ID \"%s\" not found - use --list to show available units\n", targetArg.c_str());
            return 1;
        }

        // got it - try updating it
        std::unique_ptr<PinscapePico::PWMWorkerControlInterface> worker;
        if (SUCCEEDED(match->Open(worker))
            && SUCCEEDED(worker->SetI2CAddress(static_cast<uint8_t>(addr))))
        {
            printf("Successfully updated PWMWorker (%s) I2C address to 0x%02X\n",
                   match->id.hwidStr.c_str(), addr);
            return 0;
        }
        else
        {
            printf("Error setting I2C address on PWMWorker (%s)\n", match->id.hwidStr.c_str());
            return 1;
        }
    }

    // We didn't update it by hardware ID, so try updating it through Boot Loader mode instead
    std::string drive = targetArg;
    if (drive.size() == 0)
    {
        if (drive.back() != ':')
        {
            printf("Invalid drive letter - use the format X:\n");
            return 1;
        }
        drive.append("\\");
    }

    PinscapePico::RP2BootDevice *device = nullptr;
    if (drives.size() == 0)
    {
        printf("No running PWMWorker devices or Picos in Boot Loader mode detected.\n");
        return 1;
    }
    else if (drives.size() == 1)
    {
        device = &drives.front();
        if (drive.size() != 0 && _stricmp(device->path.c_str(), drive.c_str()) != 0)
        {
            printf("Drive %s not found or does not appear to be a Pico in Boot Loader mode\n", drive.c_str());
            return 1;
        }
    }
    else if (drive.size() == 0)
    {
        printf("Multiple Boot Loader devices found - please specify the drive letter for "
               "the one you'd like to program\n");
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

