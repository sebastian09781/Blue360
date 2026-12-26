/*
 * Blue360 in the Xbox Guide: "Multimedia Blue360" (Proposal 3 — Quick 1-click devices + icons).
 *
 * The Guide's Multimedia tab (Tab3) drives Blue360 directly without leaving the active game:
 *   - Upper 5 rows (XuiButtonGuide with 20x20 right icons via memory:// PNGs):
 *       * Main view: up to 3 paired Bluetooth devices (A = connect/disconnect),
 *         "Buscar y emparejar nuevo", "Mas opciones y Manager".
 *       * Inline subviews (B = back, never closes the game or breaks Guide tabs):
 *         Pair (live 30 s scan), More (All devices, Mute, Open Manager, Native Xbox apps),
 *         Devices (paged list), Native (shows Xbox's 4 original rows), Volume (Music/Game/Mute).
 *   - Lower song row (clean song title, no prefix symbols, music icon on the right) and
 *     six-button playback bar (native icons from section://@0,hud#).
 *
 * Clean-room: written from the XDK 21256 headers and docs (xuibase.h, xuielement.h,
 * xuimessage.h, xuiresource.h), xam ordinals from Xenia's xam_table.inc (BSD-3),
 * and public facts about the 17559 Guide.
 *
 * Every XUI call runs on the Guide's own thread: in the XuiSceneCreate hook, in our class
 * procs and in their timers. The worker thread only installs the hook and clears the flag.
 */
#include "krnl_usbd.h"
#include "bt360_detour.h"
#include "bt360_guide.h"
#include "bt360_guide_icons.h"
#include "bt360_ipc.h"
#include "bt360_lang.h"
#include "bt360_log.h"
#include "bt360_music.h"
#include <string.h>

#define GUIDE_OFF_FLAG   "\\Device\\Harddisk0\\Partition1\\bt360_singuia.flag"
#define GUIDE_CRASH_FLAG "\\Device\\Harddisk0\\Partition1\\bt360_guia.flag"
#define GUIDE_CRASH_FLAG2 "\\Device\\Harddisk0\\Partition1\\bt360_guia2.flag" /* one failure already on record */
#define GUIDE_MAP_FLAG   "\\Device\\Harddisk0\\Partition1\\bt360_guia_mapa.flag"
#define GUIDE_MAP_FILE   "\\Device\\Harddisk0\\Partition1\\bt360_guia_mapa.txt"

#ifndef FILE_DELETE_ON_CLOSE
#define FILE_DELETE_ON_CLOSE 0x00001000UL
#endif
#ifndef DELETE
#define DELETE 0x00010000UL
#endif

/* ---- XUI types, same layout as the XDK headers ---- */
typedef struct _GXOBJ*   GXOBJ;
typedef struct _GXCLASS* GXCLASS;
typedef struct _GXBRUSH* GXBRUSH;

typedef struct { DWORD cbSize; DWORD dwMessage; BOOL bHandled; DWORD cbData; void* pvData; } GX_MSG;
typedef struct { DWORD dwKeyCode; WCHAR wch; DWORD dwFlags; BYTE UserIndex; } GX_INPUT;
typedef struct { DWORD nId; } GX_TIMER;
typedef struct { BOOL bShow; } GX_SHOW;
typedef struct { float fWidth; float fHeight; } GX_BOUNDS;
typedef struct { void* pvInitData; } GX_INIT;
typedef struct {
    int iItem; int iData; BOOL bItemData; LPCWSTR szText; float fPointSizeOverride;
    BOOL bDisplay; float fVScroll; DWORD dwStyleFlags; int nTextFormatInfo; void* pTextFormatInfo;
} GX_TEXT;
typedef struct { int iItem; int iData; BOOL bItemData; BOOL bDirty; LPCWSTR szPath; void* hBrush; void* hObj; } GX_IMAGE;
typedef struct { float x; float y; float z; } GX_VEC3;
typedef struct { DWORD type; union { BOOL b; DWORD u; float f; WCHAR* sz; BYTE raw[16]; } v; DWORD spare[3]; } GX_PROPVAL;

typedef HRESULT (APIENTRY *GX_PROC)(GXOBJ hObj, GX_MSG* pMsg, void* pvThis);
typedef HRESULT (APIENTRY *GX_CREATE)(GXOBJ hObj, void** ppvObj);
typedef HRESULT (APIENTRY *GX_DESTROY)(void* pvObj);
typedef struct {
    DWORD cbSize; LPCWSTR szClassName; LPCWSTR szBaseClassName; LPCWSTR szClassDetails;
    GX_PROC ObjectProc; GX_CREATE CreateInstance; GX_DESTROY DestroyInstance;
    const void* pPropDefs; DWORD dwPropDefCount; BOOL bExtensionClass;
} GX_CLASS;

#define GXM_GET_BOUNDS        6u
#define GXM_SKIN_CHANGED      9u
#define GXM_DESTROY           10u
#define GXM_GET_SHOWSTATE     17u
#define GXM_SET_SHOWSTATE     18u
#define GXM_INIT              19u
#define GXM_KEYDOWN           36u
#define GXM_KEYUP             37u
#define GXM_TIMER             39u
#define GXM_SET_SOURCE_TEXT   2016u
#define GXM_GET_SOURCE_IMAGE  2017u
#define GXM_SET_SOURCE_IMAGE  2018u
#define GX_EPT_FLOAT          4u
#define GX_EPT_STRING         5u
#define ROW_H_DEFAULT         28.0f
#define ROW_W_DEFAULT         323.0f
#define GX_NAV_DOWN           1u

/* ---- xam exports (ordinals checked line by line against xam_table.inc) ---- */
static struct {
    void    (APIENTRY *LaunchTitleEx)(const char* szPath, const char* szMount, const char* szCmd, DWORD flags); /* 421 XamLoaderLaunchTitleEx */
    HRESULT (APIENTRY *BubbleMessage)(GXOBJ hObj, GX_MSG* pMsg);                         /* 802 XuiBubbleMessage */
    HRESULT (APIENTRY *CreateObject)(LPCWSTR szClass, GXOBJ* phObj);                     /* 805 */
    HRESULT (APIENTRY *DestroyObject)(GXOBJ hObj);                                       /* 806 */
    GXOBJ   (APIENTRY *DynamicCast)(GXOBJ hObj, GXCLASS hClass);                         /* 807 */
    HRESULT (APIENTRY *AddChild)(GXOBJ hObj, GXOBJ hChild);                              /* 808 */
    HRESULT (APIENTRY *GetFirstChild)(GXOBJ hObj, GXOBJ* phChild);                       /* 811 */
    HRESULT (APIENTRY *GetId)(GXOBJ hObj, LPCWSTR* pszId);                               /* 814 */
    HRESULT (APIENTRY *GetNext)(GXOBJ hObj, GXOBJ* phNext);                              /* 816 */
    HRESULT (APIENTRY *GetParent)(GXOBJ hObj, GXOBJ* phParent);                          /* 817 */
    GXOBJ   (APIENTRY *GetUserFocus)(BYTE user);                                         /* 818 */
    HRESULT (APIENTRY *SetBounds)(GXOBJ hObj, float w, float h);                         /* 822 */
    HRESULT (APIENTRY *SetFocus)(GXOBJ hObj);                                            /* 823 */
    HRESULT (APIENTRY *SetUserFocus)(GXOBJ hObj, BYTE user);                             /* 824 */
    GXCLASS (APIENTRY *FindClass)(LPCWSTR szClass);                                      /* 826 */
    HRESULT (APIENTRY *GetClass)(GXCLASS hClass, GX_CLASS* pClass);                      /* 829 */
    GXCLASS (APIENTRY *GetObjectClass)(GXOBJ hObj);                                      /* 830 */
    HRESULT (APIENTRY *GetProperty)(GXOBJ hObj, DWORD id, DWORD idx, GX_PROPVAL* pVal);  /* 839 */
    HRESULT (APIENTRY *GetPropertyId)(GXOBJ hObj, LPCWSTR szName, DWORD* pId);           /* 840 */
    HRESULT (APIENTRY *RegisterClass)(const GX_CLASS* pClass, GXCLASS* phClass);         /* 842 */
    HRESULT (APIENTRY *SendMsg)(GXOBJ hObj, GX_MSG* pMsg);                               /* 863 */
    HRESULT (APIENTRY *TextSetText)(GXOBJ hObj, LPCWSTR szText);                         /* 867 */
    HRESULT (APIENTRY *SetTimer)(GXOBJ hObj, DWORD id, DWORD ms);                        /* 868 */
    BOOL    (APIENTRY *IsValid)(GXOBJ hObj);                                             /* 872 */
    HRESULT (APIENTRY *Broadcast)(GXOBJ hObj, GX_MSG* pMsg);                             /* 887 */
    void    (APIENTRY *PvConstruct)(GX_PROPVAL* pVal);                                   /* 889 */
    void    (APIENTRY *PvDestruct)(GX_PROPVAL* pVal);                                    /* 890 */
    HRESULT (APIENTRY *PvSetString)(GX_PROPVAL* pVal, LPCWSTR sz);                       /* 891 */
    HRESULT (APIENTRY *SetProperty)(GXOBJ hObj, DWORD id, DWORD idx, const GX_PROPVAL* pVal); /* 892 */
    HRESULT (APIENTRY *CreateBrush)(LPCWSTR szFileName, GXBRUSH* phBrush);               /* 907 XuiCreateTextureBrush */
    HRESULT (APIENTRY *DestroyBrush)(GXBRUSH hBrush);                                    /* 908 XuiDestroyBrush */
    HRESULT (APIENTRY *GetVisual)(GXOBJ hObj, GXOBJ* phVisual);                          /* 917 */
    GXOBJ   (APIENTRY *GetNavigation)(GXOBJ hObj, DWORD dir, BOOL skipDisabled, BOOL skipHidden); /* 918 */
    HRESULT (APIENTRY *SetPosition)(GXOBJ hObj, const GX_VEC3* pPos);                    /* 945 */
    HRESULT (APIENTRY *GetPosition)(GXOBJ hObj, GX_VEC3* pPos);                          /* 991 */
    void    (APIENTRY *PvSetFloat)(GX_PROPVAL* pVal, float f);                           /* 2093 */
} X;

