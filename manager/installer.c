#include "installer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* DashLaunch reads the first launch.ini it finds, USB sticks before the HDD (forum reports). Someone who installs
 * from a stick that carries its own launch.ini would never load the plugin from Hdd1's, so every launch.ini found
 * gets the line. Usb0-2 are mounted by the Manager at start. shortcut: the flash copy is not handled. */
static const char* const g_iniPaths[] = { "Usb0:\\launch.ini", "Usb1:\\launch.ini", "Usb2:\\launch.ini", "Hdd1:\\launch.ini" };
#define INST_INI_COUNT 4
#define INST_BUNDLE   "game:\\bt360.xex"
#define INST_TARGET   "Hdd1:\\bt360.xex"
#define INST_MAX_SLOT 5
#define INST_INI_CAP  (32u * 1024u)
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

static const char* ci_find(const char* hay, size_t len, const char* needle) {
    size_t n = strlen(needle), i;
    for (i = 0; i + n <= len; i++) {
        if (_strnicmp(hay + i, needle, n) == 0) return hay + i;
    }
    return NULL;
}

/* One launch.ini line, without its line break. */
typedef struct _INI_LINE {
    const char* p;
    size_t      len;     /* text only */
    size_t      full;    /* text + line break */
    int         slot;    /* N of an active "pluginN =" line in [Plugins], else 0 */
    const char* val;     /* value of that line (trimmed) */
    size_t      valLen;
} INI_LINE;

static size_t next_line(const char* s, size_t len, INI_LINE* l) {
    size_t i = 0, b, e, k;
    memset(l, 0, sizeof(*l));
    l->p = s;
    while (i < len && s[i] != '\r' && s[i] != '\n') i++;
    l->len = i;
    if (i < len && s[i] == '\r') i++;
    if (i < len && s[i] == '\n') i++;
    l->full = i;
    /* "pluginN = value" (leading blanks allowed; ';' or '#' lines are comments) */
    b = 0;
    while (b < l->len && (s[b] == ' ' || s[b] == '\t')) b++;
    if (l->len - b < 8u || _strnicmp(s + b, "plugin", 6) != 0 ||
        s[b + 6] < '1' || s[b + 6] > '9') return i;
    k = b + 7;
    while (k < l->len && (s[k] == ' ' || s[k] == '\t')) k++;
    if (k >= l->len || s[k] != '=') return i;
    k++;
    while (k < l->len && (s[k] == ' ' || s[k] == '\t')) k++;
    e = l->len;
    while (e > k && (s[e - 1] == ' ' || s[e - 1] == '\t')) e--;
    l->slot   = s[b + 6] - '0';
    l->val    = s + k;
    l->valLen = e - k;
    return i;
}

static BOOL is_section(const INI_LINE* l) {
    size_t b = 0;
    while (b < l->len && (l->p[b] == ' ' || l->p[b] == '\t')) b++;
    return b < l->len && l->p[b] == '[';
}

static BOOL is_conflict(const INI_LINE* l) {
    return ci_find(l->val, l->valLen, "usbdsecpatch") != NULL ||
           ci_find(l->val, l->valLen, "hiddriver360") != NULL;
}

static BOOL is_ours(const INI_LINE* l) {
    return l->valLen >= 9u && _strnicmp(l->val + l->valLen - 9u, "bt360.xex", 9) == 0;
}

typedef struct _OUTBUF { char* p; size_t len, cap; BOOL overflow; } OUTBUF;
static void put(OUTBUF* o, const char* s, size_t n) {
    if (o->len + n > o->cap) { o->overflow = TRUE; return; }
    memcpy(o->p + o->len, s, n);
    o->len += n;
}
static void puts_(OUTBUF* o, const char* s) { put(o, s, strlen(s)); }

