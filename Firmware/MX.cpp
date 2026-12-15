// Pinscape Pico - DOF MX interface
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY

#include <stdlib.h>
#include <stdint.h>
#include <vector>
#include <unordered_map>
#include <string>
#include "Pinscape.h"
#include "Logger.h"
#include "Main.h"
#include "MX.h"
#include "JSON.h"
#include "Devices/LEDStrip/WS2812.h"

// global singleton
DOFMX dofmx;

// Arrangement name string -> enum map
struct ArrangementDesc
{
    // name key, for configuration file
    const char *name;
    
    // integer ID for the Feedback Controller protocol
    int id;

    // translate function: xlat(x, y, width, height) -> returns LED index
    std::function<int(int, int, int, int)> xlat;
};
static const ArrangementDesc arrangementDesc[] =
{
    // These must be in order of ID, starting at 0, with no gaps
    { "<undefined>",                     0, [](int x, int y, int width, int height) { return (y * width) + x; } },
    { "LeftRightTopDown",                1, [](int x, int y, int width, int height) { return (y * width) + x; } },
    { "LeftRightBottomUp",               2, [](int x, int y, int width, int height) { return ((height - 1 - y) * width) + x; } },
    { "RightLeftTopDown",                3, [](int x, int y, int width, int height) { return (y * width) + (width - 1 - x); } },
    { "RightLeftBottomUp",               4, [](int x, int y, int width, int height) { return ((height - 1 - y) * width) + (width - 1 - x); } },
    { "TopDownLeftRight",                5, [](int x, int y, int width, int height) { return x * height + y; } },
    { "TopDownRightLeft",                6, [](int x, int y, int width, int height) { return ((width - 1 - x) * height) + y; } },
    { "BottomUpLeftRight",               7, [](int x, int y, int width, int height) { return (x * height) + (height - 1 - y); } },
    { "BottomUpRightLeft",               8, [](int x, int y, int width, int height) { return ((width - 1 - x) * height) + (height - 1 - y); } },
    { "LeftRightAlternateTopDown",       9, [](int x, int y, int width, int height) { return (width * y) + ((y & 1) == 0 ? x : (width - 1 - x)); } },
    { "LeftRightAlternateBottomUp",     10, [](int x, int y, int width, int height) { return (width * (height - 1 - y)) + (((height - 1 - y) & 1) == 0 ? x : (width - 1 - x)); } },
    { "RightLeftAlternateTopDown",      11, [](int x, int y, int width, int height) { return (width * y) + ((y & 1) == 1 ? x : (width - 1 - x)); } },
    { "RightLeftAlternateBottomUp",     12, [](int x, int y, int width, int height) { return (width * (height - 1 - y)) + (((height - 1 - y) & 1) == 1 ? x : (width - 1 - x)); } },
    { "TopDownAlternateLeftRight",      13, [](int x, int y, int width, int height) { return (height * x) + ((x & 1) == 0 ? y : (height - 1 - y)); } },
    { "TopDownAlternateRightLeft",      14, [](int x, int y, int width, int height) { return (height * (width - 1 - x)) + ((x & 1) == 1 ? y : (height - 1 - y)); } },
    { "BottomUpAlternateLeftRight",     15, [](int x, int y, int width, int height) { return (height * x) + ((x & 1) == 1 ? y : (height - 1 - y)); } },
    { "BottomUpAlternateRightLeft",     16, [](int x, int y, int width, int height) { return (height * (width - 1 - x)) + ((x & 1) == 0 ? y : (height - 1 - y)); } },
};

static const std::unordered_map<std::string, int> *GetArrangementMap()
{
    static std::unordered_map<std::string, int> *map = nullptr;
    if (map == nullptr)
    {
        map = new std::unordered_map<std::string, int>();
        for (const auto &ad : arrangementDesc)
        {
            if (ad.id != 0)
                map->emplace(ad.name, ad.id);
        }
    }
    return map;
}

