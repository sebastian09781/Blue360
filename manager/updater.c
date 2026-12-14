/*
 * Blue360 updater: checks the latest GitHub Release, verifies it and replaces the plugin and the Manager.
 *
 * Trust model: TLS is only the transport GitHub requires. The certificate chain is NOT validated (the
 * console clock is often wrong and root certificates expire); instead update.txt is signed with our own
 * ECDSA P-256 key (tools/sign_release.py) and every .xex is checked against the SHA-256 in that signed file.
 * A tampered connection can at most make the update fail, never install something we did not sign.
 */
#include "updater.h"
#include "installer.h"
#include "update_pubkey.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma warning(push, 3)
#include "bearssl.h"
#pragma warning(pop)

#define GH_HOST       "github.com"
#define GH_REPO_PATH  "/sebastian09781/Blue360/releases"
#define REPORT_HOST   "blue360-reports.sebastiancloud.workers.dev"
#define MAX_REDIRECTS 4
#define NET_TIMEOUT   15000
#define MAX_XEX_SIZE  (16u * 1024u * 1024u)

typedef struct _UPD_FILE {
    DWORD size;
    BYTE  sha[32];
} UPD_FILE;

static volatile LONG g_state    = UPD_IDLE;
static volatile LONG g_progress = 0;
static char          g_newVer[16];
static char          g_notes[512];
static char          g_err[96];
static BOOL          g_pluginStale;   /* loaded bt360.xex older than this app: the same version is offered again */

VOID Upd_SetPluginStale(BOOL stale) { g_pluginStale = stale; }
static UPD_FILE      g_plugin, g_manager;

static void upd_log(const char* fmt, ...);
static void set_err(const char* what, int code);

/* ------------------------------------------------------------------ */
/* Certificate "validator" that accepts the server key without a chain */
/* check (see trust model above).                                       */
/* ------------------------------------------------------------------ */
typedef struct _NOVAL_X509 {
    const br_x509_class*    vtable;
    br_x509_decoder_context dc;
    int                     certNum;
    int                     haveKey;
} NOVAL_X509;

static void nv_start_chain(const br_x509_class** ctx, const char* server_name) {
    NOVAL_X509* c = (NOVAL_X509*)ctx;
    (void)server_name;
    c->certNum = 0;
    c->haveKey = 0;
}
static void nv_start_cert(const br_x509_class** ctx, uint32_t length) {
    NOVAL_X509* c = (NOVAL_X509*)ctx;
    (void)length;
    if (c->certNum == 0) br_x509_decoder_init(&c->dc, NULL, NULL);
}
static void nv_append(const br_x509_class** ctx, const unsigned char* buf, size_t len) {
    NOVAL_X509* c = (NOVAL_X509*)ctx;
    if (c->certNum == 0) br_x509_decoder_push(&c->dc, buf, len);
}
static void nv_end_cert(const br_x509_class** ctx) {
    NOVAL_X509* c = (NOVAL_X509*)ctx;
    if (c->certNum == 0) c->haveKey = (br_x509_decoder_get_pkey(&c->dc) != NULL);
    c->certNum++;
}
static unsigned nv_end_chain(const br_x509_class** ctx) {
    NOVAL_X509* c = (NOVAL_X509*)ctx;
    return c->haveKey ? 0u : (unsigned)BR_ERR_X509_NOT_TRUSTED;
}
static const br_x509_pkey* nv_get_pkey(const br_x509_class* const* ctx, unsigned* usages) {
    NOVAL_X509* c = (NOVAL_X509*)ctx;
    if (usages != NULL) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return c->haveKey ? br_x509_decoder_get_pkey(&c->dc) : NULL;
}
static const br_x509_class g_novalClass = {
    sizeof(NOVAL_X509), nv_start_chain, nv_start_cert, nv_append, nv_end_cert, nv_end_chain, nv_get_pkey
};

/* ------------------------------------------------------------------ */
/* HTTPS GET into a memory buffer                                      */
/* ------------------------------------------------------------------ */
typedef struct _SINK {
    BYTE* buf;
    DWORD cap;
    DWORD len;
    DWORD expect;   /* Content-Length, 0 if unknown */
    BOOL  progress; /* report into g_progress */
} SINK;

