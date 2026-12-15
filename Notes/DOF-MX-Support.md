# DOF MX Support in Pinscape Pico - WS2812 LED Strips

Starting with version 1.0.4, Pinscape Pico includes support for WS2812
addressable LED strips.  These are popular pin cab toys that DOF can
use to display animated lighting effects.  DOF refers to these as "MX"
devices.



## DOF support

Pinscape's WS2812 support requires a DOF update, to a version from
December 2026 or later.

Once you update DOF to a compatible version, Pinscape WS2812 support
is completely plug-and-play.

### No XML editing required

Traditionally, adding a WS2812 device to DOF required hand-editing
DOF's XML configuration files.  That's not necessary with Pinscape.
Instead, you enter your LED strip geometry information in the Pinscape
JSON configuration.  DOF reads the setup data from Pinscape
automatically at the start of each session, so you don't have to do
any configuration on the DOF side.


## Physical wiring

Pinscape drives WS2812 strips through GPIO ports.  Any GPIO port
can be used as a WS2812 output.  Each strip (or daisy chain of strips)
requires one GPIO port.

However, you can't generally connect a Pico GPIO port **directly** to
a WS2812 strip.  The problem is that a WS2812 requires 5V logic input,
and Pico GPIO ports only output 3.3V.  The 3.3V signal is too weak for
most WS2812 chips to read reliably.

Fortunately, there's an easy solution, which is an IC chip called
74HCT125.  It's cheap and readily available, and it comes in a
DIY-friendly through-hole DIP version, SN74AHCT125N.  The DIP version
is easy to solder by hand or use on a breadboard.  The only other
part you need besides the chip is a common 0.1uF ceramic disk
capacitor.  You can find the chip and capacitors at Amazon, eBay, etc.
Note that 74xx125 chips come in a bunch of variants with very similar-looking
names, but some of them have important differences that make them unsuitable
for this particular application, so be sure to match the name SN74AHCT125N exactly.

<img src="../GUIConfigTool/Help/WS2812-wiring.png">

Each 74HCT125 chip has four independent voltage-shifter circuits, so
one chip can handle four GPIO-to-WS2812 connections.  Connect the
second input/output pair to the 2A/2Y pins, and so on for the third
and fourth connections.  If you need even more GPIO connections, just
add a second chip for four more ports.


### Connecting multiple strips

You can control multiple WS2812 strips from a single Pico GPIO,
by connecting the strips together in a daisy chain.  Connect one
strip's DOUT pin to the next strip's DIN pin.   As far as the Pico
is concerned, the whole daisy chain constitutes a single LED strip
with just one GPIO connection, which goes to the first strip's
DIN pin.

In theory, you can connect any number of strips together this way.
However, WS2812 is a serial protocol, so every LED you add to the
daisy chain increases the total time it takes to refresh the strip on
each update cycle.  The protocol takes 30us per LED to transmit, so if
you want to keep the refresh rate at 60 Hz or higher (for smooth fades
and animations), you're limited to about 500 LEDs per daisy chain.

If you need more than 500 LEDs, then, you should start a new chain.
Pinscape allows you to set up as many chains as you want, but of
course, each daisy chain requires a separate Pico GPIO port, so you
have to balance update speed against the Pico's limited number of GPIO
ports.  The ideal arrangement is to build out each chain to about
500 LEDs, so that you keep the refresh timing above 60 Hz, while
using as few GPIO ports as possible.



## JSON Configuration

Configuring LED strips on your Pico consists of two steps, analogous
to how you set up regular feedback devices like motors and solenoids.

* First, configure the WS2812 hardware, to tell Pinscape about your physical
WS2812 strips.  This is similar to setting up other types of external
chips and devices; it involves adding a JSON entry under the top-level `ws2812:[]`
array, where you list all of your WS2812 strips.

* Second, configure the DOF MX output ports, to tell Pinscape how you want
DOF to see your WS2812 devices.  This is just like setting up regular
DOF ports in the `outputs:[]` section

### WS2812 hardware configuration

The <tt>ws2812:[&nbsp;]</tt> section in the JSON file sets up the
physical LED strips.  Here, you specify the GPIO port that controls
each strip, how many LEDs are on the strip, and other details about
the protocol.

Each element of the <tt>ws2812</tt> array is an object with the
following properties:

