#!/usr/bin/env python3
"""Execute the production priority/affinity policy with mocked kernel calls."""
from pathlib import Path
import subprocess,tempfile

root=Path(__file__).resolve().parent.parent
header=(root/'xsdk_port/worker_policy.h').read_text()
start=header.index('typedef struct {');end=header.index('} BT_WORKER_POLICY;',start)+len('} BT_WORKER_POLICY;')
structure=header[start:end]
start=header.index('static VOID bt_worker_apply_policy(');end=header.index('\nstatic VOID bt_worker_configure_current',start)
function=header[start:end]
declarations=r'''
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define VOID void
typedef void* PVOID;
typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef int32_t NTSTATUS;
static int priorityCalls,affinityCalls,sequence;
static ULONG requestedAffinity;
static LONG requestedIncrement;
static NTSTATUS affinityResult;
static BYTE modelBase=5,modelMax=9;
static LONG KeSetBasePriorityThread(PVOID thread,LONG increment) {
    assert(thread);priorityCalls++;assert(++sequence==1);requestedIncrement=increment;
    LONG target=modelBase+increment;
    if(target<2)target=2;
    if(target>modelMax)target=modelMax;
    ((BYTE*)thread)[0x70]=target;
    return 0;
}
static NTSTATUS KeSetAffinityThread(PVOID thread,ULONG affinity,ULONG* old) {
    assert(thread);affinityCalls++;assert(++sequence==2);requestedAffinity=affinity;*old=1u<<2;
    return affinityResult;
}
static void reset_calls(void){priorityCalls=affinityCalls=sequence=0;affinityResult=0;modelBase=5;modelMax=9;}
'''
tests=r'''
int main(void) {
    BYTE thread[0x100]={0};BT_WORKER_POLICY p;
    thread[0x70]=5;thread[0xC9]=5;thread[0xCA]=9;
    bt_worker_apply_policy(thread,17559,&p);
    assert(priorityCalls==1 && affinityCalls==1 && requestedAffinity==0x10);
    assert(requestedIncrement==4 && p.priorityBefore==5 && p.priorityAfter==9 && p.processBase==5);
    assert(p.affinityStatus==0 && p.previousAffinity==4);
    reset_calls();thread[0x70]=5;thread[0xCA]=7;modelMax=7;
    bt_worker_apply_policy(thread,17559,&p);assert(requestedIncrement==2 && p.priorityAfter==7);
    reset_calls();thread[0xC9]=0;thread[0xCA]=0;
    bt_worker_apply_policy(thread,17559,&p);assert(requestedIncrement==2);
    reset_calls();thread[0xC9]=250;thread[0xCA]=250;
    bt_worker_apply_policy(thread,17489,&p);
    assert(requestedIncrement==2 && p.priorityBefore==255 && p.priorityAfter==255);
    reset_calls();bt_worker_apply_policy(NULL,17559,&p);
    assert(!priorityCalls && !affinityCalls && p.affinityStatus<0);
    reset_calls();thread[0xC9]=5;thread[0xCA]=9;affinityResult=(NTSTATUS)0xC0000001u;
    bt_worker_apply_policy(thread,17559,&p);
    assert(p.priorityAfter==9 && p.affinityStatus==affinityResult); /* priority still protects default CPU if placement fails */
    puts("Worker policy OK: 17559 priority 5->9, CPU 4 affinity, kernel limit, fallback, NULL and failed affinity");
}
'''
with tempfile.TemporaryDirectory(prefix='bt360-worker-') as d:
    d=Path(d);source=d/'worker.c';binary=d/'worker'
    source.write_text(declarations+structure+function+tests)
    subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror',str(source),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
# The production xSDK entry must actually call the policy, not just contain unused code.
main=(root/'src/main.c').read_text()
assert main.index('bt_worker_configure_current(&policy)') < main.index('BtLog_Init();') < main.index('while (g_workerRunning)')
print('Production entry OK: placement/priority configured before Bluetooth startup and loop')
