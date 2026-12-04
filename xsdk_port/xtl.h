#ifndef BT360_XSDK_XTL_H
#define BT360_XSDK_XTL_H

#include <stddef.h>
#include <stdint.h>

/* XDK spelling, used by the unchanged DMA buffers in this fork. */
#define align(n) aligned(n)
#define __declspec(attribute) __attribute__((attribute))
static inline void __lwsync(void) { __asm__ __volatile__("lwsync" ::: "memory"); }

typedef uint8_t BYTE, UCHAR;
typedef uint16_t WORD, USHORT;
typedef uint32_t DWORD, ULONG;
typedef int32_t LONG, BOOL;
typedef int16_t SHORT;
typedef uint8_t BOOLEAN;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uint32_t ULONG_PTR;
typedef uint16_t WCHAR;
typedef void VOID;
typedef void* PVOID;
typedef const void* PCVOID;
typedef char* PCHAR;
typedef const char* PCSTR;
typedef const WCHAR* LPCWSTR;
typedef BYTE* PBYTE;
typedef WORD* PWORD;
typedef USHORT* PUSHORT;
typedef ULONG* PULONG;
typedef DWORD* PDWORD;
typedef BOOL* PBOOL;
typedef void* HANDLE;
typedef HANDLE* PHANDLE;
typedef void* LPVOID;

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define WINAPI
#define APIENTRY
#define CALLBACK
#define THREAD_PRIORITY_HIGHEST 2

DWORD GetTickCount(VOID);

typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY* Flink;
    struct _LIST_ENTRY* Blink;
} LIST_ENTRY, *PLIST_ENTRY;

typedef struct _XINPUT_GAMEPAD {
    WORD wButtons;
    BYTE bLeftTrigger;
    BYTE bRightTrigger;
    int16_t sThumbLX;
    int16_t sThumbLY;
    int16_t sThumbRX;
    int16_t sThumbRY;
} XINPUT_GAMEPAD;
typedef XINPUT_GAMEPAD* PXINPUT_GAMEPAD;

typedef struct _XINPUT_STATE {
    DWORD dwPacketNumber;
    XINPUT_GAMEPAD Gamepad;
} XINPUT_STATE;

typedef struct _XINPUT_VIBRATION {
    WORD wLeftMotorSpeed;
    WORD wRightMotorSpeed;
} XINPUT_VIBRATION;

#define XUSER_INDEX_ANY 0xFFu
#define ERROR_SUCCESS 0u
#define ERROR_DEVICE_NOT_CONNECTED 1167u
#define ERROR_INVALID_PARAMETER 87u
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_GENERIC_READ 0x00120089u
#define FILE_GENERIC_WRITE 0x00120116u
#define SYNCHRONIZE 0x00100000u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u
#define FILE_SHARE_READ 0x00000001u
#define FILE_SHARE_WRITE 0x00000002u
#define FILE_APPEND_DATA 0x00000004u
#define XINPUT_DEVTYPE_GAMEPAD 0x01u
#define XINPUT_DEVSUBTYPE_GAMEPAD 0x01u

#define XINPUT_GAMEPAD_DPAD_UP        0x0001u
#define XINPUT_GAMEPAD_DPAD_DOWN      0x0002u
#define XINPUT_GAMEPAD_DPAD_LEFT      0x0004u
#define XINPUT_GAMEPAD_DPAD_RIGHT     0x0008u
#define XINPUT_GAMEPAD_START          0x0010u
#define XINPUT_GAMEPAD_BACK           0x0020u
#define XINPUT_GAMEPAD_LEFT_THUMB     0x0040u
#define XINPUT_GAMEPAD_RIGHT_THUMB    0x0080u
#define XINPUT_GAMEPAD_LEFT_SHOULDER  0x0100u
#define XINPUT_GAMEPAD_RIGHT_SHOULDER 0x0200u
#define XINPUT_GAMEPAD_GUIDE          0x0400u
#define XINPUT_GAMEPAD_A              0x1000u
#define XINPUT_GAMEPAD_B              0x2000u
#define XINPUT_GAMEPAD_X              0x4000u
#define XINPUT_GAMEPAD_Y              0x8000u

static inline LONG InterlockedIncrement(volatile LONG* value) {
    return __atomic_add_fetch(value, 1, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedExchange(volatile LONG* value, LONG replacement) {
    return __atomic_exchange_n(value, replacement, __ATOMIC_SEQ_CST);
}

#endif