static const struct { ULONG ord; PVOID* slot; } g_imports[] = {
    { 421u, (PVOID*)&X.LaunchTitleEx }, { 802u, (PVOID*)&X.BubbleMessage },
    { 805u, (PVOID*)&X.CreateObject },  { 806u, (PVOID*)&X.DestroyObject }, { 807u, (PVOID*)&X.DynamicCast },
    { 808u, (PVOID*)&X.AddChild },      { 811u, (PVOID*)&X.GetFirstChild }, { 814u, (PVOID*)&X.GetId },
    { 816u, (PVOID*)&X.GetNext },       { 817u, (PVOID*)&X.GetParent },     { 818u, (PVOID*)&X.GetUserFocus },
    { 822u, (PVOID*)&X.SetBounds },     { 823u, (PVOID*)&X.SetFocus },      { 824u, (PVOID*)&X.SetUserFocus },
    { 826u, (PVOID*)&X.FindClass },     { 829u, (PVOID*)&X.GetClass },      { 830u, (PVOID*)&X.GetObjectClass },
    { 839u, (PVOID*)&X.GetProperty },   { 840u, (PVOID*)&X.GetPropertyId }, { 842u, (PVOID*)&X.RegisterClass },
    { 863u, (PVOID*)&X.SendMsg },       { 867u, (PVOID*)&X.TextSetText },   { 868u, (PVOID*)&X.SetTimer },
    { 872u, (PVOID*)&X.IsValid },       { 887u, (PVOID*)&X.Broadcast },     { 889u, (PVOID*)&X.PvConstruct },
    { 890u, (PVOID*)&X.PvDestruct },    { 891u, (PVOID*)&X.PvSetString },   { 892u, (PVOID*)&X.SetProperty },
    { 907u, (PVOID*)&X.CreateBrush },   { 908u, (PVOID*)&X.DestroyBrush },
    { 917u, (PVOID*)&X.GetVisual },     { 918u, (PVOID*)&X.GetNavigation }, { 945u, (PVOID*)&X.SetPosition },
    { 991u, (PVOID*)&X.GetPosition },   { 2093u, (PVOID*)&X.PvSetFloat }
};

typedef HRESULT (APIENTRY *FN_SCENE_CREATE)(LPCWSTR szBasePath, LPCWSTR szScenePath, void* pvInitData, GXOBJ* phScene);
static BT_DETOUR     g_detScene;
static volatile BOOL g_guideOn = FALSE;

#define CLS_BUTTON      L"Blue360Btn"
#define GUIDE_TEXT_MAX  96

static BOOL    g_eatKeyUp;
static WCHAR   g_lblPlay[GUIDE_TEXT_MAX], g_lblMusVol[48], g_lblGameVol[48];
static GXCLASS g_xuiButton;
static int     g_sceneLogs;

static volatile LONG  g_flagArmed;
static volatile DWORD g_flagTick;
static volatile LONG  g_pendingLaunch; /* 1 or 2 (index+1 into g_appPath/g_appDir) */
static volatile DWORD g_launchTick;
static BOOL           g_armedInject;

/* Embedded 20x20 PNG icon table (memory://<addr>,<size>) */
enum {
    ICO_NONE = 0,
    ICO_HEAD_ON, ICO_HEAD_OFF,
    ICO_PAD_ON,  ICO_PAD_OFF,
    ICO_SCAN_ON, ICO_SCAN_OFF,
    ICO_MORE,
    ICO_MUSIC_ON, ICO_MUSIC_OFF,
    ICO_BACK,
    ICO_MUTE,
    ICO_COUNT
};

static const struct { const unsigned char* data; DWORD size; } g_icons[ICO_COUNT] = {
    { NULL, 0u },
    { g_ico_head_on,   (DWORD)sizeof(g_ico_head_on) },
    { g_ico_head_off,  (DWORD)sizeof(g_ico_head_off) },
    { g_ico_pad_on,    (DWORD)sizeof(g_ico_pad_on) },
    { g_ico_pad_off,   (DWORD)sizeof(g_ico_pad_off) },
    { g_ico_scan_on,   (DWORD)sizeof(g_ico_scan_on) },
    { g_ico_scan_off,  (DWORD)sizeof(g_ico_scan_off) },
    { g_ico_more,      (DWORD)sizeof(g_ico_more) },
    { g_ico_music_on,  (DWORD)sizeof(g_ico_music_on) },
    { g_ico_music_off, (DWORD)sizeof(g_ico_music_off) },
    { g_ico_back,      (DWORD)sizeof(g_ico_back) },
    { g_ico_mute,      (DWORD)sizeof(g_ico_mute) }
};

static WCHAR g_icoUri[ICO_COUNT][40];
static BOOL  g_icoUriReady;

/* ======================================================================== */
/* small helpers                                                             */
/* ======================================================================== */

static VOID w2a(LPCWSTR w, char* a, int n) {
    int i = 0;
    if (w != NULL) {
        for (; w[i] != 0 && i < n - 1; i++) a[i] = (w[i] < 0x80) ? (char)w[i] : '?';
    }
    a[i] = 0;
}

static WCHAR wlower(WCHAR c) { return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c; }

static BOOL wcontains_ci(LPCWSTR s, LPCWSTR sub) {
    int i, j;
    for (i = 0; s[i] != 0; i++) {
        for (j = 0; sub[j] != 0 && wlower(s[i + j]) == wlower(sub[j]); j++) {}
        if (sub[j] == 0) return TRUE;
    }
    return FALSE;
}

static BOOL weq_ci(LPCWSTR a, LPCWSTR b) {
    for (; *a != 0 && wlower(*a) == wlower(*b); a++, b++) {}
    return (*a == 0 && *b == 0) ? TRUE : FALSE;
}

static LPCWSTR base_name(LPCWSTR p) {
    LPCWSTR b = p;
    for (; *p != 0; p++) {
        if (*p == L'/' || *p == L'\\' || *p == L'#') b = p + 1;
    }
    return b;
}

static VOID wcopy(WCHAR* dst, int cap, LPCWSTR src) {
    int i = 0;
    if (src != NULL) {
        for (; src[i] != 0 && i < cap - 1; i++) dst[i] = src[i];
    }
    dst[i] = 0;
}

static VOID wcat(WCHAR* dst, int cap, LPCWSTR src) {
    int n = 0;
    while (dst[n] != 0) n++;
    wcopy(dst + n, cap - n, src);
}

static VOID wcopy_latin1(WCHAR* dst, int cap, const char* s) {
    int i = 0;
    for (; s != NULL && s[i] != 0 && i < cap - 1; i++) dst[i] = (WCHAR)(unsigned char)s[i];
    dst[i] = 0;
}

static VOID wcat_utf8(WCHAR* dst, int cap, const char* s) {
    int n = 0;
    while (dst[n] != 0) n++;
    while (s != NULL && *s != 0 && n < cap - 1) {
        unsigned c = (unsigned char)*s++;
        if (c >= 0xF0u) {
            while ((*s & 0xC0) == 0x80) s++;
            c = '?';
        } else if (c >= 0xE0u && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) {
            c = ((c & 0x0Fu) << 12) | (((unsigned)s[0] & 0x3Fu) << 6) | ((unsigned)s[1] & 0x3Fu);
            s += 2;
        } else if (c >= 0xC0u && (s[0] & 0xC0) == 0x80) {
            c = ((c & 0x1Fu) << 6) | ((unsigned)s[0] & 0x3Fu);
            s += 1;
        } else if (c >= 0x80u) {
            c = '?';
        }
        dst[n++] = (WCHAR)c;
    }
    dst[n] = 0;
}

static VOID wcat_uint(WCHAR* dst, int cap, DWORD v) {
    WCHAR tmp[12];
    int   i = 11;
    tmp[i] = 0;
    do { tmp[--i] = (WCHAR)(L'0' + (v % 10u)); v /= 10u; } while (v != 0u && i > 0);
    wcat(dst, cap, tmp + i);
}

static VOID wcat_hex(WCHAR* dst, int cap, DWORD v) {
    static const WCHAR hex[17] = L"0123456789ABCDEF";
    WCHAR tmp[12];
    int   i = 11;
    tmp[i] = 0;
    do { tmp[--i] = hex[v & 0xFu]; v >>= 4; } while (v != 0u && i > 0);
    wcat(dst, cap, tmp + i);
}

