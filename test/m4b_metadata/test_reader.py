#!/usr/bin/env python3
"""Compile the production chapter selection and decoder seek methods in isolation."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
def method(source, signature):
    start=source.index(signature); opening=source.index('{',start); depth=1; end=opening+1
    while depth:
        if source[end]=='{':depth+=1
        elif source[end]=='}':depth-=1
        end+=1
    return source[start:end]
reader=(root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
stream=(root/'lib/M4a/M4aStream.cpp').read_text()
code=r'''
#include <Mp4Metadata.h>
#include <AudioSoftLock.h>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <string>
#include <vector>
#include <cstdio>
struct Mp3ReaderActivity {
  struct TocEntry {std::string path,name;uint32_t sizeBytes=0,startMs=0;};
  std::vector<TocEntry> tocEntries_;
  bool embeddedToc_=true,tocDrawerVisible_=true,replacementOpen_=false;
  std::string path_="/book.m4b",tocPendingPath_;
  std::atomic<uint32_t> pendingChapterMs_{UINT32_MAX},playbackPositionMs_{0};
  std::atomic<int32_t> pendingSeekSeconds_{0};
  std::atomic<bool> playbackEnded_{false};
  AudioSoftLock softLock_;bool continuingSoftLocked_=false;
  unsigned renders=0,opens=0,closes=0;
  void renderTocDrawer(){++renders;}
  void renderPlaybackScreen(){++renders;}
  void onEnter(){++opens;}
  void onExit(){++closes;}
  uint32_t chapterResumePosition(int index) const {return tocEntries_[index].startMs;}
  void selectTocEntry(int);
  int currentEmbeddedChapter() const;
  int currentChapterIndex() const;
  void skipChapter(int);
};
using HAACDecoder=void*;
unsigned flushes=0;
void AACFlushCodec(HAACDecoder){++flushes;}
struct MP4D_track_t { uint32_t sample_count=0; };
struct MP4D_demux_t {MP4D_track_t* track;};
struct M4aStream {
  bool open_=true;void* demux_=nullptr;void* decoder_=reinterpret_cast<void*>(1);
  uint32_t trackIndex_=0,sampleIndex_=0;
  mp4_metadata::Timing timing_;
  bool seekToMs(uint32_t);
  uint32_t positionMs() const;
};
'''
code+='\n'+method(reader,'void Mp3ReaderActivity::selectTocEntry(')
code+='\n'+method(reader,'int Mp3ReaderActivity::currentEmbeddedChapter(')
code+='\n'+method(reader,'int Mp3ReaderActivity::currentChapterIndex(')
code+='\n'+method(reader,'void Mp3ReaderActivity::skipChapter(')
code+='\n'+method(stream,'bool M4aStream::seekToMs(')
code+='\n'+method(stream,'uint32_t M4aStream::positionMs(')
code+=r'''
int main(){
  Mp3ReaderActivity r;
  r.tocEntries_={{"/book.m4b","001",0,0},{"/book.m4b","002",0,2224936},{"/book.m4b","003",0,3946417}};
  assert(r.currentEmbeddedChapter()==0);
  r.playbackPositionMs_.store(2224935);assert(r.currentEmbeddedChapter()==0);
  r.playbackPositionMs_.store(2224936);assert(r.currentEmbeddedChapter()==1);
  r.pendingSeekSeconds_.store(10);r.playbackEnded_.store(true);
  r.selectTocEntry(2);
  assert(r.pendingChapterMs_.load()==3946417 && r.pendingSeekSeconds_.load()==0);
  assert(!r.playbackEnded_.load() && r.currentEmbeddedChapter()==2);
  assert(r.opens==0 && r.closes==0 && r.renders==1 && r.path_=="/book.m4b");
  r.selectTocEntry(0);assert(r.pendingChapterMs_.load()==0 && r.currentEmbeddedChapter()==0);
  r.selectTocEntry(999);assert(r.renders==2);
  r.tocDrawerVisible_=false;
  r.pendingChapterMs_.store(UINT32_MAX);r.playbackPositionMs_.store(0);
  r.skipChapter(1);assert(r.pendingChapterMs_.load()==2224936 && !r.tocDrawerVisible_);
  r.skipChapter(1);assert(r.pendingChapterMs_.load()==3946417);
  r.skipChapter(1);assert(r.pendingChapterMs_.load()==3946417);
  r.skipChapter(-1);assert(r.pendingChapterMs_.load()==2224936);
  r.skipChapter(-1);assert(r.pendingChapterMs_.load()==0);
  assert(r.opens==0 && r.closes==0);
  r.tocDrawerVisible_=true;
  r.embeddedToc_=false;r.tocEntries_={{"/first.mp3","first",10},{"/second.mp3","second",20}};
  r.path_="/first.mp3";r.selectTocEntry(1);
  assert(r.path_=="/second.mp3" && r.opens==1 && r.closes==1 && r.replacementOpen_);
  r.tocDrawerVisible_=false;r.path_="/first.mp3";
  r.skipChapter(1);assert(r.path_=="/second.mp3" && !r.replacementOpen_ && r.opens==2 && r.closes==2);
  // AAC's 1024-frame timestamps, preserving the fractional chpl seek point.
  MP4D_track_t track{3000000};
  MP4D_demux_t demux{&track};M4aStream s;s.demux_=&demux;
  s.timing_.timescale=44100; s.timing_.runs={{3000000,1024}};
  assert(s.seekToMs(2224936));
  assert(s.sampleIndex_==uint64_t(2224936)*44100/1000/1024);
  assert(s.positionMs()<=2224936 && 2224936-s.positionMs()<=24);
  assert(s.seekToMs(0) && s.sampleIndex_==0 && flushes==2);
  s.sampleIndex_=3000000;assert(s.positionMs()==uint64_t(3000000)*1024*1000/44100);
  s.open_=false;assert(!s.seekToMs(0) && s.positionMs()==UINT32_MAX);
  puts("Production chapter selection, single-file seek, chapter-zero replay, timestamp precision and MP3 transitions passed");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-m4b-reader-') as tmp:
    source=Path(tmp)/'reader.cpp';source.write_text(code);binary=Path(tmp)/'reader'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-DFREEINK_DEVICE_METALIO_EINK4_PLUS=1','-DARDUINO_ARCH_ESP32=1','-DMP4D_TIMESTAMPS_SUPPORTED=0',
        '-I'+str(root/'lib/Audio'),'-I'+str(root/'lib/AudioMetadata'),str(root/'lib/AudioMetadata/Mp4Metadata.cpp'),
        str(source),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