// Fading curve IDs -> protocol identifier map
static const std::unordered_map<std::string, int> fadingCurveNames = {
    { "Linear", 1 },
    { "Linear0To224", 2 },
    { "Linear0To192", 3 },
    { "Linear0To160", 4 },
    { "Linear0To128", 5 },
    { "Linear0To96", 6 },
    { "Linear0To64", 7 },
    { "Linear0To32", 8 },
    { "Linear0To16", 9 },
    { "InvertedLinear", 10 },
    { "SwissLizardsLedCurve", 11 },
};

// MX configuration
//
// mx: {
//   dofUnitNum: 30,          // DOF LecWiz-equivalent unit number; must be 30-39, and
//                            //   unique within the cabinet.  Use 30 if you have no
//                            //   other WS2812 devices.  Use this device number in
//                            //   your DOF Config Tool setup to configure the ports.
//   outputs: [
//     // DOF unit 30, output port #1
//     {
//       width: 20,           // width in LED pixels of this display grid
//       height: 10,          // height in LED pixels of this display grid
//       order: "LeftRightTopDown",   // mapping from LED strip segments to the grid
//       brightness: 100,     // brightness adjustment, percentage, 0-100, default 100
//       fade: "Linear",      // fading curve name, default Linear
//       segments: [          // segments - can be a single object, or an array of objects
//          {
//            type: "ws2812", // device type; "ws2812" is the only current option
//            strip: 1,       // configuration index of the WS2812 strip for this segment
//            firstLed: 1,    // LED number on the strip of the first LED in this segment, starting at 1
//            nLeds: 200,     // number of contiguous LEDs in this segment
//       ],
//     },
//
//     // Output port #4 (note that DOF treats MX ports as RGB, so each
//     // port takes up three slots in the port numbering)
//     {
//        ...
//     },
//
//     // Output port #7
//     {
//        ...
//     }
//   ],
// }
//
void DOFMX::Configure(JSONParser &json)
{
    // check for an MX configuration
    if (auto *val = json.Get("mx"); !val->IsUndefined())
    {
        // parse the DOF MX unit number
        int unitNum = val->Get("dofUnitNum")->Int(-1);
        char dofEquiv[64];
        if (unitNum >= 30 && unitNum <= 39)
        {
            // it's in DOF's reserved range for WS2811 controllers, so it will look to
            // the DOF Config Tool like a WS2811 LED Strip controller
            snprintf(dofEquiv, sizeof(dofEquiv), " (DOF Config Tool WS2811 #%d)", unitNum - 30 + 1);
        }
        else if (unitNum < 1 || unitNum > 255)
        {
            Log(LOG_ERROR, "MX config: dofUnitNum missing or invalid; must be 1 to 255\n");
            return;
        }
        else
        {
            // out of range for normal DOF Config Tool conventions - allow it, but show a warning
            Log(LOG_WARNING, "MX config: dofUnitNum %d is out of normal range for DOF Config Tool compatibility; should be 30-39\n", unitNum);
            dofEquiv[0] = '\0';
        }

        // set the MX unit number in the main configuration
        unitID.dofMXUnitNum = unitNum;

        // read the MX output ports
        bool ok = true;
        int nextPortNum = 1;
        int nPorts = 0;
        val->Get("outputs")->ForEach([&json, &ok, &nextPortNum, &nPorts](int iLed, const JSONParser::Value *portVal)
        {
            // configure this port
            char locus[64];
            snprintf(locus, sizeof(locus), "MX config: DOF WS2811 controller port %d", iLed);
            if (ConfigurePort(locus, portVal, Port::DOFIfc::WS2811, nextPortNum) < 0)
                ok = false;

            // count the port
            nPorts += 1;

            // Advance to the next nominal DOF port number.  DOF classifies
            // MX ports as RGB outputs, so each port consumes three slots in
            // the port numbering.  (DOF doesn't actually use the other two
            // ports for anything - it's just a convention, probably for the
            // sake of consistency with scalar RGB ports.)
            nextPortNum += 3;
            
        }, true);

        // log confirmation
        Log(LOG_CONFIG, "MX config: DOF virtual WS2811 device configured at DOF unit %d%s, %d ports\n", unitNum, dofEquiv, nPorts);
    }
}

