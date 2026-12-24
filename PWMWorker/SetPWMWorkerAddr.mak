# Pinscape Pico - PWM Worker Program makefile
# Copyright 2024 Michael J Roberts / BSD-3-Clause license / NO WARRANTY

OBJ = .\obj\          # trailing backslash
BIN = .\exe\          # trailing backslash
WINAPI = ..\WinAPI\   # trailing backslash
CFLAGS = /EHsc /std:c++17 /c
LD = link

APIOBJS = \
    $(OBJ)RP2BootLoaderInterface.obj \
    $(OBJ)PWMWorkerControlInterface.obj

PROGOBJS = \
    $(OBJ)SetPWMWorkerAddr.obj \
    $(OBJ)PWMWorkerLogger.obj

SETOBJS = \
    $(OBJ)SetPWMWorkerAddr.obj \
    $(APIOBJS)

LOGOBJS = \
    $(OBJ)PWMWorkerLogger.obj \
    $(APIOBJS)

all: $(BIN)SetPWMWorkerAddr.exe $(BIN)PWMWorkerLogger.exe

clean:
    del $(PROGOBJS) $(APIOBJS) $(BIN)SetPWMWorkerAddr.exe $(BIN)PWMWorkerLogger.exe

$(OBJ)RP2BootLoaderInterface.obj : $(WINAPI)RP2BootLoaderInterface.cpp

$(OBJ)PWMWorkerControlInterface.obj : $(WINAPI)PWMWorkerControlInterface.cpp

$(BIN)SetPWMWorkerAddr.exe: $(SETOBJS)
    $(LD) /out:$@ $(SETOBJS)

$(BIN)PWMWorkerLogger.exe: $(LOGOBJS)
    $(LD) /out:$@ $(LOGOBJS)

.SUFFIXES: .obj.cpp

.cpp{$(OBJ)}.obj:
    $(CC) $(CFLAGS) /Fo$(OBJ) $<

{$(WINAPI)}.cpp{$(OBJ)}.obj:
    $(CC) $(CFLAGS) /Fo$(OBJ) $<
