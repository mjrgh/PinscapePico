// Pinscape Pico Device interface
// Copyright 2024 Michael J Roberts / BSD-3-Clause license, 2025 / NO WARRANTY
//
// This module implements an API for interacting with the Pinscape
// Pico device via its USB control interfaces.  The API is designed
// for implementing programs like the Pinscape Pico Config Tool and
// other programs that automate Pinscape device configuration and
// control functions, and for programs (such as DOF) that access
// the Feedback Controller features.
//
// The Pinscape Pico device exposes several USB interfaces.  This
// API provides access to two of them:
//
// - A WinUsb vendor interface, which provides the Configuration
//   and Control functions.  This interface is designed for the
//   Pinscape Config Tool, and for any other applications that
//   need to configure the device.
// 
//   WinUsb is a native Windows device driver, so this interface
//   doesn't require the user to install any drivers; just plug
//   in the device and Windows will recognize this interface and
//   make it available to applications.  WinUsb by design only
//   allows one application to access the interface at a time,
//   which shouldn't be a hardship for Config Tool-like programs.
//   (WinUsb access doesn't lock out access to any of the OTHER
//   USB interfaces that the device exposes, so running the
//   Config Tool won't block DOF from accessing the device.)
// 
//   The vendor interface API also provides helpers for discovery
//   of Pico devices in their native "Boot Loader" mode, in which
//   the Pico emulates a USB thumb drive for the purpose of
//   installing new firmware into the Pico's flash memory.
//
//   See PinscapeVendorInterface.h for this interface.
// 
// - A Feedback Controller interface, which provides application
//   access to the feedback devices (lights, solenoids, etc)
//   attached to the Pinscape Pico's output ports.  This interface
//   is designed for use by DOF and other programs that generate
//   feedback effects.
// 
//   The Feedback Controller is a HID interface, which makes it
//   driverless and shareable (multiple applications can access
//   it concurrently).  That's why it's a separate interface
//   from the Configuration and Control interface.  The DOF-type
//   functions of the Feedback Controller interface are for use
//   by games and other UI-oriented programs, and the user is
//   likely to run more than one at a time, either because one
//   program launches another (e.g., PinballY launching VP),
//   or because the programs are taking turns in the foreground.
//   Allowing concurrent access to the DOF-type functions avoids
//   conflicts that can be difficult for users to troubleshoot.
// 
//   See FeedbackControllerInterface.h for this interface.
// 

#pragma once

#include <stdlib.h>
#include <string.h>
#include <tchar.h>
#include <memory>
#include <functional>
#include <list>
#include <string>
#include <Windows.h>
#include <winusb.h>
#include <usb.h>
#include "../USBProtocol/VendorIfcProtocol.h"
#include "../USBProtocol/FeedbackControllerProtocol.h"

// Short-hand names for the PinscapePico types
using PinscapeRequest = PinscapePico::VendorRequest;
using PinscapeResponse = PinscapePico::VendorResponse;
using FeedbackRequest = PinscapePico::FeedbackControllerRequest;
using FeedbackReport = PinscapePico::FeedbackControllerReport;

namespace PinscapePico
{
	// String of TCHAR/WCHAR
	using TSTRING = std::basic_string<TCHAR>;
	using WSTRING = std::basic_string<WCHAR>;

	// Pico hardware ID
	struct PicoHardwareId
	{
		PicoHardwareId() { memset(b, 0, sizeof(b)); }
		PicoHardwareId(const uint8_t src[8]) { memcpy(this->b, src, 8); }

		// Clear to all zeroes.  This serves as a null ID.  (There's
		// no documentation anywhere saying that all-zeroes is actually
		// a reserved ID that will never be used in a device, but it
		// seems incredibly unlikely that it would be, and contrary to
		// all industry conventions and common sense.)
		void Clear() { memset(b, 0, sizeof(b)); }

		// The 8 bytes of the ID.  Note that these are binary byte
		// values, each 0x00..0xFF - they're NOT printable ASCII or
		// anything like that.
		uint8_t b[8];

		// Get the string representation of the ID, as a series
		// of 16 hex digits.
		std::string ToString() const;

		// match against another hardware ID object
		bool operator ==(const PicoHardwareId &other) const { return memcmp(b, other.b, sizeof(b)) == 0; }
	};

