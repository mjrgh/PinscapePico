// Pinscape Pico - WS2812 individually addressable LED driver
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//
// Provides a hardware interface to WS2812B LED strips.


// standard library headers
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <vector>
#include <algorithm>
#include <numeric>

// Pico SDK headers
#include <pico/stdlib.h>
#include <hardware/gpio.h>
#include <hardware/pio.h>
#include <hardware/dma.h>

// project header"
#include "Pinscape.h"
#include "../USBProtocol/VendorIfcProtocol.h"
#include "Utils.h"

// forwards
class JSONParser;
class WS2812Parallel;

// WS2812 device driver
class WS2812
{
    friend class WS2812Parallel;
    
public:
    // get the WS2812 interface object for a given configuration index
    static WS2812 *GetStrip(int configIndex) {
        return configIndex >= 0 && configIndex < static_cast<int>(strips.size()) ? strips[configIndex].get() : nullptr;
    }

    // get my configuration index
    int GetConfigIndex() const { return configIndex; }

    // get the number of LEDs, the number of DOF ports, and the number of color channels per LED
    int GetNumLeds() const { return nLeds; }
    int GetNumDOFPorts() const { return nLeds * nColorChannels; }
    int GetNumColorChannels() const { return nColorChannels; }

    // get the refresh time in microseconds
    int GetRefreshInterval_us() const { return refreshInterval_us; }

    // configure
    static void Configure(JSONParser &json);

    // periodic task handler
    static void Task();

    // Set a DOF port level.  Each LED in the strip consists of three or
    // four consecutive DOF output ports - three for RGB format, four
    // for RGBW format.  The DOF ports map to the R, G, B, and W
    // channels of the LED:
    //
    //   DOF port     LED/Channel - RGB     LED/Channel - RGBW
    //      0           0/R                     0/R
    //      1           0/G                     0/G
    //      2           0/B                     0/B
    //      3           1/R                     0/W
    //      4           1/G                     1/R
    //      5           1/B                     1/G
    //      6           2/R                     1/B
    //      7           2/G                     1/W
    //      8           2/B                     2/R
    //     -etc-
    //
    // This routine attempts to perform "coherent writes", meaning that
    // each group of three or four channels corresponding to a single
    // physical LED is treated as an indivisible unit when sending
    // updates to the LED string.  For example, when we see a write to
    // the red channel of LED 1, we wait to see if there will also be
    // writes to the green and blue chanels of LED 1 before updating the
    // physical LED chain, so that we can update all three channels for
    // LED 1 in a single transmission to the LED string.  DOF exposes
    // RGB devices not as units but as three separate and indepedent
    // channels.  In most cases, though, the HOST thinks about an RGB
    // LED as a unit displaying a subjective color - the host only
    // breaks down the subjective color into its RGB components because
    // the structure of the DOF interface requires it to do so.  If DOF
    // had a way for the host to say "set LED 7 to puce", nearly every
    // host would do that.  But DOF doesn't have such an interface, so
    // the host has to accomplish that objective by breaking it into
    // three independent port updates, "set port 21 to 0xCC", "set port
    // 22 to 0x88", and "set port 23 to 0x99".  Our "coherent write"
    // algorithm tries to detect those grouped writes, and piece them
    // back together into a single update to the chain.
    void SetDOF(int dofPort, uint8_t level);

    // Get a DOF port value
    uint8_t GetDOF(int dofPort) const;

    // Get the DOF MX color format.  DOF MX doesn't support devices
    // with a white channel, so 4-channel devices are mapped to the
    // corresponding 3-channel DOF format.  This uses the codes
    // defined in ../USBProtocol/FeedbackControllerProtocol.h for
    // the MX CONFIG REPORT.
    uint8_t GetDOFMXColorFormat() const { return dofMxColorFormat; }

    // Set an LED level in the native format.  For 24-bit devices, the
    // value must be left-justified in the 32-bit field; the low-order
    // byte is unused.  Standard WS2812 devices use GRB (or GRBW)
    // ordering:
    //
    // Bit  31....24 23....16 15.....8 7......0
    //      GGGGGGGG RRRRRRRR BBBBBBBB WWWWWWWW      (GRBW devices)
    //      GGGGGGGG RRRRRRRR BBBBBBBB xxxxxxxx      (GRB devices)
    //
    // Since this is the native format, this is the most efficient
    // way to set an output.
    void SetNative(int led, uint32_t nativeVal);

