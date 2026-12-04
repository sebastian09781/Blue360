#!/usr/bin/env python3
"""Audit r11 connection invariants and preserve the actual v3.2.3 changes."""
from pathlib import Path
import hashlib,re,subprocess,tempfile

root=Path(__file__).resolve().parent.parent
def original(ref,path):
    return subprocess.check_output(['git','show',ref+':'+path],cwd=root).decode('utf-8').replace('\r\n','\n')
def working(path):return (root/path).read_text(encoding='utf-8')
def function(source,name):
    m=re.search(r'^[^\n;{}]*\b'+re.escape(name)+r'\([^;{}]*\)\s*\{',source,re.M)
    assert m,name
    end,depth=m.end(),1
    while depth:depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[m.start():end]

# Golden source fingerprints of the user-validated r11 reference:
# a4a65d7c272d30990351548c4b2a40eda288f319. No private Git tag/bundle is needed.
# C linkage guards are ignored for source preservation and checked separately.
R11_UPSTREAM = "60e8992915ca5adfa2e2dacff1291375448c8523"
BASE_REF = "facb54adff0549ddbfcf9c92cf94bd7e255e2eec"
def canonical(source):
    return source.replace('#ifdef __cplusplus\nextern "C"\n#endif\n', '')
def digest(source):
    return hashlib.sha256(source.encode('utf-8')).hexdigest()
R11_FILES = {'src/hci_transport_xb360.c': '6db9a4d3d7974293bf9cdeae7672f69d5dd22e9b036b42ebdd7c62be9a0c97ee', 'src/bt360_hid_parse.c': '09cf3798dcb5e071bdc6b7b322238ceedf2f0324284f596ef46e2ff7e1e3baaa', 'src/bt360_remap.c': '1eed22fb70af134dde75c5fec580064e3e26d8e6635f3c45e1bddf8bc3e3baaf', 'src/bt360_log.c': '67e9b0c380ef8671c47402140c43e019c6a9d787156ade386508f7ff2c77750e', 'src/btstack_port_xb360.c': 'b784b3de322f981331f1fd3d873dab12199e8e5879bf3de25688c7b164418694', 'src/bt360_audio.c': '6a673adbe79658ce6363f4580fbb307383d0583b2846a81eed960d69bbd648e0', 'third_party/btstack/src/hci.c': '97ec127bf20780d934976223a608930ef1287e235cd1bc207abc1bd938f9e9bf', 'third_party/btstack/src/classic/hid_host.c': 'b17833c4190b0e1909f802b2c826be1ac422831ffe6b4f51523fdad47210d6bf', 'third_party/btstack/src/ble/sm.c': '0fc281610cb98da07fc88f53b21f1fe14dc0533c67f5c0a4514f07320f335f81', 'xsdk_port/worker_policy.h': 'f75023bc9afa3489faf9010e4df8dc5c61523b95a06a5ebc89aefe6dccf2e980', 'xsdk_port/compat.c': 'cdee4b8021b568fee90de8c7400a2eb1a000abc0212baf5c7996b3535b4cafb9'}
R11_FUNCTIONS = {'request_t4_bond': '0915bc60e6273132bbb9f1df4e3f25bd761dbcf62b2603cc3a6760291b084c91', 'pump_motorola_dual_link': '5de2ff9e078c001bfb229b3a167efe0d8e3e4990cce5b6dd972d2221239861b2', 'classic_setup_busy': '6f25f32194e77fee50c344161e7884c6225ec7581635e8aae08db6de00b061fb', 'classic_retry_failed': '6a5641cd7a715f6a260a4745c0d4dde64ee8c0aa790c86851a9936f39d95fb61', 'disconnect_pad': '41a59b963b4a88ccaa6b7b64ee87cb667001a94b534dac33bf0d0ab21c3ce63d', 'host_connect_device_now': '5b4c500dbf26e04b340672229c7c056613d089e90f18d92ae169a7a3e6ee1841', 'host_connect_device_internal': 'b96357db0c527530155cdd1ba3f6cc9e848103d2acb4c4ad4d1dae97c4cb6f22', 'pump_classic_reconnect': '591a84ec43069c3e4d6fc2563117ea26e4b5e7e913edb1a22df85a130eb34c51', 'classic_descriptor': '26176aa9bece512b8193d56fc425e58a8389fefb344d8cc86cbeb892c1d21a35', 'hid_host_event_handler': '6f99a2270be2b3480230b2bc9ef53de0585f0f2917abdd36ed237cddeec25360', 'pump_rumble_feedback': '4a3320959779ba01ac72f7952e9f70030aae50dddb34a41421337278b49aa3c1'}
# Remove only the official upstream delta in a temporary copy to verify that
# the complete r11 audio/logger baseline survives, including our async changes.
upstream_paths = ['src/bt360_audio.c', 'src/bt360_log.c']
with tempfile.TemporaryDirectory(prefix='bt360-upstream-audit-') as temp:
    temp = Path(temp)
    for path in upstream_paths:
        target = temp/path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(working(path), encoding='utf-8')
    delta = subprocess.check_output(['git', 'diff', '--unified=0', R11_UPSTREAM, BASE_REF, '--']+upstream_paths, cwd=root)
    subprocess.run(['git', 'apply', '--reverse', '--unidiff-zero', '--whitespace=nowarn', '-'], input=delta, cwd=temp, check=True)
    for path, expected in R11_FILES.items():
        source = (temp/path).read_text() if path in upstream_paths else working(path)
        if path == 'xsdk_port/compat.c':
            # The only new runtime helper supports upstream's bounded log filter.
            source = source.replace('\n'+function(source, 'strncmp')+'\n', '')
        assert digest(canonical(source)) == expected, 'r11 invariant changed: '+path