	// Pinscape Pico device ID.  This is a collection of 
	// identifiers that can be used to select a device or display
	// device listings.
	struct DeviceID
	{
		// The Pico's hardware ID.  This is a universally unique 
		// 64-bit value that's assigned to each Pico at the factory
		// and burned into ROM.  This ID is immutable and unique for
		// each Pico, so it can be used to identify a physical Pico
		// across firmware updates, USB port changes, etc.
		PicoHardwareId hwid;

		// CPU type: 2040 -> RP2040, 2350 -> RP2350
		uint16_t cpuType = 0;

		// CPU version
		uint8_t cpuVersion = 0;

		// ROM version
		uint8_t romVersion = 0;

		// ROM version name, per the nomenclature used in the Pico SDK
		std::string romVersionName;

		// Pico SDK version string.  This gives the version of the
		// SDK used to build the firmware.  The firmware just passes
		// through the version string defined by the SDK headers, so
		// the format might vary at the whim of the Raspberry Pi
		// developers, but it's likely that this will always use the
		// stereotypical X.Y.Z (major.minor.patch) format favored by
		// software developers everywhere.
		std::string picoSDKVersion;

		// Tinyusb library version string.  Tinyusb is the official
		// USB API of the Pico SDK, but is a separate code base that's
		// versioned independently, so the Pico SDK version doesn't
		// necessary imply a particular Tinyusb version, thus the
		// need for separate version identification here.  This uses
		// the typical X.Y.Z format.
		std::string tinyusbVersion;

		// Compiler version string, in the form "CompilerName X.Y.Z".
		// This is the name and version of the compiler used to build
		// the firmware, which might be useful for diagnostics and
		// troubleshooting, to determine the provenance of a particular
		// build.  The current SDK toolchain is based on the GNU tools,
		// with compiler name GNUC.
		std::string compilerVersion;

		// Pinscape Pico Unit Number.  This is a small integer that
		// identifies the device locally, to distinguish it from
		// other Pinscape Pico devices on the same system.  The unit
		// number is assigned by the user in the JSON configuration.
		// It's usually set to 1 for the first unit in the system,
		// and sequentially from 2 for any additional units.  This
		// is the ID that DOF uses.
		int unitNum = -1;

		// LedWiz emulation unit mask.  This is a mask of the LedWiz
		// unit numbers that an LedWiz emulator DLL on the PC should
		// assign to virtual LedWiz units it creates to represent
		// the Pinscape Pico's output ports.  Each bit in the mask
		// enables the corresponding virtual unit number, where the
		// low-order bit corresponds to virtual unit #1, and bits
		// are assigned sequentially from there, until unit #16 at
		// bit 0x8000.
		//
		// Pinscape Pico doesn't implement the LedWiz's custom USB
		// HID protocol, so it can't be accessed directly from
		// software that works through the LedWiz HID interface.
		// However, the HID protocol was never intended to be the
		// application interface, since Groovy Game Gear never
		// documented it.  Instead, applications were always meant
		// to access the device through the C function-call API
		// implemented through the LEDWIZ.DLL library provided by
		// Groovy Game Gear.  That was was always the officially
		// designated public API.  That makes it possible for us
		// to implement LedWiz emulation purely through a custom
		// replacement for that DLL, without any need to replicate
		// the USB protocol.  A replacement DLL implementing
		// Pinscape Pico access (as well as access to genuine
		// LedWiz devices and other clone devices) is available at
		// https://github.com/mjrgh/lwcloneu2/
		// 
		// This LedWiz unit mask is a helper for the emulation DLL,
		// telling the DLL the desired unit numbers to assign to 
		// the virtual LedWiz units that the DLL creates to represent
		// the Pico, per the Pico's JSON configuration.
		// 
		// A single Pico might actually need multiple LedWiz unit
		// numbers, since a single LedWiz unit can only represent
		// 32 output ports; a Pico with more than 32 logical output
		// ports thus requires two or more virtual LedWiz units to
		// represent it through the LedWiz API.  The emulator should
		// assign unit numbers starting at the least significant bit
		// position in the mask containing a '1' bit, adding
		// sequentially higher numbered units as needed.
		int ledWizUnitMask = 0;