/*
 * Rewrites launch.ini in memory: UsbdSecPatch / hiddriver360 plugin lines are commented out (they are
 * built into Blue360 and loading them twice freezes USB) and one pluginN line loads Hdd:\bt360.xex.
 * Returns the new length; 0 = no free slot or output too small.
 */
static size_t ini_patch(const char* in, size_t inLen, char* out, size_t outCap, int* disabled) {
    INI_LINE l;
    size_t   pos, n;
    BOOL     inPlugins = FALSE, hasPlugins = FALSE, hasOurs = FALSE, inserted = FALSE;
    BOOL     used[INST_MAX_SLOT + 1];
    BOOL     emptyLine[INST_MAX_SLOT + 1];
    int      slot = 0, i;
    char     newLine[40];
    OUTBUF   o;

    memset(used, 0, sizeof(used));
    memset(emptyLine, 0, sizeof(emptyLine));
    *disabled = 0;

    /* Pass 1: which slots are taken */
    for (pos = 0; pos < inLen; pos += n) {
        n = next_line(in + pos, inLen - pos, &l);
        if (is_section(&l)) { inPlugins = (ci_find(l.p, l.len, "[plugins]") != NULL); hasPlugins |= inPlugins; continue; }
        if (!inPlugins || l.slot == 0 || l.slot > INST_MAX_SLOT) continue;
        if (l.valLen == 0u)       emptyLine[l.slot] = TRUE;
        else if (is_ours(&l))     hasOurs = TRUE;
        else if (!is_conflict(&l)) used[l.slot] = TRUE;
    }
    if (!hasOurs) {
        for (i = 1; i <= INST_MAX_SLOT && slot == 0; i++) if (!used[i]) slot = i;
        if (slot == 0) return 0;
        _snprintf_s(newLine, sizeof(newLine), _TRUNCATE, "plugin%d = Hdd:\\bt360.xex", slot);
    }

    /* Pass 2: write. Our line fills an empty "pluginN =" of the chosen slot, else goes right after [Plugins]. */
    o.p = out; o.len = 0; o.cap = outCap; o.overflow = FALSE;
    inPlugins = FALSE;
    for (pos = 0; pos < inLen; pos += n) {
        BOOL sec;
        n   = next_line(in + pos, inLen - pos, &l);
        sec = is_section(&l);
        if (sec) inPlugins = (ci_find(l.p, l.len, "[plugins]") != NULL);
        if (inPlugins && l.slot != 0 && l.slot <= INST_MAX_SLOT) {
            if (l.valLen > 0u && is_conflict(&l)) {
                puts_(&o, "; ");
                (*disabled)++;
            } else if (l.valLen == 0u && l.slot == slot && !inserted) {
                puts_(&o, newLine);
                put(&o, l.p + l.len, l.full - l.len);
                inserted = TRUE;
                continue;
            }
        }
        put(&o, l.p, l.full);
        if (sec && inPlugins && !hasOurs && !inserted && !emptyLine[slot]) {
            if (l.full == l.len) puts_(&o, "\r\n");
            puts_(&o, newLine);
            puts_(&o, "\r\n");
            inserted = TRUE;
        }
    }
    if (!hasOurs && !inserted && !hasPlugins) {
        if (o.len > 0u && o.p[o.len - 1] != '\n') puts_(&o, "\r\n");
        puts_(&o, "[Plugins]\r\n");
        puts_(&o, newLine);
        puts_(&o, "\r\n");
    }
    return o.overflow ? 0u : o.len;
}

/* Self-check against real-world shapes; Inst_Install refuses to touch launch.ini if it fails. */
static BOOL ini_check(const char* in, const char* expect, int expDisabled) {
    char out[512];
    int  dis = -1;
    size_t n = ini_patch(in, strlen(in), out, sizeof(out) - 1u, &dis);
    if (expect == NULL) return n == 0u;
    out[n] = '\0';
    return n != 0u && dis == expDisabled && strcmp(out, expect) == 0;
}