print('R11 preserved: 11 complete files after accounting for official upstream delta and C linkage/strncmp')
# Execute the exact freestanding bounded comparator used by the new log filter.
with tempfile.TemporaryDirectory(prefix='bt360-strncmp-') as temp:
    temp = Path(temp)
    code = '#include <stddef.h>\n#include <assert.h>\n'+function(working('xsdk_port/compat.c'), 'strncmp')+r"""
int main(void) {
    const char bounded[3] = {'B','T','['};
    assert(strncmp(bounded, "BT[INF]", 3) == 0);
    assert(strncmp("BT[INF] data", "BT[INF]", 7) == 0);
    assert(strncmp("BT[ERR]", "BT[INF]", 7) < 0);
    assert(strncmp("", "", 9) == 0);
    assert(strncmp("", "A", 9) < 0);
    assert(strncmp("A", "", 9) > 0);
    assert(strncmp("x", "y", 0) == 0);
    assert(strncmp("\xff", "\x01", 1) > 0);
}
"""
    (temp/'check.c').write_text(code)
    subprocess.run(['cc','-fno-builtin','-Wall','-Wextra','-Werror',str(temp/'check.c'),'-o',str(temp/'check')],check=True)
    subprocess.run([str(temp/'check')],check=True)
print('Upstream log filter helper OK: bounded, empty, unsigned and zero-length comparisons')
host=working('src/bt360_host.c')
for name, expected in R11_FUNCTIONS.items():
    assert digest(function(host,name)) == expected, name
print('R11 preserved: bond, HID/SDP/cache, reconnect, manual/scan queue, roles and rumble unchanged')
for path, names in [
    ('third_party/btstack/src/hci.c', ['bt360_hci_watchdog_reset', 'bt360_hci_classic_busy']),
    ('third_party/btstack/src/classic/hid_host.c', ['bt360_hid_host_reset_connections'])]:
    source = working(path)
    for name in names:
        assert re.search(r'#ifdef __cplusplus\nextern "C"\n#endif\n(?:void|int) '+name+r'\(', source), name
print('C/C++ linkage guards OK: new helpers retain C symbols in the original /TP build')

for path in ['src/bt360_usb_hid.c','src/bt360_ipc.h','src/bt360.def','manager/main.c',
             'manager/installer.c','manager/installer.h','manager/updater.h',
             'manager/lang.h','manager/updater.c','tools/ftp_sync.ps1']:
    assert working(path)==original(BASE_REF,path),'upstream changed: '+path
xinput=working('src/bt360_xinput.c')
assert 'g_fnUserBindDevice(BT_VIRTUAL_UID_BASE + (DWORD)slot, ctx, 0u, 1u, &assignedUser)' in xinput
assert 'g_fnUserBindDevice(BT_VIRTUAL_UID_BASE + (DWORD)slot, ctx, 0u, 1u, NULL)' not in xinput
assert '#define BT_BLE_PAD_INTERVAL         0x000Cu' in host
assert 'gap_set_connection_parameters(0x0060u, 0x0030u, BT_BLE_PAD_INTERVAL, BT_BLE_PAD_INTERVAL' in host
assert 'BT360_IPC_ABI_VERSION    0x00020100u' in working('src/bt360_ipc.h')
assert not any(marker in host+working('src/main.c') for marker in
               ['BT360_INPUT_WAKE_BOOST','pump_radio_diagnostics','TickInputDiagnostics'])
print('Official main facb54a preserved: native USB teardown/retry fixes, non-NULL XAM binding, official Manager/installer, ABI; no diagnostic experiments')

# Execute the exact upstream BLE interval handler after the merge.
pos=host.index('            if (hci_event_le_meta_get_subevent_code(packet) == HCI_SUBEVENT_LE_CONNECTION_UPDATE_COMPLETE)')
brace=host.index('{',pos);end,depth=brace+1,1
while depth:depth+=(host[end]=='{')-(host[end]=='}');end+=1
block=host[pos:end]
code=r'''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#define HCI_SUBEVENT_LE_CONNECTION_UPDATE_COMPLETE 3
#define BT_BLE_PAD_INTERVAL 12
typedef unsigned hci_con_handle_t;
static unsigned interval,updates;
static unsigned hci_event_le_meta_get_subevent_code(const uint8_t*p){return p[0];}
static unsigned hci_subevent_le_connection_update_complete_get_connection_handle(const uint8_t*p){(void)p;return 7;}
static unsigned hci_subevent_le_connection_update_complete_get_conn_interval(const uint8_t*p){(void)p;return interval;}
static void BtLog_Printf(const char*fmt,...){(void)fmt;}
static void gap_update_connection_parameters(unsigned h,unsigned min,unsigned max,unsigned latency,unsigned timeout){
    assert(h==7&&min==12&&max==12&&latency==0&&timeout==300);updates++;
}
static void event(const uint8_t*packet){
'''+block+r'''
}
int main(void){
    uint8_t packet[1]={3};interval=6;event(packet);assert(updates==1);
    interval=8;event(packet);assert(updates==2);
    interval=12;event(packet);assert(updates==2);
    interval=24;event(packet);assert(updates==2);
    packet[0]=0;interval=6;event(packet);assert(updates==2);
    puts("3.2.3 BLE behavior OK: intervals below 15ms request 15ms; equal/slower links stay unchanged");
}
'''
with tempfile.TemporaryDirectory(prefix='bt360-323-merge-') as temp:
    temp=Path(temp);source,binary=temp/'check.c',temp/'check'
    source.write_text(code,encoding='utf-8')
    subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror',str(source),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