static VOID icons_init_uris(VOID) {
    int i;
    if (g_icoUriReady) return;
    g_icoUriReady = TRUE;
    g_icoUri[0][0] = 0;
    for (i = 1; i < ICO_COUNT; i++) {
        wcopy(g_icoUri[i], 40, L"memory://");
        wcat_hex(g_icoUri[i], 40, (DWORD)(uintptr_t)g_icons[i].data);
        wcat(g_icoUri[i], 40, L",");
        wcat_hex(g_icoUri[i], 40, g_icons[i].size);
    }
}

static VOID flag_file(const char* path, BOOL create) {
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            h = NULL;
    RtlInitAnsiString(&pathStr, path);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    memset(&iosb, 0, sizeof(iosb));
    if (NT_SUCCESS(NtCreateFile(&h, create ? (GENERIC_WRITE | SYNCHRONIZE) : (DELETE | SYNCHRONIZE), &oa, &iosb, NULL,
                                FILE_ATTRIBUTE_NORMAL, 0, create ? FILE_OVERWRITE_IF : FILE_OPEN,
                                FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE |
                                (create ? 0u : FILE_DELETE_ON_CLOSE))) && h != NULL) {
        NtClose(h);
    }
}

static VOID flag_arm(VOID) {
    g_flagTick = GetTickCount();
    if (InterlockedCompareExchange(&g_flagArmed, 1, 0) == 0) flag_file(GUIDE_CRASH_FLAG, TRUE);
}

/* ======================================================================== */
/* XUI helpers                                                               */
/* ======================================================================== */

static VOID msg_init(GX_MSG* m, DWORD id, void* data, DWORD cb) {
    memset(m, 0, sizeof(*m));
    m->cbSize    = sizeof(*m);
    m->dwMessage = id;
    m->pvData    = data;
    m->cbData    = cb;
}

static BOOL ui_shown(GXOBJ h) {
    GX_MSG  m;
    GX_SHOW d;
    d.bShow = FALSE;
    msg_init(&m, GXM_GET_SHOWSTATE, &d, sizeof(d));
    X.SendMsg(h, &m);
    return d.bShow;
}

static VOID ui_show(GXOBJ h, BOOL show) {
    GX_MSG  m;
    GX_SHOW d;
    d.bShow = show;
    msg_init(&m, GXM_SET_SHOWSTATE, &d, sizeof(d));
    X.SendMsg(h, &m);
}

static BOOL ui_bounds(GXOBJ h, float* w, float* hgt) {
    GX_MSG    m;
    GX_BOUNDS d;
    d.fWidth = 0.0f;
    d.fHeight = 0.0f;
    msg_init(&m, GXM_GET_BOUNDS, &d, sizeof(d));
    if (FAILED(X.SendMsg(h, &m))) return FALSE;
    *w   = d.fWidth;
    *hgt = d.fHeight;
    return TRUE;
}

static VOID ui_text(GXOBJ h, LPCWSTR text) {
    GX_MSG  m;
    GX_TEXT d;
    memset(&d, 0, sizeof(d));
    d.szText = text;
    msg_init(&m, GXM_SET_SOURCE_TEXT, &d, sizeof(d));
    X.SendMsg(h, &m);
}

static VOID ui_image(GXOBJ h, LPCWSTR path) {
    GX_MSG   m;
    GX_IMAGE im;
    memset(&im, 0, sizeof(im));
    im.szPath = (path != NULL && path[0] != 0) ? path : NULL;
    msg_init(&m, GXM_SET_SOURCE_IMAGE, &im, sizeof(im));
    X.SendMsg(h, &m);
}

static VOID ui_focus(GXOBJ h, BYTE user) {
    if (user < 4u) X.SetUserFocus(h, user);
    else X.SetFocus(h);
}

static LPCWSTR ui_class(GXOBJ h) {
    GX_CLASS c;
    GXCLASS  hc = X.GetObjectClass(h);
    memset(&c, 0, sizeof(c));
    c.cbSize = sizeof(c);
    if (hc == NULL || FAILED(X.GetClass(hc, &c)) || c.szClassName == NULL) return L"?";
    return c.szClassName;
}

static BOOL prop_get_str(GXOBJ h, LPCWSTR name, WCHAR* out, int cap) {
    GX_PROPVAL pv;
    DWORD      id;
    BOOL       ok = FALSE;
    out[0] = 0;
    if (FAILED(X.GetPropertyId(h, name, &id))) return FALSE;
    X.PvConstruct(&pv);
    if (SUCCEEDED(X.GetProperty(h, id, 0, &pv)) && pv.type == GX_EPT_STRING) {
        wcopy(out, cap, pv.v.sz);
        ok = TRUE;
    }
    X.PvDestruct(&pv);
    return ok;
}

static BOOL prop_set_str(GXOBJ h, LPCWSTR name, LPCWSTR val) {
    GX_PROPVAL pv;
    DWORD      id;
    HRESULT    hr = E_FAIL;
    if (FAILED(X.GetPropertyId(h, name, &id))) return FALSE;
    X.PvConstruct(&pv);
    if (SUCCEEDED(X.PvSetString(&pv, val))) hr = X.SetProperty(h, id, 0, &pv);
    X.PvDestruct(&pv);
    return SUCCEEDED(hr) ? TRUE : FALSE;
}

static BOOL prop_get_float(GXOBJ h, LPCWSTR name, float* out) {
    GX_PROPVAL pv;
    DWORD      id;
    BOOL       ok = FALSE;
    if (FAILED(X.GetPropertyId(h, name, &id))) return FALSE;
    X.PvConstruct(&pv);
    if (SUCCEEDED(X.GetProperty(h, id, 0, &pv)) && pv.type == GX_EPT_FLOAT) {
        *out = pv.v.f;
        ok = TRUE;
    }
    X.PvDestruct(&pv);
    return ok;
}

static VOID prop_set_float(GXOBJ h, LPCWSTR name, float val) {
    GX_PROPVAL pv;
    DWORD      id;
    if (FAILED(X.GetPropertyId(h, name, &id))) return;
    X.PvConstruct(&pv);
    X.PvSetFloat(&pv, val);
    X.SetProperty(h, id, 0, &pv);
    X.PvDestruct(&pv);
}

static VOID ui_size(GXOBJ h, float* w, float* hgt) {
    *w = *hgt = 0.0f;
    if (!ui_bounds(h, w, hgt) || *w <= 0.0f || *hgt <= 0.0f) {
        if (!prop_get_float(h, L"Width", w)) *w = 0.0f;
        if (!prop_get_float(h, L"Height", hgt)) *hgt = 0.0f;
    }
}

static VOID ui_set_size(GXOBJ h, float w, float hgt) {
    X.SetBounds(h, w, hgt);
    prop_set_float(h, L"Width", w);
    prop_set_float(h, L"Height", hgt);
}

/* Optional diagnostic map (only runs if Hdd1:\bt360_guia_mapa.flag exists) */
static char g_map[49152];
static int  g_mapLen;
static BOOL g_mapDone;

static VOID map_tree(GXOBJ parent, int depth) {
    GXOBJ c = NULL;
    if (FAILED(X.GetFirstChild(parent, &c))) c = NULL;
    while (c != NULL && g_mapLen < (int)sizeof(g_map) - 400) {
        LPCWSTR id = NULL;
        WCHAR   wv[64];
        GX_VEC3 p;
        float   w = 0.0f, hgt = 0.0f;
        char    a[48], k[48], v[64], t[64];
        int     i, n;
        p.x = p.y = p.z = 0.0f;
        X.GetId(c, &id);
        X.GetPosition(c, &p);
        ui_size(c, &w, &hgt);
        w2a(id, a, (int)sizeof(a));
        w2a(ui_class(c), k, (int)sizeof(k));
        if (!prop_get_str(c, L"Visual", wv, 64)) wv[0] = 0;
        w2a(wv, v, (int)sizeof(v));
        if (!prop_get_str(c, L"Text", wv, 64)) wv[0] = 0;
        w2a(wv, t, (int)sizeof(t));
        for (i = 0; i < depth * 2; i++) g_map[g_mapLen++] = ' ';
        n = RtlSnprintf(g_map + g_mapLen, sizeof(g_map) - (size_t)g_mapLen - 1u,
                        "%s clase=%s visual=%s texto=%s pos=%d,%d tam=%dx%d %s\r\n", a, k, v, t,
                        (int)p.x, (int)p.y, (int)w, (int)hgt, ui_shown(c) ? "visible" : "oculto");
        if (n > 0) g_mapLen += n;
        if (depth < 6) map_tree(c, depth + 1);
        if (FAILED(X.GetNext(c, &c))) break;
    }
}

static VOID map_guide(GXOBJ tab) {
    GXOBJ             root = tab, up = NULL;
    ANSI_STRING       pathStr;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK   iosb;
    HANDLE            h = NULL;
    int               depth;
    if (g_mapDone) return;
    g_mapDone = TRUE;
    for (depth = 0; depth < 8 && !wcontains_ci(ui_class(root), L"GuideMain") &&
                    SUCCEEDED(X.GetParent(root, &up)) && up != NULL; depth++) root = up;
    g_mapLen = 0;
    map_tree(root, 0);
    RtlInitAnsiString(&pathStr, GUIDE_MAP_FILE);
    oa.RootDirectory = NULL;
    oa.ObjectName    = &pathStr;
    oa.Attributes    = OBJ_CASE_INSENSITIVE;
    memset(&iosb, 0, sizeof(iosb));
    if (NT_SUCCESS(NtCreateFile(&h, GENERIC_WRITE | SYNCHRONIZE, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL, 0,
                                FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE)) && h != NULL) {
        NtWriteFile(h, NULL, NULL, NULL, &iosb, g_map, (ULONG)g_mapLen, NULL);
        NtClose(h);
    }
    BtLog_Printf("GUIA: mapa en Hdd1:\\bt360_guia_mapa.txt (%d bytes)", g_mapLen);
}