		// DOF MX Unit Number.  If MX ports are configured on the
		// device, this is the unit number that will be assigned to
		// the DOF virtual WS2812 LED Strip controller representing
		// this Pinscape Pico unit.  DOF reserves the unit number
		// range 30-39 for WS2812 controllers, so this should always
		// be in that set.  This is 0 if no MX ports are configured,
		// or -1 if the struct hasn't been filled in from device
		// data.
		int dofMXUnitNum = -1;

		// XInput interface Player Number.  This is the player index
		// assigned by the host to the Pinscape device's virtual XBox
		// controller interface.  If the device isn't configured to
		// emulate the XInput device, or it hasn't received its player
		// number assignment from the host, this is -1.  If valid,
		// this is a value from 0 to 3.  The Windows documentation
		// says that the Player Number is stable for at least the
		// duration of the USB connection.  This can be used to
		// figure out which XInput interface on the host side
		// corresponds to the Pinscape virtual device, when other
		// XInput devices are plugged in at the same time.
		int xinputPlayerIndex = -1;

		// Unit Name.  This is a short descriptive name assigned by 
		// the user in the JSON configuration, purely for display
		// purposes.  It's mostly for use in device listings, to
		// help the user keep track of which device is which when
		// multiple Pinscape Pico units are present.
		std::string unitName;

		// Build-target board name.  This is the internal symbol
		// used in the Pico SDK to identify the target board for
		// the firmware build.  This is only the TARGET board,
		// meaning the board that the firmware was configured for
		// during compilation.  This doesn't necessarily reflect
		// the "live" board type that the software is actually
		// running on, since there might be compatible clones for
		// any given board type that will successfully run code
		// that was nominally configured for another board.  For
		// example, this won't distinguish you whether the firmware
		// is running on an original Pico from Raspberry Pi or one
		// of the compatible clones made by Adafruit or Sparkfun.
		std::string targetBoardName;

		// Get a friendly version of the board name for display
		// purposes.  The board name in targetBoardName is an
		// internal identifier used in the SDK, designed for use
		// by the build software, so it's not necessarily in a
		// human-friendly display format.  This reformats the
		// name to make it friendlier for display.
		std::string FriendlyBoardName() const;
	};

	// MX port configuration.  A Pinscape MX port corresponds
	// directly to a DOF MX port, which addresses an entire
	// WS2812 light strip collectively as a single DOF port.
	// Pinscape lets the user store all of the LED layout
	// information on the Pico; DOF queries this from Pinscape
	// at the start of each DOF session, allowing automatic
	// DOF-side configuration without the need for the user to
	// edit any DOF XML files.  
	struct MXPortConfig
	{
		// MX port index.  This is the index of the port in the
		// collection of MX ports stored on the device, starting
		// at 0.  This is NOT a DOF port number.  It's purely
		// for identifying the elements of the device's MX port
		// list.
		int index = -1;

		// DOF LedWiz Equivalent association type.  Abstractly,
		// this tells DOF which device this port is bound to:
		// the main Pinscape Pico device, or an imaginary WS2811
		// controller that also happens to be implemented by
		// the same Pico.  Concretely, it simply tells DOF
		// which "directoutputconfigXX.ini" file to bind to the
		// port.  For the main Pinscape Pico interface, the XX
		// is the Pinscape Pico LedWiz-Equivalent unit number,
		// in the range 120-135 (corresponding to Pinscape Unit
		// Numbers 1-16).  For the WS2811 interface, XX is the
		// IDReport::dofMXUnitNum value from the device ID
		// report.
		//
		// The virtual WS2811 controller, if present, is NOT
		// a separate USB interface.  It's purely contained
		// within DOF; it's just an extra object that the
		// Pinscape Pico DOF driver creates to represent the
		// MX port collection.  And it's only exposed as a
		// separate LedWiz Equivalent object to satisfy user
		// expectations that MX ports are always bound to
		// controllers of type "WS2811" in the DOF Config
		// Tool setup.  The Pinscape DOF code can just as
		// well expose the ports through the main Pinscape
		// Pico interface.  Some users might find it more
		// trouble to set up a separate WS2811 controller,
		// while others might find it confusing to mix MX
		// ports and regular ports on the main Pinscape
		// device interface.  So we leave it up to the user.
		// Each port can be designated for either interface,
		// so this information is part of the port
		// configuration data.
		enum class LedWizEquivType
		{
			Invalid = 0,
			Pinscape = 1,		// Main Pinscape Pico device
			WS2811 = 2,			// Virtual WS2811 Controller device
		};
		LedWizEquivType ledWizEquiv = LedWizEquivType::Invalid;

