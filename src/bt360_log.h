#ifndef BT360_LOG_H
#define BT360_LOG_H

#include <xtl.h>

/*
 * Lock-free / spinlock-protected ring logger safe at DISPATCH_LEVEL (CPU 2 USB
 * callbacks) and flushed strictly at PASSIVE_LEVEL by a dedicated logger thread to
 * \Device\Harddisk0\Partition1\bt360.log (/Hdd1/bt360.log).
 */
VOID BtLog_Init(VOID);
VOID BtLog_Printf(const char* fmt, ...);
VOID BtLog_FlushToDisk(VOID);
VOID BtLog_SlowStage(const char* stage, DWORD started);
/* TRUE if an NT path such as \Device\Harddisk0\Partition1\x.txt exists (PASSIVE_LEVEL only) */
BOOL BtFile_Exists(const char* ntPath);

#endif /* BT360_LOG_H */
