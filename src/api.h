#pragma once
#ifdef __cplusplus
extern "C" {
#endif

// Call serially from one worker. Connection and polling never send TX commands.
// ReturnKey and UndoKey identify the native record and noise button transitions.
// Resolve exactly once with restoreMic (enabled) or disconnectMic (native).
enum {
    Waiting=0, Ready=1, ReturnKey=2, UndoKey=3, Busy=4, Unsafe=5, NoSpace=6,
    Interrupted=7, HardwareError=8, WrongDevice=9
};
int connectMic(void);
int nextPower(void);
int restoreMic(void);
void disconnectMic(void);
int resetMicInterface(void);

#ifdef __cplusplus
}
#endif
