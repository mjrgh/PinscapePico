// Pinscape Pico - DOF MX interface
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//
// This module handles DOF "MX" configuration and runtime operations for
// addressable LED strips (WS2812 devices).
//
// "MX" is DOF's name for its addressable LED effects system, which displays
// animated lighting effects on linear LED strips and 2D LED pixel grids.
// DOF treats MX effects as a completely different kind of feedback output
// from the original LedWiz-like system, and as a result, it requires each
// device that supports LED strips to implement special code within DOF
// specifically for MX support.  DOF unfortunately doesn't have a way to
// layer MX effects onto its internal LedWiz-like device model, so a device
// like Pinscape that supports both LedWiz-like devices and LED strips has
// to implement two completely separate DOF drivers.  This is mostly
// historical; the initial MX implementation was a pet project by
// SwissLizard (DOF's original developer) to add support for his own WS2812
// controller project, and like most open-source projects, it was more of a
// hack for his own use than an intentional design.  No thought was given
// tto a common abstraction that would encompass both LED strips and scalar
// devices.  When other people came along and added their own WS2812
// controllers to DOF, they did what people usually do, which is to say,
// copy and paste.  So DOF now has a pretty extensive collection of WS2812
// drivers alongside its collection of LedWiz-like controllers.  It's a
// little late to fix it now, so Pinscape Pico works within the existing
// design, by providing both kinds of DOF drivers (LedWiz-like and MX).
//
// Traditionally, DOF required the user to hand-edit an XML file on the host
// (the DOF "cabinet config" file) to define the geometry of the LED grids
// and their mappings to physical WS2812 daisy chains.  Dude's Cab
// Controller invented the idea of storing the layout information on the
// device instead, and loading it into DOF during the device discovery phase
// at DOF startup.  Pinscape Pico does the same thing, which of course
// requires us to have a way to represent the configuration data.
// 

#pragma once

#include <stdlib.h>
#include <stdint.h>
#include <vector>
#include <list>
#include <unordered_map>
#include "Pinscape.h"
#include "JSON.h"
#include "../USBProtocol/VendorIfcProtocol.h"

// forwards/externals
class WS2812;

class DOFMX
{
public:
    // Configure MX devices
    static void Configure(JSONParser &json);

    // MX output port definition.  This represents one DOF MX port, which
    // correponds to a linear array of LEDs.  The port defines a mapping
    // from the linear LED array to a two-dimensional grid layout, which DOF
    // uses to map 2D dot matrix effects onto the LED array.
    struct Port
    {
        // Turn off all LEDs associated with the port
        void AllOff();

        // Set an LED's native value.  LEDs are numbered from 1.
        void SetNative(int led, uint32_t val);

        // Run periodic tasks
        void Task();
        
        // Invoke test mode on this port
        void VendorIfcTestMode(const PinscapePico::VendorRequest::Args::MXTest &args);

        // Test mode
        struct TestMode
        {
            // Is a test running?  We set this during the task handler when
            // a test mode mode other than NORMAL is set and a non-zero
            // color is set, so that we can detect later if we need to clear
            // the remnants of a test when the mode or color is set back
            // to normal operation.
            bool isRunning = false;

            // Current mode, as defined in the Request::Args::MXTest structure
            // in ../USBProtocol/VendorIfcProtocol.h.
            int mode = MODE_NORMAL;
            static const int MODE_NORMAL = 0;    // normal operation, no test in progress
            static const int MODE_ALL = 1;       // set all pixels to the specified color
            static const int MODE_PULSATE = 2;   // pulsate: fade between off and the specified color on a timer
            static const int MODE_SCAN = 3;      // scan: set one pixel at a time to the specified color, scanning
                                                 // the grid in order from left to right then top to bottom

            // color setting; setting all to zero disables test mode
            uint32_t color = 0;

            // next test mode update time
            uint64_t tUpdate = 0;

            // current scan mode position - X/Y coordinates in 2D grid,
            // and the corresponding index in the linear LED array
            int x = 0;
            int y = 0;
            int scanIndex = 0;
        };
        TestMode testMode;

        // Physical LED strip segment.  Each segment object defines a
        // contiguous range of LEDs on a physical device.
        //
        // This is an abstract base class that must be specialized for the
        // underlying physical device type.  At the moment, the only
        // concrete implementation is for WS2812 strips, but in principle
        // this could be extended to any collection of LEDs controlled
        // through a serial data signal.  For example, DMDs with serial
        // interfaces could also be supported, or LED arrays controlled
        // through shift-register PWM chips like TLC5940.
        class Segment
        {
        public:
            Segment(int nLeds) : nLeds(nLeds) { }

            // set the color value for an LED on this segment, numbered from 0
            virtual void SetNative(int led, uint32_t val) = 0;