/* ======================================================================== */
/* our button class                                                          */
/* ======================================================================== */

static HRESULT APIENTRY BtnProc(GXOBJ hObj, GX_MSG* pMsg, void* pvThis);
static HRESULT APIENTRY ClsCreate(GXOBJ hObj, void** ppvObj) { *ppvObj = (void*)hObj; return S_OK; }
static HRESULT APIENTRY ClsDestroy(void* pvObj) { (void)pvObj; return S_OK; }

static BOOL classes_ready(VOID) {
    if (X.FindClass(CLS_BUTTON) == NULL) {
        GX_CLASS c;
        GXCLASS  hc = NULL;
        HRESULT  hr;
        memset(&c, 0, sizeof(c));
        c.szClassName     = CLS_BUTTON;
        c.szBaseClassName = L"XuiButton";
        c.ObjectProc      = BtnProc;
        c.CreateInstance  = ClsCreate;
        c.DestroyInstance = ClsDestroy;
        hr = X.RegisterClass(&c, &hc);
        if (FAILED(hr)) {
            BtLog_Printf("GUIA ERR: XuiRegisterClass 0x%08lX", (unsigned long)hr);
            return FALSE;
        }
    }
    if (g_xuiButton == NULL) g_xuiButton = X.FindClass(L"XuiButton");
    return (g_xuiButton != NULL) ? TRUE : FALSE;
}

static GXOBJ make_button(GXOBJ parent, LPCWSTR id, LPCWSTR visual, float x, float y, float w, float h) {
    GXOBJ   b = NULL, vis = NULL;
    GX_VEC3 p;
    GX_MSG  m;
    GX_INIT d;
    HRESULT hr = X.CreateObject(CLS_BUTTON, &b);
    if (FAILED(hr) || b == NULL) {
        BtLog_Printf("GUIA ERR: XuiCreateObject 0x%08lX", (unsigned long)hr);
        return NULL;
    }
    prop_set_str(b, L"Id", id);
    prop_set_str(b, L"Visual", visual);
    ui_set_size(b, w, h);
    p.x = x; p.y = y; p.z = 0.0f;
    X.SetPosition(b, &p);
    hr = X.AddChild(parent, b);
    if (FAILED(hr)) {
        BtLog_Printf("GUIA ERR: XuiElementAddChild 0x%08lX", (unsigned long)hr);
        X.DestroyObject(b);
        return NULL;
    }
    d.pvInitData = NULL;
    msg_init(&m, GXM_INIT, &d, sizeof(d));
    X.SendMsg(b, &m);
    msg_init(&m, GXM_SKIN_CHANGED, NULL, 0);
    X.Broadcast(b, &m);
    if (FAILED(X.GetVisual(b, &vis)) || vis == NULL) {
        BtLog_Printf("GUIA ERR: el boton no cargo el visual");
        X.DestroyObject(b);
        return NULL;
    }
    return b;
}

/* ======================================================================== */
/* texts & formatting                                                        */
/* ======================================================================== */

static VOID vol_text(WCHAR* t, LPCWSTR label, DWORD v) {
    wcopy(t, GUIDE_TEXT_MAX, label);
    wcat(t, GUIDE_TEXT_MAX, L"   <  ");
    wcat_uint(t, GUIDE_TEXT_MAX, v);
    wcat(t, GUIDE_TEXT_MAX, L"%  >");
}

static VOID labels_load(VOID) {
    wcopy_latin1(g_lblPlay, GUIDE_TEXT_MAX, BtLang_Str(BL_GUIDE_PLAY_ALL));
    wcopy_latin1(g_lblMusVol, 48, BtLang_Str(BL_GUIDE_MUSIC_VOL));
    wcopy_latin1(g_lblGameVol, 48, BtLang_Str(BL_GUIDE_GAME_VOL));
}

/* Clean song title only (empty when stopped, never "Play my music") */
static VOID now_text(WCHAR* t, const BT360_IPC_MUSIC_STATUS* st) {
    if (st->state == BT360_MUSIC_STATE_STOPPED || st->title[0] == 0) {
        t[0] = 0;
        return;
    }
    t[0] = 0;
    wcat_utf8(t, GUIDE_TEXT_MAX, st->title);
}

static VOID dev_text(WCHAR* t, const BT360_IPC_DEVICE* d, BYTE batt) {
    t[0] = 0;
    if (d->name[0] != 0) wcat_utf8(t, GUIDE_TEXT_MAX, d->name);
    else wcopy(t, GUIDE_TEXT_MAX, (d->deviceClass == BT360_DEV_CLASS_AUDIO) ? L"Audio Bluetooth" : L"Mando Bluetooth");
    if (d->isConnected && batt != BT360_BATT_UNKNOWN) {
        wcat(t, GUIDE_TEXT_MAX, L" (");
        wcat_uint(t, GUIDE_TEXT_MAX, (DWORD)(batt & 0x7Fu));
        wcat(t, GUIDE_TEXT_MAX, L"%)");
    }
}

static BOOL is_left(DWORD key)  { return (key == VK_PAD_DPAD_LEFT || key == VK_PAD_LTHUMB_LEFT) ? TRUE : FALSE; }
static BOOL is_right(DWORD key) { return (key == VK_PAD_DPAD_RIGHT || key == VK_PAD_LTHUMB_RIGHT) ? TRUE : FALSE; }

/* ======================================================================== */
/* Multimedia Blue360 — Proposal 3 (5 dynamic upper rows + clean player)     */
/* ======================================================================== */

#define TIMER_MEDIA     0x0B360003u
#define IMG_MAX         160
#define MUSIC_OPEN_FLAG "\\Device\\Harddisk0\\Partition1\\bt360_abrir_musica.flag"

enum {
    MB_NOW, MB_PLAY, MB_PREV, MB_STOP, MB_NEXT, MB_MODE, MB_VOL,
    MB_R0, MB_R1, MB_R2, MB_R3, MB_R4,
    MB_COUNT
};
#define MB_BAR_LAST MB_VOL

enum { GV_MAIN, GV_PAIR, GV_MORE, GV_DEVICES, GV_NATIVE, GV_VOL };
enum {
    ACT_NONE = 0,
    ACT_TOGGLE_DEV,
    ACT_PAIR_DEV,
    ACT_START_SCAN,
    ACT_STOP_SCAN,
    ACT_GO_PAIR,
    ACT_GO_MORE,
    ACT_GO_DEVICES,
    ACT_GO_NATIVE,
    ACT_TOGGLE_MUTE,
    ACT_LAUNCH_MGR,
    ACT_VOL_MUSIC,
    ACT_VOL_GAME,
    ACT_BACK
};

static const WCHAR* const g_mbId[MB_COUNT] = {
    L"B360MNow", L"B360MPlay", L"B360MPrev", L"B360MStop", L"B360MNext", L"B360MMode", L"B360MVol",
    L"B360R0", L"B360R1", L"B360R2", L"B360R3", L"B360R4"
};
static const WCHAR* const g_mbNative[MB_BAR_LAST + 1] = {
    L"btnPlaylist", L"btnPlay", L"btnPrev", L"btnStop", L"btnNext", L"btnPlaybackMode", L"btnVolume"
};
static const char* const g_appPath[2] = {
    "\\Device\\Harddisk0\\Partition1\\Apps\\Blue360\\default.xex",
    "\\Device\\Harddisk0\\Partition1\\Apps\\BT360\\default.xex"
};
static const char* const g_appDir[2] = {
    "\\Device\\Harddisk0\\Partition1\\Apps\\Blue360",
    "\\Device\\Harddisk0\\Partition1\\Apps\\BT360"
};
static WCHAR g_baseMmp[IMG_MAX], g_baseMain[IMG_MAX];

typedef struct {
    int   act;
    BYTE  bdAddr[6];
    BYTE  addrType;
    BYTE  devClass;
    BYTE  connected;
} ROW_SLOT;

static struct {
    GXOBJ    tab, mcx;
    GXOBJ    nat[MB_BAR_LAST + 1], our[MB_COUNT];
    GXOBJ    rows[6];                   /* Tab3 native rows (btnVideo..btnMCX) */
    int      nRows, ticks;
    GXOBJ    lbl[2];                    /* txt_Media, txt_MediaSel */
    WCHAR    lblText[2][64];
    WCHAR    img[MB_BAR_LAST + 1][IMG_MAX];
    WCHAR    text[MB_COUNT][GUIDE_TEXT_MAX];
    int      icon[MB_COUNT];            /* ICO_* currently applied to our[k] */
    ROW_SLOT slot[5];                   /* actions for MB_R0..MB_R4 */
    int      visRows;                   /* how many of MB_R0..MB_R4 are visible (1..5) */
    int      wiredView, wiredRows;      /* last view/row count whose NavUp/NavDown were wired */
    int      view;                      /* GV_* */
    int      devPage;                   /* pagination in GV_DEVICES */
    BOOL     active, tabWasShown;
    BYTE     user;
} M;