    // Set an RGBW value.  For the uint32_t version, the value is packed
    // into the uint32_t with the bytes in RGBW order, with R in MSB.
    void SetRGBW(int led, uint32_t rgbw) {
        uint8_t r = static_cast<uint8_t>((rgbw >> 24) & 0xff);
        uint8_t g = static_cast<uint8_t>((rgbw >> 16) & 0xff);
        uint8_t b = static_cast<uint8_t>((rgbw >> 8) & 0xff);
        uint8_t w = static_cast<uint8_t>((rgbw >> 0) & 0xff);
        SetRGBW(led, r, g, b, w);
    }
    void SetRGBW(int led, uint8_t r, uint8_t g, uint8_t b, uint8_t w) {
        SetNative(led, (r << dofBitOffset[0]) | (g << dofBitOffset[1]) || (b << dofBitOffset[2]) | (w << dofBitOffset[3]));
    }

    // Get the current RGBW/GRBW setting on an LED
    uint32_t GetNative(int led) const;
    
    // count configured strips
    static size_t CountConfigurations() { return std::count_if(strips.begin(), strips.end(),
        [](const std::unique_ptr<WS2812>& s){ return s != nullptr; }); }

    // Count ports across all configured chains, for the purposes of
    // vendor interface device reporting.  We expose the entire strip
    // as a single RGB port triplet.
    static size_t CountPorts() { return std::accumulate(strips.begin(), strips.end(), 0,
        [](int acc, const std::unique_ptr<WS2812>& s){ return s != nullptr ? acc + 3 : acc; }); }

    // Populate an output port query result buffer
    static void PopulateDescs(PinscapePico::OutputDevDesc* &descs);

    // Populate physical output port descriptions
    static void PopulateDescs(PinscapePico::OutputDevPortDesc* &descs);

    // Populate an output level query report
    static void PopulateLevels(PinscapePico::OutputDevLevel* &dst);

    // Set an output level via the vendor interface - this is primarily
    // for configuration tools
    void SetDevicePortLevel(int port, int pwmLevel);

    // Prepare the reply for a vendor interface SUBCMD_WS2812_QUERY_DESCS.
    // Populates the buffer with the extra transfer data for the reply.
    // Returns the size of the populated data on success, or 0 on failure.
    static size_t VendorIfcQueryDescs(uint8_t *buf, size_t bufSize);

    // Prepare the reply for a vendor interface SUBCMD_WS2812_QUERY_PORT_LEVELS.
    // Populates the buffer with a four-byte RGBW value for each port.
    // Returns the size of the populated data on success, or 0 on failure.
    size_t VendorIfcQueryLevels(uint8_t *buf, size_t bufSize);

protected:
    // protected constructor - called from Configure
    WS2812(int configIndex, int gp, int nLeds, std::string &format, int bitFreq, int refreshFreq, bool isParallel);

    // internal member function task handler
    void TaskInternal();

    // Master list of configured WS2812 LED strips.  Each element
    // represents one linear LED strip, which is arranged as a daisy
    // chain of individually addressable WS2812 LEDs.  The entire chain
    // is controlled through a single GPIO port, which connects to the
    // first LED's DIN (data in) pin.  Each additional LED on the strip
    // is daisy-chained, with each LED's DOUT tied to the next LED's
    // DIN.
    static std::vector<std::unique_ptr<WS2812>> strips;

    // initialize
    bool Init();

    // configuration file index, for diagnostic reporting
    int configIndex;

    // GPIO port for DIN (data in serial transmission)
    int gp;

    // number of LEDs in this strip
    int nLeds;

    // format name ("rgb", "rgbw")
    std::string format;

    // number of color channels (3 for RGB, 4 for RGBW)
    int nColorChannels = 3;

    // bit clock frequency, Hz
    int bitFreq;

    // refresh rate, Hz, and its inverse (time between refreshes, in microseconds)
    int refreshFreq;
    int refreshInterval_us;

    // is this output in parallel mode?
    bool isParallel;