* <b>din:</b>  The GPIO port number connected to the LED strip's DIN pin.

* <b>nLeds:</b>  The number of LEDs on the strip.

There are some additional properties you can specify if you have
non-standard WS2812 strips (with unusual bit rates or formats), but
these aren't needed in most cases.  The details are in the [JSON Config Reference](../GUIConfigTool/Help/JSONConfigRef.htm).

```
ws2812: [
   { din: 16, nLeds, 1 },    // on-board NeoPixel (some third-party Pico clones)
   { din: 8, nLeds: 100 },   // 100-LED strip on GPIO 8
   { din: 9, nLeds: 160 },   // 160-LED strip on GPIO 9
],
```

Pinscape thinks of each element of the `ws2812:[]` array as a "strip".
You refer to these in the output ports configuration (and other
places) using "strip numbers", which are just indices in the
`ws2812:[]` array.  The first item in the list is `strip: 0`, the second
is `strip: 1`, and so on.


### On-board NeoPixels (Pico clones)

Many of the third-party Pico clones feature on-board "NeoPixel"
RGB LEDs.  Those are actually WS2812 devices, so as far as Pinscape
is concerned, you can configure them like a very short WS2812 strip
that has only one LED.

On the clones that feature these, they're usually connected internally
to GPIO 16 (but not always, so check your device's documentation).  If
you're using a clone with a NeoPixel on GPIO 16, you can configure it
as shown in the first line above, with `{ din: 16, nLeds: 1 }`.

You could use an on-board NeoPixel as a DOF output device.  But the
job they're really perfect for is the Pinscape RGB status indicator:

```
rgbStatusLight: {
  red: { type: "ws2812", strip: 0, port: "1R" },
  green: { type: "ws2812", strip: 0, port: "1G" },
  blue: { type: "ws2812", strip: 0, port: "1B" },
},
```


## DOF Config Tool setup

There are two options for how you set up your Pinscape WS2812 strips
with the DOF Config Tool.  You choose which one when you set up your
Pinscape JSON configuration.

* <b>As a separate "WS2811 controller":</b>  If you want to set up
your Pico so that DOF thinks about the LED strips as belonging
to a completely separate, dedicated WS2811 controller, you set
up a top-level <tt>mx:{}</tt> object in the JSON configuration,
and you list the DOF outputs there.  You don't actually need a
second Pico in this case - the "separate" controller is purely
virtual, just something that DOF thinks is there, but it's still
just the one Pico acting as both a Pinscape unit and a DOF WS2811
controller device.

* <b>As part of your Pinscape Pico unit:</b>  If you want all
of your outputs - LED strips as well as shaker motors, solenoids,
etc - to appear in the DOF Config Tool under a single unified
Pinscape Pico unit, simply add your MX outputs to the <tt>outputs:[]</tt>
section in the JSON configuration, using an <tt>mx:{}</tt> specification
for each MX port.

It's completely up to you which approach to use.  The first,
where you create a separate, virtual DOF "WS2811 controller", is
probably the one that will align most readily with all of the existing
DOF MX tutorials and guides.  Up until now, DOF has always treated
LED strip controllers as dedicated, single-purpose USB device, which
is why DOF has this whole separate "WS2811 controller" category
for them.  If you go this route, it won't affect your USB setup;
the additional "WS2811 controller" is a pure fiction that only
DOF will see.  But it keeps DOF's view of the devices consistent
with how many of the tutorials describe things.

The second approach, where everything is unified under the single
Pinscape Pico interface in DOF, seems a lot simpler to me, so that's
the approach I'd use.  As far as DOF is concerned, you'll still just
have a single Pinscape Pico device in your DOF Config Tool list.
It will just have some additional output ports that are connected
on the Pico to the LED strips, and which you can assign to MX effects
in the DOF Config Tool port setup.


### LED Strips, DOF MX Ports, and Segments

In DOF, an "MX Port" corresponds to a single rectangular grid of
LEDs, where DOF will display a selected set of effects.

Pinscape lets you map your physical WS2812 strips to DOF MX ports
just about any way you like.  Pinscape's approach is to think about
a DOF MX Port as a collection of one or more "segments".  A segment
is simply a contiguous section of an LED strip, specified with the
starting LED number and the number of consecutive LEDs to include.
When you set up each MX port in the JSON configuration, you list
all of the segments you want to include in that port.  This gives
you tons of flexibility in how you slice and dice your LED strips
into DOF MX ports:

* You can map a DOF MX port to an entire WS2812 strip, by configuring
the port as one segment starting at the first LED on the strip and
using all of the LEDs on the strip.

* You can divide a single LED strip into two or more DOF MX ports,
by assigning the first N LEDs on the strip to one MX port, assigning
the next N to the next MX port, and so on.

* You can combine multiple LED strips into a single DOF port, by
listing each strip to include in the port's segment list.



### DOF Config Tool Setup: Separate WS2811 Controller

If you want the DOF Config Tool to segregate your WS2811 LED
strip outputs from your regular feedback device outputs, set up
your JSON with a top-level <tt>mx:{}</tt> object.  Think of this
object as the "DOF WS2811 Controller" description.  Here, you
have to define two things:

* The DOF unit number for the WS2811 controller, which must be from 30 to 39.
This is how DOF links the Config Tool setup information to your Pinscape unit.

* The MX output ports tied to the virtual WS2811 controller.

Here's how the JSON entry for the MX controller might look.

```
mx: {
  dofUnitNum: 30,   // DOF unit 30 is "WS2811 #1" in the DOF Config Tool
  outputs: [
    // DOF output port #1 in "WS2811 #1"
    {
      width: 1,                    // "width" of LED grid in pixels; this is a "vertical" strip 1 wide
      height: 10,                  // "height" of the LED grid in pixels; for a "vertical" strip, the number of LEDs on the strip
      order: "BottomUpLeftRight",  // DIN pin is at the "bottom" of the strip = front of cabinet
      segments: { strip: 0, firstLed: 1, nLeds: 10 },   // one segment on WS2812 device 0, starting at the first LED on the strip
    },

    // DOF output port #4 (each port takes up 3 port numbers in a row for its "RGB-ness")
    { ... },

    // DOF output port #7 (and so on)
    { ... },
  ]
},
```

The <tt>dofUnitNum</tt> is what connected the DOF Config Tool "WS2811"
device to the Pico.  This has to be in DOF's reserved range for WS2811
controllers, from 30 to 39.  If you don't have any other WS2811 devices
in your system, simply enter 30, which corresponds to "WS2811 #1" in the
DOF Config Tool.  Then go to the DOF Config Tool, under **Cabinet &gt; Devices**,
find "WS2811: 0", and change it to "WS2811: 1".  That tells the DOF
Config Tool you now have one dedicated WS2811 controller in your system,
so it'll add a page in your Ports list where you can set up the ports
for that device.

If you already have one or more of these devices listed in your DOF
Config Tool setup under **Cabinet &gt; Devices**, increase the number
by one, and assign <b>that number plus 29</b> for <tt>dofUnitNum</tt>
in your JSON configuration.  For example, if your DOF Config Tool device
list shows "WS2811: 2", increase that to "WS2811: 3", and set <tt>dofUnitNum</tt>
to 32 in the JSON.

Now you can go to the DOF Config Tool **Cabinet &gt; Port Assignments**
Page, and select that newly created WS2811 unit in the device drop list.
That'll present you with a list of 128 blank ports.  (The Config Tool doesn't
have any way for you to tell it exactly how many ports you actually have
on this type of device, so it just shows a gigantic list that it hopes
is big enough for every possible setup.)

