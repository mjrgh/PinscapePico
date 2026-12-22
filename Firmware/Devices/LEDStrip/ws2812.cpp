// Pinscape Pico - WS2812 individually addressable LED driver
// Copyright 2026 Michael J Roberts / BSD-3-Clause license / NO WARRANTY


// standard library headers
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <cstdlib>
#include <ctype.h>

// Pico SDK headers
#include <pico/stdlib.h>
#include <hardware/gpio.h>

// project header"
#include "Pinscape.h"
#include "../USBProtocol/VendorIfcProtocol.h"
#include "JSON.h"
#include "Logger.h"
#include "CommandConsole.h"
#include "GPIOManager.h"
#include "Outputs.h"
#include "ws2812.h"
#include "ws2812.pio.h"

// master list of configured WS2812 LED strips
std::vector<std::unique_ptr<WS2812>> WS2812::strips;

// Configure from JSON data
//
// ws2812: {
//   din: <gpnumber>,      // GPIO connected to the DIN pin on the first LED on the strip
//   nLeds: <number>,      // number of LEDs on the strip
//   format: <string>,     // data format (bit order) of the native protocol; standard WS2812 LEDs use "grb"
//   freq: <number>,       // data clock frequency in Hz; default 800000
//   refresh: <number>,    // refresh ferquency in Hz; default 200
// }
//
// If more than one WS2812 LED strip is configured, use an array
// of the objects defined above:
//
// ws2812: [
//    { ... },      // first LED strip
//    { ... },      // second LED strip
// }
//
void WS2812::Configure(JSONParser &json)
{
    // Parallel GPIO port list.  This is indexed by GPIO number, with each entry
    // set to the configuration index of the element assigned to this port and
    // configured in parallel mode.  -1 means that the GPIO isn't used for a
    // parallel-mode output.  We intentionally have more array elements than
    // actual GPIO ports on the Pico, so that our scan for runs of ports will
    // always find the end of the last run before reaching the end of the array.
    int parallelPorts[33]{
        -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1,
        -1, -1, -1, -1, -1, -1, -1, -1,
        -1
    };
    int nParallel = 0;

    // Object parser callback.  This is invoked for each object in
    // the ws2812 array, or for the single object if it's not an array.
    int nConfigured = 0;
    auto Parse = [&nConfigured, &parallelPorts, &nParallel](int index, const JSONParser::Value *value)
    {
        // get and validate the parameters
        int nLeds = value->Get("nLeds")->Int(-1);
        uint8_t din = value->Get("din")->UInt8(255);
        std::string format = value->Get("format")->String("grb");
        int freq = value->Get("freq")->Int(800000);
        int refresh = value->Get("refresh")->Int(200);
        bool isParallel = value->Get("parallel")->Bool(false);
        if (!IsValidGP(din))
        {
            Log(LOG_ERROR, "ws2812[%d]: 'din' (Data In GPIO pin assignment) is invalid or missing\n", index);
            return;
        }
        if (nLeds < 1)
        {
            Log(LOG_ERROR, "ws2812[%d]: 'nLeds' is missing or invalid; the strip must have at least 1 LED\n", index);
            return;
        }
        if (refresh < 1 || refresh > 1000)
        {
            Log(LOG_WARNING, "ws2812[%d]: invalid refresh rate %s; using default 200 Hz\n", index, refresh);
            refresh = 200;
        }

        // validate the format: it must be 3 or 4 characters long, and must
        // contain exactly one each of each color channel
        int colorFound = 0;
        std::transform(format.begin(), format.end(), format.begin(), ::tolower);
        for (const char *p = format.c_str() ; *p != 0 ; ++p)
        {
            switch (*p)
            {
            case 'r': colorFound |= 0x01; break;
            case 'g': colorFound |= 0x02; break;
            case 'b': colorFound |= 0x04; break;
            case 'w': colorFound |= 0x08; break;
            }
        }
        if (!((format.length() == 3 && colorFound == 0x07) || (format.length() == 4 && colorFound == 0x0F)))
        {
            Log(LOG_ERROR, "ws2812[%d]: invalid format \"%s\"; specify the wire protocol bit order with R,G,B,W elements, "
                "as in \"grb\", \"rgb\", etc\n", index, format.c_str());
            return;
        }

        // claim the GPIO
        if (!gpioManager.Claim(Format("WS2812[%d] DIN", index), din))
            return;

        // if this port is in parallel mode, mark it in the list
        if (isParallel)
        {
            parallelPorts[din] = index;
            nParallel += 1;
        }

        // create the device
        strips[index].reset(new WS2812(index, din, nLeds, format, freq, refresh, isParallel));
    };

    // The 'ws2812' entry can be a single WS2812 configuration
    // object, or an array of objects.
    auto *cfg = json.Get("ws2812");
    if (cfg->IsObject() || cfg->IsArray())
    {
        strips.resize(cfg->Length(1));
        cfg->ForEach(Parse, true);
    }
    else if (!cfg->IsUndefined())
    {
        Log(LOG_ERROR, "Config: 'ws2812' key must be an object, or an array of objects\n");
    }

    // Check for parallel ports
    if (nParallel != 0)
    {
        // Find parallel groups.
        //
        // We traverse the parallel port list in GPIO order, appending elements
        // to groupPorts as we go, so groupPorts will naturally be arranged in
        // GPIO order, as required for the WS2812Parallel constructor.
        //
        // The parallelPorts array is intentionally sized so that the last
        // element is beyond the last GPIO.  This guarantees that we'll go past
        // the end of the parallel group while still in the loop, since the loop
        // will traverse the final array element, but that element cannot be
        // part of a parallel group.  This lets us do just one test for exiting
        // a group, inside the loop, without the need to test to see if we
        // still have an unfinished group after the loop terminates.
        int gpFirst = -1, gpLast = -1;
        std::list<WS2812*> groupPorts;
        bool inGroup = false;
        for (int gp = 0 ; gp < static_cast<int>(_countof(parallelPorts)) ; ++gp)
        {
            if (!inGroup)
            {
                // check if we're entering a new group
                if (parallelPorts[gp] >= 0 && strips[parallelPorts[gp]] != nullptr)
                {
                    // enter a group
                    groupPorts.emplace_back(strips[parallelPorts[gp]].get());
                    gpFirst = gp;
                    inGroup = true;
                }
            }
            else
            {
                // check if we're exiting the group
                if (parallelPorts[gp] < 0)
                {
                    // this port is not part of the group, so the
                    // previous port is the last in the group
                    gpLast = gp - 1;

                    // if the group has at least two pins, initialize it;
                    // otherwise leave it in independent mode
                    if (gpLast > gpFirst)
                    {
                        // create a parallel-mode driver
                        std::unique_ptr<WS2812Parallel> para(new WS2812Parallel(groupPorts));

                        // initialize it
                        if (para->Init())
                        {
                            // success - add it to the parallel master list
                            WS2812Parallel::all.emplace_back(para.release());

                            // count the configured strips
                            nConfigured += gpFirst - gpLast + 1;
                        }
                    }
                    else
                    {
                        // convert the port to independent mode
                        int index = parallelPorts[gpFirst];
                        strips[index]->isParallel = false;

                        // log an error
                        Log(LOG_ERROR, "ws2812[%d]: 'parallel: true' ignored because this port's DIN GPIO (GP%d)"
                            "is not adjacent to any other parallel-mode strip's GPIO; parallel mode requires "
                            "two or more ports with consecutive GPIO ports\n", index, gpFirst);
                    }

                    // exit the group
                    groupPorts.clear();
                    inGroup = false;
                }
                else
                {
                    // still in the group - add the group port
                    groupPorts.emplace_back(strips[parallelPorts[gp]].get());
                }
            }
        }
    }

    // configure non-parallel devices
    for (auto &s : strips)
    {
        // initialize if valid and non-parallel
        if (s != nullptr && !s->isParallel)
        {
            // initialize; delete the device on failure to disable it
            if (s->Init())
                ++nConfigured;
            else
                s.reset();
        }
    }

    // If we configured any devices, set up the console command
    if (nConfigured != 0)
    {
        CommandConsole::AddCommand(
            "ws2812", "ws2812 LED strip interface diagnostics",
            "ws2812 [stripNum] <options>\n"
            "  <stripNum> selects a light strip by configuration index, starting at 0; default is 0\n"
            "\n"
            "options:\n"
            "  <port>=<level>    set a port, in the form 1R (first LED, Red channel), level 0..255\n"
            "  <led>=#<color>    set an LED's ports as a group to an HTML hex color color;\n"
            "                    for RGBW devices, add two extra hex digits for the white channel\n"
            "  --levels, -l      list port levels\n"
            "  --stats, -s       show statistics\n"
            "  --reset-stats     reset statistics\n"
            "\n"
            "Setting a port level suspends output management to allow direct chip testing.\n",
            &Command_main_S);
    }
}