static BOOL ini_selftest(VOID) {
    return
        /* conflict disabled, its slot reused */
        ini_check("[Plugins]\r\nplugin1 = Hdd:\\UsbdSecPatch.xex\r\nplugin2 = Hdd:\\xbdm.xex\r\n",
                  "[Plugins]\r\nplugin1 = Hdd:\\bt360.xex\r\n; plugin1 = Hdd:\\UsbdSecPatch.xex\r\nplugin2 = Hdd:\\xbdm.xex\r\n", 1) &&
        /* already installed: unchanged */
        ini_check("[Plugins]\r\nplugin1 = Hdd:\\bt360.xex\r\n", "[Plugins]\r\nplugin1 = Hdd:\\bt360.xex\r\n", 0) &&
        /* empty key filled in place, other sections kept */
        ini_check("[QuickLaunchButtons]\r\nDefault = Hdd:\\Aurora\\Aurora.xex\r\n[Plugins]\r\nplugin1 = Hdd:\\a.xex\r\nplugin2 = \r\n[Settings]\r\nnohud = true\r\n",
                  "[QuickLaunchButtons]\r\nDefault = Hdd:\\Aurora\\Aurora.xex\r\n[Plugins]\r\nplugin1 = Hdd:\\a.xex\r\nplugin2 = Hdd:\\bt360.xex\r\n[Settings]\r\nnohud = true\r\n", 0) &&
        /* no [Plugins] section, no final line break */
        ini_check("[Settings]\nnohud = true", "[Settings]\nnohud = true\r\n[Plugins]\r\nplugin1 = Hdd:\\bt360.xex\r\n", 0) &&
        /* hiddriver360 disabled even when we are already there; comments ignored */
        ini_check("[plugins]\n; plugin1 = old\nplugin1 = Hdd:\\bt360.xex\nplugin3 = Hdd:\\hiddriver360.xex\n",
                  "[plugins]\n; plugin1 = old\nplugin1 = Hdd:\\bt360.xex\n; plugin3 = Hdd:\\hiddriver360.xex\n", 1) &&
        /* every slot taken */
        ini_check("[Plugins]\r\nplugin1 = a\r\nplugin2 = b\r\nplugin3 = c\r\nplugin4 = d\r\nplugin5 = e\r\n", NULL, 0);
}

static BYTE* read_file(const char* path, DWORD* outLen, DWORD maxLen) {
    FILE* fp = fopen(path, "rb");
    BYTE* buf;
    long  n;
    if (fp == NULL) return NULL;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (n <= 0 || (DWORD)n > maxLen || (buf = (BYTE*)malloc((size_t)n + 1u)) == NULL) { fclose(fp); return NULL; }
    if (fread(buf, 1, (size_t)n, fp) != (size_t)n) { fclose(fp); free(buf); return NULL; }
    fclose(fp);
    *outLen = (DWORD)n;
    return buf;
}

/* Flushed to the disk before returning: the user may reboot from the dialog right after. */
static BOOL write_file(const char* path, const void* data, DWORD len) {
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD  done = 0;
    BOOL   ok;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(h, data, len, &done, NULL) && done == len;
    if (!FlushFileBuffers(h)) ok = FALSE;
    if (!CloseHandle(h)) ok = FALSE;
    return ok;
}

/* xboxkrnl ord 40; 1 = HalRebootRoutine (full reset). Not 6: RebootQuiesce is noted to cause E79. */
VOID __stdcall HalReturnToFirmware(DWORD routine);

VOID Inst_Reboot(VOID) {
    Sleep(1500); /* file data is flushed; give renames/directory updates (updater) time to reach the disk */
    HalReturnToFirmware(1u);
}

BOOL Inst_PluginBundled(VOID) {
    return GetFileAttributesA(INST_BUNDLE) != INVALID_FILE_ATTRIBUTES;
}

const char* Inst_IniPath(int i) {
    return (i >= 0 && i < INST_INI_COUNT) ? g_iniPaths[i] : NULL;
}