static BOOL is_inside(GXOBJ root, GXOBJ h) {
    int i;
    for (i = 0; h != NULL && i < 8; i++) {
        if (h == root) return TRUE;
        if (FAILED(X.GetParent(h, &h))) break;
    }
    return FALSE;
}

static int media_index(GXOBJ h) {
    int i;
    for (i = 0; h != NULL && i < MB_COUNT; i++) {
        if (M.our[i] == h) return i;
    }
    return -1;
}

static GXOBJ find_id(GXOBJ parent, LPCWSTR want, int depth) {
    GXOBJ c = NULL, hit;
    int   n;
    if (FAILED(X.GetFirstChild(parent, &c))) c = NULL;
    for (n = 0; c != NULL && n < 64; n++) {
        LPCWSTR id = NULL;
        if (SUCCEEDED(X.GetId(c, &id)) && id != NULL && weq_ci(id, want)) return c;
        if (depth > 0 && (hit = find_id(c, want, depth - 1)) != NULL) return hit;
        if (FAILED(X.GetNext(c, &c))) break;
    }
    return NULL;
}

static VOID pos_in(GXOBJ h, GXOBJ root, GX_VEC3* out) {
    int i;
    out->x = out->y = out->z = 0.0f;
    for (i = 0; h != NULL && h != root && i < 8; i++) {
        GX_VEC3 p;
        p.x = p.y = p.z = 0.0f;
        X.GetPosition(h, &p);
        out->x += p.x;
        out->y += p.y;
        if (FAILED(X.GetParent(h, &h))) break;
    }
}

/* Folder a scene loads from: base path (if any) else scene path, trimmed after the last / \ or # */
static VOID scene_base(WCHAR* out, LPCWSTR base, LPCWSTR scene) {
    LPCWSTR src = (base != NULL && base[0] != 0) ? base : scene;
    int     n;
    wcopy(out, IMG_MAX, src);
    n = (int)(base_name(src) - src);
    if (n < IMG_MAX) out[n] = 0;
}

static VOID media_text(int k, LPCWSTR t) {
    int i;
    if (M.our[k] == NULL) return;
    for (i = 0; t[i] != 0 && t[i] == M.text[k][i]; i++) {}
    if (t[i] == 0 && M.text[k][i] == 0) return;
    wcopy(M.text[k], GUIDE_TEXT_MAX, t);
    ui_text(M.our[k], M.text[k]);
}

static VOID media_icon(int k, int ico) {
    if (M.our[k] == NULL || ico < 0 || ico >= ICO_COUNT) return;
    if (M.icon[k] == ico) return;
    M.icon[k] = ico;
    icons_init_uris();
    ui_image(M.our[k], (ico == ICO_NONE) ? NULL : g_icoUri[ico]);
}

static VOID swap_shown(GXOBJ from, GXOBJ to) {
    BYTE u;
    if (from == NULL || to == NULL) return;
    ui_show(to, TRUE);
    for (u = 0; u < 4u; u++) {
        if (X.GetUserFocus(u) == from) ui_focus(to, u);
    }
    ui_show(from, FALSE);
}

/* Sort paired devices: connected first, then disconnected */
static DWORD load_paired_sorted(BT360_IPC_DEVICE* list, BYTE* batts, DWORD cap) {
    BT360_IPC_PORT_INFO  ports[4];
    BT360_IPC_AUDIO_STATUS ast;
    DWORD count = 0, i, j;
    BOOL  hasPorts, hasAud;

    if (!Bt360Ipc_GetPairedDevices(list, cap, &count)) return 0;
    hasPorts = Bt360Ipc_GetActivePorts(ports);
    hasAud   = Bt360Ipc_GetAudioStatus(&ast);

    for (i = 0; i < count; i++) {
        batts[i] = list[i].reserved[0];
        if (list[i].deviceClass == BT360_DEV_CLASS_AUDIO && hasAud &&
            ast.state >= BT360_AUDIO_STATE_CONNECTED &&
            memcmp(ast.bdAddr, list[i].bdAddr, 6) == 0) {
            list[i].isConnected = 1;
        }
        if (hasPorts && list[i].deviceClass == BT360_DEV_CLASS_GAMEPAD) {
            for (j = 0; j < 4u; j++) {
                if (ports[j].active && !ports[j].isUsb &&
                    memcmp(ports[j].deviceId, list[i].bdAddr, 6) == 0) {
                    list[i].isConnected = 1;
                    batts[i] = ports[j].batteryInfo;
                }
            }
        }
    }
    /* Stable partition: connected first */
    for (i = 0; i < count; i++) {
        if (!list[i].isConnected) {
            for (j = i + 1; j < count; j++) {
                if (list[j].isConnected) {
                    BT360_IPC_DEVICE tmp = list[i];
                    BYTE tb = batts[i];
                    list[i] = list[j]; batts[i] = batts[j];
                    list[j] = tmp;     batts[j] = tb;
                    break;
                }
            }
        }
    }
    return count;
}

static VOID slot_set(int idx, LPCWSTR label, int ico, int act) {
    if (idx < 0 || idx >= 5) return;
    memset(&M.slot[idx], 0, sizeof(M.slot[idx]));
    M.slot[idx].act = act;
    media_text(MB_R0 + idx, label);
    media_icon(MB_R0 + idx, ico);
}

static VOID slot_set_dev(int idx, const BT360_IPC_DEVICE* d, BYTE batt, int act) {
    WCHAR t[GUIDE_TEXT_MAX];
    int   ico;
    if (idx < 0 || idx >= 5) return;
    dev_text(t, d, batt);
    if (d->deviceClass == BT360_DEV_CLASS_AUDIO) ico = d->isConnected ? ICO_HEAD_ON : ICO_HEAD_OFF;
    else ico = d->isConnected ? ICO_PAD_ON : ICO_PAD_OFF;
    memset(&M.slot[idx], 0, sizeof(M.slot[idx]));
    M.slot[idx].act       = act;
    M.slot[idx].addrType  = d->addrType;
    M.slot[idx].devClass  = d->deviceClass;
    M.slot[idx].connected = d->isConnected;
    memcpy(M.slot[idx].bdAddr, d->bdAddr, 6);
    media_text(MB_R0 + idx, t);
    media_icon(MB_R0 + idx, ico);
}