static br_ssl_client_context  g_cc;
static br_x509_minimal_context g_xmin;
static NOVAL_X509              g_noval;
static unsigned char           g_iobuf[BR_SSL_BUFSIZE_BIDI];
static char                    g_hdr[16384];

/*
 * A title socket may only reach Microsoft servers on a retail kernel (connect -> WSAEHOSTUNREACH 10065,
 * even with XNET_STARTUP_BYPASS_SECURITY). The system-app network stack in xam.xex (NetDll_* with
 * caller XNCALLER_SYSAPP) has no such restriction; homebrew uses it for plain internet access.
 * Ordinals are the xam.xex exports NetDll_WSAStartup=1, socket=3, closesocket=4, setsockopt=7,
 * connect=12, recv=18, send=22, WSAGetLastError=27.
 */
#define XNCALLER_SYSAPP 2u
typedef int    (*PFN_NET_STARTUP)(DWORD caller, WORD ver, WSADATA* data);
typedef SOCKET (*PFN_NET_SOCKET)(DWORD caller, int af, int type, int proto);
typedef int    (*PFN_NET_CLOSE)(DWORD caller, SOCKET s);
typedef int    (*PFN_NET_SETOPT)(DWORD caller, SOCKET s, int level, int opt, const char* val, int len);
typedef int    (*PFN_NET_CONNECT)(DWORD caller, SOCKET s, const struct sockaddr* sa, int len);
typedef int    (*PFN_NET_RECV)(DWORD caller, SOCKET s, char* buf, int len, int flags);
typedef int    (*PFN_NET_SEND)(DWORD caller, SOCKET s, const char* buf, int len, int flags);
typedef int    (*PFN_NET_LASTERR)(VOID);
extern long XexGetModuleHandle(const char* ModuleName, PHANDLE ModuleHandle);
extern long XexGetProcedureAddress(HANDLE ModuleHandle, ULONG Ordinal, PVOID* Address);

static PFN_NET_SOCKET  g_nSocket;
static PFN_NET_CLOSE   g_nClose;
static PFN_NET_SETOPT  g_nSetOpt;
static PFN_NET_CONNECT g_nConnect;
static PFN_NET_RECV    g_nRecv;
static PFN_NET_SEND    g_nSend;
static PFN_NET_LASTERR g_nLastErr;

static BOOL netdll_resolve(VOID) {
    HANDLE xam = NULL;
    PFN_NET_STARTUP st = NULL;
    WSADATA wsa;
    if (XexGetModuleHandle("xam.xex", &xam) < 0 || xam == NULL) return FALSE;
    XexGetProcedureAddress(xam, 1u,  (PVOID*)(void*)&st);
    XexGetProcedureAddress(xam, 3u,  (PVOID*)(void*)&g_nSocket);
    XexGetProcedureAddress(xam, 4u,  (PVOID*)(void*)&g_nClose);
    XexGetProcedureAddress(xam, 7u,  (PVOID*)(void*)&g_nSetOpt);
    XexGetProcedureAddress(xam, 12u, (PVOID*)(void*)&g_nConnect);
    XexGetProcedureAddress(xam, 18u, (PVOID*)(void*)&g_nRecv);
    XexGetProcedureAddress(xam, 22u, (PVOID*)(void*)&g_nSend);
    XexGetProcedureAddress(xam, 27u, (PVOID*)(void*)&g_nLastErr);
    if (!st || !g_nSocket || !g_nClose || !g_nSetOpt || !g_nConnect || !g_nRecv || !g_nSend || !g_nLastErr) return FALSE;
    upd_log("NetDll_WSAStartup(SYSAPP)=%d", st(XNCALLER_SYSAPP, MAKEWORD(2, 2), &wsa));
    return TRUE;
}

static int sock_read(void* ctx, unsigned char* buf, size_t len) {
    int r = g_nRecv(XNCALLER_SYSAPP, *(SOCKET*)ctx, (char*)buf, (int)len, 0);
    return (r > 0) ? r : -1;
}
static int sock_write(void* ctx, const unsigned char* buf, size_t len) {
    int r = g_nSend(XNCALLER_SYSAPP, *(SOCKET*)ctx, (const char*)buf, (int)len, 0);
    return (r > 0) ? r : -1;
}

