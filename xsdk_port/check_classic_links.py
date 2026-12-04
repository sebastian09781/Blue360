#!/usr/bin/env python3
"""Exercise real host bond/role policies; this does not simulate RF latency."""
from pathlib import Path
import subprocess
import tempfile
import re

root = Path(__file__).resolve().parent.parent
host = (root / 'src/bt360_host.c').read_text(encoding='utf-8')

def function(name):
    match = re.search(r'^[^\n;{}]*\b' + re.escape(name) + r'\([^;{}]*\)\s*\{', host, re.M)
    assert match, name
    start, brace = match.start(), match.end() - 1
    end, depth = brace + 1, 1
    while depth:
        depth += (host[end] == '{') - (host[end] == '}')
        end += 1
    return host[start:end]

declarations = r'''
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define VOID void
#define BOOL int
#define TRUE 1
#define FALSE 0
#define LEVEL_2 2
#define HCI_CON_HANDLE_INVALID 65535
#define HCI_ROLE_MASTER 0
#define HCI_ROLE_SLAVE 1
#define BT360_MAX_VIRTUAL_PADS 4
static void BtLog_Printf(const char* format,...) { (void)format; }
typedef unsigned ULONG;
typedef uint16_t USHORT;
typedef struct {
    int inUse,isBle,disconnecting,xinputSlot,descriptorReady;
    int classicBondRequested,classicBondPending,classicMasterRequested;
    uint16_t conHandle;
    uint8_t bdAddr[6];
    char name[48];
} BT_ACTIVE_PAD;
static BT_ACTIVE_PAD g_activePads[4];
static int g_btstackWorking=1,busy,authCalls,roleCalls,secure[16],roles[16],syncCompletion;
static uint8_t roleStatus;
static unsigned lastAuthHandle,lastRoleAddress;
static USHORT vid=0x22b8,pid=0x0850;
static int bt360_hci_classic_busy(void) { return busy; }
static int gap_security_level(uint16_t handle) { assert(handle<16);return secure[handle]; }
static int gap_get_role(uint16_t handle) { assert(handle<16);return roles[handle]; }
static void gap_request_security_level(uint16_t handle,int level) {
    assert(level==2 && handle<16);
    assert(g_activePads[0].classicBondPending); /* state precedes reentrant API */
    authCalls++;lastAuthHandle=handle;
    if(syncCompletion) { secure[handle]=2;g_activePads[0].classicBondPending=0; }
}
static uint8_t gap_request_role(const uint8_t* addr,int role) {
    assert(role==HCI_ROLE_MASTER);roleCalls++;lastRoleAddress=addr[0];return roleStatus;
}
static void BtUsb_GetDongleInfo(USHORT* v,USHORT* p,void* a,void* b,void* c,void* d) {
    (void)a;(void)b;(void)c;(void)d;*v=vid;*p=pid;
}
static BT_ACTIVE_PAD make_pad(int handle,const char* name) {
    BT_ACTIVE_PAD pad={0};pad.inUse=1;pad.descriptorReady=1;
    pad.conHandle=handle;pad.bdAddr[0]=handle;strcpy(pad.name,name);return pad;
}
'''