    // for parallel strips, the parallel-mode driver this port is part of
    WS2812Parallel *parallelDriver = nullptr;

    // our LED strip index in the parallel set
    int parallelStripIndex = -1;

    // Output level array.  Each element contains the native 24-bit or
    // 32-bit setting for one LED in the strip.  The bytes are in the
    // native order used by the device's serial protocol, with the bits
    // clocked out most significant first.  For a 24-bit device, the
    // bytes are left-justified (i.e., they use the high-order 3 bytes,
    // with the low-order byte unused).  Standard WS2812 devices use
    // GRB byte ordering, so the bits are arranged in this format:
    //
    //     31....24 23....16 15.....8 7......0
    //     GGGGGGGG RRRRRRRR BBBBBBBB xxxxxxxx
    //
    // However, this is only for standard GRB byte ordering.  We always
    // use the native format as specified in the "format:" property in
    // the JSON.
    //
    // NOTE: This is only used for standard mode.  For parallel mode,
    // the values are stored in the parallel driver object instead, so
    // that it can optimize the arrangement for fast access from the
    // CPU-intensive bit plane transformer routine.
    std::unique_ptr<uint32_t[]> level;

    // Config Tool control port.  This lets a host configuration tool
    // address the strip as a whole, to let the user test the hardware
    // without the need for the config tool to create a UI for every LED
    // on the strip individually.  This is the virtual port we expose
    // through the configuration API (SetDevicePortLevel, etc).
    struct ControlPort
    {
        // R G B W elements
        uint8_t level[4]{ 0, 0, 0, 0 };
    };
    ControlPort controlPort;
    
    // PIO state machine allocation
    PIO pio = nullptr;
    int piosm = -1;
    uint pioOffset = 0;

    // DMA channel for PIO data transmission.  We use DMA only if
    // the strip has more than 8 LEDs configured; for smaller strips,
    // we can send a full update with direct writes from the main
    // thread without blocking, since the TX FIFO has room to buffer
    // data for up to 8 LEDs.
    int dmaChannel = -1;
    dma_channel_config dmaConfig;

    // Start time of last DMA transmission.  This is the system clock
    // time when we initiated the DMA send.
    uint64_t tDMA = 0;

    // Minimum delay time after the DMA completion interrupt
    uint32_t minDMAWaitTime = 0;

    // Desired time of next direct TX FIFO write cycle for non-DMA
    // operation (for small LED strips with up to 8 LEDs).  We use this
    // to throttle updates to (approximately) the desired refresh rate.
    uint64_t tNextDirectWrite = 0;

    // Start a DMA send
    void StartDMASend();

    // DMA IRQ handler
    static void DMAIRQ();

    // Alarm IRQ callback
    static int64_t OnAlarm(alarm_id_t id, void *ctx);

    // Coherent write cache, for DOF writes.  We cache writes to
    // individual DOF channels until one of the following occurs:
    //
    //  - all color components of the same LED have been written to the cache
    //  - a new write occurs addressing a different LED than the one in the cache
    //  - no new writes occur over a timeout period
    //
    // This is intended to maintain good color integrity in cases where
    // the asynchronous DMA transfer happens to read an LED just as DOF
    // is in the middle of an update to that LED.  Without the cache,
    // the DMA reader might pick up a partially updated RGB triplet, so
    // the color it sends might not match what the host intended.
    //
    // This only applies to the main feedback controller interface.  The
    // MX interface works in whole RGB triplets at the USB level, so it
    // doesn't need any extra caching.
    struct DOFCache
    {
        // target LED index
        int led = -1;
        
        // cache accumulator, in native GRBW order
        uint32_t val = 0x00000000;

        // bit mask of components written so far
        uint32_t mask = 0x00000000;

        // mask matching a full color set 
        uint32_t fullMask = 0xFFFFFF00;

        // time of last write, for aging out the cache
        uint64_t tWrite = 0;
    };
    DOFCache dofCache;

    // DOF MX color format code, as defined in the USB feedback
    // protocol's MX QUERY REPORT.
    uint8_t dofMxColorFormat = 3;
    