// Configure a port
int DOFMX::ConfigurePort(const char *jsonLocus, const JSONParser::Value *portVal, Port::DOFIfc ifc, int dofPortNum)
{
    // presume success
    bool ok = true;
    
    // get the basic scalar elements
    int width = portVal->Get("width")->Int(0);
    int height = portVal->Get("height")->Int(0);
    int brightness = portVal->Get("brightness")->Int(100);
    std::string order = portVal->Get("order")->String();
    std::string fade = portVal->Get("fade")->String("Linear");

    // validate the settings
    if (width <= 0 || height <= 0)
    {
        Log(LOG_ERROR, "%s: width/height must be greater than zero\n", jsonLocus);
        ok = false;
    }
    if (brightness < 0 || brightness > 100)
    {
        Log(LOG_WARNING, "%s: brightness is out of range, must be 0 to 100; using default 100", jsonLocus);
        brightness = 100;
    }

    int arrangement = 1;
    auto *arrangementMap = GetArrangementMap();
    if (auto it = arrangementMap->find(order); it != arrangementMap->end())
        arrangement = it->second;
    else
    {
        Log(LOG_ERROR, "%s: order is invalid\n", jsonLocus);
        ok = false;
    }

    int fadeID = 1;
    if (auto it = fadingCurveNames.find(fade); it != fadingCurveNames.end())
        fadeID = it->second;
    else
    {
        Log(LOG_ERROR, "%s: fade is invalid\n", jsonLocus);
        ok = false;
    }

    // create the output ports entry
    auto &port = dofmx.ports.emplace_back(ifc, dofPortNum, width, height, arrangement, brightness, fadeID);
    
    // parse the segment list, which can be a single object or an array of objects
    int totalLeds = 0;
    portVal->Get("segments")->ForEach([jsonLocus, &ok, &port, &totalLeds](int iSeg, const JSONParser::Value *segVal)
    {
        // get the common fields - device type and LED count
        std::string devType = segVal->Get("type")->String();
        int nLeds = segVal->Get("nLeds")->Int(-1);

        // the rest depends on device type
        if (devType == "ws2812" || devType == "")
        {
            // WS2812 LED strip
            
            // get the elements
            int stripNum = segVal->Get("strip")->Int(-1);
            int firstLed = segVal->Get("firstLed")->Int(-1);
            
            // validate
            WS2812 *dev = WS2812::GetStrip(stripNum);
            if (dev == nullptr)
            {
                Log(LOG_ERROR, "%s: segments[%d]: 'strip' number is missing, invalid, or this strip is not configured\n",
                    jsonLocus, iSeg);
                ok = false;
            }
            if (firstLed < 1 || (dev != nullptr && firstLed > dev->GetNumLeds()))
            {
                Log(LOG_ERROR, "%s: segments[%d]: firstLed is out of range, must be 1 to %d (number of LEDs on strip)\n",
                    jsonLocus, iSeg, dev != nullptr ? dev->GetNumLeds() : 0);
                ok = false;
            }
            if (nLeds >= 1 && (dev != nullptr && firstLed + nLeds - 1 > dev->GetNumLeds()))
            {
                Log(LOG_ERROR, "%s: segments[%d]: nLeds is out of range, must be 1 to %d (number of LEDs on strip after firstLed)\n",
                    jsonLocus, iSeg, dev != nullptr ? dev->GetNumLeds() - firstLed + 1 : 0);
                ok = false;
            }

            // if the color format hasn't been defined, use this segment's
            // native format; otherwise, we must match the existing format
            if (port.dofColorFormat == 0)
            {
                // no format defined yet - adopt this format
                port.dofColorFormat = dev->GetDOFMXColorFormat();
            }
            else if (port.dofColorFormat != dev->GetDOFMXColorFormat())
            {
                Log(LOG_ERROR, "%s: segments[%d]: this segment doesn't match the color format of previous segments; "
                    "segments with different color formats cannot be combined in a single DOF port\n", jsonLocus);
                ok = false;
            }

            // if successful, add it to the segment list
            if (ok)
            {
                // set the overall port refresh rate to the fastest device refresh rate
                int refreshInterval = dev->GetRefreshInterval_us() / 1000;
                if (port.segments.size() == 0 || refreshInterval < port.refreshInterval_us)
                    port.refreshInterval_us = refreshInterval;

                // add the segment list entry
                port.segments.emplace_back(new Port::WS2812Segment(dev, firstLed, nLeds));
                totalLeds += nLeds;
            }
        }
        else if (devType == "null")
        {
            // Null segment; placeholder for LEDs that aren't physically implemented
            port.segments.emplace_back(new Port::NullSegment(nLeds));
        }
        else
        {
            // invalid device type
            Log(LOG_ERROR, "%s: segments[%d]: invalid device type \"%s\"; valid types are: \"ws2812\" (default)\n",
                jsonLocus, iSeg, devType.c_str());
        }

    }, true);

    // If there's no color format assigned, all segments must be virtual,
    // so assign a default format.  Given that none of the segments care
    // about format, the format we pick doesn't matter, so let's use the
    // canonical RGB.
    if (port.dofColorFormat == 0)
        port.dofColorFormat = 1;

    // make sure that the segments match the width x height layout
    if (ok && totalLeds != width * height)
    {
        Log(LOG_ERROR, "%s: the total number of LEDs in all segments is %d, which doesn't match width x height (%d x %d = %d)\n",
            jsonLocus, totalLeds, width, height, width*height);
        ok = false;
    }

    // build the segment index
    port.BuildLedIndex();

    if (ok)
    {
        char devName[64];
        Log(LOG_CONFIG, "%s: MX port %s, %dx%d (%d LEDs)\n",
            jsonLocus, ok ? "configured OK" : "not configured (see error reports above)",
            port.width, port.height, port.width * port.height);
    }

    // return the result
    return ok ? dofmx.ports.size() - 1 : -1;
}

