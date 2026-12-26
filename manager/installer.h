#ifndef BLUE360_INSTALLER_H
#define BLUE360_INSTALLER_H

#include <xtl.h>

/* Self-install: copy the plugin shipped next to the app (game:\bt360.xex) to Hdd1:\bt360.xex and register it
 * in every DashLaunch launch.ini found on Usb0-2 and Hdd1 (backup in launch.ini.bak next to each). */
typedef enum _INST_RESULT {
    INST_OK = 0,
    INST_NO_LAUNCHINI,   /* no DashLaunch launch.ini found */
    INST_NO_SLOT,        /* plugin1..plugin5 all taken */
    INST_WRITE_FAIL,     /* could not read the bundled plugin or write the HDD */
    INST_SELFTEST_FAIL   /* launch.ini editor failed its own check: nothing touched */
} INST_RESULT;

BOOL        Inst_PluginBundled(VOID);
BOOL        Inst_LaunchIniExists(VOID);
const char* Inst_IniPath(int i);            /* launch.ini places checked, in DashLaunch order; NULL past the end */
BOOL        Inst_IniHasPlugin(int i);       /* that launch.ini has an active line loading bt360.xex */
WORD        Inst_KernelBuild(VOID);         /* 17559 on the last dashboard */
INST_RESULT Inst_Install(int* outDisabled); /* outDisabled: UsbdSecPatch/hiddriver360 lines turned off */
VOID        Inst_Reboot(VOID);              /* full console restart (files written by Inst_Install are already flushed) */

#endif /* BLUE360_INSTALLER_H */
