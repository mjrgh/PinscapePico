// Pinscape Pico - PWM Worker - logger
// Copyright 2024, 2025 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//

#include <stdio.h>
#include <pico/stdlib.h>

// Log buffer.  This is a circular buffer where we store log text
// until we can send it through the USB interface.
struct LogBuffer
{
    // Add text to the buffer (null-terminated)
    void Add(const char *txt);

    // are any bytes ready?
    bool IsReady() const { return read != write; }

    // read bytes, up to the given limit; returns the number of bytes actually copied
    size_t Read(char *buf, size_t maxBytes);

    // buffer space
    static const int BUF_SIZE = 16*1024;
    char buf[BUF_SIZE];

    // read/write pointers
    int read = 0;
    int write = 0;
};
extern LogBuffer logBuffer;

// log level
enum LogLevel
{
    LOG_INFO,
    LOG_WARNING,
    LOG_ERROR
};

// log a message
void LogV(LogLevel level, const char *f, va_list va);
void Log(LogLevel level, const char *msg, ...);