// Set an LED's color value
void DOFMX::SetNative(int configIndex, int led, uint32_t val)
{
    if (configIndex >= 0 && static_cast<size_t>(configIndex) < ports.size())
        ports[configIndex].SetNative(led, val);
}

// Turn off all MX ports
void DOFMX::AllOff(Port::DOFIfc ifc)
{
    for (auto &port : ports)
    {
        if (port.dofIfc == ifc)
            port.AllOff();
    }
}

// populate a vendor interface configuration query (SMBCMD_MX_QUERY_CONFIG)
size_t DOFMX::VendorIfcQueryConfig(uint8_t *buf, size_t bufSize)
{
    // figure the size required WS2812DescList + one WS2812Desc per device
    using Header = PinscapePico::MXPortDescList;
    using Desc = PinscapePico::MXPortDesc;
    size_t nPorts = static_cast<int>(ports.size());
    size_t replySize = sizeof(Header) + (nPorts * sizeof(Desc));

    // make sure there's room; if not, return 0 to indicate failure
    if (replySize > bufSize)
        return 0;

    // zero the buffer, to set predictable defaults for fields we don't explicitly set
    memset(buf, 0, replySize);

    // build the header
    Header *hdr = reinterpret_cast<Header*>(buf);
    hdr->cb = sizeof(Header);
    hdr->cbDesc = sizeof(Desc);
    hdr->numDescs = nPorts;

    // populate the port descriptors
    Desc *pdesc = reinterpret_cast<Desc*>(hdr + 1);
    for (const auto &p : ports)
    {
        pdesc->dofIfc = static_cast<uint8_t>(p.dofIfc);
        pdesc->dofPort = p.dofPort;
        pdesc->width = p.width;
        pdesc->height = p.height;
        pdesc->dofColorFormat = p.dofColorFormat;
        pdesc->dofArrangement = static_cast<uint8_t>(p.arrangement);
        pdesc->fadingCurveID = static_cast<uint8_t>(p.fadingCurveID);
        pdesc->brightness = static_cast<uint8_t>(p.brightness);
        pdesc->refreshTime = static_cast<uint8_t>(std::min(p.refreshInterval_us / 1000U, 255U));
        
        ++pdesc;
    }

    // success - return the populated size
    return replySize;
}

