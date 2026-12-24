// Pinscape Pico - PWM Worker Debug Logger
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <shlwapi.h>
#include <conio.h>
#include "../WinAPI/PWMWorkerControlInterface.h"

#pragma comment(lib, "Shlwapi.lib")

int main(int argc, char **argv)
{
    // enumerate PWMWorker HID control interfaces
    std::list<PinscapePico::PWMWorkerControlInterface::Desc> hids;
    PinscapePico::PWMWorkerControlInterface::EnumerateDevices(hids);

    // nothing to do if empty
    if (hids.size() == 0)
    {
        printf("No ative PWMWorker units found\n");
        return 1;
    }

    // list if desired
    if (argc == 2 && strcmp(argv[1], "--list") == 0)
    {
        printf("Pico ID            I2C Addr\n"
               "----------------   --------\n");
        for (auto &h : hids)
            printf("%-16.16s   0x%02X\n", h.id.hwidStr.c_str(), h.id.i2cAddr);

        return 0;
    }

    // If we found more than one, we need an argument telling us which one to use.
    // And if we have an argument, make sure we match the ID, even if there's only
    // one unit available.
    PinscapePico::PWMWorkerControlInterface::Desc *match = nullptr;
    if (hids.size() > 1 || argc >= 2)
    {
        // if we have multiple units, an ID is required
        if (hids.size() > 1 && argc < 2)
        {
            printf("Multiple active PWMWorker units found; specify the ID of the desired unit (use --list to show available units)\n");
            return 1;
        }
        
        // find the best match
        const char *target = argv[1];
        for (auto &h : hids)
        {
            // check for a fragment match to the ID
            if (StrStrIA(h.id.hwidStr.c_str(), target) != nullptr)
            {
                // if we already have another fragment match, this is ambiguous
                if (match != nullptr)
                {
                    printf("More than one device matched this hardware ID fragment (%s) - use a longer "
                           "fragment that uniquely identifies a single device\n", target);
                    return 1;
                }

                // remember the match
                match = &h;
            }
        }

        // make sure we found a match
        if (match == nullptr)
        {
            printf("No match to ID \"%s\" found - use --list to show available units\n", target);
            return 1;
        }
    }
    else
    {
        // exactly one unit found, no ID argument -> select the unit found
        match = &hids.front();
    }

    // open it
    std::unique_ptr<PinscapePico::PWMWorkerControlInterface> worker;
    if (!SUCCEEDED(match->Open(worker)))
    {
        printf("Error conecting to PWMWorker unit %s\n", match->id.hwidStr.c_str());
        return 1;
    }

    // read log reports until the user cancels
    printf("\x1B[7mPress Q to exit\x1B[0m");
    std::string pending;
    for (bool userCanceled = false ; !userCanceled ; )
    {
        // try reading a log message
        std::string text;
        uint16_t seq;
        if (SUCCEEDED(worker->ReadLog(text, seq, 100)))
        {
            // append to the pending buffer
            pending += text;

            // process full lines from the pending buffer
            const char *lineStart = pending.c_str();
            for (const char *p = lineStart ; *p != 0 ; ++p)
            {
                if (*p == '\n')
                {
                    printf("\x1B[0G\x1b[0K%.*s\n\x1B[7mPress Q to exit\x1B[0m", static_cast<int>(p - lineStart), lineStart);
                    lineStart = p + 1;
                }
            }

            if (lineStart != pending.c_str())
            {
                std::string theRest = lineStart;
                pending = theRest;
            }
        }

        // check for keyboard input
        if (_kbhit())
        {
            switch (_getch())
            {
            case 3: // Ctrl+C
            case 'Q':
            case 'q':
                // exit
                userCanceled = true;
                break;
            }
        }
    }

    // normal exit
    return 0;
}
