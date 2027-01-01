#!/usr/bin/env python3
"""Verify the actual patched MP4 index on boundary cases and Dark Age."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
header=root/'.pio/libdeps/metalio/minimp4/minimp4.h'
assert 'MP4D_compact_sample_sizes' in header.read_text()
code=r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdlib.h> // Load libstdc++'s C compatibility wrapper before allocator macros.
#include <cstring>
#include <vector>
static bool failShrink;
static void* index_realloc(void* p,size_t bytes){return failShrink?nullptr:std::realloc(p,bytes);}
#define realloc index_realloc
#define MP4D_TIMESTAMPS_SUPPORTED 0
#define MP4D_COMPACT_STSZ 0
#define MINIMP4_IMPLEMENTATION
#include <minimp4.h>
#undef realloc
static void verifySynthetic(bool oversized,bool shrinkFailure) {
 MP4D_demux_t m{};m.track_count=1;m.track=(MP4D_track_t*)calloc(1,sizeof(MP4D_track_t));
 auto& t=m.track[0];t.sample_count=2048;t.chunk_count=1;
 t.chunk_offset=(MP4D_file_offset_t*)malloc(sizeof(*t.chunk_offset));t.chunk_offset[0]=4096;
 t.entry_size=(unsigned*)malloc(t.sample_count*sizeof(unsigned));
 std::vector<unsigned> sizes(t.sample_count);std::vector<uint64_t> offsets(t.sample_count);
 uint64_t offset=4096;
 for(unsigned i=0;i<t.sample_count;++i){
  unsigned size=i%4==0?0:i%4==1?1:i%4==2?65535:1234;
  if(oversized && i==t.sample_count-1)size=65536;
  offsets[i]=offset;offset+=size;sizes[i]=size;t.entry_size[i]=size;
 }
 auto* original=t.entry_size;failShrink=shrinkFailure;
 const size_t saved=MP4D_compact_sample_sizes(&m,0);failShrink=false;
 assert(saved==(!oversized&&!shrinkFailure?4096:0));
 assert(t.entry_size_is_u16==unsigned(!oversized));
 if(oversized || shrinkFailure)assert(t.entry_size==original);
 assert(MP4D_compact_sample_sizes(&m,0)==0);
 for(unsigned pass=0;pass<2;++pass)for(unsigned i=0;i<t.sample_count;++i){
  unsigned sample=pass?(i*1337)%t.sample_count:i,bytes;
  assert(MP4D_frame_offset(&m,0,sample,&bytes,nullptr,nullptr,nullptr,nullptr)==offsets[sample]);
  assert(bytes==sizes[sample]);
 }
 MP4D_close(&m);
}
static int readFile(int64_t offset,void* out,size_t bytes,void* token){
 auto* f=(FILE*)token;return fseeko(f,offset,SEEK_SET)||fread(out,1,bytes,f)!=bytes;
}
static uint64_t checksum(MP4D_demux_t* m,unsigned track){
 uint64_t hash=0xcbf29ce484222325ULL;
 for(unsigned i=0;i<m->track[track].sample_count;++i){
  unsigned bytes=0;const uint64_t offset=MP4D_frame_offset(m,track,i,&bytes,nullptr,nullptr,nullptr,nullptr);
  assert(bytes && offset);hash=(hash^offset)*1099511628211ULL;hash=(hash^bytes)*1099511628211ULL;
 }
 return hash;
}
int main(int argc,char** argv){
 verifySynthetic(false,false);verifySynthetic(true,false);verifySynthetic(false,true);
 assert(!MP4D_compact_sample_sizes(nullptr,0));
 puts("Compact index: exact 0/1/65535 sizes, 65536 fallback, sequential/random seeking, shrink failure and close passed");
 if(argc<2)return 0;
 FILE* f=fopen(argv[1],"rb");assert(f);fseeko(f,0,SEEK_END);const auto size=ftello(f);
 MP4D_demux_t m{};assert(MP4D_open(&m,readFile,f,size));
 unsigned track=0;while(track<m.track_count && m.track[track].handler_type!=MP4D_HANDLER_TYPE_SOUN)++track;
 assert(track<m.track_count);
 auto& t=m.track[track];std::vector<unsigned> probes;
 for(unsigned i=0;i<256;++i)probes.push_back(uint64_t(i)*t.sample_count/256);
 std::vector<uint64_t> offsets;std::vector<unsigned> bytes;
 const uint64_t reference=checksum(&m,track);
 for(auto sample:probes){unsigned n;offsets.push_back(MP4D_frame_offset(&m,track,sample,&n,nullptr,nullptr,nullptr,nullptr));bytes.push_back(n);}
 const size_t saved=MP4D_compact_sample_sizes(&m,track);assert(saved==size_t(t.sample_count)*2);
 assert(checksum(&m,track)==reference);
 for(unsigned i=0;i<probes.size();++i){unsigned n;assert(MP4D_frame_offset(&m,track,probes[i],&n,nullptr,nullptr,nullptr,nullptr)==offsets[i]);assert(n==bytes[i]);}
 printf("Real book: %u samples; %zu bytes reclaimed; all packet offsets/sizes and 256 seek probes unchanged\n",t.sample_count,saved);
 MP4D_close(&m);fclose(f);
}
'''
with tempfile.TemporaryDirectory(prefix='mp4-compact-') as d:
 p=Path(d);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++17','-O2','-Wall','-Wextra','-Wno-unused-function','-Wno-sign-compare','-fsanitize=address,undefined','-I'+str(header.parent),str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 sample=Path('/Users/macganibo/Desktop/Audiobooks/Dark Age.m4b')
 subprocess.run([str(p/'test')]+([str(sample)] if sample.exists() else []),check=True,timeout=90)