    // Bit offsets of the DOF RGBW ports in the level[] array entries.
    // These are in R-G-B(-W) order: dofBitOffset[0] is the shift for
    // Red, [1] is for Blue, etc.  So if you have a byte written to the
    // DOF RED port for an LED, shift it left by dofBitOffset[0] to get
    // the native bit field in the levels[] array.
    //
    // The default order is for standard GRB(W) format.
    int dofBitOffset[4]{ 16, 24, 8, 0 };

    // Cache mask for the color components in the DOF RGBW port ordering.
    // The default order is for standard GRB(W) format.
    uint32_t dofCacheMask[4]{ 0x00FF0000, 0xFF000000, 0x0000FF00, 0x000000FF };

    // flush the cache
    void FlushDOFCache()
    {
        // save the cached components to the level array
        uint32_t l = GetNative(dofCache.led);
        l &= ~dofCache.mask;
        l |= dofCache.val;
        SetNative(dofCache.led, l);
        
        // clear the cache
        dofCache.mask = 0;
        dofCache.val = 0;
        dofCache.led = -1;
    }

    // DMA buffer indices: the buffer currently being transmitted,
    // and the buffer under construction for the next cycle.
    volatile int dmaCur = 0;
    volatile int dmaNxt = 0;

    // Statistics
    struct Stats
    {
        // end a DMA cycle; 'dt' is the elapsed time between DMA start
        // and DMA completion
        void EndCycle(uint64_t dt)
        {
            dmaTotalTime += dt;
            nCycles += 1;
        }

        // reset stats
        void Reset()
        {
            IRQDisabler irqd;
            t0 = time_us_64();
            nCycles = 0;
            dmaTotalTime = 0;
            nAgedOut = 0;
        }

        // start time for statistics
        uint64_t t0 = 0;

        // Number of transmission cycles
        uint64_t nCycles = 0;

        // Cumulative time between DMA starts and completions
        uint64_t dmaTotalTime = 0;
        
        // Number of aged-out DOF cache writes
        uint64_t nAgedOut = 0;
    };
    Stats stats;

    // console commands
    static void Command_main_S(const ConsoleCommandContext *c);
    void Command_main(const ConsoleCommandContext *c, int firstOptionIndex);
};

// WS2812 parallel driver.  This is a helper object for the WS2812
// driver that handles a parallel bank of ports.
class WS2812Parallel
{
    friend class WS2812;
    
public:
    // Construction.  The port list must be arrange in GPIO order.
    WS2812Parallel(const std::list<WS2812*> &groupPorts);

    // initialize
    bool Init();

    // Second-core task handler.  This does a small increment of work
    // (updates one LED worth of DMA data) and returns.  This is
    // designed so that the secondary loop can call it at very short
    // intervals, to distribute the DMA preparation work over many
    // secondary loop cycles so as to have a negligible effect on the
    // loop's latency.
    static void SecondCoreTask();

    // master list of parallel drivers
    static std::vector<WS2812Parallel*> all;

protected:
    // GPIO port block
    int gpFirst;
    int gpLast;

    // number of LEDs - this is the number in the longest chain
    int nLeds = 0;

    // number of color channels
    int nColorChannels = 3;

    // number of data bits per LED
    int bitsPerLed = 24;
    
    // underlying WS2812 port objects
    std::vector<WS2812*> ports;

    // refresh frequency/interval - this is the fastest setting of the
    // underlying ports
    int refreshFreq;
    int refreshInterval_us;

    // Shared level array.  This is arranged in a special order that
    // optimizes speed for the transformation into the bit-plane format
    // that the PIO program ingests.  The "width" of the array is in
    // strips, and this is always a multiple of 8, rounded up from the
    // actual number of strips if necessary.  The "height" of the array
    // is the number of LEDs times the number of color channels.  The
    // elements are then striped as follows:
    //
    // Strips across -->   0 1 2 3 4 5 6 7
    // vv Colors down vv
    //   LED 0 G           g g g g g g g g
    //   LED 0 R           r r r r r r r r
    //   LED 0 B           b b b b b b b g
    //   LED 1 G           g g g g g g g g
    //   LED 2 R           r r r r r r r r
    //   LED 2 B           b b b b b b b b
    //
    // If there are fewer than 8 strips, the columns at the right are
    // unused.  If there are 9-16 strips, the width is extended by
    // another 8 columns.
    //
    // THE COLORS ARE STRIPED IN NATIVE ORDER.  The G-R-B ordering shown
    // above is an example only; if the underlying strips use a
    // different color order, the bytes must be prepared in that order.
    // Since each strip pokes its bytes into the shared array in its own
    // order, the underlying strips can use heterogeneous byte orders,
    // EXCEPT that they must all have the same number of channels (3 for
    // RGB, 4 for RGBW).
    std::unique_ptr<uint32_t[]> sharedLevelArray;