You now simply assign an MX function to each port you created in
the <tt>mx: { outputs: [ ] }</tt> list in your JSON.  In the Config
Tool drop lists,look for the functions with "MX" in their name, such
as "PF Effects Left MX".  LED strips **must** always be associated
with MX functions.

DOF considers an MX port to be an RGB-type device, so by convention,
each actual MX port takes up three port numbers.  The first device in
your <tt>outputs:[]</tt> list is port #1 in the DOF Config Tool list,
the second is port #4, and so on.  You don't have to assign these
port numbers anywhere - Pinscape automatically assigns the port numbers
in the <tt>mx.output</tt> list, starting at DOF port #1, then #4 for
the second port, #7 for the third, and so on, following the DOF rule.



### DOF Config Tool Setup: Unified Pinscape Pico outputs

If you prefer to set everything up under a single, unified Pinscape
Pico unit in the DOF Config Tool, **don't** enter an <tt>mx:{}</tt>
section in your JSON file.  Instead, define the MX ports in your
regular top-level <tt>outputs:[]</tt> list, by specifying a device
with type "mx":

```
outputs: [
    // DOF output #1
    // this is a regular DOF output, maybe for a shaker motor
    {
      device: { type: "gpio", gp: 7, pwm: true },
    },

    // DOF output #2
    // MX device - WS2812 LED strip #0, 10 LEDs
    {
      device: {
        type: "mx",     // this is an MX device
        width: 1,
        height: 10,
        order: "BottomUpLeftRight",
        segments: { strip: 0, firstLed: 1, nLeds: 10 },
      },
    },

    // MX ports take 3 ports in the DOF setup, so block out the next two
    // ports (#3 and #4) with "virtual" devices, which don't do anything.
    // Virtual devices can be specified with an explicit device type of
    // "virtual", or with a simple null entry for the whole line.
    { device: { type: "virtual" } },   // empty port #3
    null,                              // empty port #4
],
```