		// DOF port number.  This is the nominal DOF port
		// number, starting at 1, where the MX port is bound.
		// This is within the interface given by ledWizEquiv.
		// In the directoutputconfigXX.ini files, this is the
		// column number of the table configuration rule that
		// DOF binds to the port.
		int dofPort = 0;

		// RGB data format.  This specifies the byte ordering
		// of the port's RGB data.  The host MUST use this
		// ordering in the SET MX PORTS command (which updates
		// the color setting on one or more LED strip ports).
		// This is typically set to the native byte ordering
		// of the underlying LEDs, which is GRB for standard
		// WS2812 light strips.  Pinscape requires the host to
		// use a format of Pinscape's choosing for the sake of
		// efficiency on the device side, so that the Pinscape
		// firmware program doesn't have to reorder bytes
		// between the host's preferred color format and the
		// native device format.  Since DOF is the primary
		// target client, and since DOF itself is already
		// designed to conform to the native device format,
		// we considered this requirement to impose no extra
		// cost on the host, so we take advantage of it for
		// the modest efficiency gain on the device side.
		enum class RGBFormat
		{
			Invalid = 0,
			RGB = 1,
			RBG = 2,
			GRB = 3,
			GBR = 4,
			BRG = 5,
			BGR = 6,
		};
		RGBFormat rgbFormat = RGBFormat::Invalid;

		// Width and height of the LED matrix, in pixels (LEDs).
		// Dof MX grids are rectangular, so the total number of
		// LEDs equals width*height.
		int width = 0;
		int height = 0;

		// Arrangement (grid pixel ordering).  At the protocol
		// level (SET MX PORTS), the LED pixels are addressed
		// as a simple linear array, reflecting that the typical
		// (and currently only) physical implementation uses
		// WS2812 LED strips, which likewise appear as linear
		// arrays at the logic level.  At an MX effects level,
		// though, DOF conceives of this logically linear LED
		// array being physically chopped up into segments and
		// arranged into a rectangular grid.  DOF rasterizes
		// 2D graphics onto this grid to generate its effects.
		// The Arrangement code specifies how the linear array
		// maps to rows and columns of the rectangular grid.
		//
		// To interpret the Arrangement code, think of the
		// first LED in the linear array as being placed at
		// the starting point implied by the arrangement, then
		// work across the first row (for LeftRightXxx and
		// RightLeftXxx codes) or column (for TopDownXxx and
		// BottomUpXxx codes), assigning each subsequent LED
		// in the linear array to the next slot.  At the end
		// of the first row or column, move to the next and
		// continue.  The "Alternate" codes mean that the
		// rows or columns alternate directions: so
		// LeftRightAlternateXxx means that the first row
		// is left to right, the second is right to left,
		// the third is left to right again, etc.  This is
		// useful when constructing grids out of WS2812-type
		// strips because it lets you minimize wire lengths
		// connecting adjacent rows by placing the DIN of
		// each row on the same side of the grid as the
		// DOUT of the prior row.
		enum class Arrangement
		{
			Invalid = 0,
			LeftRightTopDown = 1,
			LeftRightBottomUp = 2,
			RightLeftTopDown = 3,
			RightLeftBottomUp = 4,
			TopDownLeftRight = 5,
			TopDownRightLeft = 6,
			BottomUpLeftRight = 7,
			BottomUpRightLeft = 8,
			LeftRightAlternateTopDown = 9,
			LeftRightAlternateBottomUp = 10,
			RightLeftAlternateTopDown = 11,
			RightLeftAlternateBottomUp = 12,
			TopDownAlternateLeftRight = 13,
			TopDownAlternateRightLeft = 14,
			BottomUpAlternateLeftRight = 15,
			BottomUpAlternateRightLeft = 16,
		};
		Arrangement arrangement = Arrangement::Invalid;

		// Refresh time in milliseconds.  This indicates the
		// typical time between physical LED updates on the
		// Pico.  The host can use this as desired to throttle
		// the rate at which it sends USB updates to the Pico.
		// This is purely advisory; it's harmless for the host
		// to send updates at faster or slower rates.  This is
		// provided simply to help the host optimize its own
		// resource usage by pacing USB updates according to
		// how often the physical LEDs are updated.
		int refreshTime = 0;