/* Rebuilds the 5 upper rows for the current view and wires NavUp/NavDown */
static VOID view_refresh(BOOL moveFocus, BYTE focusUser) {
    BT360_IPC_DEVICE       devs[BT360_IPC_MAX_DEVICES];
    BYTE                   batts[BT360_IPC_MAX_DEVICES];
    BT360_IPC_STATUS       stBt;
    BT360_IPC_AUDIO_STATUS stAud;
    BT360_IPC_MUSIC_STATUS stMus;
    WCHAR                  t[GUIDE_TEXT_MAX];
    DWORD                  cnt, i;
    int                    r = 0;

    if (M.tab == NULL || M.our[MB_R0] == NULL) return;

    if (M.view == GV_NATIVE) {
        /* Show Xbox's 4 original rows + our Row 4 ("Volver") at y=113 */
        for (i = 0; i < (DWORD)M.nRows; i++) ui_show(M.rows[i], TRUE);
        for (i = 0; i < 4u; i++) ui_show(M.our[MB_R0 + (int)i], FALSE);
        slot_set(4, L"Volver", ICO_BACK, ACT_BACK);
        ui_show(M.our[MB_R4], TRUE);
        prop_set_str(M.mcx, L"NavDown", g_mbId[MB_R4]);
        prop_set_str(M.our[MB_R4], L"NavUp", L"btnMCX");
        prop_set_str(M.our[MB_R4], L"NavDown", g_mbId[MB_PLAY]);
        for (i = MB_PLAY; i <= MB_BAR_LAST; i++) prop_set_str(M.our[i], L"NavUp", g_mbId[MB_R4]);
        M.visRows = 1;
        M.wiredView = GV_NATIVE;
        M.wiredRows = 1;
        if (moveFocus && M.nRows > 0) ui_focus(M.rows[0], focusUser);
        return;
    }

    /* All other views hide the 4 native rows and use M.our[MB_R0..MB_R4] */
    for (i = 0; i < (DWORD)M.nRows; i++) {
        if (ui_shown(M.rows[i])) ui_show(M.rows[i], FALSE);
    }

    if (M.view == GV_MAIN) {
        /* Option B: up to 2 paired devices + Emparejar dispositivo + Abrir Blue360 (4 rows, native empty slot below) */
        cnt = load_paired_sorted(devs, batts, BT360_IPC_MAX_DEVICES);
        for (i = 0; i < cnt && r < 2; i++, r++) {
            slot_set_dev(r, &devs[i], batts[i], ACT_TOGGLE_DEV);
        }
        slot_set(r++, L"Emparejar dispositivo", ICO_SCAN_OFF, ACT_GO_PAIR);
        slot_set(r++, L"Abrir Blue360",         ICO_MUSIC_ON, ACT_LAUNCH_MGR);
    } else if (M.view == GV_PAIR) {
        BOOL scanning = (Bt360Ipc_GetStatus(&stBt) && stBt.scanning) ? TRUE : FALSE;
        if (scanning) {
            wcopy(t, GUIDE_TEXT_MAX, L"Buscando dispositivos (");
            wcat_uint(t, GUIDE_TEXT_MAX, stBt.scanRemainingSec);
            wcat(t, GUIDE_TEXT_MAX, L" s)");
            slot_set(r++, t, ICO_SCAN_ON, ACT_STOP_SCAN);
        } else {
            slot_set(r++, L"Iniciar escaneo Bluetooth", ICO_SCAN_OFF, ACT_START_SCAN);
        }
        cnt = 0;
        if (Bt360Ipc_GetDiscoveredDevices(devs, BT360_IPC_MAX_DEVICES, &cnt)) {
            for (i = 0; i < cnt && r < 4; i++) {
                if (devs[i].isConnected) continue;
                slot_set_dev(r++, &devs[i], BT360_BATT_UNKNOWN, ACT_PAIR_DEV);
            }
        }
        slot_set(r++, L"Volver", ICO_BACK, ACT_BACK);
    } else if (M.view == GV_MORE) {
        BOOL muted = (Bt360Ipc_GetAudioStatus(&stAud) && stAud.muted) ? TRUE : FALSE;
        slot_set(r++, L"Todos los dispositivos", ICO_PAD_OFF, ACT_GO_DEVICES);
        slot_set(r++, muted ? L"Activar sonido audifonos" : L"Silenciar audifonos",
                 muted ? ICO_HEAD_ON : ICO_MUTE, ACT_TOGGLE_MUTE);
        slot_set(r++, L"Abrir Manager en Musica", ICO_MUSIC_ON, ACT_LAUNCH_MGR);
        slot_set(r++, L"Apps nativas de Xbox",    ICO_MORE,     ACT_GO_NATIVE);
        slot_set(r++, L"Volver",                  ICO_BACK,     ACT_BACK);
    } else if (M.view == GV_DEVICES) {
        int start;
        cnt = load_paired_sorted(devs, batts, BT360_IPC_MAX_DEVICES);
        if (M.devPage * 4 >= (int)cnt) M.devPage = 0;
        start = M.devPage * 4;
        for (i = (DWORD)start; i < cnt && r < 4; i++, r++) {
            slot_set_dev(r, &devs[i], batts[i], ACT_TOGGLE_DEV);
        }
        if (r == 0) slot_set(r++, L"Sin dispositivos guardados", ICO_NONE, ACT_NONE);
        slot_set(r++, L"Volver", ICO_BACK, ACT_BACK);
    } else if (M.view == GV_VOL) {
        DWORD mvol = 80u, gvol = 100u;
        BOOL  muted = (Bt360Ipc_GetAudioStatus(&stAud) && stAud.muted) ? TRUE : FALSE;
        if (Bt360Ipc_MusicGetStatus(&stMus)) { mvol = stMus.musicVol; gvol = stMus.gameVol; }
        vol_text(t, g_lblMusVol, mvol);
        slot_set(r++, t, ICO_MUSIC_ON, ACT_VOL_MUSIC);
        vol_text(t, g_lblGameVol, gvol);
        slot_set(r++, t, ICO_PAD_ON,   ACT_VOL_GAME);
        slot_set(r++, muted ? L"Audio: Silenciado" : L"Audio: Activo",
                 muted ? ICO_MUTE : ICO_HEAD_ON, ACT_TOGGLE_MUTE);
        slot_set(r++, L"Volver", ICO_BACK, ACT_BACK);
    }

    M.visRows = r;
    if (M.wiredView != M.view || M.wiredRows != r) {
        M.wiredView = M.view;
        M.wiredRows = r;
        for (i = 0; i < 5u; i++) {
            GXOBJ row = M.our[MB_R0 + (int)i];
            BOOL  vis = ((int)i < r) ? TRUE : FALSE;
            if (ui_shown(row) != vis) ui_show(row, vis);
            if (vis) {
                prop_set_str(row, L"NavUp",   (i > 0u) ? g_mbId[MB_R0 + (int)i - 1] : L"");
                prop_set_str(row, L"NavDown", ((int)i + 1 < r) ? g_mbId[MB_R0 + (int)i + 1]
                                                                : ((M.view == GV_VOL) ? L"" : g_mbId[MB_PLAY]));
            }
        }
        if (r > 0) {
            for (i = MB_PLAY; i <= MB_BAR_LAST; i++) {
                prop_set_str(M.our[i], L"NavUp", g_mbId[MB_R0 + r - 1]);
            }
        }
    } else {
        for (i = 0; i < 5u; i++) {
            GXOBJ row = M.our[MB_R0 + (int)i];
            BOOL  vis = ((int)i < r) ? TRUE : FALSE;
            if (ui_shown(row) != vis) ui_show(row, vis);
        }
    }
    if (moveFocus && r > 0) ui_focus(M.our[MB_R0], focusUser);
}

static VOID view_set(int nextView, BYTE user) {
    int prev = M.view;
    if (prev == GV_PAIR && nextView != GV_PAIR) Bt360Ipc_StopScan();
    M.view = nextView;
    if (nextView == GV_DEVICES) M.devPage = 0;
    if (nextView == GV_PAIR) Bt360Ipc_StartScan(30u);
    view_refresh(TRUE, user);
    if (prev == GV_VOL && nextView == GV_MAIN) ui_focus(M.our[MB_VOL], user);
}

static VOID media_inject(GXOBJ root) {
    static const signed char ring[MB_BAR_LAST + 1][2] = {
        { -1, -1 }, { MB_VOL, MB_PREV }, { MB_PLAY, MB_STOP }, { MB_PREV, MB_NEXT },
        { MB_STOP, MB_MODE }, { MB_NEXT, MB_VOL }, { MB_MODE, MB_PLAY }
    };
    GXOBJ   mmp;
    GX_VEC3 p;
    float   w, h, baseX = 0.0f, baseY = 1.0f;
    WCHAR   vis[48];
    char    a[80], b[80];
    int     k;
    if (M.our[MB_NOW] != NULL && X.IsValid(M.our[MB_NOW])) return;
    memset(&M, 0, sizeof(M));
    if (!classes_ready()) return;
    M.tab = find_id(root, L"Tab3", 2);
    M.mcx = (M.tab != NULL) ? find_id(M.tab, L"btnMCX", 0) : NULL;
    mmp   = (M.tab != NULL) ? find_id(M.tab, L"sceneMiniMediaPlayer", 2) : NULL;
    for (k = 0; mmp != NULL && k <= MB_BAR_LAST; k++) {
        M.nat[k] = find_id(mmp, g_mbNative[k], 3);
        if (M.nat[k] == NULL) mmp = NULL;
    }
    if (mmp == NULL || M.mcx == NULL) {
        BtLog_Printf("GUIA: Multimedia no tiene la forma esperada; se queda nativa");
        memset(&M, 0, sizeof(M));
        return;
    }
    if (!g_armedInject) {
        g_armedInject = TRUE;
        flag_arm();
    }
    /* Create lower song row + 6 bar buttons */
    for (k = 0; k <= MB_BAR_LAST; k++) {
        w = h = 0.0f;
        pos_in(M.nat[k], M.tab, &p);
        ui_size(M.nat[k], &w, &h);
        if (w < 16.0f) w = (k == MB_NOW) ? ROW_W_DEFAULT : 50.0f;
        if (h < 16.0f) h = ROW_H_DEFAULT;
        if (!prop_get_str(M.nat[k], L"Visual", vis, 48) || vis[0] == 0) {
            wcopy(vis, 48, (k == MB_NOW) ? L"XuiButtonGuide" : L"xuiButtonImageCenteredMusic");
        }
        M.our[k] = make_button(M.tab, g_mbId[k], vis, p.x, p.y, w, h);
        if (M.our[k] == NULL) break;
        ui_show(M.our[k], FALSE);
    }
    /* Create 5 dynamic upper rows (y = 1, 29, 57, 85, 113) */
    if (k > MB_BAR_LAST) {
        GXOBJ firstRow = find_id(M.tab, L"btnVideoLibrary", 0);
        if (firstRow != NULL) {
            pos_in(firstRow, M.tab, &p);
            baseX = p.x;
            baseY = p.y;
        }
        if (!prop_get_str(M.mcx, L"Visual", vis, 48) || vis[0] == 0) wcopy(vis, 48, L"XuiButtonGuide");
        for (k = 0; k < 5; k++) {
            M.our[MB_R0 + k] = make_button(M.tab, g_mbId[MB_R0 + k], vis, baseX, baseY + (float)k * ROW_H_DEFAULT,
                                           ROW_W_DEFAULT, ROW_H_DEFAULT);
            if (M.our[MB_R0 + k] == NULL) break;
            ui_show(M.our[MB_R0 + k], FALSE);
        }
    }
    if (M.our[MB_R4] == NULL) {
        for (k = MB_COUNT - 1; k >= 0; k--) {
            if (M.our[k] != NULL) X.DestroyObject(M.our[k]);
        }
        memset(&M, 0, sizeof(M));
        return;
    }
    prop_set_str(M.our[MB_NOW], L"NavDown", g_mbId[MB_PLAY]);
    for (k = MB_PLAY; k <= MB_BAR_LAST; k++) {
        prop_set_str(M.our[k], L"NavUp", g_mbId[MB_R4]);
        prop_set_str(M.our[k], L"NavLeft", g_mbId[(int)ring[k][0]]);
        prop_set_str(M.our[k], L"NavRight", g_mbId[(int)ring[k][1]]);
    }
    X.SetTimer(M.our[MB_NOW], TIMER_MEDIA, 30u);
    w2a(g_baseMmp, a, (int)sizeof(a));
    w2a(g_baseMain, b, (int)sizeof(b));
    BtLog_Printf("GUIA: Multimedia lista (base reproductor '%s', base guia '%s')", a, b);
}