Note how you can freely mix MX ports and regular ports.  The only
weird restriction is that each MX port must be followed by two
"virtual" ports.  That restriction comes from DOF, because DOF treats
MX ports as "RGB" devices that take up three port numbers.  Pinscape
doesn't enforce the restriction, since it's a purely artificial rule
on the DOF side, but you should obey it anyway.  If you do put
anything other than null devices in the next two slots, DOF simply
won't let you access them from your table configurations.

Now you can go to your DOF Config Tool setup under <b>Cabinet &gt; Port Assignments</b>.
Select your Pinscape Pico unit from the device drop list.  For each port that
you configured as a `type: "mx"` device, you can select one of the "MX" effects
in the port list.  These are the effects with names ending in "MX": "PF Effects Left MX",
and so on.  When you select one of these, you'll see how the Config Tool blocks
out the next two ports - that's why we had to add the two "null" device entries
after each MX device port.

<a name="parallelMode"></a>
## Parallel GPIO drivers

By default, Pinscape allocates some Pico hardware resources to each
GPIO port driving a WS2812 strip.  In particular, each GPIO port gets
assigned a DMA channel and a PIO state machine unit.  These hardware
resources do virtually all of the work of driving the GPIO port, so
there's essentially no load on the Pico CPU for the ports.  However,
these hardware resources are limited in number (12 DMA channels,
8 PIO SM units), so it's possible to exhaust them - especially if
your system uses other external chips and sensors, because Pinscape
draws on the same hardware resources for many of the devices it
supports.

If you have multiple WS2812 strips in your system, you can minimize
their hardware resource usage by running them in "parallel" mode.  In
parallel mode, Pinscape allows a group of two or more WS2812 GPIO
ports to share a single DMA channel and PIO SM unit.  But there's a
major restriction: parallel mode only works with consecutively numbered
GPIO ports.  If the GPIO ports you're using for WS2812 connections
aren't consecutive, they can't share hardware resources, so there's
no point in marking them as parallel.

To take advantage of parallel mode, you only have to do two things:

* Make sure that all of the GPIOs assigned to WS281w devices are
consecutively numbered.  You can use any of the Pico's GPIOs, as
long as they're all grouped together in a single block.

* In the JSON configuration, add <tt>parallel: true</tt> (no quotes)
to each <tt>ws2812:[]</tt> element that you wish to make part of
the parallel group.

You can freely mix parallel and standard ports.  Any ports you
don't mark as parallel in the JSON configuration will run in
standard mode by default.

Parallel mode comes with a slight trade-off, which is that it creates
more work for the CPU than standard mode.  In standard mode, virtually
all of the WS2812 work is handled by the separate hardware units.  In
contrast, parallel mode requires the CPU to do some ongoing work to
feed data into the DMA/PIO systems.  The Pinscape software goes to
some trouble to do the added CPU work "in the background" and as
invisibly as possible, so in principle, you shouldn't see any
performance degradation in any other Pinscape functions.  Even so,
this is a resource trade-off, so standard mode might be preferable as
long as you're not seeing resource conflicts with other devices.
Parallel mode is indicated if you see error messages in the log about
insufficient DMA or PIO resources.



## How many LEDs can Pinscape support?

The quick summary is: I'm not sure, but probably at least a few
hundred, maybe a couple thousand.

