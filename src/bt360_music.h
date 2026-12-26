#ifndef BT360_MUSIC_H
#define BT360_MUSIC_H

#include <xtl.h>
#include <stdint.h>

/*
 * Music folder player: plays the MP3 songs of the folder named in Hdd1:\bt360_music.cfg (default Hdd1:\Music)
 * with its own decoder (minimp3) on a system thread, so the music goes on after the title that started it exits.
 * The audio code mixes it into the Bluetooth headset stream (BtMusic_Mix). Commands are the BT360_MUSIC_* values
 * in bt360_ipc.h.
 */

#ifdef __cplusplus
extern "C" {
#endif

VOID  BtMusic_Init(VOID);             /* worker thread, once: starts the music thread */
VOID  BtMusic_Command(DWORD cmd);     /* any thread: queue a command for the music thread */
DWORD BtMusic_GetState(VOID);         /* BT360_MUSIC_STATE_* (same values as AVRCP's stopped/playing/paused) */
VOID  BtMusic_TickPassive(VOID);      /* worker thread: Guide hotkeys */
DWORD BtMusic_GetVolume(VOID);        /* music volume, 0..100 */
DWORD BtMusic_GetGameVolume(VOID);    /* game audio volume in the headset, 0..100 */
VOID  BtMusic_Mix(int16_t* dstStereo, uint32_t numFrames, uint32_t gainQ15); /* audio code: add the music */

#ifdef __cplusplus
}
#endif

#endif /* BT360_MUSIC_H */