		// Brightness adjustment, as a percentage, 0 to 100.
		// This is a global attenuation setting that the 
		// should apply to all LEDs on this port.  This is
		// another small bit of work (like color channel byte
		// order) that we offload to the host simply because
		// DOF has built-in code to handle it, and it slightly
		// improves efficiency on the Pico to handle it on the
		// host.  The point of the brightness adjustment is
		// simply to let the user correct for overly bright
		// LED arrays; many users prefer high-density WS2812
		// strips for the sake of fine pixel pitch, but don't
		// want the extreme brightness that so many LEDs
		// produce.
		int brightness = 100;

		// Fading curve.  This selects one of the built-in
		// DOF fading curves, OR a user-defined curve.
		//
		// User-defined curves are in the numeric range
		// 128-255.  The Pico assigns these numbers
		// sequentially from 128 at Pico reboot, so they're
		// stable between Pico reboots, but they have no
		// permanent meaning.
		enum class FadingCurve
		{
			Invalid = 0,
			Linear = 1,
			Linear0To224 = 2,
			Linear0To192 = 3,
			Linear0To160 = 4,
			Linear0To128 = 5,
			Linear0To96 = 6,
			Linear0To64 = 7,
			Linear0To32 = 8,
			Linear0To16 = 9,
			InvertedLinear = 10,
			SwissLizardLedCurve = 11,
			UserDefinedFirst = 128,
		};
		FadingCurve fadingCurve = FadingCurve::Invalid;
	};

	// Vendor Interface descriptor object.  The device enumerator returns a 
	// list of these objects representing the connected devices.  The object
	// can then be used to open a live USB connection to the physical device.
	class VendorInterface;
	class VendorInterfaceDesc
	{
		// Note that the vendor interface constructor is private, for use by 
		// the enumerator.  We let the enumerator access it by making the
		// vendor class a friend, and we let std::list's emplace() access it
		// via the private ctor key type that only friends can use.
		friend class VendorInterface;
		struct private_ctor_key_t {};

	public:
		// construct - called from the enumerator
		VendorInterfaceDesc(private_ctor_key_t, const WCHAR *path, size_t len, const WCHAR *deviceInstanceId) :
			path(path, len),
			deviceInstanceId(deviceInstanceId)
		{ }

		// the device's file system name as a string
		const WCHAR *Name() const { return path.c_str(); }

		// get the Win32 device instance ID for the underlying device
		const WCHAR *DeviceInstanceId() const { return deviceInstanceId.c_str(); }
		
		// get associated HID interfaces
		struct AssociatedHID
		{
			AssociatedHID(const WCHAR *path, USHORT usagePage, USHORT usage, 
				USHORT inputReportByteLength, USHORT outputReportByteLength,
				const WCHAR *inputReportStringUsage) :
				path(path), usagePage(usagePage), usage(usage), 
				inputReportByteLength(inputReportByteLength), outputReportByteLength(outputReportByteLength),
				inputReportStringUsage(inputReportStringUsage)
			{ }

			// device path
			std::wstring path;

			// interface usage identifiers
			USHORT usagePage;
			USHORT usage;

			// report sizes
			USHORT inputReportByteLength;
			USHORT outputReportByteLength;

			// Input report string usage.  If the IN report descriptor has a string
			// usage associated with its button caps, it will be reported here.  This
			// is useful for positively identifying certain HIDs, particularly Open
			// Pinball Device.
			std::wstring inputReportStringUsage;
		};
		HRESULT GetAssociatedHIDs(std::list<AssociatedHID> &hids) const;

		// get the device's file system path
		const WCHAR *Path() const { return path.c_str(); }

		// Find the CDC (virtual COM) port associated with this device.
		// The device sets up a CDC port for logging and command console
		// access.  Windows assigns the COM port number, and the device
		// itself has no way to control or query the port number, so we
		// provide this method to help applications find the associated
		// port number.
		// 
		// The COM port is returned as a "COMn" string that can be used
		// in many Windows system calls accepting COM port device names.
		// For CreateFile(), prepend "\\\\.\\" to the COMn string to
		// form the device path.
		bool GetCDCPort(TSTRING &name) const;