BOOL Inst_IniHasPlugin(int i) {
    INI_LINE l;
    DWORD    len = 0;
    size_t   pos, n;
    BOOL     inPlugins = FALSE, found = FALSE;
    BYTE*    ini = read_file(g_iniPaths[i], &len, INST_INI_CAP);
    if (ini == NULL) return FALSE;
    for (pos = 0; pos < len; pos += n) {
        n = next_line((const char*)ini + pos, len - pos, &l);
        if (is_section(&l)) inPlugins = (ci_find(l.p, l.len, "[plugins]") != NULL);
        else if (inPlugins && l.slot != 0 && is_ours(&l)) found = TRUE;
    }
    free(ini);
    return found;
}

extern WORD* XboxKrnlVersion; /* xboxkrnl data export: major, minor, build, qfe */

WORD Inst_KernelBuild(VOID) {
    return XboxKrnlVersion[2];
}

BOOL Inst_LaunchIniExists(VOID) {
    int i;
    for (i = 0; i < INST_INI_COUNT; i++) {
        if (GetFileAttributesA(g_iniPaths[i]) != INVALID_FILE_ATTRIBUTES) return TRUE;
    }
    return FALSE;
}

INST_RESULT Inst_Install(int* outDisabled) {
    BYTE*  plug;
    BYTE*  ini[INST_INI_COUNT];
    char*  out[INST_INI_COUNT];
    DWORD  plugLen = 0, iniLen[INST_INI_COUNT];
    size_t outLen[INST_INI_COUNT];
    char   bak[32];
    int    i, found = 0, dis;
    INST_RESULT r = INST_OK;

    *outDisabled = 0;
    if (!ini_selftest()) return INST_SELFTEST_FAIL;
    memset(ini, 0, sizeof(ini));
    memset(out, 0, sizeof(out));
    /* Patch every launch.ini in memory first: nothing is written unless all of them can take the line */
    for (i = 0; i < INST_INI_COUNT && r == INST_OK; i++) {
        if ((ini[i] = read_file(g_iniPaths[i], &iniLen[i], INST_INI_CAP)) == NULL) continue;
        found++;
        if ((out[i] = (char*)malloc(iniLen[i] + 256u)) == NULL) { r = INST_WRITE_FAIL; break; }
        outLen[i] = ini_patch((const char*)ini[i], iniLen[i], out[i], iniLen[i] + 256u, &dis);
        if (outLen[i] == 0u) r = INST_NO_SLOT;
        if (dis > *outDisabled) *outDisabled = dis;
    }
    if (r == INST_OK && found == 0) r = INST_NO_LAUNCHINI;
    if (r == INST_OK) {
        if ((plug = read_file(INST_BUNDLE, &plugLen, 16u * 1024u * 1024u)) == NULL) {
            r = INST_WRITE_FAIL;
        } else {
            /* plugin first: a launch.ini pointing at a missing file would be worse than an unused file */
            if (!write_file(INST_TARGET, plug, plugLen)) r = INST_WRITE_FAIL;
            for (i = 0; i < INST_INI_COUNT && r == INST_OK; i++) {
                /* unchanged (already installed): leave it and its original .bak alone */
                if (ini[i] == NULL || (outLen[i] == iniLen[i] && memcmp(out[i], ini[i], iniLen[i]) == 0)) continue;
                _snprintf_s(bak, sizeof(bak), _TRUNCATE, "%s.bak", g_iniPaths[i]);
                if (!write_file(bak, ini[i], iniLen[i]) || !write_file(g_iniPaths[i], out[i], (DWORD)outLen[i])) {
                    r = INST_WRITE_FAIL;
                }
            }
            free(plug);
        }
    }
    for (i = 0; i < INST_INI_COUNT; i++) {
        free(out[i]);
        free(ini[i]);
    }
    return r;
}