tests = r'''
int main(void) {
    BT_ACTIVE_PAD* t=&g_activePads[0];
    *t=make_pad(7,"Gamesir-T4pro_09E4");
    request_t4_bond(t);request_t4_bond(t);
    assert(authCalls==1 && lastAuthHandle==7 && t->classicBondRequested && t->classicBondPending);
    assert(t->inUse && t->descriptorReady); /* no forced detach/reset */
    *t=make_pad(6,"GameSir-Nova Lite");request_t4_bond(t);assert(authCalls==1 && !t->classicBondRequested);
    *t=make_pad(7,"DualShock 3");request_t4_bond(t);assert(authCalls==1);
    *t=make_pad(7,"");request_t4_bond(t);assert(authCalls==1);
    strcpy(t->name,"GAMESIR-T4PRO_09E4");syncCompletion=1;request_t4_bond(t);
    assert(authCalls==2 && !t->classicBondPending);syncCompletion=0;
    *t=make_pad(7,"Gamesir-T4pro");request_t4_bond(t);assert(authCalls==2 && !t->classicBondPending);
    secure[7]=0;
    for(int condition=0;condition<5;condition++) {
        *t=make_pad(7,"Gamesir-T4pro");
        switch(condition) {case 0:t->inUse=0;break;case 1:t->isBle=1;break;
            case 2:t->disconnecting=1;break;case 3:t->xinputSlot=-1;break;
            case 4:t->conHandle=65535;break;}
        request_t4_bond(t);assert(authCalls==2);
    }
    request_t4_bond(NULL);assert(authCalls==2);

    memset(g_activePads,0,sizeof(g_activePads));
    *t=make_pad(6,"GameSir-Nova Lite");roles[6]=HCI_ROLE_SLAVE;
    pump_motorola_dual_link();assert(roleCalls==0 && !t->classicMasterRequested);
    g_activePads[1]=make_pad(7,"Gamesir-T4pro");
    g_activePads[1].classicBondPending=1;
    pump_motorola_dual_link();assert(roleCalls==0);
    g_activePads[1].classicBondPending=0;
    vid=0x0a12;pid=1;pump_motorola_dual_link();assert(roleCalls==0);
    vid=0x22b8;pid=0x0850;
    busy=1;pump_motorola_dual_link();assert(roleCalls==0);busy=0;
    g_btstackWorking=0;pump_motorola_dual_link();assert(roleCalls==0);g_btstackWorking=1;
    g_activePads[1].descriptorReady=0;pump_motorola_dual_link();assert(roleCalls==0);
    g_activePads[1].descriptorReady=1;roles[6]=HCI_ROLE_MASTER;
    pump_motorola_dual_link();assert(roleCalls==0); /* never switch an existing master */
    roles[6]=HCI_ROLE_SLAVE;roleStatus=0x11;
    pump_motorola_dual_link();assert(roleCalls==1 && lastRoleAddress==6);
    for(int i=0;i<1000;i++) pump_motorola_dual_link();
    assert(roleCalls==1 && t->inUse && t->descriptorReady); /* unsupported: no retry/reset storm */
    roles[7]=HCI_ROLE_SLAVE;roleStatus=0;
    pump_motorola_dual_link();assert(roleCalls==2 && lastRoleAddress==7);
    assert(t->conHandle==6 && g_activePads[1].conHandle==7);
    memset(g_activePads,0,sizeof(g_activePads));
    *t=make_pad(6,"GameSir-Nova Lite");roles[6]=HCI_ROLE_SLAVE;
    g_activePads[1]=make_pad(7,"Gamesir-T4pro");g_activePads[1].disconnecting=1;
    pump_motorola_dual_link();assert(roleCalls==2);
    g_activePads[1].disconnecting=0;g_activePads[1].isBle=1;
    pump_motorola_dual_link();assert(roleCalls==2);
    g_activePads[1].isBle=0;g_activePads[1].conHandle=65535;
    pump_motorola_dual_link();assert(roleCalls==2);
    puts("Classic links OK: T4-only bonding, late name, reentrant completion, existing security; Nova-alone untouched; dual Motorola slave->master once; failed request never drops links");
}
'''

with tempfile.TemporaryDirectory(prefix='bt360-classic-links-') as folder:
    folder = Path(folder)
    source, binary = folder/'check.c', folder/'check'
    source.write_text(declarations + '\n'.join(function(n) for n in
                      ('str_contains_ci_local','request_t4_bond','pump_motorola_dual_link')) + tests, encoding='utf-8')
    subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror',str(source),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
hid = function('hid_host_event_handler')
hci = function('hci_packet_handler')
opened = hid[hid.index('case HID_SUBEVENT_CONNECTION_OPENED:'):hid.index('case HID_SUBEVENT_DESCRIPTOR_AVAILABLE:')]
named = hci[hci.index('case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE:'):hci.index('case HCI_EVENT_LE_META:')]
assert 'request_t4_bond(pad);' in opened and 'request_t4_bond(pad);' in named
assert 'pump_motorola_dual_link();' in function('BtHost_TickPassive')
assert 'classicBondPending = FALSE' in hci
assert 'gap_set_security_level(LEVEL_0)' in host
print('Production integration OK: open + late-name bond paths, completion clears pending, passive worker policy, global LEVEL_0 preserved')