            // turn off LEDs on this segment
            virtual void AllOff() = 0;

            // number of LEDs in this segment
            int nLeds;
        };

        // Null segment - a placeholder for LEDs that aren't physically connected
        class NullSegment : public Segment
        {
        public:
            NullSegment(int nLeds) : Segment(nLeds) { }
            virtual void SetNative(int led, uint32_t val) override { }
            virtual void AllOff() override { }
        };

        // WS2812 segment
        class WS2812Segment : public Segment
        {
        public:
            // Construction.  The configuration numbers LEDs starting at 1,
            // whereas the underlying WS2812 driver numbers them from 0, so
            // adjust the first LED number accordingly.
            WS2812Segment(WS2812 *dev, int firstLed, int nLeds) : Segment(nLeds), dev(dev), firstLed(firstLed - 1) { }

            virtual void SetNative(int led, uint32_t val) override;
            virtual void AllOff() override;

            // WS2812 light strip device containing this segment
            WS2812 *dev;

            // first LED in the segment, starting at 0
            int firstLed;
        };

        // DOF interface association.  This sets which DOF LedWizEquivalent
        // object the port is associated with.
        //
        // Note that we refer to the LED strip controller as "WS2811" rather than
        // WS2812 (the term we use everywhere else internally) because that's the
        // label used in the DOF Config Tool.  All of the WS281x devices are
        // identical at the protocol level.
        //
        // The enum uses the same integer values as the vendor interface protocol
        // so that it can be directly cast to a protocol byte.
        enum class DOFIfc
        {
            Main = PinscapePico::MXPortDesc::IFC_PINSCAPE,  // main Pinscape Pico device (LedWizEquivalent unit number 120-135)
            WS2811 = PinscapePico::MXPortDesc::IFC_WS2811,  // virtual WS2811 device (LedWizEquivalent unit number 30-39)
        };
        DOFIfc dofIfc = DOFIfc::Main;
        
        // construction
        Port(DOFIfc dofIfc,  int dofPort, int width, int height, int arrangement, int brightness, int fadingCurve);

        // DOF port number, starting at 1
        int dofPort = 0;

        // DOF color format, as defined in ../USB/FeedbackControllerProtocol.h
        // for RPT MX CONFIG.  This the native color format of the underlying
        // devices making up the segment list.
        //
        // Our interface requires the host to use the native RGB byte ordering
        // of the underlying device when sending RGB updates through the USB
        // protocol.  DOF is set up to do exactly that, so we take advantage
        // of that to eliminate the need to rearrange the RGB values from the
        // host to match the native device interface - DOF just sends us the
        // native format, so we can pass it through without any translation.
        // This saves a little work in handling the USB messages, but it
        // comes at a slight cost: ALL SEGMENTS IN A PORT MUST USE THE SAME
        // BYTE FORMAT.  At the moment, this condition is essentially always
        // met, because we only support one kind of physical device (WS2812)
        // in the segment list.  But if we ever wanted to support more
        // diverse device types, it might become more of an issue.  (To the
        // extent that anyone actually wants to mix different device types
        // on a single DOF MX port in a real setup, anyway.  I'm not sure
        // there's a good use case where that would happen even if more
        // device types were added.)  If we ever did want to relax this
        // restriction, it would be fairly easy: pick one format for DOF to
        // use, and set that here, then rewrite Segment::SetNative() to
        // translate from the DOF format to the native device format (and
        // rename SetNative() to something like SetFromDOF(), to indicate
        // that the value is in this possibly different DOF format).  The
        // simplest way to accomplish this might be to choose a fixed DOF
        // format, say RGB, and then have each device expose a SetRGB()
        // method that does its own translation to its native format.
        uint8_t dofColorFormat = 0;

        // Physical device refresh interval, in microseconds.  This is the
        // minimum of the refresh times of the individual devices making up
        // the port's segment list.  (It's the minimum because we assume
        // that the physical device interfaces run their refreshes
        // asynchronously: each device is separately updated at its own
        // refresh rate.  So the fastest device will update at its own rate
        // even if other devices in other segemtns are slower.)
        unsigned int refreshInterval_us = 0;

        // Width and height of the 2D grid, in LED pixels
        int width = 0;
        int height = 0;

        // Arrangement.  This defines the order of mapping from the linear
        // WS2812 daisy chains to the 2D grid.  Conceptually, all of the
        // physical daisy chain segments underlying the grid are concatenated
        // into a single 1D array of pixels, then these pixels are mapped in the
        // order defined in the arrangement to positions in the 2D grid.
        // The value is from the ID set defined in the feedback controller
        // protocol report for RPT_MX_CONFIG.
        // See ../USBProtocol/FeedbackControllerProtocol.h -> RPT_MX_CONFIG
        int arrangement = 0;