static VOID media_look(VOID) {
    GXOBJ tabs = NULL, c = NULL;
    int   i, n;
    if (SUCCEEDED(X.GetParent(M.tab, &tabs)) && tabs != NULL) {
        M.lbl[0] = find_id(tabs, L"txt_Media", 0);
        M.lbl[1] = find_id(tabs, L"txt_MediaSel", 0);
    }
    for (i = 0; i < 2; i++) {
        if (M.lbl[i] == NULL || !prop_get_str(M.lbl[i], L"Text", M.lblText[i], 48)) M.lbl[i] = NULL;
        else wcat(M.lblText[i], 64, L" Blue360");
    }
    if (FAILED(X.GetFirstChild(M.tab, &c))) c = NULL;
    for (n = 0; c != NULL && n < 24 && M.nRows < 6; n++) {
        if (media_index(c) < 0 && ui_shown(c) && X.DynamicCast(c, g_xuiButton) != NULL) M.rows[M.nRows++] = c;
        if (FAILED(X.GetNext(c, &c))) break;
    }
    BtLog_Printf("GUIA: Multimedia: titulo %s, %d filas nativas", (M.lbl[0] != NULL) ? "encontrado" : "NO encontrado", M.nRows);
}

static VOID media_set(VOID) {
    int  k, got = 0;
    char a[IMG_MAX];
    BYTE u;
    media_look();
    for (k = MB_PLAY; k <= MB_BAR_LAST; k++) {
        GX_IMAGE im;
        GX_MSG   m;
        memset(&im, 0, sizeof(im));
        msg_init(&m, GXM_GET_SOURCE_IMAGE, &im, sizeof(im));
        X.SendMsg(M.nat[k], &m);
        if (im.szPath != NULL && im.szPath[0] != 0) {
            M.img[k][0] = 0;
            if (!wcontains_ci(im.szPath, L"://") && !weq_ci(g_baseMmp, g_baseMain)) wcopy(M.img[k], IMG_MAX, g_baseMmp);
            wcat(M.img[k], IMG_MAX, im.szPath);
            ui_image(M.our[k], M.img[k]);
            got++;
        }
        w2a(M.img[k], a, (int)sizeof(a));
        BtLog_Printf("GUIA: icono %d: %s", k, a[0] ? a : "(sin ruta)");
    }
    for (k = 0; k < 2; k++) {
        if (M.lbl[k] != NULL) X.TextSetText(M.lbl[k], M.lblText[k]);
    }
    labels_load();
    for (k = 0; k <= MB_BAR_LAST; k++) swap_shown(M.nat[k], M.our[k]);
    M.view = GV_MAIN;
    M.wiredView = -1;
    M.wiredRows = -1;
    view_refresh(FALSE, 0u);
    /* Move initial focus off any hidden native row onto our first row */
    for (u = 0; u < 4u; u++) {
        GXOBJ foc = X.GetUserFocus(u);
        for (k = 0; k < M.nRows; k++) {
            if (foc == M.rows[k]) ui_focus(M.our[MB_R0], u);
        }
    }
    X.SetTimer(M.our[MB_NOW], TIMER_MEDIA, 200u);
    M.active = TRUE;
    BtLog_Printf("GUIA: Multimedia Blue360 activa (Propuesta 3, %d/6 iconos barra, R0->R1 %s)", got,
                 (X.GetNavigation(M.our[MB_R0], GX_NAV_DOWN, FALSE, FALSE) == M.our[MB_R1]) ? "llega" : "NO llega");
}

static VOID media_tick(VOID) {
    BT360_IPC_MUSIC_STATUS st;
    WCHAR t[GUIDE_TEXT_MAX];
    int   k;
    BYTE  u;
    BOOL  tabShown;
    if (M.tab == NULL) return;
    if (!M.active) media_set();
    if (!g_mapDone && ++M.ticks == 2) {
        if (BtFile_Exists(GUIDE_MAP_FLAG)) map_guide(M.tab);
        else g_mapDone = TRUE;
    }
    for (k = 0; k < 2; k++) {
        WCHAR cur[64];
        if (M.lbl[k] != NULL && prop_get_str(M.lbl[k], L"Text", cur, 64) && !weq_ci(cur, M.lblText[k])) {
            X.TextSetText(M.lbl[k], M.lblText[k]);
        }
    }
    for (k = 0; k <= MB_BAR_LAST; k++) {
        if (ui_shown(M.nat[k])) ui_show(M.nat[k], FALSE);
        if (!ui_shown(M.our[k])) ui_show(M.our[k], TRUE);
        for (u = 0; u < 4u; u++) {
            if (X.GetUserFocus(u) == M.nat[k]) ui_focus(M.our[k], u);
        }
    }
    if (M.view != GV_NATIVE) {
        for (k = 0; k < M.nRows; k++) {
            if (ui_shown(M.rows[k])) ui_show(M.rows[k], FALSE);
        }
    }
    tabShown = ui_shown(M.tab);
    if (tabShown && M.view != GV_NATIVE && M.visRows > 0) {
        GXOBJ tabs = NULL;
        BOOL  anyOurs = FALSE;
        X.GetParent(M.tab, &tabs);
        for (u = 0; u < 4u; u++) {
            GXOBJ foc = X.GetUserFocus(u);
            if (media_index(foc) >= 0) {
                anyOurs = TRUE;
            } else if (foc == M.tab || (tabs != NULL && foc == tabs) || is_inside(M.tab, foc)) {
                ui_focus(M.our[MB_R0], u);
                anyOurs = TRUE;
            }
        }
        /* When switching into Tab3, XuiTabScene tries to focus hidden btnVideoLibrary and may leave focus NULL */
        if (!anyOurs && !M.tabWasShown) {
            ui_focus(M.our[MB_R0], M.user);
            X.SetFocus(M.our[MB_R0]);
        }
    }
    M.tabWasShown = tabShown;
    view_refresh(FALSE, M.user);
    if (!Bt360Ipc_MusicGetStatus(&st)) return;
    now_text(t, &st);
    media_text(MB_NOW, t);
    media_icon(MB_NOW, (st.state == BT360_MUSIC_STATE_STOPPED || st.title[0] == 0)
                       ? ICO_NONE
                       : ((st.state == BT360_MUSIC_STATE_PLAYING) ? ICO_MUSIC_ON : ICO_MUSIC_OFF));
}

static VOID media_launch(VOID) {
    GX_MSG   m;
    GX_INPUT in;
    int      i;
    for (i = 0; i < 2 && !BtFile_Exists(g_appPath[i]); i++) {}
    if (i == 2) {
        BtLog_Printf("GUIA ERR: la app de Blue360 no esta en Hdd1:\\Apps\\Blue360 ni Hdd1:\\Apps\\BT360");
        return;
    }
    /* Open Blue360 Manager on its main screen (clear any leftover Music flag) */
    flag_file(MUSIC_OPEN_FLAG, FALSE);
    BtLog_Printf("GUIA: cerrando Guia y abriendo Blue360 (%s)", g_appPath[i]);
    /* Close the Xbox Guide cleanly by bubbling a B press from Tab3 in main view */
    if (M.tab != NULL) {
        memset(&in, 0, sizeof(in));
        in.dwKeyCode = VK_PAD_B;
        in.UserIndex = M.user;
        msg_init(&m, GXM_KEYDOWN, &in, sizeof(in));
        X.BubbleMessage(M.tab, &m);
    }
    g_launchTick = GetTickCount();
    InterlockedExchange(&g_pendingLaunch, (LONG)(i + 1));
}

static VOID slot_activate(int idx, BYTE user) {
    const ROW_SLOT* s = &M.slot[idx];
    BT360_IPC_AUDIO_STATUS ast;
    switch (s->act) {
        case ACT_TOGGLE_DEV:
            if (s->devClass == BT360_DEV_CLASS_AUDIO) {
                if (s->connected) Bt360Ipc_DisconnectAudio();
                else Bt360Ipc_ConnectAudio(s->bdAddr);
            } else {
                if (s->connected) Bt360Ipc_DisconnectDevice(s->bdAddr);
                else Bt360Ipc_ConnectDevice(s->bdAddr, s->addrType);
            }
            break;
        case ACT_PAIR_DEV:
            Bt360Ipc_StopScan();
            if (s->devClass == BT360_DEV_CLASS_AUDIO) Bt360Ipc_ConnectAudio(s->bdAddr);
            else Bt360Ipc_ConnectDevice(s->bdAddr, s->addrType);
            view_set(GV_MAIN, user);
            break;
        case ACT_START_SCAN:
            Bt360Ipc_StartScan(30u);
            break;
        case ACT_STOP_SCAN:
            Bt360Ipc_StopScan();
            break;
        case ACT_GO_PAIR:
            view_set(GV_PAIR, user);
            break;
        case ACT_GO_MORE:
            view_set(GV_MORE, user);
            break;
        case ACT_GO_DEVICES:
            view_set(GV_DEVICES, user);
            break;
        case ACT_GO_NATIVE:
            view_set(GV_NATIVE, user);
            break;
        case ACT_TOGGLE_MUTE:
            Bt360Ipc_SetMute((Bt360Ipc_GetAudioStatus(&ast) && ast.muted) ? FALSE : TRUE);
            break;
        case ACT_LAUNCH_MGR:
            media_launch();
            break;
        case ACT_VOL_MUSIC:
        case ACT_VOL_GAME:
        case ACT_BACK:
            view_set((M.view == GV_DEVICES) ? GV_MORE : GV_MAIN, user);
            break;
        default:
            break;
    }
}

