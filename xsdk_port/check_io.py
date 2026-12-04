#!/usr/bin/env python3
"""Test production RX queue priority/overflow and nonblocking disk-log dispatch."""
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parent.parent
usb=(root/'src/hci_transport_xb360.c').read_text()
log=(root/'src/bt360_log.c').read_text()

def function(source,name):
    start=source.rfind('\n',0,source.index(name+'('))+1
    # A forward declaration can precede the definition.
    while source.index(';',start)<source.index('{',start):
        start=source.rfind('\n',0,source.index(name+'(',start+1))+1
    brace=source.index('{',start);end=brace+1;depth=1
    while depth:
        depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]

rx_declarations=r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define VOID void
#define BOOL int
#define TRUE 1
#define FALSE 0
#define BT_MAX_PKT_BYTES 688
#define BT_RX_QUEUE_CAP 4
#define BT_EVT_QUEUE_CAP 4
#define HCI_EVENT_PACKET 4
typedef unsigned ULONG;
typedef uint32_t DWORD;
typedef int KIRQL;
typedef struct { uint8_t type; uint16_t len; uint8_t data[688]; } BT_PKT_SLOT;
static BT_PKT_SLOT g_rxQ[4];
static struct {uint16_t len;uint8_t data[258];}g_evtQ[4];
static ULONG g_rxHead,g_rxTail,g_evtHead,g_evtTail,g_rxDrops,g_evtDrops,g_rxLock;
static BOOL g_transportError;
static KIRQL KfAcquireSpinLock(ULONG* lock) { (void)lock;return 0; }
static void KfReleaseSpinLock(ULONG* lock,KIRQL level) { (void)lock;(void)level; }
static void BtWorker_Wake(void) { }
'''
rx_tests=r'''
int main(void) {
    BT_PKT_SLOT packet;const uint8_t event[]={5,4,0,6,0,0x13};
    for(uint8_t i=0;i<3;i++)rx_queue_push(2,&i,1);
    rx_queue_push(4,event,sizeof(event));assert(!g_transportError);
    assert(rx_queue_pop(&packet) && packet.type==4 && !memcmp(packet.data,event,sizeof(event)));
    for(uint8_t i=0;i<3;i++)assert(rx_queue_pop(&packet) && packet.type==2 && packet.data[0]==i);
    assert(!rx_queue_pop(&packet));
    for(uint8_t i=0;i<4;i++)rx_queue_push(2,&i,1);
    assert(g_transportError && g_rxDrops==1 && !g_evtDrops);
    rx_queue_push(4,event,sizeof(event));assert(rx_queue_pop(&packet) && packet.type==4);
    g_evtHead=g_evtTail=0;g_transportError=0;
    for(int i=0;i<4;i++)rx_queue_push(4,event,sizeof(event));
    assert(g_evtDrops==1 && g_transportError);
    puts("RX OK: full ACL queue cannot discard disconnect/command events; FIFO retained per queue; overflow signals recovery");
}
'''
logger_declarations=r'''
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#include <setjmp.h>
#define VOID void
#define FALSE 0
#define TRUE 1
#define NT_SUCCESS(s) ((s)>=0)
#define EX_CREATE_FLAG_SYSTEM 2
typedef void* PVOID;
typedef void* HANDLE;
typedef unsigned ULONG;
typedef uint32_t DWORD;
typedef struct { int64_t QuadPart; } LARGE_INTEGER_K;
static ULONG g_ringHead,g_ringTail,g_ringSpinLock,g_droppedBytes;
static int g_loggerReady;
static unsigned char g_logWakeEvent[32];
static int signals,writes,waits,closed,settings;
static DWORD GetTickCount(void) { return 1; }
static void BtLang_PollSettings(void) { settings++; }
static void BtLog_SlowStage(const char* name,DWORD tick) { (void)name;(void)tick; }
static jmp_buf stop;
static void* XapiThreadStartup;
static void (*writer)(PVOID);
static void flush_disk_sync(void) { writes++; }
static void KeWaitForSingleObject(void* event,unsigned a,unsigned b,int alert,LARGE_INTEGER_K* timeout) {
    (void)event;(void)a;(void)b;(void)alert;
    assert(timeout->QuadPart==-10000000LL);
    if(++waits==3)longjmp(stop,1);
}
static void KeInitializeEvent(void* event,unsigned type,int state) { (void)event;assert(type==1 && state==0); }
static void KeSetEvent(void* event,unsigned priority,int wait) { (void)event;(void)priority;(void)wait;signals++; }
static int ExCreateThread(HANDLE* h,unsigned stack,ULONG* tid,void* startup,void(*fn)(PVOID),PVOID ctx,unsigned flags) {
    (void)stack;(void)tid;(void)startup;assert(ctx==NULL && flags==0x10000002u);*h=(void*)1;writer=fn;return 0;
}
static void NtClose(HANDLE h) { (void)h;closed++; }
'''
logger_tests=r'''
int main(void) {
    BtLog_FlushToDisk();assert(!writes && !signals);
    BtLog_Init();assert(g_loggerReady && closed==1 && !writes);
    BtLog_FlushToDisk();assert(signals==1 && !writes);
    BtLog_FlushToDisk();assert(signals==2 && !writes);
    if(!setjmp(stop))writer(NULL);
    assert(writes==2 && settings==2);
    puts("Logger OK: public flush only signals; file IO runs exclusively in persistent system writer thread");
}
'''
with tempfile.TemporaryDirectory(prefix='bt360-io-') as d:
    d=Path(d)
    for name,code in [('rx',rx_declarations+function(usb,'rx_queue_push')+function(usb,'rx_queue_pop')+rx_tests),
            ('logger',logger_declarations+function(log,'log_writer_thread')+function(log,'BtLog_Init')+function(log,'BtLog_FlushToDisk')+logger_tests)]:
        source=d/(name+'.c');binary=d/name;source.write_text(code)
        subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror',str(source),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True)