WS2812::WS2812(int configIndex, int gp, int nLeds, std::string &format, int bitFreq, int refreshFreq, bool isParallel) :
    configIndex(configIndex), gp(gp), nLeds(nLeds), format(format), bitFreq(bitFreq), refreshFreq(refreshFreq), isParallel(isParallel)
{
    // Set the number of color channels: 4 for RGBW, 3 for RGB
    nColorChannels = format.length();

    // set the DOF cache mask for all bytes if it's a 4-channel format
    if (nColorChannels == 4)
        dofCache.fullMask = 0xFFFFFFFF;

    // Set the DOF cache bit shifts.  We expose the DOF ports in a fixed
    // R-G-B(-W) order, regardless of the underlying native format.  And
    // we store the 32-bit 'level' array in native format.  So we need
    // to know the bit shifts to access the individual fields of the
    // UINT32 in native order.
    int shift = 24;
    for (const char *p = format.c_str() ; *p != 0 ; ++p, shift -= 8)
    {
        const char *search = "rgbw";
        if (const auto *c = strchr(search, *p); c != nullptr)
        {
            int idx = (c - search);
            dofBitOffset[idx] = shift;
            dofCacheMask[idx] = 0xFF << shift;
        }
    }

    // Figure the DOF color format.  DOF can only handle 3-channel
    // formats, so 4-channel formats are all 0 for "invalid".
    dofMxColorFormat =
        (format == "rgb" ? 1 :
         format == "rbg" ? 2 :
         format == "grb" ? 3 :
         format == "gbr" ? 4 :
         format == "brg" ? 5 :
         format == "bgr" ? 6 :
         0);

    // calculate the refresh interval in microseconds
    refreshInterval_us = refreshFreq != 0 ? 1000000/refreshFreq : 1;

    // Calculate the minimum delay time betwen the DMA completion
    // interrupt and the start of the next DMA transmission.  The WS2812
    // protocol requires a minimum 50us LOW pulse between transmission
    // cycles, which signals the LEDs to latch the last data received
    // and reset their protocol state the next cycle.
    //
    // But we can't just use a fixed 50us delay and call it good,
    // because the DMA interrupt occurs when the **DMA** operation has
    // finished, whereas the LOW pulse starts when **PIO** finishes
    // clocking out the last bit of the last buffer.  There will
    // therefore be a significant (on this scale) interval between the
    // DMA interrupt and PIO completion, because the DMA interrupt will
    // fire as soon as the DMA engine successfully transfers the last
    // buffer word into the PIO TX FIFO.  The FIFO is 8 DWORDs deep
    // (since we join the PIO's two FIFOs into one big TX FIFO), so the
    // PIO still has 8*24 or 8*32 bits left to clock out at the moment
    // the DMA interrupt occurs.  We have to take that additional time
    // into account when calculating when we can start the next DMA
    // send.
    //
    // So we have to wait at least 50us PLUS 8*nColorBits*timePerBit.
    // There are 8 bits per color channel, and the time per bit is
    // simply 1/freq ('freq' is the number of WS2812 bits per second,
    // and there's no padding between bits in the protocol).  Therefore,
    // the minimum wait time after a DMA interrupt is:
    //
    //   50us + 8*8*nColorChannels/freq
    //
    // To be safe, add in a little extra margin of error to the 50us
    // minimum.  50us is a minimum for the LOW latch/reset pulse, but
    // the LEDs will be perfectly happy if it's even longer, and the
    // longer it is, the less likely they are to miss it.  Note that
    // 'freq' is in Hz, and the time is in microseconds, so we have to
    // roll in a factor of 1e6us/s on the time side.  8*8*nCh will be
    // 192 (for RGB) or 256 (for RGBW), so 8*8*nCh*1e6 will always fit
    // in a UINT32, so we can safely do this whole calculation with
    // UINT32's.
    //
    minDMAWaitTime = 70 + (64*nColorChannels * 1000000UL)/bitFreq;
}