void DOFMX::VendorIfcTestMode(const PinscapePico::VendorRequest::Args::MXTest &args)
{
    if (args.configIndex < ports.size())
        ports[args.configIndex].VendorIfcTestMode(args);
}

void DOFMX::VendorIfcCancelTestMode()
{
    // set up a CANCEL TEST request
    PinscapePico::VendorRequest::Args::MXTest args;
    args.mode = 0;
    args.r = 0;
    args.g = 0;
    args.b = 0;

    // deliver to all ports
    for (auto &port : ports)
        port.VendorIfcTestMode(args);
}

void DOFMX::Task()
{
    // run port tasks
    for (auto &p : ports)
        p.Task();
}

// ----------------------------------------------------------------------------
//
// Ports
//

DOFMX::Port::Port(DOFIfc dofIfc,  int dofPort, int width, int height, int arrangement, int brightness, int fadingCurve) :
    dofIfc(dofIfc), dofPort(dofPort), width(width), height(height), arrangement(arrangement),
    fadingCurveID(fadingCurve), brightness(brightness)
{
    if (arrangement > 0 && arrangement < _countof(arrangementDesc))
        arrangementFunc = arrangementDesc[arrangement].xlat;
}

// Turn off all LEDs on a port
void DOFMX::Port::AllOff()
{
    for (const auto &seg : segments)
        seg->AllOff();
}

// Set an LED to a color value in the underlying device's native format.
// Ignores updates when Test Mode is active.
void DOFMX::Port::SetNative(int led, uint32_t val)
{
    if (led >= 1 && static_cast<size_t>(led) <= ledIndex.size() && !testMode.isRunning)
        ledIndex[led - 1].SetNative(val);
}

// build the LED index
void DOFMX::Port::BuildLedIndex()
{
    // allocate the index
    int n = width * height;
    ledIndex.resize(n);

    // populate the index from the segment list
    int i = 0;
    for (auto &seg : segments)
    {
        if (seg != nullptr)
        {
            for (int j = 0 ; j < seg->nLeds && i < n ; ++j, ++i)
                ledIndex[i] = { seg, j };
        }
    }
}

void DOFMX::Port::VendorIfcTestMode(const PinscapePico::VendorRequest::Args::MXTest &args)
{
    // translate the color to native format
    switch (dofColorFormat)
    {
    case 1:
        // RGB
        testMode.color = (args.r << 24) | (args.g << 16) | (args.b << 8);
        break;

    case 2:
        // RBG
        testMode.color = (args.r << 24) | (args.b << 16) | (args.g << 8);
        break;

    case 3:
        // GRB
        testMode.color = (args.g << 24) | (args.r << 16) | (args.b << 8);
        break;

    case 4:
        // GBR
        testMode.color = (args.g << 24) | (args.b << 16) | (args.r << 8);
        break;

    case 5:
        // BRG
        testMode.color = (args.b << 24) | (args.r << 16) | (args.g << 8);
        break;

    case 6:
        // BGR
        testMode.color = (args.b << 24) | (args.g << 16) | (args.r << 8);
        break;
    }

    // initialize the mode
    switch (args.mode)
    {
    case TestMode::MODE_ALL:
        // set all ports to the RGB color setting
        for (auto &led : ledIndex)
            led.SetNative(testMode.color);
        break;

    case TestMode::MODE_SCAN:
        // if we're not already in scan mode, reset the starting point
        // to upper left and turn off all LEDs
        if (testMode.mode != TestMode::MODE_SCAN || !testMode.isRunning)
        {
            testMode.x = testMode.y = 0;
            AllOff();
        }
        break;
    }

    // set the new mode
    testMode.mode = args.mode;
}

