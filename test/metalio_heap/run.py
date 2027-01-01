#!/usr/bin/env python3
"""Verify the production Metalio task-memory wrapper and allocation policy."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/platform/MetalioTaskMemory.cpp').read_text()
start=source.index('extern "C" BaseType_t __wrap_xTaskCreateUniversal(')
end=source.rindex('#endif')
code=r'''
#include <cassert>
#include <cstdint>
#include <cstring>
using BaseType_t=int;using UBaseType_t=unsigned;using TaskHandle_t=void*;using TaskFunction_t=void(*)(void*);
constexpr int pdPASS=1,MALLOC_CAP_SPIRAM=4,MALLOC_CAP_8BIT=8;
static bool hasPsram=true,fail=false;static int externalCalls,normalCalls;
static int legacyLoads;
namespace bluetooth_audio {void loadLegacyPreferencesAtBoot(){++legacyLoads;}}
static void entry(void*){}
static int context;static TaskHandle_t task;
bool psramFound(){return hasPsram;}
static void check(TaskFunction_t fn,const char* name,uint32_t bytes,void* arg,unsigned priority,TaskHandle_t* handle,int core){
 assert(fn==entry && name && bytes==16384 && arg==&context && priority==1 && handle==&task && core==1);
}
extern "C" int __real_xTaskCreateUniversal(TaskFunction_t fn,const char* name,uint32_t bytes,void* arg,
    unsigned priority,TaskHandle_t* handle,int core){
 check(fn,name,bytes,arg,priority,handle,core);++normalCalls;return pdPASS;
}
int xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn,const char* name,uint32_t bytes,void* arg,
    unsigned priority,TaskHandle_t* handle,int core,unsigned caps){
 check(fn,name,bytes,arg,priority,handle,core);assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 ++externalCalls;return fail?0:pdPASS;
}
'''+source[start:end]+r'''
int main(){
 auto call=[](const char* name){return __wrap_xTaskCreateUniversal(entry,name,16384,&context,1,&task,1);};
 assert(call("loopTask")==pdPASS && externalCalls==1 && normalCalls==0);
 assert(call("driverTask")==pdPASS && externalCalls==1 && normalCalls==1);
 hasPsram=false;assert(call("loopTask")==pdPASS && externalCalls==1 && normalCalls==2);
 hasPsram=true;fail=true;assert(call("loopTask")==pdPASS && externalCalls==2 && normalCalls==3);
 assert(legacyLoads==3);
}
'''
with tempfile.TemporaryDirectory(prefix='metalio-heap-') as d:
 p=Path(d);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
# All and only Metalio build flags must wrap the Arduino entry. Read the actual
# environment rather than a duplicate test setting.
ini=(root/'platformio.ini').read_text();assert ini.count('-Wl,--wrap=xTaskCreateUniversal')==1
assert '-Wl,--wrap=xTaskCreateUniversal' in ini.split('[s31_common]')[1].split('[',1)[0]
policy=(root/'lib/DeviceRuntime/DeviceRuntime.cpp').read_text()
assert '#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)\n  // Preserve internal SRAM' in policy
assert 'if (psramFound()) heap_caps_malloc_extmem_enable(0);' in policy
# The production early-boot function must call the supported allocator policy
# only for real Metalio hardware with PSRAM present. Compile the actual body.
policy_start=policy.index('void earlyBoot() {')
policy_end=policy.index('\nvoid initialize(',policy_start)
policy_body=policy[policy_start:policy_end]
policy_code=r'''
#include <cassert>
static bool available=true;static int calls;
bool psramFound(){return available;}
void heap_caps_malloc_extmem_enable(unsigned threshold){assert(threshold==0);++calls;}
'''+policy_body+r'''
int main(){earlyBoot();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
 assert(calls==1);available=false;earlyBoot();assert(calls==1);
#else
 assert(calls==0);
#endif
}
'''
with tempfile.TemporaryDirectory(prefix='metalio-heap-policy-') as d:
 p=Path(d);(p/'policy.cpp').write_text(policy_code)
 for flags in (['-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1'],
               ['-DFREEINK_DEVICE_METALIO_EINK4_PLUS=0'],
               ['-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1','-DSIMULATOR=1']):
  subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-variable',*flags,str(p/'policy.cpp'),'-o',str(p/'policy')],check=True)
  subprocess.run([str(p/'policy')],check=True)
# WithCaps allocation must use the matching deletion API on both natural exits
# and forced stop. Generic and simulator tasks keep standard deletion.
audio=(root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
assert audio.count('vTaskDeleteWithCaps(nullptr);')==2
assert 'vTaskDeleteWithCaps(task);' in audio
print('Metalio memory: loop-only external stack with boot fallback; argument preservation; Metalio-only policy; matched audio task deletion')