static BOOL media_key(int k, DWORD key, BYTE user) {
    static const DWORD cmd[MB_BAR_LAST + 1] = {
        BT360_MUSIC_PAUSE, BT360_MUSIC_PAUSE, BT360_MUSIC_PREV, BT360_MUSIC_STOP, BT360_MUSIC_NEXT, BT360_MUSIC_SHUFFLE, 0u
    };
    M.user = user;

    /* B in any subview returns cleanly instead of closing the Guide */
    if (key == VK_PAD_B && M.view != GV_MAIN) {
        g_eatKeyUp = TRUE;
        view_set((M.view == GV_DEVICES) ? GV_MORE : GV_MAIN, user);
        return TRUE;
    }

    if (k >= MB_R0 && k <= MB_R4) {
        int idx = k - MB_R0;
        if (M.view == GV_VOL) {
            if (is_left(key) || is_right(key)) {
                if (M.slot[idx].act == ACT_VOL_MUSIC) {
                    BtMusic_Command(is_right(key) ? BT360_MUSIC_VOL_UP : BT360_MUSIC_VOL_DOWN);
                    media_tick();
                    return TRUE;
                }
                if (M.slot[idx].act == ACT_VOL_GAME) {
                    BtMusic_Command(is_right(key) ? BT360_MUSIC_GAME_VOL_UP : BT360_MUSIC_GAME_VOL_DOWN);
                    media_tick();
                    return TRUE;
                }
            }
            if (key == VK_PAD_LSHOULDER || key == VK_PAD_RSHOULDER ||
                key == VK_PAD_LTRIGGER || key == VK_PAD_RTRIGGER) return TRUE;
        } else if (M.view == GV_DEVICES && (is_left(key) || is_right(key))) {
            M.devPage += is_right(key) ? 1 : -1;
            if (M.devPage < 0) M.devPage = 0;
            view_refresh(FALSE, user);
            return TRUE;
        }
        if (key != VK_PAD_A) return FALSE;
        slot_activate(idx, user);
        media_tick();
        return TRUE;
    }

    if (key != VK_PAD_A) return FALSE;
    if (k == MB_NOW) return TRUE; /* display-only song title row */
    if (k == MB_VOL) view_set((M.view == GV_VOL) ? GV_MAIN : GV_VOL, user);
    else BtMusic_Command(cmd[k]);
    media_tick();
    return TRUE;
}

static HRESULT APIENTRY BtnProc(GXOBJ hObj, GX_MSG* pMsg, void* pvThis) {
    (void)pvThis;
    if (pMsg == NULL) return S_OK;
    if ((pMsg->dwMessage == GXM_KEYDOWN || pMsg->dwMessage == GXM_KEYUP) && pMsg->pvData != NULL) {
        const GX_INPUT* in = (const GX_INPUT*)pMsg->pvData;
        int             k  = media_index(hObj);
        if (pMsg->dwMessage == GXM_KEYDOWN) {
            if (k >= 0 && media_key(k, in->dwKeyCode, in->UserIndex)) pMsg->bHandled = TRUE;
        } else if (g_eatKeyUp || (in->dwKeyCode == VK_PAD_A && k >= 0)) {
            pMsg->bHandled = TRUE;
            g_eatKeyUp = FALSE;
        }
    } else if (pMsg->dwMessage == GXM_TIMER && pMsg->pvData != NULL &&
               ((const GX_TIMER*)pMsg->pvData)->nId == TIMER_MEDIA) {
        if (hObj == M.our[MB_NOW]) media_tick();
        pMsg->bHandled = TRUE;
    } else if (pMsg->dwMessage == GXM_DESTROY && hObj == M.our[MB_NOW]) {
        if (M.view == GV_PAIR) Bt360Ipc_StopScan();
        memset(&M, 0, sizeof(M));
    }
    return S_OK;
}

/* ======================================================================== */
/* hook and entry points                                                     */
/* ======================================================================== */

static HRESULT APIENTRY Hook_XuiSceneCreate(LPCWSTR szBasePath, LPCWSTR szScenePath, void* pvInitData, GXOBJ* phScene) {
    FN_SCENE_CREATE orig = (FN_SCENE_CREATE)(uintptr_t)g_detScene.trampoline;
    HRESULT         hr   = orig(szBasePath, szScenePath, pvInitData, phScene);
    if (SUCCEEDED(hr) && g_guideOn && phScene != NULL && *phScene != NULL && szScenePath != NULL) {
        LPCWSTR name = base_name(szScenePath);
        if (g_sceneLogs < 120) {
            char a[96];
            g_sceneLogs++;
            w2a(szScenePath, a, (int)sizeof(a));
            BtLog_Printf("GUIA: escena %s", a);
        }
        if (weq_ci(name, L"MiniMediaPlayer.xur")) {
            scene_base(g_baseMmp, szBasePath, szScenePath);
        } else if (weq_ci(name, L"GuideMain.xur")) {
            scene_base(g_baseMain, szBasePath, szScenePath);
            media_inject(*phScene);
        }
    }
    return hr;
}

VOID BtGuide_Init(VOID) {
    HANDLE hXam = NULL;
    PVOID  src  = NULL;
    DWORD  i;
    if (BtFile_Exists(GUIDE_OFF_FLAG)) {
        BtLog_Printf("GUIA: desactivada por Hdd1:\\bt360_singuia.flag");
        return;
    }
    if (BtFile_Exists(GUIDE_CRASH_FLAG)) {
        /* Turning the console off within 10 s of opening the Guide leaves the flag too: only two in a row count */
        if (BtFile_Exists(GUIDE_CRASH_FLAG2)) {
            BtLog_Printf("GUIA: la Guia no llego a estabilizarse 2 veces seguidas (Hdd1:\\bt360_guia.flag). "
                         "Multimedia Blue360 desactivada; borra ese archivo para reintentar.");
            return;
        }
        BtLog_Printf("GUIA: la ultima vez no llego a estabilizarse; se intenta una vez mas");
        flag_file(GUIDE_CRASH_FLAG2, TRUE);
        flag_file(GUIDE_CRASH_FLAG, FALSE);
    }
    if (!NT_SUCCESS(XexGetModuleHandle("xam.xex", &hXam)) || hXam == NULL) {
        BtLog_Printf("GUIA ERR: sin handle de xam.xex");
        return;
    }
    for (i = 0; i < sizeof(g_imports) / sizeof(g_imports[0]); i++) {
        if (!NT_SUCCESS(XexGetProcedureAddress(hXam, g_imports[i].ord, g_imports[i].slot)) || *g_imports[i].slot == NULL) {
            BtLog_Printf("GUIA ERR: falta el ordinal %lu de xam", (unsigned long)g_imports[i].ord);
            return;
        }
    }
    if (!NT_SUCCESS(XexGetProcedureAddress(hXam, 855u, &src)) || src == NULL) {
        BtLog_Printf("GUIA ERR: falta XuiSceneCreate (855)");
        return;
    }
    for (i = 0; i < 20u && *(volatile uint32_t*)src == 0x48000000u; i++) {
        LARGE_INTEGER_K w;
        w.QuadPart = -500000LL;
        KeDelayExecutionThread(0, FALSE, &w);
    }
    g_guideOn = TRUE;
    if (!BtDetour_Install(&g_detScene, src, (void*)(uintptr_t)Hook_XuiSceneCreate)) {
        g_guideOn = FALSE;
        BtLog_Printf("GUIA ERR: no se pudo enganchar XuiSceneCreate");
        return;
    }
    BtLog_Printf("GUIA: XuiSceneCreate enganchado; Multimedia Blue360 (Propuesta 3) entra al abrir la Guia");
}

VOID BtGuide_TickPassive(VOID) {
    LONG launchIdx;
    if (g_flagArmed && (GetTickCount() - g_flagTick) >= 10000u) {
        flag_file(GUIDE_CRASH_FLAG, FALSE);
        flag_file(GUIDE_CRASH_FLAG2, FALSE);
        InterlockedExchange(&g_flagArmed, 0);
        BtLog_Printf("GUIA: estable 10 s; bandera anti-bucle borrada");
    }
    if (g_pendingLaunch != 0 && (GetTickCount() - g_launchTick) >= 120u) {
        launchIdx = InterlockedExchange(&g_pendingLaunch, 0);
        if (launchIdx == 1 || launchIdx == 2) {
            int i = (int)(launchIdx - 1);
            X.LaunchTitleEx(g_appPath[i], g_appDir[i], NULL, 0u);
        }
    }
}