        // Arrangment translation function: transaltes an (x,y) coordinate in
        // the 2D grid to an LED index.
        std::function<int(int x, int y, int width, int height)> arrangementFunc{
            [](int x, int y, int width, int height) { return y*width + x; } };

        // Brightness adjustment, as a percentage, 0..100.  DOF applies this
        // globally to all LEDs in the grid after calculating the native effect
        // level.  This is a fixed level set at DOF startup; it doesn't change
        // dynamically at runtime.  Its purpose is simply to allow the user to
        // tone down an LED array that's too bright for comfort, without having
        // to edit the DOF effects definitions.
        int brightness = 100;

        // Fading curve ID.  The value is from the ID set defined in the feedback
        // controller protocol report for RPT_MX_CONFIG.
        // See ../USBProtocol/FeedbackControllerProtocol.h -> RPT_MX_CONFIG
        //
        // ID values 128-255 are reserved for user-defined curves, which are
        // references to elements of userDefinedCurves.
        int fadingCurveID = 0;

        // Segment list.  The segments are conceptually joined into a single
        // logical linear LED strip.
        std::list<Segment*> segments;

        // LED index.  This maps an LED number in the aggregate segment
        // list to the device and port number on the device, for fast
        // translation from global LED number to device address.
        struct LedIndexEntry
        {
            Segment *segment;    // segment containing the LED
            int ledNum;          // index within the segment of the LED

            void SetNative(uint32_t val) { if (segment != nullptr) segment->SetNative(ledNum, val); }
        };
        std::vector<LedIndexEntry> ledIndex;

        // build the LED index
        void BuildLedIndex();
    };

    // Configure an MX port to the given DOF interface and port number.
    // This reads a single port configuration object, and enrolls a port in
    // the MX ports list.  On success, returns the configuration index of
    // the new port, starting at 0; returns -1 on failure.
    static int ConfigurePort(
        const char *jsonLocus, const JSONParser::Value *val,
        Port::DOFIfc dofIfc, int dofPortNum);

    // Periodic tasks
    void Task();

    // Populate the reply to a vendor interface SUBCMD_MX_QUERY_CONFIG.
    // Returns the size of the reply data on success, 0 on failure.
    size_t VendorIfcQueryConfig(uint8_t *buf, size_t bufSize);

    // Invoke test mode on a port through the vendor interface
    void VendorIfcTestMode(const PinscapePico::VendorRequest::Args::MXTest &args);

    // Cancel test mode across all ports
    void VendorIfcCancelTestMode();

    // get the port at the given configuration index, or null if the index is invalid
    Port *GetPort(int configIndex) {
        return configIndex >= 0 && configIndex < static_cast<int>(ports.size()) ? &ports[configIndex] : nullptr;
    }

    // Output port list
    std::vector<Port> ports;
    
    // User-defined curves.  This can represent a REFERENCE to a curve
    // defined on the host side, in the host machine's DOF cabinet.xml
    // configuration file, or a DEFINTION of a curve.  In either case, the
    // curve has a name that's used to reference it from MX output
    // definitions.  For locally-defined curves, we also store the 256-byte
    // data point set defining the curve.
    struct UserDefinedCurve
    {
        UserDefinedCurve(const char *name, uint8_t id) :
            name(name), id(id), hasData(false) { }

        UserDefinedCurve(const char *name, uint8_t id, const uint8_t *data) :
            name(name), id(id), hasData(true) { memcpy(this->data, data, sizeof(this->data)); }

        // Name of the user-defined curve
        std::string name;

        // Protocol identifier.  This is a value assigned internally to
        // identify the curve in the Feedback Controller protocol.  The
        // protocol reserves ID range 128-255 for user-defined curves.  This
        // value isn't exposed to the user; it's purely for use in the
        // Feedabck Controller protcol to associate curves with MX output
        // port definitions.
        uint8_t id;
        
        // Is the curve data defined locally?  If true, data[] contains the
        // curve data set, which consists of 256 UINT8 values.  If false,
        // this is a reference to a named curve defined on the host side in
        // the user's DOF cabinet config XML file.
        bool hasData;

        // Curve data.  For a curve 
        uint8_t data[256];
    };

    // Turn off all MX ports on a given interface
    void AllOff(Port::DOFIfc ifc);

    // Set an LED's native color value.  LEDs are numbered from 1.
    void SetNative(int configIndex, int led, uint32_t val);

    // Curves in order of assigned IDs.  The IDs are assigned consecutively
    // from 128, so element [N] has ID N+128.
    std::vector<UserDefinedCurve> curvesById;

    // Curves by name
    std::unordered_map<std::string, UserDefinedCurve*> curvesByName;
};

// global singleton
extern DOFMX dofmx;