    // spin lock for accessing the shared level array
    spin_lock_t *spinLock = nullptr;
    int spinLockId = 0;

    // number of columns in shared array
    int nCols = 8;

    // number of rows in shared array - one per color stripe
    int nRows = nColorChannels;

    // LED stride - byte offset between LED rows
    int ledStride = nCols * nColorChannels;

    // Set an LED in the shared level array.  The 32-bit value must
    // be arranged in native order, left-justified in the 32-bit field.
    // For standard WS2812 GRB byte order, this is GGRRBBxx.
    void SetNative(int stripIndex, int ledIndex, uint32_t val)
    {
        // figure the starting location of this LED row and column
        int byteOfs = (ledIndex * ledStride) + stripIndex;
        uint8_t *p = reinterpret_cast<uint8_t*>(sharedLevelArray.get()) + byteOfs;

        // acquire the spin lock, to make the write coherent for the
        // DMA transformer on the second core
        uint32_t irqStatus = spin_lock_blocking(spinLock);

        // write the striped elements
        *p = static_cast<uint8_t>((val >> 24) & 0xFF);
        p += nCols; *p = static_cast<uint8_t>((val >> 16) & 0xFF);
        p += nCols; *p = static_cast<uint8_t>((val >> 8) & 0xFF);
        if (nColorChannels == 4) { p += nCols; *p = static_cast<uint8_t>((val >> 0) & 0xFF); }

        // release the spin lock
        spin_unlock(spinLock, irqStatus);
    }

    uint32_t GetNative(int stripIndex, int ledIndex) const
    {
        // figure the starting location of this LED row and column
        int byteOfs = (ledIndex * ledStride) + stripIndex;
        const uint8_t *p = reinterpret_cast<const uint8_t*>(sharedLevelArray.get()) + byteOfs;

        // combine the striped bytes
        uint32_t val = (*p << 24);
        p += nCols; val |= (*p << 16);
        p += nCols; val |= (*p << 8);
        if (nColorChannels == 4) { p += nCols; val |= *p; }

        return val;
    }

    // current translation state
    struct Translator
    {
        // current shared array row
        int row = -1;

        // which buffer are we working on?
        int whichBuffer = -1;
        
        // output (DMA) buffer pointer
        uint32_t *dst{ nullptr };

        // input buffer pointer - this is the pointer in the
        // shared level array to the current LED position
        uint32_t *src{ nullptr };

        // start time of current staging job
        uint64_t t0 = 0;
    };
    Translator xlat;

    // translate a buffer
    void Translate();

    // DMA buffer space - this has space for two full DMA cycles, so
    // that we can prepare the next buffer while DMA is clocking out the
    // last
    uint32_t dmaBufCnt = 0;
    std::vector<uint32_t> dmaBufSpace;

    // individual buffer pointers for double buffering
    uint32_t *dmaBuf[2]{ nullptr, nullptr };

    // Buffer ownershp tracking.  ONLY the following state transitions
    // are valid:
    //
    //   Main thread context:
    //     MainThread -> Staged
    //
    //   IRQ context:
    //     DMA -> MainThread
    //     Staged -> DMA
    //
    // In essence, only the current "owner" of a buffer can change its
    // state, which makes it unnecessary to use a separate serialization
    // mechanism (mutex, semaphore, etc) to negotiate access between
    // IRQ and main thread contexts.
    //
    // We start with one buffer owned by the main thread, ready to be
    // populated, and the other owned by the DMA thread.
    //
    // (Note that the DMA "thread" isn't formally a thread in the
    // multitasking OS sense.  It's a notional thread that runs only
    // during DMA IRQ handler invocations.  The "main thread" is simply
    // the regular user-mode context, running the main program loop.)
    enum class BufOwner
    {
        // Buffer is owned by DMA.  This state exists while a DMA
        // transfer out of this buffer is in progress.  When the DMA
        // completion interrupt occurs, the DMA IRQ will release this
        // buffer to the main thread.
        DMA = 0,