// Periodic port tasks
void DOFMX::Port::Task()
{
    // check for test mode
    if (testMode.color == 0 || testMode.mode == TestMode::MODE_NORMAL)
    {
        // if a test was previously running, clear its LED settings
        if (testMode.isRunning)
        {
            testMode.isRunning = false;
            AllOff();
        }

        // we're done for this task interval
        return;
    }

    // check if it's time for an update
    uint64_t now = time_us_64();
    if (now < testMode.tUpdate)
        return;

    // update based on the mode
    switch (testMode.mode)
    {
    case TestMode::MODE_PULSATE:
        // pulsate mode
        {
            // Figure a ramp for a 2.097152-second fade in/out cycle.
            // (2.0197152 seconds = 20197152 us = 2^21 us - it's a nice
            // round power of two that's close to 2 seconds, so we can
            // take the modulo with a bitwise AND.  This is equivalent
            // to (dt % 20197152).  For simplicity, our 2-second cycle
            // starts at the Pico's last boot time.
            uint32_t dt = static_cast<uint32_t>(time_us_64() & 0x1FFFFFULL);
            uint32_t c0 = ((testMode.color >> 24) & 0xff);
            uint32_t c1 = ((testMode.color >> 16) & 0xff);
            uint32_t c2 = ((testMode.color >> 8) & 0xff);
            uint32_t numerator = (dt < 0x100000UL ? dt : 0x1FFFFF - dt);
            c0 = (c0 * numerator) / 0x0FFFFF;
            c1 = (c1 * numerator) / 0x0FFFFF;
            c2 = (c2 * numerator) / 0x0FFFFF;
            uint32_t color = (c0 << 24) | (c1 << 16) | (c2 << 8);
            
            // now set all LEDs to this color
            for (auto &led : ledIndex)
                led.SetNative(color);

            // wait for 16ms between updates; this will give us reasonably
            // smooth fades without excessive CPU load
            testMode.tUpdate = now + 16000;
        }
        break;

    case TestMode::MODE_SCAN:
        // turn off the LED at the current location
        ledIndex[testMode.scanIndex].SetNative(0x00000000);
        
        // advance the X coordinate, wrapping at the end of the row
        if (++testMode.x >= width)
        {
            // wrap and advance the Y coordinate, wrapping at the bottom
            testMode.x = 0;
            if (++testMode.y >= height)
                testMode.y = 0;
        }

        // Translate the X/Y position to the linear pixel array
        testMode.scanIndex = arrangementFunc(testMode.x, testMode.y, width, height);

        // update the lED at the new scan position
        ledIndex[testMode.scanIndex].SetNative(testMode.color);

        // set the next update time - keep the rate slow enough to follow
        // the moving pixel visually
        testMode.tUpdate = now + 200000;
        break;
    }

    // test mode is in progress
    testMode.isRunning = true;
}


// ----------------------------------------------------------------------------
//
// WS2812 segments
//

void DOFMX::Port::WS2812Segment::SetNative(int led, uint32_t val)
{
    dev->SetNative(firstLed + led, val);
}

void DOFMX::Port::WS2812Segment::AllOff()
{
    for (int led = firstLed, i = 0 ; i < nLeds ; ++i, ++led)
        dev->SetNative(led, 0x00000000);
}

