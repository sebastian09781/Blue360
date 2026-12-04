#!/usr/bin/env python3
"""Run the actual host scheduler/cache and HCI watchdog against simulated events."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent.parent
host = (root/'src/bt360_host.c').read_text()
hci = (root/'third_party/btstack/src/hci.c').read_text()
xinput = (root/'src/bt360_xinput.c').read_text()
usb = (root/'src/hci_transport_xb360.c').read_text()

def function(source, name):
    start = source.rfind('\n', 0, source.index(name+'(')) + 1
    brace = source.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]

declarations = r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define VOID void
#define BOOL int
#define TRUE 1
#define FALSE 0
#define BT_PAIRED_MAX 12
#define BT360_MAX_VIRTUAL_PADS 4
#define BT360_IPC_NAME_LEN 48
#define BT360_ADDR_CLASSIC 0
#define BT360_DEV_CLASS_GAMEPAD 0
#define BT360_AUDIO_STATE_CONNECTING 1
#define BT360_AUDIO_STATE_CONNECTED 2
#define BT_PAD_GENERIC_HID 1
#define HCI_CON_HANDLE_INVALID 65535
#define BtLog_Printf(...) ((void)0)
typedef uint32_t DWORD;
typedef unsigned ULONG;
typedef int BT360_PAD_TYPE;
typedef struct { int inUse,isBle,descriptorReady,xinputSlot,disconnecting; uint32_t setupTick; uint8_t bdAddr[6]; uint16_t hidCid,conHandle; char name[48]; } BT_ACTIVE_PAD;
typedef struct { int inUse,addrType,deviceClass,padType; uint8_t bdAddr[6]; char name[48]; } BT_PAIRED_ENTRY;
typedef struct { uint8_t addr[6]; uint16_t len; uint8_t data[1024]; } BT_DESC_CACHE;
static BT_ACTIVE_PAD g_activePads[4];
static struct { BT_PAIRED_ENTRY entries[12]; } g_pairedFile;
static BT_DESC_CACHE g_descCache[12];
static unsigned g_descCacheNext;
static int g_classicBlocked[12],g_setupTimedOut;
static uint32_t g_classicRetryTick,clock_ms;
static DWORD g_classicIncomingUntil;
static unsigned g_classicRetryIndex;
static DWORD g_classicRetryAfter[12];
static uint8_t g_classicFailures[12];
static int g_btstackWorking=1,g_scanning,g_bleConnecting,g_ipcHead,g_ipcTail;
static struct { int valid; uint8_t addr[6],addrType; int type; char name[48]; } g_connectRequest;
static int hciBusy,sdpReady=1,audioState,calls,lastAddress;
static uint8_t liveDesc[4]={5,1,9,5};
static int liveLen;
static DWORD GetTickCount(void) { return clock_ms; }
static int bt360_hci_classic_busy(void) { return hciBusy; }
static int sdp_client_ready(void) { return sdpReady; }
static int BtAudio_GetState(void) { return audioState; }
static const uint8_t* hid_descriptor_storage_get_descriptor_data(uint16_t cid) { (void)cid;return liveLen?liveDesc:NULL; }
static uint16_t hid_descriptor_storage_get_descriptor_len(uint16_t cid) { (void)cid;return liveLen; }
static const uint8_t* BtHid_KnownDescriptor(const char* name,uint16_t* len) { (void)name;*len=0;return NULL; }
static BT_ACTIVE_PAD* find_pad_by_addr(const uint8_t* addr) {
    for (int i=0;i<4;i++) if (g_activePads[i].inUse && !memcmp(g_activePads[i].bdAddr,addr,6)) return &g_activePads[i];
    return NULL;
}
static const BT_PAIRED_ENTRY* paired_db_find(const uint8_t* addr) {
    for(int i=0;i<12;i++) if(g_pairedFile.entries[i].inUse && !memcmp(g_pairedFile.entries[i].bdAddr,addr,6)) return &g_pairedFile.entries[i];
    return NULL;
}
static BOOL BtHost_HasConnectedClassicBtPad(void) {
    for(int i=0;i<4;i++) if(g_activePads[i].inUse && g_activePads[i].descriptorReady) return TRUE;
    return FALSE;
}
static int disconnects,detaches,frees;
static void BtXInput_DetachSlot(int slot) { (void)slot;detaches++; }
static void gap_disconnect(uint16_t handle) { assert(handle!=65535);disconnects++; }
static void gap_connect_cancel(void) { }
static void hid_host_disconnect(uint16_t cid) { (void)cid; }
static void free_active_pad(BT_ACTIVE_PAD* pad) { frees++;memset(pad,0,sizeof(*pad)); }
static void host_stop_scan_internal(void) { if (g_scanning) hciBusy=1; g_scanning=0; }
static void host_connect_device_now(const uint8_t* addr,uint8_t addrType,const char* name,int type) {
    (void)addrType;(void)name;(void)type;
    assert(!hciBusy && sdpReady && !g_scanning);
    calls++;lastAddress=addr[0];
    BT_ACTIVE_PAD* pad=&g_activePads[addr[0]-1];
    memset(pad,0,sizeof(*pad));pad->inUse=1;pad->setupTick=clock_ms;memcpy(pad->bdAddr,addr,6);
}
'''

tests = r'''
int main(void) {
    for (int i=0;i<2;i++) { BT_PAIRED_ENTRY* p=&g_pairedFile.entries[i];p->inUse=1;p->deviceClass=BT360_DEV_CLASS_GAMEPAD;p->bdAddr[0]=i+1; }
    clock_ms=5000;g_classicIncomingUntil=8000;pump_classic_reconnect();assert(calls==0);
    g_classicIncomingUntil=0;
    clock_ms=10000;pump_classic_reconnect();assert(calls==1 && lastAddress==1);
    clock_ms=20000;pump_classic_reconnect();assert(calls==1); /* setup not completed */
    g_activePads[0].descriptorReady=1;pump_classic_reconnect();assert(calls==2 && lastAddress==2);
    g_activePads[1].descriptorReady=1;clock_ms=30000;pump_classic_reconnect();assert(calls==2);
    memset(g_activePads,0,sizeof(g_activePads));clock_ms=50000;
    g_scanning=1;pump_classic_reconnect();assert(calls==2);
    g_scanning=0;g_ipcHead=1;pump_classic_reconnect();assert(calls==2);
    g_ipcHead=0;hciBusy=1;pump_classic_reconnect();assert(calls==2);
    hciBusy=0;sdpReady=0;pump_classic_reconnect();assert(calls==2);
    sdpReady=1;audioState=1;pump_classic_reconnect();assert(calls==2);
    audioState=0;pump_classic_reconnect();assert(calls==3 && lastAddress==1);
    memset(g_activePads,0,sizeof(g_activePads));clock_ms=60000;
    pump_classic_reconnect();assert(calls==4 && lastAddress==2); /* fairness after both power off */
    memset(g_activePads,0,sizeof(g_activePads));g_classicBlocked[0]=g_classicBlocked[1]=1;
    clock_ms=70000;pump_classic_reconnect();assert(calls==4);
    g_scanning=1;
    host_connect_device_internal(g_pairedFile.entries[0].bdAddr,0,"T4",1);
    assert(g_connectRequest.valid && !g_scanning);
    pump_classic_reconnect();assert(calls==4); /* actual inquiry cancel must complete first */
    hciBusy=0;pump_classic_reconnect();assert(calls==5 && !g_connectRequest.valid);
    clock_ms+=30001;assert(classic_setup_busy() && g_setupTimedOut);
    pump_classic_reconnect();assert(calls==5);
    memset(g_activePads,0,sizeof(g_activePads));
    assert(!classic_setup_busy() && !g_setupTimedOut); /* r6 regression: reset must clear the expired setup. */
    g_activePads[0].inUse=1;g_activePads[0].descriptorReady=1;
    g_activePads[1].inUse=1;g_activePads[1].setupTick=1;
    assert(classic_setup_busy() && g_setupTimedOut); /* inspect every live setup */
    memset(g_activePads,0,sizeof(g_activePads));
    assert(!classic_setup_busy() && !g_setupTimedOut);
    for(int retry=0;retry<5;retry++) {
        const unsigned delays[]={8000,16000,32000,60000,60000};
        classic_retry_failed(g_pairedFile.entries[0].bdAddr);
        assert(g_classicRetryAfter[0]==clock_ms+delays[retry]);
    }
    BT_ACTIVE_PAD closing={0};closing.inUse=1;closing.conHandle=6;closing.xinputSlot=0;
    disconnect_pad(&closing);
    assert(disconnects==1 && detaches==1 && !frees && closing.inUse && closing.disconnecting && closing.xinputSlot==-1);
    g_activePads[0]=closing;g_activePads[0].descriptorReady=1;
    clock_ms+=30001;
    assert(classic_setup_busy() && g_setupTimedOut); /* late SDP response cannot hide a stuck disconnect */
    memset(g_activePads,0,sizeof(g_activePads));assert(!classic_setup_busy() && !g_setupTimedOut);
    /* Cache is keyed by BD_ADDR, never by the recyclable HID CID or XInput slot. */
    uint16_t len;BT_ACTIVE_PAD pad={0};pad.bdAddr[0]=1;
    liveLen=4;const uint8_t* p=classic_descriptor(&pad,&len,1);assert(p && len==4);
    liveLen=0;p=classic_descriptor(&pad,&len,0);assert(p && len==4 && !memcmp(p,liveDesc,4));
    pad.bdAddr[0]=2;p=classic_descriptor(&pad,&len,0);assert(!p && !len);
    pad.bdAddr[0]=1;pad.hidCid=99;p=classic_descriptor(&pad,&len,0);assert(p && len==4);
    puts("Reconnect OK: serialized setup, two pads, scan/IPC priority, inquiry cancel, manual block, timeout, descriptor cache");
    return 0;
}
'''
watchdog_declarations = r'''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define HCI_STATE_INITIALIZING 1
#define HCI_STATE_WORKING 2
#define log_error(...) ((void)0)
static struct { uint32_t zero_since_ms,init_since_ms; unsigned init_substate; uint16_t init_opcode; } bt360_watchdog;
static struct { int state,substate; uint16_t last_cmd_opcode; unsigned num_cmd_packets; } stack;
static __typeof__(stack)* hci_stack=&stack;
'''
guide_declarations = r'''
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#define VOID void
#define FALSE 0
#define TRUE 1
#define NT_SUCCESS(s) ((s)>=0)
typedef void* PVOID;
typedef void* HANDLE;
typedef uint32_t DWORD;
typedef unsigned ULONG;
typedef int NTSTATUS;
typedef int KIRQL;
static ULONG g_padLock;
static DWORD g_pendingGuideMask;
static int g_guideDispatchBusy,failCreate,calls,closed;
static void (*entry)(PVOID);
static PVOID argument;
static void* XapiThreadStartup;
static KIRQL KfAcquireSpinLock(ULONG* p) { (void)p;return 0; }
static void KfReleaseSpinLock(ULONG* p,KIRQL level) { (void)p;(void)level; }
static int sendGuide(DWORD user) { calls+=(int)user+1;return 0; }
static int (*g_fnSendXenonBtn)(DWORD)=sendGuide;
static NTSTATUS ExCreateThread(HANDLE* h,unsigned stack,ULONG* tid,void* startup,void (*fn)(PVOID),PVOID arg,unsigned flags) {
    (void)stack;(void)tid;(void)startup;(void)flags;
    if (failCreate) return -1;
    *h=(void*)1;entry=fn;argument=arg;return 0;
}
static void NtClose(HANDLE h) { (void)h;closed++; }
'''
guide_tests = r'''
int main(void) {
    g_pendingGuideMask=3;failCreate=1;BtXInput_TickGuide();
    assert(g_pendingGuideMask==3 && !g_guideDispatchBusy && !calls);
    failCreate=0;BtXInput_TickGuide();assert(!g_pendingGuideMask && g_guideDispatchBusy && !calls && closed==1);
    g_pendingGuideMask=4;BtXInput_TickGuide();assert(closed==1 && g_pendingGuideMask==4);
    entry(argument);assert(calls==3 && !g_guideDispatchBusy);
    BtXInput_TickGuide();entry(argument);assert(calls==6 && !g_guideDispatchBusy && !g_pendingGuideMask);
    puts("Guide OK: no XAM call in read hook/BT worker, separate thread and retry after creation failure");
}
'''
usb_declarations = r'''
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#define VOID void
#define BOOL int
#define TRUE 1
#define FALSE 0
#define BtLog_Printf(...) ((void)0)
typedef void* PVOID;
typedef void* PKDPC_K;
typedef unsigned ULONG;
static struct {
    int attached,removing,ready,ctrlBusy,bulkOutBusy,intEpOpen,intPending,bulkInOpen,bulkInPending;
    unsigned vid,pid,attachGen;
    void* device;
    int ctrlTrb,bulkOutTrb;
} g_usb;
static int g_deviceResetRequested,g_motorolaBootResetDone,g_transportError,g_txDpc;
static void* g_deviceResetNode;
static unsigned g_deviceResetGeneration;
static int g_ctrlCancelRequested,g_bulkCancelRequested,g_ctrlCancelIssued,g_bulkCancelIssued;
static int txIdle=1,queued,resets;
static BOOL BtUsb_IsTxIdle(void) { return txIdle; }
static int KeInsertQueueDpc(void* d,void* a,void* b) { (void)d;(void)a;(void)b;queued++;return 1; }
static void UsbdResetDevice(void* dev,unsigned reenum) { assert(dev==g_usb.device && reenum==1);resets++; }
static void UsbdCancelAsyncTransfer(void* t) { (void)t; }
static void submit_interrupt_in(void) { }
static void submit_bulk_in(void) { }
static void PumpTxOnCpu2(void) { }
'''
usb_tests = r'''
int main(void) {
    g_usb.ready=1;g_usb.attached=1;g_usb.device=(void*)1;g_usb.attachGen=1;
    assert(!BtUsb_RecoverMotorolaBoot()); /* another VID/PID */
    g_usb.vid=0x22B8;g_usb.pid=0x0850;txIdle=0;assert(!BtUsb_RecoverMotorolaBoot());
    txIdle=1;assert(BtUsb_RecoverMotorolaBoot() && queued==1 && !resets);
    UsbTxDpcRoutine(NULL,NULL,NULL,NULL);assert(resets==1 && !g_deviceResetRequested);
    assert(!BtUsb_RecoverMotorolaBoot()); /* bounded to one reset */
    g_motorolaBootResetDone=0;g_transportError=0;
    assert(BtUsb_RecoverMotorolaBoot());g_usb.attachGen++;
    UsbTxDpcRoutine(NULL,NULL,NULL,NULL);assert(resets==1 && !g_deviceResetRequested);
    puts("USB recovery OK: Motorola only, idle OUT, asynchronous DPC, one reset, reject stale attach generation");
}
'''
watchdog_tests = r'''
int main(void) {
    stack.state=HCI_STATE_WORKING;stack.num_cmd_packets=0;stack.last_cmd_opcode=0x405;
    assert(bt360_hci_watchdog_tick(1)==0);
    assert(bt360_hci_watchdog_tick(1801)==0 && !stack.num_cmd_packets);
    assert(bt360_hci_watchdog_tick(12002)==2 && !stack.num_cmd_packets);
    stack.num_cmd_packets=1;assert(bt360_hci_watchdog_tick(12003)==0);
    stack.state=HCI_STATE_INITIALIZING;stack.substate=2;stack.last_cmd_opcode=0xC03;
    assert(bt360_hci_watchdog_tick(13000)==0);
    assert(bt360_hci_watchdog_tick(21000)==2);
    stack.substate=3;assert(bt360_hci_watchdog_tick(21001)==0);
    bt360_hci_watchdog_reset();
    /* Same opcode/substate after a reset gets its full startup deadline. */
    assert(bt360_hci_watchdog_tick(50000)==0);
    assert(bt360_hci_watchdog_tick(57999)==0);
    assert(bt360_hci_watchdog_tick(58000)==2);
    puts("Watchdog OK: init progress/timeout and stalled commands, without fabricated HCI credits");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='bt360-reconnect-') as d:
    d=Path(d)
    for name,code in [('reconnect',declarations + '\n'.join(function(host,n) for n in
            ['classic_descriptor','classic_setup_busy','classic_retry_failed','disconnect_pad','host_connect_device_internal','pump_classic_reconnect'])+tests),
            ('watchdog',watchdog_declarations+function(hci,'bt360_hci_watchdog_reset')+function(hci,'bt360_hci_watchdog_tick')+watchdog_tests),
            ('guide',guide_declarations+function(xinput,'GuideDispatchThread')+function(xinput,'BtXInput_TickGuide')+guide_tests),
            ('usb',usb_declarations+function(usb,'UsbTxDpcRoutine')+function(usb,'BtUsb_RecoverMotorolaBoot')+usb_tests)]:
        source=d/(name+'.c');binary=d/name
        source.write_text(code)
        subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror',str(source),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True)
assert 'g_fnSendXenonBtn(' not in function(xinput,'Hook_XInputdReadState')
assert 'BtHost_QueuePadPowerOff(offAddr)' in function(xinput,'Hook_XInputdReadState')