Pinscape's WS2812 integration is brand new, and I've only tested it
with modestly sized LED arrays (a couple hundred LEDs).  In terms of
hardware performance, though, the Pico will easily handle very large
arrays (thousands of LEDs) without breaking a sweat.  The WS2812
signal is generated almost entirely through the Pico's PIO and DMA
hardware, so the CPU is barely involved.  (The CPU has to do more work
when operating in <a href="#parallelMode">parallel mode</a>, but even
then, the software is designed to scale with the LED array size
without affecting other Pinscape functions.  The Pico is fast enough
that the extra parallel-mode CPU work runs faster than the inherent
speed limit of the WS2812 protocol for at least 8 parallel GPIO
ports, so it will readily scale to at least 4000 LEDs.)

If there's a performance limit, then, it won't come from the Pico hardware;
it will most likely come from the USB HID protocol that Pinscape uses
to communicate with DOF.  Pinscape uses HID for MX devices for the
same reasons that it uses HID for regular feedback device control.
HID is driverless, plug-and-play, discoverable, transparent to the
user in every way, low-latency, and shareable without any contention
between processes or applications.  Its one big drawback is that it
has relatively low bandwidth, even on a fast USB connection.  HID
packets are limited to 64 bytes each, and can be sent once per
millisecond, for a maximum bandwidth of 64 KB/sec.  That's well below
the Pico's native USB speed of 12 Mbps, or about 1.5 MB/sec.
Switching to a different USB protocol, such as CDC or a Vendor
interface, would eliminate this bottleneck, but at the expense of all
of HID's good properties.  It would be particularly nettlesome to lose
HID's effortless multitasking; the single-process exclusive access
restriction on CDC and other USB protocols is a common source of
headaches for other DOF devices that rely on something other than HID.

The protocol that Pinscape uses on the USB HID channel uses simple
compression techniques to minimize bandwidth (sending only deltas,
run-length encoding).  In my own testing, the typical data that DOF MX
generates compresses extremely well with this approach, so the actual
USB traffic is quite small.  But I haven't tested that extensively
yet.  Hopefully the high compression ratios will hold true with larger
LED arrays and across a wide range of playing conditions.

We can at least make some solid guesses about upper and lower limits.
The "worst case" for any compression system is completely random data,
so the worst case for MX devices would be DOF displaying continuously
changing random "static" on all of the LEDs.  DOF doesn't ever really
do that, but if it did, my estimate is that the Pinscape HID protocol
could handle about 20,000 completely random RGB updates per second,
which works out to enough bandwidth to update about 600 LEDs at 30
frames per second.  (And note that HID bandwidth is "reserved",
meaning that a device gets its full HID bandwidth whether it uses it
or not.  So even in our worst-case scenario, with DOF blasting
as much data across the HID connection as it can, this wouldn't
have any effect at all on slowing down other USB connections
or other Pinscape functions.  This nice property is another benefit
of running this over HID.)

600 LEDs is enough for a modest pin cab, but I know that some people
go a little nuts with these and have thousands of LEDs in their cabs.
It remains to be seen how things will scale to such large
installations.  Remember that "continuous random static" isn't a
likely real-world scenario, so 600 LEDs isn't any kind of hard limit.
I expect that the real protocol performance limit on LED count will be
at least a few multiples of that, which is closing in on numbers high
enough to support those really over-the-top pin cab setups.

The Pinscape DOF MX driver code collects statistics on its USB timing,
and includes a summary in the Direct Output log at the end of each
session.  You can therefore get some concrete information on whether
you're encountering any USB bottlenecks in your specific setup by
checking the log.  If the average and maximum USB send times are under
about 16ms (the equivalent of 60 Hz), the USB protocol is just fine as
it is for your setup.

If the HID protocol does prove to be an unacceptable bottleneck, it's
always possible for Pinscape to switch to a higher-bandwidth protocol
in the future.  Pinscape already exposes a WinUSB (Vendor) interface
for configuration functions, which allows for much higher bandwidth;
it would be relatively easy at a technical level to add a second
vendor interface for MX functions.  It would just come with some
trade-offs that I'd rather not make if I don't have to (particularly
the cross-process sharing restrictions), so I'm going to wait and see
how the HID approach works out in real deployments.