static BOOL net_started = FALSE;
static BOOL net_start(VOID) {
    XNetStartupParams xnsp;
    WSADATA wsa;
    if (net_started) return TRUE;
    memset(&xnsp, 0, sizeof(xnsp));
    xnsp.cfgSizeOfStruct = sizeof(xnsp);
    xnsp.cfgFlags        = XNET_STARTUP_BYPASS_SECURITY;
    {
        int xr = XNetStartup(&xnsp);
        int wr = WSAStartup(MAKEWORD(2, 2), &wsa);
        upd_log("XNetStartup=%d WSAStartup=%d", xr, wr);
        if (xr != 0 || wr != 0) { set_err("red", xr != 0 ? xr : wr); return FALSE; }
    }
    if (!netdll_resolve()) { set_err("NetDll", 0); return FALSE; }
    net_started = TRUE;
    return TRUE;
}

static BOOL resolve(const char* host, IN_ADDR* out) {
    XNDNS* dns = NULL;
    WSAEVENT ev = WSACreateEvent();
    BOOL ok = FALSE;
    int lr = XNetDnsLookup(host, ev, &dns);
    if (lr == 0 && dns != NULL) {
        WaitForSingleObject(ev, NET_TIMEOUT);
        upd_log("DNS %s: iStatus=%d cina=%u", host, dns->iStatus, (unsigned)dns->cina);
        if (dns->iStatus == 0 && dns->cina > 0u) {
            *out = dns->aina[0];
            upd_log("DNS %s -> %u.%u.%u.%u", host, out->S_un.S_un_b.s_b1, out->S_un.S_un_b.s_b2,
                    out->S_un.S_un_b.s_b3, out->S_un.S_un_b.s_b4);
            ok = TRUE;
        }
        XNetDnsRelease(dns);
    } else {
        upd_log("DNS %s: XNetDnsLookup=%d", host, lr);
    }
    WSACloseEvent(ev);
    return ok;
}

/* Every step goes to Hdd1:\blue360_update.log so a failed check can be diagnosed over FTP */
static void upd_log(const char* fmt, ...) {
    FILE* fp = fopen("Hdd1:\\blue360_update.log", "ab");
    va_list ap;
    if (fp == NULL) return;
    fprintf(fp, "[%08lu] ", (unsigned long)GetTickCount());
    va_start(ap, fmt);
    vfprintf(fp, fmt, ap);
    va_end(ap);
    fputs("\r\n", fp);
    fclose(fp);
}

static void set_err(const char* what, int code) {
    _snprintf_s(g_err, sizeof(g_err), _TRUNCATE, "%s (%d)", what, code);
    upd_log("ERROR %s", g_err);
}

static int hdr_value(const char* hdr, const char* name, char* out, size_t outSize) {
    size_t nlen = strlen(name);
    const char* p = hdr;
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (_strnicmp(p, name, nlen) == 0 && p[nlen] == ':') {
            const char* v = p + nlen + 1;
            size_t n = 0;
            while (*v == ' ') v++;
            while (v[n] != '\0' && v[n] != '\r' && n + 1u < outSize) n++;
            memcpy(out, v, n);
            out[n] = '\0';
            return 1;
        }
    }
    return 0;
}

/* One HTTPS request (GET, or POST of a text body when body != NULL). Returns HTTP status, or -1 on
 * network/TLS error. Fills location on 3xx. */
