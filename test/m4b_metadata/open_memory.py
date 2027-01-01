#!/usr/bin/env python3
"""Compare real parser results and peak allocations with compact STSZ on/off."""
from pathlib import Path
import contextlib
import io
import runpy
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
header = ROOT / '.pio/libdeps/metalio/minimp4/minimp4.h'
if not header.exists():
    header = ROOT / '.pio/release-verify/libdeps/metalio/minimp4/minimp4.h'


def method(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


stream_source = (ROOT / 'lib/M4a/M4aStream.cpp').read_text()
buffer_start = stream_source.index('  demux_ = allocatePsram(sizeof(MP4D_demux_t));')
buffer_end = stream_source.index('  auto* demux = static_cast<MP4D_demux_t*>(demux_);', buffer_start)
buffer_allocation = stream_source[buffer_start:buffer_end]

code = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdlib.h> // Load libstdc++'s C compatibility wrapper before allocator macros.
#include <cstring>
#include <map>
#include <string>
#include <vector>
static std::map<void*,size_t> live;
static size_t currentBytes,peakBytes,largest,denied,limitBytes=SIZE_MAX,calls,failCall;
static bool reject(size_t bytes){++calls;if((failCall&&calls==failCall)||bytes>limitBytes){denied=bytes;return true;}return false;}
static void account(void* pointer,size_t bytes){if(pointer){live[pointer]=bytes;currentBytes+=bytes;peakBytes=std::max(peakBytes,currentBytes);largest=std::max(largest,bytes);}}
static void* trackedMalloc(size_t bytes){if(reject(bytes))return nullptr;void* p=std::malloc(bytes);account(p,bytes);return p;}
static void trackedFree(void* pointer){if(!pointer)return;auto it=live.find(pointer);assert(it!=live.end());currentBytes-=it->second;live.erase(it);std::free(pointer);}
static void* trackedRealloc(void* pointer,size_t bytes){
 if(reject(bytes))return nullptr;
 if(!bytes){trackedFree(pointer);return nullptr;}
 auto it=live.find(pointer);const size_t old=pointer?live.at(pointer):0;
 void* p=std::realloc(pointer,bytes);
 if(p){if(old){live.erase(it);currentBytes-=old;}account(p,bytes);}return p;
}
#define malloc trackedMalloc
#define realloc trackedRealloc
#define free trackedFree
#define MP4D_TIMESTAMPS_SUPPORTED 0
#define MINIMP4_IMPLEMENTATION
#include <minimp4.h>
#undef free
#undef realloc
#undef malloc
static void reset(size_t cap=SIZE_MAX,size_t fail=0){assert(live.empty()&&currentBytes==0);limitBytes=cap;calls=peakBytes=largest=denied=0;failCall=fail;}
using Bytes=std::vector<unsigned char>;
static void be32(Bytes& out,uint32_t n){for(int shift:{24,16,8,0})out.push_back(static_cast<unsigned char>(n>>shift));}
static Bytes box(const char* name,const Bytes& payload){Bytes b;be32(b,payload.size()+8);b.insert(b.end(),name,name+4);b.insert(b.end(),payload.begin(),payload.end());return b;}
static Bytes fixture(const std::vector<unsigned>& sizes,int bits=32){
 Bytes table(4);be32(table,bits==32?0:bits);be32(table,sizes.size());
 for(size_t i=0;i<sizes.size();++i){
  if(bits==32)be32(table,sizes[i]);
  else if(bits==16){table.push_back(sizes[i]>>8);table.push_back(sizes[i]);}
  else if(bits==8)table.push_back(sizes[i]);
  else if(!(i&1))table.push_back((sizes[i]<<4)|(i+1<sizes.size()?sizes[i+1]:0));
 }
 Bytes stbl=box(bits==32?"stsz":"stz2",table),chunks(4);be32(chunks,1);be32(chunks,4096);
 const auto stco=box("stco",chunks);stbl.insert(stbl.end(),stco.begin(),stco.end());
 return box("moov",box("trak",box("mdia",box("minf",box("stbl",stbl)))));
}
struct Input{const Bytes& bytes;size_t failAt=SIZE_MAX;};
static int readMemory(int64_t offset,void* buffer,size_t bytes,void* token){
 auto& in=*static_cast<Input*>(token);
 if(offset<0||uint64_t(offset)>in.bytes.size()||bytes>in.bytes.size()-size_t(offset)||uint64_t(offset)+bytes>in.failAt)return 1;
 memcpy(buffer,in.bytes.data()+offset,bytes);return 0;
}
static int readFile(int64_t offset,void* buffer,size_t bytes,void* token){auto* f=static_cast<FILE*>(token);return fseeko(f,offset,SEEK_SET)||fread(buffer,1,bytes,f)!=bytes;}
static uint64_t packets(MP4D_demux_t& m,unsigned track){
 uint64_t hash=0xcbf29ce484222325ULL;
 for(unsigned i=0;i<m.track[track].sample_count;++i){unsigned bytes=0;auto offset=MP4D_frame_offset(&m,track,i,&bytes,nullptr,nullptr,nullptr,nullptr);hash=(hash^uint64_t(offset))*1099511628211ULL;hash=(hash^bytes)*1099511628211ULL;}return hash;
}
static void verify(MP4D_demux_t& m,const std::vector<unsigned>& sizes){
 assert(m.track_count==1&&m.track[0].sample_count==sizes.size());uint64_t expected=4096;
 for(unsigned i=0;i<sizes.size();++i){unsigned bytes;assert(MP4D_frame_offset(&m,0,i,&bytes,nullptr,nullptr,nullptr,nullptr)==expected);assert(bytes==sizes[i]);expected+=sizes[i];}
}
static unsigned externalAllocations,externalFrees;
static int failBuffer=-1;
constexpr size_t kMp4ReadAheadBytes=1024;
static void audioLog(const char*,...){}
static void* externalAlloc(size_t bytes){++externalAllocations;return std::malloc(bytes);}
static void heap_caps_free(void* pointer){if(pointer){++externalFrees;std::free(pointer);}}
using HAACDecoder=void*;static void AACFreeDecoder(HAACDecoder){assert(false);}
#define FREEINK_DEVICE_METALIO_EINK4_PLUS 1
#define ARDUINO_ARCH_ESP32 1
struct M4aStream{
 void* decoder_=nullptr;void* demux_=nullptr;uint8_t* sample_=nullptr;int16_t* pcm_=nullptr;uint8_t* readAhead_=nullptr;
 size_t readAheadCapacity_=0,readAheadOffset_=0,readAheadBytes_=0,parseBaseOffset_=0,parseWindowBytes_=0,sampleCapacity_=0;
 bool parsingMoovWindow_=false,open_=false;unsigned trackIndex_=0,sampleIndex_=0,sampleRate_=0,channels_=0,frameSamples_=0,durationSeconds_=0;
 std::string path_,coverPath_;struct Empty{}metadata_,timing_;
 struct File{bool isOpen(){return false;}void close(){}}file_;
 void* allocatePsram(size_t bytes){
  if((failBuffer==0&&bytes==sizeof(MP4D_demux_t))||(failBuffer==1&&bytes==4096)||(failBuffer==2&&bytes==kMp4ReadAheadBytes))return nullptr;
  void* p=externalAlloc(bytes);memset(p,0xA5,bytes);return p;
 }
 bool allocateBuffers();void close();
};
'''+method(stream_source, 'void M4aStream::close()')+'bool M4aStream::allocateBuffers(){\n'+buffer_allocation+'return true;\n}\n'+r'''
int main(int argc,char** argv){
 std::vector<unsigned> sizes(40000);for(size_t i=0;i<sizes.size();++i)sizes[i]=i%3==0?0:i%3==1?1:65535;
 auto data=fixture(sizes);Input input{data};MP4D_demux_t m{};
 reset(sizes.size()*2+1024);bool opened=MP4D_open(&m,readMemory,&input,data.size());
#if MP4D_COMPACT_STSZ
 assert(opened&&m.track[0].entry_size_is_u16&&largest==sizes.size()*2);verify(m,sizes);
#else
 assert(!opened&&denied==sizes.size()*4);
#endif
 MP4D_close(&m);assert(live.empty());
 for(int bits:{4,8,16,32}){
  std::vector<unsigned> s(2049);const unsigned maximum=bits==32?65535:(1u<<bits)-1;
  for(size_t i=0;i<s.size();++i)s[i]=i%3==0?0:i%3==1?1:maximum;
  auto bytes=fixture(s,bits);Input in{bytes};reset();assert(MP4D_open(&m,readMemory,&in,bytes.size()));verify(m,s);
  assert(bool(m.track[0].entry_size_is_u16)==bool(MP4D_COMPACT_STSZ&&bits==32));MP4D_close(&m);
 }
 sizes.back()=65536;data=fixture(sizes);Input wide{data};reset();
 assert(MP4D_open(&m,readMemory,&wide,data.size()));verify(m,sizes);assert(!m.track[0].entry_size_is_u16);
 const size_t allocations=calls;assert(peakBytes<=sizes.size()*4+65536+2048);MP4D_close(&m);
 for(size_t fail=1;fail<=allocations;++fail){reset(SIZE_MAX,fail);assert(!MP4D_open(&m,readMemory,&wide,data.size()));MP4D_close(&m);assert(live.empty());}
 reset();Input truncated{data,100};assert(!MP4D_open(&m,readMemory,&truncated,data.size()));MP4D_close(&m);assert(live.empty());
 for(int repeat=0;repeat<20;++repeat){reset();assert(MP4D_open(&m,readMemory,&wide,data.size()));verify(m,sizes);MP4D_close(&m);assert(live.empty());}
 for(int repeat=0;repeat<20;++repeat){
  M4aStream stream;stream.demux_=externalAlloc(sizeof(MP4D_demux_t));memset(stream.demux_,0,sizeof(MP4D_demux_t));
  stream.pcm_=static_cast<int16_t*>(externalAlloc(4096));stream.sample_=static_cast<uint8_t*>(externalAlloc(2048));stream.readAhead_=static_cast<uint8_t*>(externalAlloc(1024));
  stream.close();stream.close();assert(externalFrees==externalAllocations);
 }
 for(failBuffer=-1;failBuffer<3;++failBuffer){
  M4aStream stream;assert(stream.allocateBuffers()==(failBuffer<0||failBuffer==2));
  stream.close();assert(externalFrees==externalAllocations);
 }
 puts("Synthetic parser: compact/32-bit limits, 0/1/65535/65536 sizes, stz2 4/8/16, allocation failures, short reads, repeated opens and production stream close passed");
 if(argc>1){
  FILE* f=fopen(argv[1],"rb");assert(f);fseeko(f,0,SEEK_END);const auto bytes=ftello(f);
  reset();assert(MP4D_open(&m,readFile,f,bytes));unsigned track=0;while(track<m.track_count&&m.track[track].handler_type!=MP4D_HANDLER_TYPE_SOUN)++track;assert(track<m.track_count);
  const uint64_t reference=packets(m,track);const size_t samples=m.track[track].sample_count;
  printf("real_hash=%llu samples=%zu peak=%zu largest=%zu packed=%u\n",static_cast<unsigned long long>(reference),samples,peakBytes,largest,m.track[track].entry_size_is_u16);
  MP4D_close(&m);reset(6*1024*1024);opened=MP4D_open(&m,readFile,f,bytes);
#if MP4D_COMPACT_STSZ
  assert(opened&&m.track[track].entry_size_is_u16&&packets(m,track)==reference&&largest==samples*2);
#else
  assert(!opened&&denied==samples*4);
#endif
  MP4D_close(&m);assert(live.empty());fclose(f);
 }
}
'''

with tempfile.TemporaryDirectory(prefix='mp4-open-memory-') as directory:
    path = Path(directory)
    dependency = path / 'metalio/minimp4'
    dependency.mkdir(parents=True)
    (dependency / 'minimp4.h').write_bytes(header.read_bytes())

    class Env:
        def subst(self, value):
            return {'$PIOENV': 'metalio', '$PROJECT_LIBDEPS_DIR': str(path)}[value]

    def patch():
        with contextlib.redirect_stdout(io.StringIO()):
            runpy.run_path(str(ROOT / 'scripts/patch_minimp4_s31.py'),
                          init_globals={'env': Env(), 'Import': lambda name: None})

    patch()
    patched = (dependency / 'minimp4.h').read_bytes()
    patch()
    assert (dependency / 'minimp4.h').read_bytes() == patched
    # Reproduce the release flags without supplying the compact macro: the old
    # test's explicit -DMP4D_COMPACT_STSZ=1 hid defaults inside timestamp guards.
    compact_default = '#ifndef MP4D_COMPACT_STSZ\n#define MP4D_COMPACT_STSZ 1\n#endif\n'
    unconfigured = patched.decode().replace(compact_default, '')
    timestamp_define = '#define MP4D_TIMESTAMPS_SUPPORTED 1'
    shadowed = unconfigured.replace(timestamp_define, timestamp_define + '\n' + compact_default, 1)
    (path / 'config.cpp').write_text('''#define MINIMP4_IMPLEMENTATION
#include <minimp4.h>
static_assert(MP4D_COMPACT_STSZ == EXPECT_COMPACT, "compact override/default was lost");
''')

    def compile_config(override=None):
        command = ['c++', '-std=c++17', '-fsyntax-only', '-DMP4D_TIMESTAMPS_SUPPORTED=0',
                   '-DEXPECT_COMPACT=' + str(1 if override is None else override),
                   '-I' + str(dependency), str(path / 'config.cpp')]
        if override is not None:
            command.append('-DMP4D_COMPACT_STSZ=' + str(override))
        return subprocess.run(command, capture_output=True, text=True)

    for broken in (unconfigured, shadowed):
        (dependency / 'minimp4.h').write_text(broken)
        failed = compile_config()
        assert failed.returncode != 0 and 'MP4D_COMPACT_STSZ' in failed.stderr
        patch()
        for override in (None, 0, 1):
            result = compile_config(override)
            assert result.returncode == 0, result.stderr
        repaired = (dependency / 'minimp4.h').read_bytes()
        patch()
        assert (dependency / 'minimp4.h').read_bytes() == repaired
    print('Release configuration: missing/shadowed defaults repaired; timestamps disabled without a compact override; explicit 0/1 overrides and repeated patching passed', flush=True)
    if (header.parent / '.git').exists():
        # Exercise the original pinned dependency too, rather than relying on
        # local edits to an already-patched PlatformIO package.
        pristine = subprocess.check_output(['git', '-C', str(header.parent), 'show', 'HEAD:minimp4.h'])
        (dependency / 'minimp4.h').write_bytes(pristine)
        patch()
        for override in (None, 0, 1):
            result = compile_config(override)
            assert result.returncode == 0, result.stderr
        repaired = (dependency / 'minimp4.h').read_bytes()
        patch()
        assert (dependency / 'minimp4.h').read_bytes() == repaired
        print('Pristine pinned dependency: patching, default configuration and repeat builds passed', flush=True)
    (path / 'test.cpp').write_text(code)
    sample = Path('/Users/macganibo/Desktop/Audiobooks/Dark Age.m4b')
    hashes = []
    for compact in (0, 1):
        binary = path / ('test-' + str(compact))
        subprocess.run(['c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Wno-unused-function',
                        '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-sign-compare',
                        '-fsanitize=address,undefined',
                        *(['-DMP4D_COMPACT_STSZ=0'] if compact == 0 else []),
                        '-I' + str(dependency), str(path / 'test.cpp'), '-o', str(binary)], check=True)
        result = subprocess.check_output([str(binary)] + ([str(sample)] if sample.exists() else []),
                                         text=True, timeout=90)
        print(result, end='')
        hashes.extend(line.split()[0] for line in result.splitlines() if line.startswith('real_hash='))
    assert not hashes or len(hashes) == 2 and hashes[0] == hashes[1]