bool WS2812::Init()
{
    // Tentatively claim a free DMA channel.  This is an RAII object
    // that frees the channel if we exit before taking ownership.
    struct DMAClaim
    {
        DMAClaim(bool claim) { if (claim) ch = dma_claim_unused_channel(false); }
        ~DMAClaim() { if (ch >= 0) dma_channel_unclaim(ch); }
        int Release() { int ret = ch; ch = -1; return ret; }
        int ch = -1;
    } dmaClaim(nLeds > 8);
    if (nLeds > 8 && dmaClaim.ch < 0)
    {
        Log(LOG_ERROR, "WS2812[%d]: unable to allocate a DMA channel\n", configIndex);
        return false;
    }

    // allocate the 'level' array
    level.reset(new uint32_t[nLeds]);

    // If an earlier instance has already loaded the PIO program, we can
    // use the existing copy, as long as there's an available state
    // machine on the same PIO unit.  All SM's on a PIO unit share the
    // same program storage, so the program can be reused as many times
    // as there are available SM's on the unit.  This is important
    // because PIO program storage space is extremely limited.
    for (auto &other : strips)
    {
        if (other != nullptr && other->pio != nullptr
            && (this->piosm = pio_claim_unused_sm(other->pio, false)) >= 0)
        {
            // got it - attach to the same PIO
            this->pio = other->pio;
            this->pioOffset = other->pioOffset;

            // we can stop looking
            break;
        }
    }

    // if we couldn't attach to an existing copy of the program, load
    // a new one
    if (this->piosm < 0)
    {
        // try one PIO
        auto TryClaimPIO = [this](PIO pio)
        {
            // make sure there's space to load the program into this PIO
            if (!pio_can_add_program(pio, &ws2812_program))
                return false;

            // try claiming a state machine on the PIO
            this->piosm = pio_claim_unused_sm(pio, false);
            if (this->piosm < 0)
                return false;

            // success - add the program
            this->pioOffset = pio_add_program(pio, &ws2812_program);
            this->pio = pio;
            return true;
        };

        // try each PIO
        if (!TryClaimPIO(pio0) && !TryClaimPIO(pio1))
        {
            // Failed - log an error and return
            Log(LOG_ERROR, "WS2812[%d]: insufficient PIO resources\n", configIndex);
            return false;
        }
    }

    // initialize the PIO program, which also initializes the GPIO pin
    ws2812_program_init(pio, piosm, pioOffset, gp, bitFreq, format == "rgbw");

    // If there are more than 8 LEDs on this strip, configure a DMA
    // channel for asynchronous transmission.  We don't need DMA for 8
    // or fewer LEDs, since the PIO TX FIFO is 8 entries deep, so we can
    // do a full update from the main thread on each cycle without
    // blocking.
    if (nLeds > 8)
    {
        // configure our DMA channel to write data to the PIO
        dmaConfig = dma_channel_get_default_config(dmaClaim.ch);
        channel_config_set_read_increment(&dmaConfig, true);
        channel_config_set_write_increment(&dmaConfig, false);
        channel_config_set_transfer_data_size(&dmaConfig, DMA_SIZE_32);
        channel_config_set_dreq(&dmaConfig, pio_get_dreq(pio, piosm, true));
        dma_channel_configure(dmaClaim.ch, &dmaConfig, &pio->txf[piosm], nullptr, nLeds, false);
        
        // successful setup - take ownership of the DMA channel
        dmaChannel = dmaClaim.Release();
        
        // set up the DMA completion interrupt
        irq_add_shared_handler(DMA_IRQ_0, &WS2812::DMAIRQ, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
        irq_set_enabled(DMA_IRQ_0, true);
        dma_channel_set_irq0_enabled(dmaChannel, true);

        // reset statistics to set the zero point for DMA timing
        stats.Reset();

        // set up the first DMA transmission
        StartDMASend();
    }

    // confirm the configuration in the log
    char dmaDesc[32];
    snprintf(dmaDesc, sizeof(dmaDesc), dmaChannel < 0 ? "no DMA" : "DMA channel %d", dmaChannel);
    Log(LOG_CONFIG, "WS2812[%d] initialized; DIN on GP%d, %d LED%s, %d Hz refresh, %d bits/second, %s, PIO %d.%d@%u\n",
        configIndex, gp, nLeds, nLeds == 1 ? "" : "s", refreshFreq, bitFreq, dmaDesc, pio_get_index(pio), piosm, pioOffset);

    // success
    return true;
}

// periodic task handler
void WS2812::Task()
{
    // age out old DOF write cache entries
    // notify each configured LED string
    for (size_t i = 0 ; i < strips.size() ; ++i)
    {
        // if it's configured, invoke its task handler
        if (auto *s = strips[i].get(); s != nullptr)
            s->TaskInternal();
    }
}

void WS2812::TaskInternal()
{
    // check for DOF cache timeout
    uint64_t now = time_us_64();
    if (dofCache.led >= 0 && now - dofCache.tWrite > 5000)
    {
        // flush the DOF cache
        FlushDOFCache();
        
        // count the timeout
        stats.nAgedOut += 1;
    }
    
    // If it's not a DMA-based, do a direct write cycle.  The PIO TX
    // FIFO is 8 elements deep, so we can do a write on each cycle
    // without risk of blocking on external I/O, since writes into a
    // FIFO with available space are essentially instantaneous.
    //
    // Throttle updates to the configured refresh rate.  We won't the
    // rate exactly, since this routine is invoked in a "polling"
    // fashion from the main loop, but it should be close.  The refresh
    // rate is typically in the 200 Hz range, which is 5ms between
    // refrehes; and the main loop typically runs in well under 1ms even
    // for complex configurations.  So we should be within about 20% of
    // the desired rate.  The throttling will also incidentally take
    // care of the 50us "blanking" period between cycles that the WS2812
    // protocol requires: the actual write time for 8 LEDs is 240us, so
    // as long as the refresh interval is 1ms or longer (1000 Hz or
    // less), we're leaving plenty of time between cycles.
    if (dmaChannel < 0 && nLeds <= 8 && now > tNextDirectWrite)
    {
        // Write each level; abort is the FIFO is full, so that we don't
        // block the thread.  This shouldn't happen, since we only use
        // this code path at all if our full set of LEDs is small enough
        // to fit entirely in the FIFO, but check out of an abundance of
        // caution.
        const uint32_t *pLevel = level.get();
        for (int i = 0 ; i < nLeds && !pio_sm_is_tx_fifo_full(pio, piosm) ; ++i)
            pio_sm_put(pio, piosm, *pLevel++);

        // update the next write time
        tNextDirectWrite = now + refreshInterval_us;

        // count the cycle
        stats.EndCycle(time_us_64() - now);
    }
}

// Start a DMA transmission
void WS2812::StartDMASend()
{
    // note the start time of the transmission
    tDMA = time_us_64();

    // transmit the level buffer
    dma_channel_transfer_from_buffer_now(dmaChannel, level.get(), nLeds);
}

// DMA completion IRQ - static entrypoint
void __not_in_flash_func(WS2812::DMAIRQ)()
{
    // notify each configured LED string
    for (size_t i = 0 ; i < strips.size() ; ++i)
    {
        // if this entry is configured, call its member function interrupt handler
        if (auto *s = strips[i].get(); s != nullptr && dma_channel_get_irq0_status(s->dmaChannel))
        {
            // count statistics
            uint64_t now = time_us_64();
            s->stats.EndCycle(now - s->tDMA);
            
            // clear the interrupt status flag in the channel
            dma_channel_acknowledge_irq0(s->dmaChannel);

            // Calculate the start time for the next DMA transmission,
            // based on the refresh frequency.
            uint64_t tNext = s->tDMA + s->refreshInterval_us;
            uint64_t dt = tNext < now ? 0 : tNext - now;

            // The WS2812 protocol requires a LOW pulse of AT LEAST 50us
            // betweeen transmission cycles, to act as a latch/reset
            // signal to the chain.  But that's not just a 50us delay
            // from right now, because the DMA interrupt fires when the
            // DMA writer finishes its last transfer.  That transfer
            // goes into the PIO TX FIFO, which is 8 DWORDs deep, so
            // when DMA finishes, the PIO still has 8*24 or 8*32 bits
            // still left in the FIFO that it needs to clock out.  The
            // 50us LOW pulse has to be timed to occur after the PIO
            // finishes clocking out that last pending bit.  We already
            // calculated the time that will take, and stashed the
            // result in minDMAWaitTime.  So we just need to make sure
            // that the wait time we just calculated is at least that.
            if (dt < s->minDMAWaitTime)
                dt = s->minDMAWaitTime;

            // We're in IRQ context, so we can't just sit here waiting
            // for this time to elapse.  We need to return ASAP to let
            // the main program go about its business.  So set an alarm
            // timer that fires after the delay.
            add_alarm_in_us(dt, &WS2812::OnAlarm, s, true);
        }
    }
}

// DMA completion IRQ - member function
int64_t __not_in_flash_func(WS2812::OnAlarm)(alarm_id_t id, void *ctx)
{
    // the user data context is 'this'
    auto *self = reinterpret_cast<WS2812*>(ctx);

    // start the new DMA transfer
    self->StartDMASend();

    // this is a one shot, so return 0 for "done, do not repeat"
    return 0;
}

void WS2812::SetDOF(int port, uint8_t level)
{
    // Figure the LED unit and color channel offset.  DOF ports are
    // mapped to individual LEDs in consecutive blocks of 3 DOF ports
    // for RGB devices, or 4 DOF ports for RGBW devices.  So we get the
    // LED index by dividing by the number of color channels.  The
    // remainder is the color channel index, 0 to 3.  DOF ports are
    // mapped in R,G,B or R,G,B,W order.
    auto [led, color] = std::div(port, nColorChannels);
    if (led >= 0 && led < nLeds)
    {
        // Flush the DOF write cache if we're writing to a new LED, or
        // we're re-writing the same channel of the last LED.  In the
        // first case, we assume that DOF has finished with its grouped
        // update of the last LED.  In the second case, we assume that
        // DOF is starting a new write to the same LED, so we should
        // send out the old one.
        uint32_t mask = dofCacheMask[color];
        if (dofCache.led >= 0 && (dofCache.led != led || (dofCache.mask & mask) != 0))
            FlushDOFCache();

        // cache the write
        dofCache.led = led;
        dofCache.val |= static_cast<uint32_t>(level) << dofBitOffset[color];
        dofCache.mask |= mask;
        dofCache.tWrite = time_us_64();

        // if this LED is fully written, flush the cache
        if (dofCache.mask == dofCache.fullMask)
            FlushDOFCache();
    }
}

uint8_t WS2812::GetDOF(int port) const
{
    auto [led, color] = std::div(port, nColorChannels);
    if (led >= 0 && led < nLeds)
    {
        // retrieve the level value, and pull out the desired color component
        uint32_t val = isParallel ? parallelDriver->GetNative(parallelStripIndex, led) : level[led];
        return static_cast<uint8_t>((val >> dofBitOffset[color]) & 0xFF);
    }
    else
    {
        // invalid port, so return a fixed 0x00 level
        return 0x00;
    }
}

void WS2812::SetNative(int led, uint32_t nativeVal)
{
    if (led >= 0 && led < nLeds)
    {
        if (isParallel)
            parallelDriver->SetNative(parallelStripIndex, led, nativeVal);
        else
            level[led] = nativeVal;
    }
}

uint32_t WS2812::GetNative(int led) const
{
    return (led >= 0 && led < nLeds) ?
        isParallel ? parallelDriver->GetNative(parallelStripIndex, led) : level[led] :
        0;
}

// Populate an output port query result buffer
void WS2812::PopulateDescs(PinscapePico::OutputDevDesc* &descs)
{
    for (auto &s : strips)
    {
        if (s != nullptr)
        {
            // Expose the entire strip as just one RGB port triplet (or RGBW
            // quartet), representing the control port.
            //
            // The primary reason we do this is practical: we're responding to a
            // query in the vendor interface protocol, and that query can't
            // handle more than a few hundred ports in the reply.  If we
            // responded with three ports per LED (for R, G, and B), we could
            // easily blow past the protocol limits, because WS2812 makes it not
            // just possible, but easy, to connect strips with hundreds or even
            // thousands of LEDs.  The device query just wasn't set up for that,
            // because it was designed befoer WS2812 support was added, when
            // there was just no practical way to attach so many individually
            // addressable devices.
            //
            // But we'd probably want to treat addressable LED strips as a
            // qualitatively different category anyway, for solid design
            // reasons.  From the user's perspective, the individual LEDs aren't
            // the "ports", any more than the individual pixels on a monitor
            // constitute "ports".  LED strips are better thought of as
            // composite devices containing many LEDs.  That's how DOF treats
            // them as well: DOF has its special "MX" port type that represents
            // a whole LED strip as a single DOF "port".
            descs->configIndex = s->configIndex;
            descs->devType = PinscapePico::OutputPortDesc::DEV_WS2812;
            descs->numPorts = s->nColorChannels;
            descs->numPortsPerChip = s->nColorChannels;
            descs->pwmRes = 256;
            descs->addr = 0;   // these devices have no equivalent of a bus address
            ++descs;
        }
    }
}

// Populate physical output port descriptions
void WS2812::PopulateDescs(PinscapePico::OutputDevPortDesc* &descs)
{
    for (auto &s : strips)
    {
        if (s != nullptr)
        {
            // expose a single RGB port triplet that represents the entire strip
            // (see the explanation in PopulateDescs(OutputDevDesc*))
            for (int i = 0 ; i < s->nColorChannels ; ++i, ++descs)
                descs->type = descs->TYPE_PWM;
        }
    }
}

// Populate an output level query result buffer
void WS2812::PopulateLevels(PinscapePico::OutputDevLevel* &dst)
{
    for (auto &s : strips)
    {
        if (s != nullptr)
        {
            // this interface sees the Control Port
            for (int i = 0 ; i < s->nColorChannels ; ++i, ++dst)
                dst->level = s->controlPort.level[i];
        }
    }
}

void WS2812::SetDevicePortLevel(int port, int pwmLevel)
{
    // validate the control port (0=R, 1=G, 2=B)
    if (port >= 0 && port < nColorChannels)
    {
        // set the control port level
        controlPort.level[port] = pwmLevel;

        // set DOF levels on this color channel across the strip
        for (int led = 0, dofPort = port ; led < nLeds ; ++led, dofPort += nColorChannels)
            SetDOF(dofPort, pwmLevel);
    }
}

size_t WS2812::VendorIfcQueryDescs(uint8_t *buf, size_t bufSize)
{
    // figure the size required WS2812DescList + one WS2812Desc per device
    using Header = PinscapePico::WS2812DescList;
    using Desc = PinscapePico::WS2812Desc;
    int numDevices = CountConfigurations();
    size_t replySize = sizeof(Header) + (numDevices * sizeof(Desc));

    // make sure there's room; if not, return 0 to indicate failure
    if (replySize > bufSize)
        return 0;

    // zero the buffer, to set predictable defaults for fields we don't explicitly set
    memset(buf, 0, replySize);

    // build the header
    Header *hdr = reinterpret_cast<Header*>(buf);
    hdr->cb = sizeof(Header);
    hdr->cbDesc = sizeof(Desc);
    hdr->numDescs = numDevices;

    // populate the device descriptors
    Desc *pdesc = reinterpret_cast<Desc*>(hdr + 1);
    for (auto &s : strips)
    {
        if (s != nullptr)
        {
            pdesc->nLeds = s->nLeds;
            pdesc->gpio = s->gp;
            if (s->isParallel) pdesc->flags |= Desc::F_PARALLEL_MODE;
            strncpy(pdesc->format, s->format.c_str(), 4);
            pdesc->bitRate = s->bitFreq;
            pdesc->refreshRate = s->refreshFreq;

            ++pdesc;
        }
    }

    // success - return the populated size
    return replySize;
}

size_t WS2812::VendorIfcQueryLevels(uint8_t *buf, size_t bufSize)
{
    // we need 4 bytes per LED
    size_t replySize = nLeds * 4;
    if (replySize > bufSize)
        return 0;

    // populate the buffer
    uint8_t *p = buf;
    for (int i = 0 ; i < nLeds ; ++i)
    {
        // get the value in native format
        uint32_t native = GetNative(i);

        // extract the R G B W elements into the reply buffer
        *p++ = static_cast<uint8_t>((native >> dofBitOffset[0]) & 0xFF);
        *p++ = static_cast<uint8_t>((native >> dofBitOffset[1]) & 0xFF);
        *p++ = static_cast<uint8_t>((native >> dofBitOffset[2]) & 0xFF);
        *p++ = static_cast<uint8_t>((native >> dofBitOffset[3]) & 0xFF);
    }

    // success
    return replySize;
}

// Console command handler - main static entrypoint
void WS2812::Command_main_S(const ConsoleCommandContext *c)
{
    // check for a <strip> index
    int stripNum = 0;
    int firstOptionIndex = 1;
    if (c->argc >= 2)
    {
        // try parsing the strip number
        int acc = 0;
        bool ok = false;
        bool haveChain = false;
        for (const char *p = c->argv[1] ; ; ++p)
        {
            if (*p == 0)
            {
                stripNum = acc;
                ok = true;
                break;
            }
            else if (isdigit(*p))
            {
                // accumulate the next digit
                acc = acc*10 + (*p - '0');
            }
            else
            {
                // anything else is invalid syntax, so this isn't a chain:chip designator
                break;
            }
        }

        // if we found a valid chain:chip designator, consume the argument;
        // otherwise reset everything to defaults if we didn't find valid syntax
        if (ok)
            ++firstOptionIndex;
        else
            stripNum = 0;
    }

    // look up the strip
    if (stripNum < 0 || stripNum >= strips.size() || strips[stripNum] == nullptr)
        return c->Printf("ws2812: no such strip number (%d)\n", stripNum);

    // get the strip object
    auto *strip = strips[stripNum].get();
    
    // proceed to the member function for the strip
    strip->Command_main(c, firstOptionIndex);
}

void WS2812::Command_main(const ConsoleCommandContext *c, int firstOptionIndex)
{
    // at least one argument is required
    int argi = firstOptionIndex;
    if (argi >= c->argc)
        return c->Usage();

    // scan arguments
    for ( ; argi < c->argc ; ++argi)
    {
        const char *a = c->argv[argi];
        if (strcmp(a, "-s") == 0 || strcmp(a, "--stats") == 0)
        {
            if (isParallel && parallelDriver != nullptr)
            {
                // parallel mode
                uint64_t dt = time_us_64() - stats.t0;
                auto &pstats = parallelDriver->stats;
                c->Printf(
                    "ws2812 - strip #%d (parallel mode)\n"
                    "  DMA TX cycles:         %llu\n"
                    "  Avg DMA TX time:       %llu us\n"
                    "  Avg refresh interval:  %llu us (%llu Hz)\n"
                    "  Xlat steps:            %llu\n"
                    "  Avg xlat step time:    %llu us\n"
                    "  Buffers prepared:      %llu\n"
                    "  Avg buffer prep time:  %llu us\n"
                    "  DMA buffer waits:      %llu\n"
                    "  DOF cache age-outs:    %llu\n",
                    configIndex,
                    pstats.nCycles,
                    pstats.nCycles != 0 ? pstats.dmaTotalTime/pstats.nCycles : 0,
                    pstats.nCycles != 0 ? dt/pstats.nCycles : 0,
                    dt != 0 ? 1000000ULL*pstats.nCycles/dt : 0,
                    pstats.nXlat,
                    pstats.nXlat != 0 ? pstats.xlatTotalTime/pstats.nXlat : 0,
                    pstats.nStaged,
                    pstats.nStaged != 0 ? pstats.stagingTotalTime/pstats.nStaged : 0,
                    pstats.nLateDMA,
                    stats.nAgedOut);
            }
            else
            {
                // regular non-parallel driver stats
                uint64_t dt = time_us_64() - stats.t0;
                c->Printf(
                    "ws2812 - strip #%d (standard mode)\n"
                    "  TX cycles:             %llu\n"
                    "  Avg TX time:           %llu us\n"
                    "  Avg refresh interval:  %llu us (%llu Hz)\n"
                    "  DOF cache age-outs:    %llu\n",
                    configIndex,
                    stats.nCycles,
                    stats.nCycles != 0 ? stats.dmaTotalTime/stats.nCycles : 0,
                    stats.nCycles != 0 ? dt/stats.nCycles : 0,
                    dt != 0 ? 1000000ULL*stats.nCycles/dt : 0,
                    stats.nAgedOut);
            }
        }
        else if (strcmp(a, "--reset-stats") == 0)
        {
            stats.Reset();
            c->Printf("ws2812 chain %d statistics reset\n", configIndex);
        }
        else if (strcmp(a, "-l") == 0 || strcmp(a, "--levels") == 0)
        {
            if (nColorChannels == 4)
            {
                for (int i = 0 ; i < nLeds ; ++i)
                {
                    uint32_t l = GetNative(i);
                    c->Printf("  %2dR: %3d, %2dG: %3d, %2dB: %3d, %2dW: %3d  (#%08lX)\n",
                              i + 1, (l >> 16) & 0xff,
                              i + 1, (l >> 24) & 0xff,
                              i + 1, (l >> 8) & 0xff, l & 0xff,
                              l);
                }
            }
            else
            {
                for (int i = 0 ; i < nLeds ; ++i)
                {
                    uint32_t l = GetNative(i);
                    c->Printf("  %2dR: %3d, %2dG: %3d, %2dB: %3d  (#%06lX)\n",
                              i + 1, (l >> 16) & 0xff,
                              i + 1, (l >> 24) & 0xff,
                              i + 1, (l >> 8) & 0xff,
                              l);
                }
            }
        }
        else if (isdigit(a[0]))
        {
            // parse it as a port=level setting:  <lednum><color>=<level>, <color> in R,G,B,W
            const char *p = a;
            int ledNum = 0;
            int colorNum = -1;
            int level = -1;

            // parse the port number
            for ( ; isdigit(*p) ; ledNum = ledNum*10 + *p++ - '0') ;

            // If there's a color channel character, it's a DOF port level setting: "1R=255".
            // Otherwise, it's an LED number and HTML hex color code setting: "3=#ff00ff"
            if (*p && *(p+1) == '#')
            {
                // LED port and hex color code - parse the color code
                uint32_t color = 0;
                p += 2;
                auto ParseHexDigit = [&color, &p]() {
                    color <<= 4;
                    char c = *p++;
                    if (isdigit(c))
                        color += (c - '0');
                    else if (c >= 'a' && c <= 'f')
                        color += (c - 'a' + 10);
                    else if (c >= 'A' && c <= 'F')
                        color += (c - 'A' + 10);
                    else
                        return false;

                    return true;
                };
                for (int i =  nColorChannels*2 ; i > 0 ; --i)
                {
                    if (!ParseHexDigit())
                        return c->Printf("Invalid hex color code in set (%s)\n", a);
                }

                // validate the LED number
                if (ledNum < 1 || ledNum > nLeds)
                    return c->Printf("Invalid LED number in set (%s); must be 1 to %d\n", a, nLeds);

                // suspend output management
                OutputManager::SuspendIfActive(c);

                // set the level
                uint32_t native;
                if (nColorChannels == 4)
                {
                    uint32_t r = (color >> 24) & 0xff;
                    uint32_t g = (color >> 16) & 0xff;
                    uint32_t b = (color >> 8) & 0xff;
                    uint32_t w = (color) & 0xff;
                    native = (r << dofBitOffset[0]) | (g << dofBitOffset[1]) | (b << dofBitOffset[2]) | (w << dofBitOffset[3]);
                    SetNative(ledNum - 1, native);
                }
                else
                {
                    uint32_t r = (color >> 16) & 0xff;
                    uint32_t g = (color >> 8) & 0xff;
                    uint32_t b = (color) & 0xff;
                    native = (r << dofBitOffset[0]) | (g << dofBitOffset[1]) | (b << dofBitOffset[2]);
                    SetNative(ledNum - 1, native);
                }

                // report success
                c->Printf("ws2812[%d] LED %d -> #%*X (native %08X)\n", configIndex, ledNum, nColorChannels*2, color, native);
            }
            else
            {
                // DOF port level setting - parse the color channel code
                switch (*p)
                {
                case 'r': case 'R': colorNum = 0; ++p; break;
                case 'g': case 'G': colorNum = 1; ++p; break;
                case 'b': case 'B': colorNum = 2; ++p; break;
                case 'w': case 'W': colorNum = 3; ++p; break;
                }
                
                // parse the '='
                if (*p == '=')
                {
                    // skip the '=' and parse the level
                    for (++p, level = 0 ; isdigit(*p) ; level = level*10 + *p++ - '0') ;
                }
                
                // validate syntax
                if (ledNum < 1 || ledNum > nLeds)
                    return c->Printf("Invalid LED number in set (%s); must be 1 to %d\n", a, nLeds);
                if (colorNum < 0 || colorNum == 3 && nColorChannels == 3)
                    return c->Printf("Invalid color channel name in set (%s); must be in R,G,B%s\n", a, nColorChannels == 3 ? "" : ",W");
                if (level < 0 || level > 255)
                    return c->Printf("Invalid brightness level in set (%s); must be 0 to 255\n", a);
                if (*p != 0)
                    return c->Printf("Invalid syntax in set (%s); extraneous extra text at end\n", a);
                
                // suspend output management
                OutputManager::SuspendIfActive(c);
                
                // translate the LED number + color channel to a DOF port number
                int portNum = ((ledNum - 1) * nColorChannels) + colorNum;
                
                // set the port
                SetDOF(portNum, level);

                // report success
                static const char *colorName[]{ "Red", "Green", "Blue", "White" };
                c->Printf("ws2812[%d] LED %d %s -> %d\n", configIndex, ledNum, colorName[colorNum], level);
            }
        }
        else
        {
            return c->Printf("74hc595: invalid option \"%s\"\n", a);
        }
    }
}

// ------------------------------------------------------------------------
//
// Parallel mode driver
//

// master list of parallel WS2812 drivers
std::vector<WS2812Parallel*> WS2812Parallel::all;

// construction
WS2812Parallel::WS2812Parallel(const std::list<WS2812*> &srcPorts)
{
    // make room for the ports in our internal list
    ports.reserve(srcPorts.size());

    // allocate and initialize our spin lock
    spinLockId = spin_lock_claim_unused(true);
    spinLock = spin_lock_init(spinLockId);

    // scan ports: build the description string, figure the GPIO range,
    // figure the fastest refresh time
    char buf[128] = "ws2812[";
    char *bufp = &buf[strlen(buf)];
    const char *sep = "";
    gpFirst = 32;
    gpLast = 0;
    refreshFreq = 0;
    for (auto &port : srcPorts)
    {
        // copy it to the port list
        ports.emplace_back(port);

        // append it to the port description
        snprintf(bufp, sizeof(buf) - (bufp - buf), "%s%d", sep, port->configIndex);
        bufp += strlen(bufp);
        sep = ",";

        // note the GPIO range
        if (port->gp < gpFirst) gpFirst = port->gp;
        if (port->gp > gpLast) gpLast = port->gp;

        // note the fastest refresh rate
        if (port->refreshFreq > refreshFreq) refreshFreq = port->refreshFreq;
    }

    // finish the description string
    if (bufp + 2 <= &buf[_countof(buf)]) *bufp++ = ']', *bufp++ = 0;
    portDesc = buf;

    // figure the refresh interval in microseconds
    refreshInterval_us = refreshFreq != 0 ? 1000000/refreshFreq : 1;

    // Figure the bits per LED.  All underlying LEDs must use the same
    // format, so can use any LED as the source of this information.
    nColorChannels = ports.front()->nColorChannels;
    bitsPerLed = ports.front()->nColorChannels * 8;
}

bool WS2812Parallel::Init()
{
    // scan ports
    nLeds = 0;
    for (auto &port : ports)
    {
        // frequency and format settings must be identical across devices
        if (port->bitFreq != ports.front()->bitFreq
            || port->format != ports.front()->format)
        {
            Log(LOG_ERROR, "WS2812: all parallel ports in a group must use the same frequency "
                "and data formats; port group %s will be disabled for this session\n", portDesc.c_str());
            return false;
        }

        // keep track of the longest daisy chain
        if (auto n = port->GetNumLeds(); n > nLeds)
            nLeds = n;
    }

    // Figure the shared level array layout.  The number of columns must be a
    // multiple of 8; the number of rows is the number of LEDs in the longest
    // underlying strip, times the number of color channels.
    nCols = ((ports.size() + 7) / 8) * 8;
    nRows = nColorChannels * nLeds;

    // Set the byte distance between 
    ledStride = nCols * nColorChannels;

    // Allocate a block of memory big enough for all of the level arrays
    // for all of the ports.  We'll stripe each port's LEDs horizontally
    // across this memory block, so that all of the LED #0's are
    // together in a contiguous memory block, all of the LED #1's are
    // together, etc.  This improves locality of reference in the bit
    // plane separation loop, which is our performance hot spot.
    int nPorts = ports.size();
    sharedLevelArray.reset(new uint32_t[nCols * nRows / sizeof(uint32_t)]);
    memset(sharedLevelArray.get(), 0, nCols * nRows);

    // tell each port its index in the shared level array
    for (int i = 0 ; i < nPorts ; ++i)
        ports[i]->parallelStripIndex = i;

    // Calculate the minimum DMA wait time.  The WS2812 protocol
    // requires 50us of LOW input between refresh cycles, to serve as a
    // latch signal.  To be on the safe side, pad this to 70us.  In
    // addition, we have to account for the time between DMA completion
    // and TX FIFO exhaustion, since the DMA IRQ fires as soon as DMA
    // stuffs the last element into the FIFO, at which point the PIO
    // will still have 8 elements (the FIFO depth) to clock out.  Each
    // element coresponds to one WS2812 bit, and the time per bit is
    // simply 1/bit-rate-in-Hz, so the FIFO clearance time is
    // 8/bit-rate-in-Hz.  Note that the frequency is in Hz but our time
    // units are microseconds, so we need a factor of 1e6 in the
    // numerator for unit conversion (which also conveniently lets
    // us do the calculation entirely in 32-bit int arithmetic).
    minDMAWaitTime = 70 + (8 * 1000000UL)/ports[0]->bitFreq;

    // Tentatively claim a free DMA channel.  This is an RAII object
    // that frees the channel if we exit before taking ownership.
    struct DMAClaim
    {
        DMAClaim() { ch = dma_claim_unused_channel(false); }
        ~DMAClaim() { if (ch >= 0) dma_channel_unclaim(ch); }
        int Release() { int ret = ch; ch = -1; return ret; }
        int ch = -1;
    } dmaClaim;
    if (dmaClaim.ch < 0)
    {
        Log(LOG_ERROR, "WS2812: unable to allocate a DMA channel for parallel port group %s\n", portDesc.c_str());
        return false;
    }

    // Allocate space for the DMA buffers.  We use two buffers, so that
    // we can prepare one buffer while DMA is clocking out the other
    // one.  Input to the PIO program consists of one DWORD per bit, per
    // LED, on the longest chain.
    dmaBufCnt = nLeds * bitsPerLed;
    dmaBufSpace.resize(dmaBufCnt * 2);
    dmaBuf[0] = dmaBufSpace.data();
    dmaBuf[1] = dmaBuf[0] + dmaBufCnt;

    // If an earlier instance has already loaded the PIO program, we can
    // use the existing copy, as long as there's an available state
    // machine on the same PIO unit.  All SM's on a PIO unit share the
    // same program storage, so the program can be reused as many times
    // as there are available SM's on the unit.  This is important
    // because PIO program storage space is extremely limited.
    for (auto &other : all)
    {
        if (other != nullptr && other->pio != nullptr
            && (this->piosm = pio_claim_unused_sm(other->pio, false)) >= 0)
        {
            // got it - attach to the same PIO
            this->pio = other->pio;
            this->pioOffset = other->pioOffset;

            // we can stop looking
            break;
        }
    }

    // if we couldn't attach to an existing copy of the program, load
    // a new one
    if (this->piosm < 0)
    {
        // try one PIO
        auto TryClaimPIO = [this](PIO pio)
        {
            // make sure there's space to load the program into this PIO
            if (!pio_can_add_program(pio, &ws2812_parallel_program))
                return false;

            // try claiming a state machine on the PIO
            this->piosm = pio_claim_unused_sm(pio, false);
            if (this->piosm < 0)
                return false;

            // success - add the program
            this->pioOffset = pio_add_program(pio, &ws2812_parallel_program);
            this->pio = pio;
            return true;
        };

        // try each PIO
        if (!TryClaimPIO(pio0) && !TryClaimPIO(pio1))
        {
            // Failed - log an error and return
            Log(LOG_ERROR, "WS2812: insufficient PIO resources for port group %s\n", portDesc.c_str());
            return false;
        }
    }

    // initialize the PIO program, which also initializes the GPIO pin
    ws2812_parallel_program_init(pio, piosm, pioOffset, gpFirst, gpLast - gpFirst + 1, ports[0]->bitFreq);

    // configure our DMA channel to write data to the PIO
    dmaConfig = dma_channel_get_default_config(dmaClaim.ch);
    channel_config_set_read_increment(&dmaConfig, true);
    channel_config_set_write_increment(&dmaConfig, false);
    channel_config_set_transfer_data_size(&dmaConfig, DMA_SIZE_32);
    channel_config_set_dreq(&dmaConfig, pio_get_dreq(pio, piosm, true));
    dma_channel_configure(dmaClaim.ch, &dmaConfig, &pio->txf[piosm], nullptr, dmaBufCnt, false);

    // successful setup - take ownership of the DMA channel
    dmaChannel = dmaClaim.Release();

    // set up the DMA completion interrupt
    irq_add_shared_handler(DMA_IRQ_0, &WS2812Parallel::DMAIRQ, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
    irq_set_enabled(DMA_IRQ_0, true);
    dma_channel_set_irq0_enabled(dmaChannel, true);

    // set all of my individual strip objects to point here
    for (auto &port : ports)
        port->parallelDriver = this;
    
    // reset statistics to set the zero point for DMA timing
    stats.Reset();

    // Don't start the first DMA cycle yet, since the second-core thread, which
    // prepares buffers for the DMA reader, hasn't started running yet.
    // Instead, set the "DMA restart needed" flag to let the thread know that it
    // should kick off DMA from user-mode context as soon as everything's going.
    dmaRestartNeeded = true;

    // confirm the configuration in the log
    Log(LOG_CONFIG, "WS2812: parallel group %s initialized; DIN on GP%d to GP%d, %d LED%s on longest chain, "
        "%d Hz refresh, %d bits/second, DMA channel %d, PIO %d.%d@%u, striped array %d columns x %d rows\n",
        portDesc.c_str(), gpFirst, gpLast, nLeds, nLeds == 1 ? "" : "s",
        refreshFreq, ports[0]->bitFreq, dmaChannel, pio_get_index(pio), piosm, pioOffset,
        nCols, nRows);

    // success
    return true;
}

// Start a DMA transmission
bool __not_in_flash_func(WS2812Parallel::StartDMASend)()
{
    // note the start time of the transmission
    tDMA = time_us_64();

    // If one of the buffers is marked as STAGED, take it as the next
    // DMA source.  Otherwise, the main thread must not have finished
    // preparing the other buffer yet, so set the "restart" flag to
    // tell the task loop to start DMA when the buffer is ready.
    if (TakeForDMA(0))
    {
        dma_channel_transfer_from_buffer_now(dmaChannel, dmaBuf[0], dmaBufCnt);
        return true;
    }
    else if (TakeForDMA(1))
    {
        dma_channel_transfer_from_buffer_now(dmaChannel, dmaBuf[1], dmaBufCnt);
        return true;
    }
    else
    {
        return false;
    }
}

// DMA completion IRQ - static entrypoint
void __not_in_flash_func(WS2812Parallel::DMAIRQ)()
{
    // notify each configured LED string
    for (auto &p : all)
    {
        if (p != nullptr)
        {
            // count statistics
            uint64_t now = time_us_64();
            p->stats.EndCycle(now - p->tDMA);

            // clear the interrupt status flag in the channel
            dma_channel_acknowledge_irq0(p->dmaChannel);

            // Calculate the start time for the next DMA transmission,
            // based on the refresh frequency.
            uint64_t tNext = p->tDMA + p->refreshInterval_us;
            uint64_t dt = tNext < now ? 0 : tNext - now;

            // apply the minimum wait time, to allow the PIO to finish
            // consuming the TX FIFO contents and then hold the output
            // LOW for the 50us (minimum) latch period required between
            // refresh cycles
            if (dt < p->minDMAWaitTime)
                dt = p->minDMAWaitTime;

            // We're in IRQ context, so we can't just sit here waiting
            // for this time to elapse.  We need to return ASAP to let
            // the main program go about its business.  So set an alarm
            // timer that fires after the delay.
            add_alarm_in_us(dt, &WS2812Parallel::OnAlarm, p, true);
        }
    }
}

// DMA completion IRQ - member function
int64_t __not_in_flash_func(WS2812Parallel::OnAlarm)(alarm_id_t id, void *ctx)
{
    // the user data context is 'this'
    auto *self = reinterpret_cast<WS2812Parallel*>(ctx);

    // start the new DMA transfer
    if (!self->StartDMASend())
    {
        // no buffer availble - count the late DMA translation, and flag
        // that a restart is needed in the main loop
        ++self->stats.nLateDMA;
        self->dmaRestartNeeded = true;
    }

    // this is a one shot, so return 0 for "done, do not repeat"
    return 0;
}

// secondary core task
void __not_in_flash_func(WS2812Parallel::SecondCoreTask)()
{
    // translate one LED in each parallel port group
    for (auto &s : all)
        s->Translate();
}

// translate the next LED into the DMA buffer
void __attribute__((optimize("O3"))) __not_in_flash_func(WS2812Parallel::Translate)()
{
    // check if we need to start the next DMA cycle
    if (dmaRestartNeeded)
    {
        // clear the restart flag presumptively; we need to do this before
        // the restart to ensure that there's no race condition with the
        // DMA interrupt once DMA starts
        dmaRestartNeeded = false;

        // try restarting; if that fails, put the flag back
        if (!StartDMASend())
            dmaRestartNeeded = true;
    }

    // check for a translation in progrss
    if (xlat.whichBuffer >= 0)
    {
        // Mark the start time of this pass, for statistics collection.  The
        // goal is to complete each pass (i.e., each call to this method) in a
        // very short time so that we don't block the second-core task thread
        // for long enough to cause latency in its other work.  However, each
        // call should do enough work that we complete our job of translating
        // the entire DMA buffer under construction in less time that it takes
        // to transmit the last buffer out of the PIO, so that a new buffer is
        // ready by the time the current DMA finishes.  20us per pass seems to
        // be a good balance point.
        uint64_t t0 = time_us_64();

        // Our whole job here is to extract bit planes from the parallel LED
        // strips, to feed into the parallel-mode WS2812 PIO program.  The PIO
        // program takes input in the form of 32-bit DWORDs.  Each PIO DWORD
        // input contains all of the LED bits across the whole set of strips for
        // one WS2812 transmit cycle, arranged in the DWORD in order of the
        // underlying GPIO pins, with the lowest-numbered GPIO pin at the least
        // significant bit of the DWORD.  In other words, we have to feed the
        // data into the PIO in the form of "bit planes".  The WS2812 protocol
        // sends data most significant bit first, so for each row of LEDs, we
        // have to extra the high bit of each Green channel and pack all of
        // those high bits into the first DWORD in the DMA buffer, then we
        // extract bit 6 of each Green channel and stuff these into the second
        // DWORD of the DMA buffer, and so on, repeating for red and blue
        // channels.
        //
        // This bit rearrangement into bit planes is equivalent to a matrix
        // transposition, if we think of each input byte as a row in a matrix
        // where each position is a single bit.  If we stack 8 consecutive
        // inputs this way, we get a square 8x8 bit matrix, and transposing this
        // produces a new 8x8 matrix with the input rows forming the output
        // columns, which is equivalent to separateion into bit planes.  There
        // are several well-known algorithms for bit matrix transposition, but
        // there's one for that optimizes especially well on RP2040 ARM
        // architecture, known as "SIMD within a register", a/k/a SWAR.
        // 
        // The outer loop works through source rows.  We complete one entire row
        // on each loop pass.  Each row consists of like color components for
        // the same LED position of each LED strip: all of the green components
        // for LED #0 on each strip, all of the red for LED #22, etc.
        //
        // We limit the loop to about 16 transpositions, so that we don't block
        // here for more than about 16us (each iteration of the transposition
        // algorithm takes about 1us on RP2040).  This is important beacuse the
        // second-core task thread also manages button inputs, which require
        // extremely low latency, and thus extremely short overall loop times.
        // The chosen limit allows us to process 16 8-byte blocks on each call,
        // or about 5 LEDs worth of data, given a typical setup with 8 or fewer
        // parallel strips.  That lets us comfortably finish a full translation
        // pass in less time than the DMA transmission takes, which is our goal,
        // so that we'll have the next DMA buffer ready by the time the last DMA
        // transmission ended.  A fully loaded second-core loop runs in abouty
        // 60us on average, and the DMA send takes 30us per LED (based on the
        // longest strip in our collection), so we get called about once for
        // every two LEDs in the DMA transmission.  To keep up, then, we only
        // have to transform two LEDs worth of data on every call.  Doing a few
        // more ensrues that we stay well ahead.  We don't want to do too many
        // at a time, though, because the more we do, the longer we block the
        // second-core loop, so we just want to pick a level that keeps us
        // reliably ahead without working unnecessarily far ahead.
        const uint32_t *src = sharedLevelArray.get() + (xlat.row * nCols / sizeof(uint32_t));
        for (int nTransposes = 0 ; xlat.row < nRows && nTransposes < 16 ; ++xlat.row)
        {
            // Loop over 8-column groups.  The number of columns is always a
            // multiple of 8 - we add extra columns at initialization if
            // necessary to make sure of that.  This constraint speeds up
            // the core algorithm by giving it fixed-size input, with no
            // need for special cases for different sizes.
            uint8_t *dstStripe = reinterpret_cast<uint8_t*>(xlat.dst);
            for (int col = 0 ; col < nCols ; col += 8, dstStripe++, ++nTransposes)
            {
                // hold the spin lock while reading, to ensure the
                // striped values for a given LED are coherent
                uint32_t irqStatus = spin_lock_blocking(spinLock);
                
                // load the next 8 color values
                uint32_t x = *src++;
                uint32_t y = *src++;
                
                // release the lock
                spin_unlock(spinLock, irqStatus);
                
                //
                // 8x8 bit matrix transposition, using the "SIMD within a
                // register" algorithm.  This algorithm optimizes well on the
                // RP2040 ARM architecture.
                //
                
                // Stage 1: Swap 4x4 bit blocks
                uint32_t t = (x ^ (x >> 7)) & 0x00AA00AAu;
                x = x ^ t ^ (t << 7);
                t = (y ^ (y >> 7)) & 0x00AA00AAu;
                y = y ^ t ^ (t << 7);
                
                // Stage 2: Swap 2x2 bit blocks
                t = (x ^ (x >> 14)) & 0x0000CCCCu;
                x = x ^ t ^ (t << 14);
                t = (y ^ (y >> 14)) & 0x0000CCCCu;
                y = y ^ t ^ (t << 14);

                // Stage 3: Interleave x and y nibbles into final bit-planes
                t = (x & 0x0F0F0F0Fu) | ((y << 4) & 0xF0F0F0F0u);
                y = ((x >> 4) & 0x0F0F0F0Fu) | (y & 0xF0F0F0F0u);
                x = t;
                
                // Interleave the outputs into the DMA DWORDs.
                //
                // The output from the 8x8 transform arranges the planes into bytes
                // of x and y:
                //  y contains bit-planes 7 6 5 4    (low-order byte first)
                //  x contains bit-planes 3 2 1 0    (low-order byte first)
                //
                // The PIO input takes the bit planes in the same order as the WS2812
                // protocol, MSB to LSB.  The DMA input is in 32-bit DWORDs, so place
                // the bit-plane bytes into the DMA buffer at staggered 4-byte offsets.
                // If we have additional 8-column groups, each additional pass through
                // this step will deposit them into the next higher-order byte of each
                // DWORD, since dstStripe will be incremented by one byte in the loop
                // reinit.  This will compose the DMA DWORDs in the proper bit order for
                // any number of columns from 1 to 32.  (There's no point in extending
                // this algorithm beyond 32 bits, since it would be impossible to drive
                // more than 32 WS2812 strips in parallel with an RP2040 anyway: each
                // strip requires its own GPIO, and RP2040 has fewer than 32 GPIOs.)
                dstStripe[0]  = static_cast<uint8_t>(y >> 24);
                dstStripe[4]  = static_cast<uint8_t>(y >> 16);
                dstStripe[8]  = static_cast<uint8_t>(y >> 8);
                dstStripe[12] = static_cast<uint8_t>(y >> 0);
                dstStripe[16] = static_cast<uint8_t>(x >> 24);
                dstStripe[20] = static_cast<uint8_t>(x >> 16);
                dstStripe[24] = static_cast<uint8_t>(x >> 8);
                dstStripe[28] = static_cast<uint8_t>(x >> 0);
            }

            // Advance past the 8 decoded bit planes.  We always decode exactly
            // 8 bits planes i the "row" loop, no matter how many columns there are,
            // since the inner loop always completes all columns.
            xlat.dst += 8;
        }

        // collect statistics on this translation run
        uint64_t t1 = time_us_64();
        stats.xlatTotalTime += t1 - t0;
        stats.nXlat += 1;

        // If we're done with this pass, stage the buffer to DMA
        if (xlat.row >= nRows)
        {
            // hand off the buffer to DMA
            bufOwner[xlat.whichBuffer] = BufOwner::Staged;

            // xlat is no longer active
            xlat.whichBuffer = -1;

            // count the statistics for the total translation time
            stats.stagingTotalTime += t1 - xlat.t0;
            stats.nStaged += 1;
        }
    }
    else
    {
        // Translation is not currently in progress.  Check to see if DMA has
        // handed off a buffer for us to fill for the next round.
        if (bufOwner[0] == BufOwner::MainThread)
        {
            // start work on buffer 0
            xlat.whichBuffer = 0;
            xlat.dst = dmaBuf[0];
        }
        else if (bufOwner[1] == BufOwner::MainThread)
        {
            // start work on buffer 1
            xlat.whichBuffer = 1;
            xlat.dst = dmaBuf[1];
        }
        else
        {
            // No buffer available - there's nothing to do right now.
            // This happens between the time when we hand off a buffer
            // to the DMA thread (by marking it as staged), and DMA
            // completing transmission of the current DMA buffer, during
            // which time BOTH buffers are owned by DMA.  The DMA thread
            // will return ownership of the completed buffer to us when
            // the DMA IRQ fires, so for now we have no work to do.
            return;
        }

        // mark the start time for statistics
        xlat.t0 = time_us_64();

        // reset the row counter
        xlat.row = 0;
    }
}
