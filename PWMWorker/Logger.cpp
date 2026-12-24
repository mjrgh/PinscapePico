// Pinscape Pico - PWM Worker - logger
// Copyright 2024, 2025 Michael J Roberts / BSD-3-Clause license / NO WARRANTY
//

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <alloca.h>
#include <pico/stdlib.h>
#include "Logger.h"

// log buffer
LogBuffer logBuffer;

void LogBuffer::Add(const char *txt)
{
    // add the bytes
    while (*txt != 0)
    {
        // add this byte
        buf[write] = *txt++;

        // advance the write pointer
        if (++write >= BUF_SIZE)
            write = 0;

        // if we collided with the read pointer, delete up to the next newline
        if (write == read)
        {
            for (;;)
            {
                // note and drop the next character
                char c = buf[read];
                if (++read >= BUF_SIZE)
                    read = 0;

                // if we just dropped a newline, or the buffer is empty, stop here
                if (c == '\n' || read == write)
                    break;
            }
        }
    }
}

size_t LogBuffer::Read(char *dst, size_t maxBytes)
{
    size_t nCopied = 0;
    while (read != write && nCopied < maxBytes)
    {
        // copy one byte
        dst[nCopied++] = buf[read];

        // consume it
        if (++read >= BUF_SIZE)
            read = 0;
    }

    return nCopied;
}

void LogV(LogLevel level, const char *f, va_list va)
{
    // there's nothing to do if the string is null or empty
    if (f == nullptr || f[0] == 0)
        return;

    // Measure the size of the formatted string
    va_list vaCount;
    va_copy(vaCount, va);
    int len = vsnprintf(nullptr, 0, f, vaCount);
    va_end(vaCount);

    // if we can't format it, drop it
    if (len < 0)
        return;

    // get the level string
    const char *levelStr = "";
    switch (level)
    {
    case LOG_INFO:
        levelStr = "[Info]    ";
        break;

    case LOG_WARNING:
        levelStr = "[Warning] ";
        break;

    case LOG_ERROR:
        levelStr = "[Error]   ";
        break;
    }

    // allocate space on the stack for the text, plus a null terminator,
    // plus the message type prefix
    size_t levelStrLen = strlen(levelStr);
    char *buf = static_cast<char*>(alloca(len + levelStrLen + 1));
    if (buf != nullptr)
    {
        // add the level string
        memcpy(buf, levelStr, levelStrLen);
        
        // format the text and add it to the ring buffer
        if (vsnprintf(buf + levelStrLen, len + 1, f, va) >= 0)
        {
            // add it to the log buffer
            logBuffer.Add(buf);
        }
    }
}

void Log(LogLevel level, const char *msg, ...)
{
    // pass the varargs through to the va_list function
    va_list va;
    va_start(va, msg);
    LogV(level, msg, va);
    va_end(va);
}