static int https_once(const char* host, const char* path, const char* body_out, DWORD bodyLen,
                      SINK* sink, char* location, size_t locSize) {
    SOCKET s;
    SOCKADDR_IN sa;
    br_sslio_context ioc;
    BYTE seed[32];
    char req[2560];
    DWORD to = NET_TIMEOUT;
    BOOL one = TRUE;
    int hlen = 0, status = -1, r;
    char* body = g_hdr;
    char  cl[24];

    upd_log("%s https://%s%.120s", body_out ? "POST" : "GET", host, path);
    if (!resolve(host, &sa.sin_addr)) { set_err("DNS", 0); return -1; }
    s = g_nSocket(XNCALLER_SYSAPP, AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { set_err("socket", g_nLastErr()); return -1; }
    g_nSetOpt(XNCALLER_SYSAPP, s, SOL_SOCKET, 0x5801, (const char*)&one, sizeof(one)); /* insecure (non-Live) socket */
    g_nSetOpt(XNCALLER_SYSAPP, s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    g_nSetOpt(XNCALLER_SYSAPP, s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(443);
    if (g_nConnect(XNCALLER_SYSAPP, s, (struct sockaddr*)&sa, sizeof(sa)) != 0) {
        set_err("connect", g_nLastErr());
        g_nClose(XNCALLER_SYSAPP, s);
        return -1;
    }
    upd_log("TCP conectado, iniciando TLS");

    br_ssl_client_init_full(&g_cc, &g_xmin, NULL, 0);
    g_noval.vtable = &g_novalClass;
    br_ssl_engine_set_x509(&g_cc.eng, &g_noval.vtable);
    br_ssl_engine_set_buffer(&g_cc.eng, g_iobuf, sizeof(g_iobuf), 1);
    XNetRandom(seed, sizeof(seed));
    br_ssl_engine_inject_entropy(&g_cc.eng, seed, sizeof(seed));
    br_ssl_client_reset(&g_cc, host, 0);
    br_sslio_init(&ioc, &g_cc.eng, sock_read, &s, sock_write, &s);

    /* HTTP/1.0: no chunked bodies, server closes when done */
    if (body_out != NULL) {
        _snprintf_s(req, sizeof(req), _TRUNCATE,
                    "POST %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Blue360/" BLUE360_VERSION "\r\nAccept: */*\r\n"
                    "X-Blue360-App: report-v1\r\nContent-Type: text/plain; charset=utf-8\r\n"
                    "Content-Length: %lu\r\nConnection: close\r\n\r\n",
                    path, host, (unsigned long)bodyLen);
    } else {
        _snprintf_s(req, sizeof(req), _TRUNCATE,
                    "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Blue360/" BLUE360_VERSION "\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                    path, host);
    }
    if (br_sslio_write_all(&ioc, req, strlen(req)) != 0 ||
        (body_out != NULL && br_sslio_write_all(&ioc, body_out, bodyLen) != 0) ||
        br_sslio_flush(&ioc) != 0) {
        set_err("TLS", br_ssl_engine_last_error(&g_cc.eng));
        g_nClose(XNCALLER_SYSAPP, s);
        return -1;
    }

    /* Headers */
    for (;;) {
        char* end;
        r = br_sslio_read(&ioc, g_hdr + hlen, sizeof(g_hdr) - 1u - (size_t)hlen);
        if (r <= 0) { set_err("TLS read", br_ssl_engine_last_error(&g_cc.eng)); g_nClose(XNCALLER_SYSAPP, s); return -1; }
        hlen += r;
        g_hdr[hlen] = '\0';
        end = strstr(g_hdr, "\r\n\r\n");
        if (end != NULL) {
            body = end + 4;
            end[2] = '\0'; /* keep the last "\r\n" so hdr_value finds the last header */
            break;
        }
        if (hlen >= (int)sizeof(g_hdr) - 1) { set_err("headers", hlen); g_nClose(XNCALLER_SYSAPP, s); return -1; }
    }
    if (strncmp(g_hdr, "HTTP/1.", 7) == 0) status = atoi(g_hdr + 9);
    upd_log("HTTP %d", status);

    if (status >= 300 && status < 400) {
        if (!hdr_value(g_hdr, "Location", location, locSize)) status = -1;
        br_sslio_close(&ioc);
        g_nClose(XNCALLER_SYSAPP, s);
        return status;
    }
    if (status != 200) {
        set_err("HTTP", status);
        g_nClose(XNCALLER_SYSAPP, s);
        return status;
    }

    sink->len    = 0;
    sink->expect = hdr_value(g_hdr, "Content-Length", cl, sizeof(cl)) ? (DWORD)strtoul(cl, NULL, 10) : 0u;
    if (sink->expect > sink->cap) { set_err("too big", (int)sink->expect); g_nClose(XNCALLER_SYSAPP, s); return -1; }
    {
        DWORD pre = (DWORD)(hlen - (int)(body - g_hdr));
        if (pre > sink->cap) pre = sink->cap;
        memcpy(sink->buf, body, pre);
        sink->len = pre;
    }
    while (sink->expect == 0u || sink->len < sink->expect) {
        if (sink->len >= sink->cap) break;
        r = br_sslio_read(&ioc, sink->buf + sink->len, sink->cap - sink->len);
        if (r <= 0) break; /* close */
        sink->len += (DWORD)r;
        if (sink->progress && sink->expect > 0u) {
            InterlockedExchange(&g_progress, (LONG)((sink->len * 100u) / sink->expect));
        }
    }
    g_nClose(XNCALLER_SYSAPP, s);
    if (sink->expect != 0u && sink->len != sink->expect) { set_err("short body", (int)sink->len); return -1; }
    return 200;
}

static BOOL https_get(const char* url_path, SINK* sink) {
    static char host[128];
    static char path[2048];
    static char loc[2048];
    int i, st;

    _snprintf_s(host, sizeof(host), _TRUNCATE, "%s", GH_HOST);
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s", url_path);
    for (i = 0; i <= MAX_REDIRECTS; i++) {
        loc[0] = '\0';
        st = https_once(host, path, NULL, 0u, sink, loc, sizeof(loc));
        if (st == 200) return TRUE;
        if (st < 300 || st >= 400) return FALSE;
        if (_strnicmp(loc, "https://", 8) == 0) {
            const char* h = loc + 8;
            const char* slash = strchr(h, '/');
            size_t hl = slash ? (size_t)(slash - h) : strlen(h);
            if (hl == 0u || hl >= sizeof(host)) return FALSE;
            memcpy(host, h, hl);
            host[hl] = '\0';
            _snprintf_s(path, sizeof(path), _TRUNCATE, "%s", slash ? slash : "/");
        } else if (loc[0] == '/') {
            _snprintf_s(path, sizeof(path), _TRUNCATE, "%s", loc);
        } else {
            return FALSE;
        }
    }
    set_err("redirects", i);
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* Manifest                                                             */
/* ------------------------------------------------------------------ */
static void parse_ver(const char* v, int out[3]) {
    out[0] = out[1] = out[2] = 0;
    sscanf_s(v, "%d.%d.%d", &out[0], &out[1], &out[2]);
}
static int ver_newer(const char* a, const char* b) {
    int x[3], y[3], i;
    parse_ver(a, x);
    parse_ver(b, y);
    for (i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] > y[i];
    return 0;
}

static BOOL hex32(const char* s, BYTE out[32]) {
    int i;
    for (i = 0; i < 32; i++) {
        unsigned v;
        if (sscanf_s(s + i * 2, "%2x", &v) != 1) return FALSE;
        out[i] = (BYTE)v;
    }
    return TRUE;
}

static BOOL parse_file_line(const char* line, UPD_FILE* f) {
    char sha[65];
    unsigned long size = 0;
    const char* sp = strchr(line, ' ');
    if (sp == NULL || sscanf_s(sp + 1, "%lu %64s", &size, sha, (unsigned)sizeof(sha)) != 2) return FALSE;
    if (size == 0u || size > MAX_XEX_SIZE || strlen(sha) != 64u) return FALSE;
    f->size = (DWORD)size;
    return hex32(sha, f->sha);
}

static BOOL verify_sig(const BYTE* data, DWORD len, const BYTE* sig, DWORD sigLen) {
    br_sha256_context h;
    BYTE hash[32];
    br_ec_public_key pk;
    if (sigLen != 64u) return FALSE;
    br_sha256_init(&h);
    br_sha256_update(&h, data, len);
    br_sha256_out(&h, hash);
    pk.curve = BR_EC_secp256r1;
    pk.q     = (unsigned char*)g_updPubKey;
    pk.qlen  = sizeof(g_updPubKey);
    return br_ecdsa_i31_vrfy_raw(&br_ec_p256_m31, hash, 32, &pk, sig, 64) == 1;
}

static DWORD WINAPI check_thread(LPVOID unused) {
    static BYTE man[4096];
    static BYTE sig[256];
    SINK sm, ss;
    char* line;
    char* next;
    BOOL gotP = FALSE, gotM = FALSE;
    (void)unused;

    memset(&sm, 0, sizeof(sm)); sm.buf = man; sm.cap = sizeof(man) - 1u;
    memset(&ss, 0, sizeof(ss)); ss.buf = sig; ss.cap = sizeof(sig);
    g_newVer[0] = '\0';
    g_notes[0]  = '\0';

    g_err[0] = '\0';
    upd_log("---- Buscando actualizaciones (instalada v" BLUE360_VERSION ")");
    if (!net_start() ||
        !https_get(GH_REPO_PATH "/latest/download/update.txt", &sm) ||
        !https_get(GH_REPO_PATH "/latest/download/update.sig", &ss)) {
        InterlockedExchange(&g_state, UPD_CHECK_FAILED); /* offline or no release yet: silent at startup */
        return 0;
    }
    upd_log("update.txt %lu bytes, update.sig %lu bytes", (unsigned long)sm.len, (unsigned long)ss.len);
    if (!verify_sig(man, sm.len, sig, ss.len)) {
        set_err("firma", 0);
        InterlockedExchange(&g_state, UPD_CHECK_FAILED);
        return 0;
    }
    upd_log("Firma OK");

    man[sm.len] = '\0';
    for (line = (char*)man; line != NULL && *line != '\0'; line = next) {
        next = strchr(line, '\n');
        if (next != NULL) { *next = '\0'; next++; }
        if (strncmp(line, "version=", 8) == 0) {
            _snprintf_s(g_newVer, sizeof(g_newVer), _TRUNCATE, "%s", line + 8);
        } else if (strncmp(line, "plugin ", 7) == 0) {
            gotP = parse_file_line(line, &g_plugin);
        } else if (strncmp(line, "manager ", 8) == 0) {
            gotM = parse_file_line(line, &g_manager);
        } else if (strncmp(line, "notes=", 6) == 0) {
            char* p;
            _snprintf_s(g_notes, sizeof(g_notes), _TRUNCATE, "%s", line + 6);
            for (p = g_notes; *p; p++) if (*p == '|') *p = '\n';
        }
    }
    {
        BOOL newer  = ver_newer(g_newVer, BLUE360_VERSION);
        BOOL repair = g_pluginStale && strcmp(g_newVer, BLUE360_VERSION) == 0;
        upd_log("Ultima version v%s (plugin=%d app=%d) -> %s", g_newVer, gotP, gotM,
                newer ? "hay actualizacion" : repair ? "plugin viejo cargado: reinstalar" : "al dia");
        InterlockedExchange(&g_state, (gotP && gotM && g_newVer[0] && (newer || repair))
                                      ? UPD_AVAILABLE : UPD_UP_TO_DATE);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Install                                                              */
/* ------------------------------------------------------------------ */
static BOOL download_verified(const char* name, const UPD_FILE* f, BYTE** out) {
    char path[160];
    SINK sk;
    br_sha256_context h;
    BYTE hash[32];

    *out = (BYTE*)malloc(f->size);
    if (*out == NULL) { set_err("memoria", (int)f->size); return FALSE; }
    memset(&sk, 0, sizeof(sk));
    sk.buf = *out; sk.cap = f->size; sk.progress = TRUE;
    _snprintf_s(path, sizeof(path), _TRUNCATE, GH_REPO_PATH "/download/v%s/%s", g_newVer, name);
    InterlockedExchange(&g_progress, 0);
    if (!https_get(path, &sk) || sk.len != f->size) return FALSE;
    br_sha256_init(&h);
    br_sha256_update(&h, *out, sk.len);
    br_sha256_out(&h, hash);
    if (memcmp(hash, f->sha, 32) != 0) { set_err("SHA-256", 0); return FALSE; }
    return TRUE;
}

/* Flushed before returning: the done dialog offers an immediate restart. */
static BOOL write_all(const char* path, const BYTE* data, DWORD len) {
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD  done = 0;
    BOOL   ok;
    if (h == INVALID_HANDLE_VALUE) return FALSE;
    ok = WriteFile(h, data, len, &done, NULL) && done == len;
    if (!FlushFileBuffers(h)) ok = FALSE;
    if (!CloseHandle(h)) ok = FALSE;
    return ok;
}

/* Write next to the target, keep the old file as .bak, then swap. Falls back to overwriting in place. */
static BOOL replace_file(const char* target, const BYTE* data, DWORD len) {
    char tmp[MAX_PATH], bak[MAX_PATH];
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s.new", target);
    _snprintf_s(bak, sizeof(bak), _TRUNCATE, "%s.bak", target);
    if (!write_all(tmp, data, len)) return FALSE;
    DeleteFileA(bak);
    if (MoveFileA(target, bak)) {
        if (MoveFileA(tmp, target)) return TRUE;
        MoveFileA(bak, target);
        DeleteFileA(tmp);
        return FALSE;
    }
    /* Rename refused (file in use): overwrite directly, the new copy is already verified */
    DeleteFileA(tmp);
    return write_all(target, data, len);
}

/* Plugin path as DashLaunch loads it: the first plugin line naming bt360.xex, launch.ini files read in DashLaunch's
 * order (USB sticks before the HDD), else Hdd1:\bt360.xex. Until v3.4.0 only Hdd1's launch.ini was read, so a
 * plugin loaded from a stick was never updated (reports #45, #47, #89). */
static void find_plugin_path(char* out, size_t outSize) {
    const char* ini;
    char line[256];
    int  i, j, k;
    _snprintf_s(out, outSize, _TRUNCATE, "Hdd1:\\bt360.xex");
    for (i = 0; (ini = Inst_IniPath(i)) != NULL; i++) {
        FILE* fp = fopen(ini, "rb");
        if (fp == NULL) continue;
        while (fgets(line, sizeof(line), fp) != NULL) {
            char* eq = strchr(line, '=');
            char* v;
            size_t n;
            if (_strnicmp(line, "plugin", 6) != 0 || eq == NULL) continue;
            v = eq + 1;
            while (*v == ' ' || *v == '\t') v++;
            n = strcspn(v, "\r\n");
            while (n > 0u && (v[n - 1] == ' ' || v[n - 1] == '\t')) n--;
            v[n] = '\0';
            if (n < 9u || _stricmp(v + n - 9, "bt360.xex") != 0) continue;
            fclose(fp);
            if (_strnicmp(v, "Hdd:", 4) == 0) {
                _snprintf_s(out, outSize, _TRUNCATE, "Hdd1:%s", v + 4);
            } else if (_strnicmp(v, "Hdd1:", 5) == 0) {
                _snprintf_s(out, outSize, _TRUNCATE, "%s", v);
            } else if (_strnicmp(v, "Usb:", 4) == 0) {
                /* DashLaunch's Usb: is the first stick found: this launch.ini's stick if the plugin is there,
                   else any stick that has it, else this launch.ini's stick */
                k = (_strnicmp(ini, "Usb", 3) == 0) ? ini[3] - '0' : 0;
                for (j = 0; j < 4; j++) {
                    _snprintf_s(out, outSize, _TRUNCATE, "Usb%d:%s", (j == 0) ? k : j - 1, v + 4);
                    if (GetFileAttributesA(out) != (DWORD)-1) break;
                }
                if (j == 4) _snprintf_s(out, outSize, _TRUNCATE, "Usb%d:%s", k, v + 4);
            }
            /* shortcut: other DashLaunch devices (Mu:, IntMu:, UsbMu:...) are not mounted here and keep Hdd1:\bt360.xex */
            upd_log("Plugin segun %s: %s -> %s", ini, v, out);
            return;
        }
        fclose(fp);
    }
}

static DWORD WINAPI install_thread(LPVOID unused) {
    BYTE* plug = NULL;
    BYTE* mgr  = NULL;
    char  plugPath[MAX_PATH];
    BOOL  ok = FALSE;
    (void)unused;

    /* Both files are downloaded and verified before anything on disk is touched */
    if (download_verified("bt360.xex", &g_plugin, &plug) && download_verified("default.xex", &g_manager, &mgr)) {
        find_plugin_path(plugPath, sizeof(plugPath));
        if (!replace_file(plugPath, plug, g_plugin.size)) {
            set_err("escribir plugin", 0);
        } else if (!replace_file("game:\\default.xex", mgr, g_manager.size)) {
            set_err("escribir app", 0);
        } else {
            ok = TRUE;
        }
    }
    free(plug);
    free(mgr);
    upd_log("Instalacion %s", ok ? "OK" : "fallida");
    InterlockedExchange(&g_state, ok ? UPD_DONE : UPD_FAILED);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Diagnostic report: POST to our Cloudflare Worker (server/report-worker) */
/* ------------------------------------------------------------------ */
static volatile LONG g_repState = REP_IDLE;
static const char*   g_repBody;
static DWORD         g_repLen;
static char          g_repId[24];

static DWORD WINAPI report_thread(LPVOID unused) {
    static BYTE resp[64];
    SINK sk;
    char loc[8];
    int st;
    (void)unused;
    memset(&sk, 0, sizeof(sk));
    sk.buf = resp; sk.cap = sizeof(resp) - 1u;
    g_err[0] = '\0';
    st = net_start() ? https_once(REPORT_HOST, "/report", g_repBody, g_repLen, &sk, loc, sizeof(loc)) : -1;
    resp[(st == 200) ? sk.len : 0u] = '\0';
    if (st == 200 && strncmp((const char*)resp, "id=", 3) == 0) {
        _snprintf_s(g_repId, sizeof(g_repId), _TRUNCATE, "%s", (const char*)resp + 3);
        upd_log("Reporte enviado: #%s", g_repId);
        InterlockedExchange(&g_repState, REP_SENT);
    } else {
        if (g_err[0] == '\0') set_err("HTTP", st);
        InterlockedExchange(&g_repState, REP_FAILED);
    }
    return 0;
}

/* The TLS context and buffers are shared, so a report never runs alongside a check or an install. */
static BOOL net_busy(VOID) {
    return g_state == UPD_CHECKING || g_state == UPD_DOWNLOADING || g_repState == REP_SENDING;
}

BOOL Upd_StartReport(const char* body, DWORD len) {
    HANDLE t;
    if (net_busy()) return FALSE;
    g_repBody = body;
    g_repLen  = len;
    g_repId[0] = '\0';
    InterlockedExchange(&g_repState, REP_SENDING);
    t = CreateThread(NULL, 64u * 1024u, report_thread, NULL, 0, NULL);
    if (t == NULL) { set_err("thread", 0); InterlockedExchange(&g_repState, REP_FAILED); }
    else CloseHandle(t);
    return TRUE;
}

REP_STATE   Upd_ReportState(VOID) { return (REP_STATE)g_repState; }
VOID        Upd_ReportReset(VOID) { if (g_repState != REP_SENDING) InterlockedExchange(&g_repState, REP_IDLE); }
const char* Upd_ReportId(VOID)    { return g_repId; }

/* ------------------------------------------------------------------ */
VOID Upd_StartCheck(VOID) {
    HANDLE t;
    if (g_repState == REP_SENDING) return;
    if (g_state != UPD_IDLE && g_state != UPD_UP_TO_DATE && g_state != UPD_CHECK_FAILED) return;
    InterlockedExchange(&g_state, UPD_CHECKING);
    t = CreateThread(NULL, 64u * 1024u, check_thread, NULL, 0, NULL);
    if (t == NULL) InterlockedExchange(&g_state, UPD_UP_TO_DATE);
    else CloseHandle(t);
}

VOID Upd_StartInstall(VOID) {
    HANDLE t;
    if (g_state != UPD_AVAILABLE || g_repState == REP_SENDING) return;
    InterlockedExchange(&g_state, UPD_DOWNLOADING);
    t = CreateThread(NULL, 64u * 1024u, install_thread, NULL, 0, NULL);
    if (t == NULL) { set_err("thread", 0); InterlockedExchange(&g_state, UPD_FAILED); }
    else CloseHandle(t);
}

UPD_STATE   Upd_GetState(VOID)    { return (UPD_STATE)g_state; }
int         Upd_GetProgress(VOID) { return (int)g_progress; }
const char* Upd_NewVersion(VOID)  { return g_newVer; }
const char* Upd_Notes(VOID)       { return g_notes; }
const char* Upd_Error(VOID)       { return g_err; }