		// Open the path to get a live handle to a device
		HRESULT Open(VendorInterface* &device) const;
		HRESULT Open(std::unique_ptr<VendorInterface> &device) const;
		HRESULT Open(std::shared_ptr<VendorInterface> &device) const;

		// Get the VID/PID for the device
		HRESULT GetVIDPID(uint16_t &vid, uint16_t &pid);

	protected:
		// File system path to the device
		WSTRING path;

		// Device Instance ID.  This is a unique identifier for
		// the device that Windows assigns.  It serves as the device
		// identifier in some system APIs.
		WSTRING deviceInstanceId;
	};

	// IR command description, for transmission, and for identifying
	// a received command.  A command description represents a particular
	// button on a particular remote control device; it contains the
	// information that the firmware needs to recognize that button's
	// transmissions on the receiver, and to mimic the button's code
	// for transmission via the IR emitter.
	struct IRCommand
	{
		IRCommand() { }
		IRCommand(const IRCommand &c) :
			protocol(c.protocol), flags(c.flags), command(c.command) { }
		IRCommand(uint8_t protocol, uint8_t flags, uint64_t command) :
			protocol(protocol), flags(flags), command(command) { }

		// The code elements are defined by the Pinscape firmware's IR
		// subsystem.  Refer to ../firmware/IRRemote/IRCommand.h for
		// details on the meanings of these fields.  Most applications
		// consider the whole IR command structure to be opaque, since
		// an application can obtain any codes that it wants to recognize
		// or transmit by reading them from the receiver.  At that level,
		// an IRCommand structure amounts to an opaque unique identifier
		// for a particular button on a particular remote control.
		// Codes can be converted to and from strings
		uint8_t protocol = 0;     // IR protocol ID
		uint8_t flags = 0;        // protocol flags
		uint64_t command = 0;     // command code

		// test for equality
		bool operator ==(const IRCommand &c) const {
			return protocol == c.protocol && flags == c.flags && command == c.command ;
		}

		// Build the string representation in our universal format.  The
		// resulting string can be used as input to IRCommand::Parse().
		std::string ToString() const;

		// Parse a string from our universal format: xx.xx.xxxxxxxx, all 
		// hex digits, for the protocol ID, flags, and command code.  The
		// command code can range from 4 to 16 hex digits (for 16 to 64 
		// bits).  Returns true on success, false if the format is invalid.
		bool Parse(const char *str, size_t len);
		bool Parse(const char *str) { return Parse(str, strlen(str)); }
		bool Parse(const std::string &str) { return Parse(str.c_str()); }
	};

	// IR Command Received.  This extends an IRCommand with additional
	// information about the specific bit sequence received for an
	// individual command.
	struct IRCommandReceived : IRCommand
	{
		// Compare against another report for equality.  Two codes
		// match if they have the same protocol and command code.
		// Note that the flags don't have to match, since those
		// might vary during auto-repeats.  Even the "protocol
		// uses dittos" flag might vary, because we can't know if
		// the specific device uses dittos - even if its protocol
		// has a defined ditto format - until we see a ditto
		// actually used in an auto-repeat.
		bool operator==(const IRCommandReceived &other) const {
			return protocol == other.protocol && command == other.command;
		}

		uint64_t elapsedTime_us = 0;    // elapsed time since previous command, in microseconds

		bool proHasDittos = false;      // protocol uses dittos

		bool hasDitto = false;          // ditto bit is valid for this command
		bool ditto = false;             // ditto bit

		bool hasToggle = false;         // toggle bit is valid for this command
		bool toggle = false;            // toggle bit

		bool isAutoRepeat = false;      // code is an auto-repeat of the previous command, due to
										// the user holding down the button

		uint8_t posCode = POS_NULL;     // position code encoded in this transmission
		static const uint8_t POS_NULL   = 0;   // no position code present
		static const uint8_t POS_FIRST  = 1;   // first transmission for a new key press
		static const uint8_t POS_MIDDLE = 2;   // second+ transmission, for a key being held down
		static const uint8_t POS_LAST   = 3;   // last transmission for a key that was just released

		// command flags from the report; this might vary from the
		// protocol flags, since some protocol features can't be
		// sensed until a command is auto-repeated
		uint8_t cmdFlags = 0;
	};

}


