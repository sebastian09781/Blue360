#!/usr/bin/env python3
"""Exercise actual cached UI/settings code with simulated 6.656-second blocking calls."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parent.parent

def fn(source,name):
    at=source.index(name+'(')
    while True:
        start=source.rfind('\n',0,at)+1
        if source.index('{',at)<source.index(';',at):break
        at=source.index(name+'(',at+1)
    end=source.index('{',at)+1;depth=1
    while depth:depth+=(source[end]=='{')-(source[end]=='}');end+=1
    return source[start:end]

base=r'''
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <assert.h>
#include <setjmp.h>
#define VOID void
#define BOOL int
#define TRUE 1
#define FALSE 0
typedef uint32_t DWORD;
typedef unsigned ULONG;
typedef uint16_t WORD;
typedef int16_t SHORT;
typedef int KIRQL;
typedef void* PVOID;
static DWORD clock_ms=1;
static DWORD GetTickCount(void){return clock_ms;}
static KIRQL KfAcquireSpinLock(ULONG* l){(void)l;return 0;}
static void KfReleaseSpinLock(ULONG* l,KIRQL i){(void)l;(void)i;}
'''
ui_decls=r'''
#define BT360_MAX_VIRTUAL_PADS 4u
typedef struct {int64_t QuadPart;} LARGE_INTEGER_K;
static int g_uiActive;
static DWORD g_uiPollTick,g_guideInputTick;
static int g_guideRightY,g_guideButtons;
static ULONG g_padLock;
static struct {int active;struct { WORD wButtons;SHORT sThumbRY;}state;}g_pads[4];
static jmp_buf stop;
static int queries;
static BOOL slow_ui(void){queries++;clock_ms+=6656;return TRUE;}
static BOOL(*g_fnXamIsUIActive)(void)=slow_ui;
static void BtLog_SlowStage(const char* name,DWORD tick){(void)name;(void)tick;}
static void KeDelayExecutionThread(unsigned mode,int alert,LARGE_INTEGER_K* timeout){
 (void)mode;(void)alert;assert(timeout->QuadPart==-1000000LL);longjmp(stop,1);
}
'''
ui_test=r'''
int main(void){
 WORD buttons;SHORT y;
 for(int i=0;i<1000;i++)assert(!poll_guide_inputs(&buttons,&y));
 assert(!queries && clock_ms==1);
 if(!setjmp(stop))ui_settings_thread(NULL);
 assert(queries==1 && clock_ms==6657);
 g_pads[0].active=1;g_pads[0].state.wButtons=0x1000;
 for(int i=0;i<1000;i++)assert(poll_guide_inputs(&buttons,&y) && buttons==0x1000);
 assert(queries==1 && clock_ms==6657); /* BT getters neither call XAM nor inherit its delay */
 clock_ms+=1000;assert(!poll_guide_inputs(&buttons,&y) && !buttons && !y);
 puts("UI cache OK: simulated 6656ms XAM query runs separately; BT polling is immediate; stale state expires");
}
'''
cfg_decls=r'''
#define BT_LANG_CFG_PATH "settings"
#define NT_SUCCESS(s) ((s)>=0)
typedef void* HANDLE;
typedef char* PCHAR;
typedef uint16_t USHORT;
typedef int NTSTATUS;
typedef int BT_LSTR;
#define BL_COUNT 1
typedef struct { USHORT Length,MaximumLength;PCHAR Buffer;} ANSI_STRING;
typedef struct { HANDLE RootDirectory;ANSI_STRING* ObjectName;unsigned Attributes;} OBJECT_ATTRIBUTES;
typedef struct { unsigned Information;} IO_STATUS_BLOCK;
#define OBJ_CASE_INSENSITIVE 0
static uint8_t g_langCached;
static DWORD g_langReadTick;
static BOOL g_langLoaded,g_cfgAutoOff;
static uint8_t g_cfgPrefAudio[6];
static ULONG g_cfgLock;
static const char* g_langStr[1][3]={{"es","en","pt"}};
static int opens;
static int open_cfg(HANDLE* h,OBJECT_ATTRIBUTES* oa,IO_STATUS_BLOCK* io){
 (void)oa;(void)io;opens++;clock_ms+=6656;*h=(void*)1;return 0;
}
static int read_cfg(IO_STATUS_BLOCK* io,void* out,unsigned len){
 const uint8_t data[10]={0,0,3,1,1,2,3,4,5,6};assert(len==10);
 memcpy(out,data,10);io->Information=10;return 0;
}
#define NtCreateFile(h,access,oa,io,alloc,attr,share,disp,opt) open_cfg(h,oa,io)
#define NtReadFile(h,e,apc,ctx,io,out,len,offset) read_cfg(io,out,len)
#define NtClose(h) ((void)(h))
'''
cfg_test=r'''
int main(void){
 uint8_t addr[6];
 for(int i=0;i<1000;i++){assert(BtCfg_AudioAutoReconnect());assert(!BtCfg_PreferredAudio(addr));assert(!strcmp(BtLang_Str(0),"es"));}
 assert(!opens && clock_ms==1);
 BtLang_PollSettings();assert(opens==1 && clock_ms==6657 && g_langReadTick==6657);
 for(int i=0;i<1000;i++){assert(!BtCfg_AudioAutoReconnect());assert(BtCfg_PreferredAudio(addr));assert(!strcmp(BtLang_Str(0),"pt"));}
 assert(!memcmp(addr,"\1\2\3\4\5\6",6) && opens==1 && clock_ms==6657);
 BtLang_PollSettings();assert(opens==1); /* slow IO must not immediately re-expire the cache */
 clock_ms+=2999;BtLang_PollSettings();assert(opens==1);
 clock_ms++;BtLang_PollSettings();assert(opens==2 && g_langReadTick==clock_ms);
 BtLang_PollSettings();assert(opens==2);
 puts("Settings cache OK: 6656ms file IO isolated; getters do no IO; reload deadline starts after completion");
}
'''
ui=(root/'src/bt360_xinput.c').read_text();cfg=(root/'src/bt360_lang.c').read_text()
with tempfile.TemporaryDirectory(prefix='bt360-ui-') as d:
 d=Path(d)
 for name,code in [('ui',base+ui_decls+fn(ui,'ui_settings_thread')+fn(ui,'poll_guide_inputs')+ui_test),
    ('cfg',base+cfg_decls+'\n'.join(fn(cfg,n) for n in ['BtLang_PollSettings','BtCfg_AudioAutoReconnect','BtCfg_PreferredAudio','BtLang_Str'])+cfg_test)]:
  source=d/(name+'.c');binary=d/name;source.write_text(code)
  subprocess.run(['cc','-std=gnu17','-Wall','-Wextra','-Werror',str(source),'-o',str(binary)],check=True)
  subprocess.run([str(binary)],check=True)