        // Buffer is owned by the main thread.  In this state, the
        // main thread can write into this buffer to prepare it for
        // an upcoming DMA transfer.  When the buffer is completed,
        // the main thread will promot this buffer to Staged state
        // for use by the DMA reader.
        MainThread = 1,

        // Buffer is staged for DMA.  The main thread sets this state
        // when it finished preparing a buffer, and the DMA IRQ is
        // allowed to take ownership of the buffer.
        Staged = 2,
    };
    volatile BufOwner bufOwner[2]{ BufOwner::MainThread, BufOwner::Staged };

    // Try taking a buffer for DMA use.  If the buffer is marked as
    // Staged, transfer it to DMA, transfer the other buffer to user
    // mode, and return true; otherwise do nothing and return false.
    inline bool TakeForDMA(int i)
    {
        if (bufOwner[i] == BufOwner::Staged)
        {
            bufOwner[i] = BufOwner::DMA;
            bufOwner[i ^ 1] = BufOwner::MainThread;
            return true;
        }
        return false;
    }

    // PIO state machine allocation
    PIO pio = nullptr;
    int piosm = -1;
    uint pioOffset = 0;

    // DMA channel for PIO data transmission.  We use DMA only if
    // the strip has more than 8 LEDs configured; for smaller strips,
    // we can send a full update with direct writes from the main
    // thread without blocking, since the TX FIFO has room to buffer
    // data for up to 8 LEDs.
    int dmaChannel = -1;
    dma_channel_config dmaConfig;

    // Start time of last DMA transmission.  This is the system clock
    // time when we initiated the DMA send.
    uint64_t tDMA = 0;

    // Minimum delay time after the DMA completion interrupt
    uint32_t minDMAWaitTime = 0;

    // Flag: DMA needs restart from the task loop.  The DMA IRQ will
    // start the next cycle if a new translation buffer is ready, but if
    // the translation buffer is late, the IRQ will set this flag and
    // leave it to the task loop to start the next cycle.
    volatile bool dmaRestartNeeded = false;

    // Desired time of next direct TX FIFO write cycle for non-DMA
    // operation (for small LED strips with up to 8 LEDs).  We use this
    // to throttle updates to (approximately) the desired refresh rate.
    uint64_t tNextDirectWrite = 0;

    // Start a DMA send.  If a buffer is staged, claims the buffer fo
    // DMA, starts transmission, and returns true.  If no buffer is
    // staged, simply returns false.
    bool StartDMASend();

    // DMA IRQ handler
    static void DMAIRQ();

    // Alarm IRQ callback
    static int64_t OnAlarm(alarm_id_t id, void *ctx);

    // descriptor string for the port group, for log messages
    std::string portDesc;

    // Statistics
    struct Stats
    {
        // end a DMA cycle; 'dt' is the elapsed time between DMA start
        // and DMA completion
        void EndCycle(uint64_t dt)
        {
            dmaTotalTime += dt;
            nCycles += 1;
        }

        // reset stats
        void Reset()
        {
            IRQDisabler irqd;
            t0 = time_us_64();
            nCycles = 0;
            dmaTotalTime = 0;
            nXlat = 0;
            xlatTotalTime = 0;
            nLateDMA = 0;
            nStaged = 0;
            stagingTotalTime = 0;
        }

        // start time for statistics
        uint64_t t0 = 0;

        // Number of transmission cycles
        uint64_t nCycles = 0;

        // Cumulative time in DMA sends (time between DMA start and completion)
        uint64_t dmaTotalTime = 0;

        // Number of times through TranslateNext() (translate one LED from each
        // source into 24/32 DMA buffer elements), and cumulate time.
        uint64_t nXlat = 0;
        uint64_t xlatTotalTime = 0;

        // Number of full DMA buffers staged, cumulative time doing staging
        uint64_t nStaged = 0;
        uint64_t stagingTotalTime = 0;

        // Number of "late" DMA buffers (the next translation buffer wasn't
        // finished in time for the next timed DMA send cycle)
        uint64_t nLateDMA = 0;
    };
    Stats stats;
};
