#!/usr/bin/env python3
"""Exercise production per-chapter accounting and persistence with an in-memory SD."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root/'src/activity/reader/Mp3ReaderActivity.cpp').read_text()
def method(signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        if source[end] == '{': depth += 1
        elif source[end] == '}': depth -= 1
        end += 1
    return source[start:end]

code = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include <cstdio>
std::map<std::string, std::vector<uint8_t>> files;
struct FsFile {
  std::string path; size_t offset = 0;
  size_t read(void* data, size_t count) {
    auto& bytes=files[path];count=std::min(count,bytes.size()-offset);
    memcpy(data,bytes.data()+offset,count);offset+=count;return count;
  }
  size_t write(const void* data, size_t count) {
    auto p=static_cast<const uint8_t*>(data);files[path].insert(files[path].end(),p,p+count);return count;
  }
  void close() {}
};
struct Storage {
  bool openFileForRead(const char*,const char* path,FsFile& f) {
    if (!files.count(path)) return false;f.path=path;f.offset=0;return true;
  }
  bool openFileForWrite(const char*,const char* path,FsFile& f) {f.path=path;files[path].clear();return true;}
  bool exists(const char* path) {return files.count(path);}
  void mkdir(const char*) {}
  void remove(const char* path) {files.erase(path);}
  bool rename(const char* from,const char* to) {files[to]=files[from];files.erase(from);return true;}
} SdMan;
struct SdIoMutex {struct Lock {Lock(){} ~Lock(){}};};
std::string audioProgressDirectory(const std::string&) {return "/progress";}
struct Mp3ReaderActivity {
  struct TocEntry {uint32_t startMs;};
  struct ChapterProgress {uint32_t startMs=0,resumeMs=0,playedMs=0;};
  std::string path_="/book.m4b";
  bool embeddedToc_=true;
  uint32_t durationMs_=300000;
  std::vector<TocEntry> tocEntries_={{0},{100000},{200000}};
  std::vector<ChapterProgress> chapterProgress_;
  mutable std::mutex chapterProgressMutex_;
  uint32_t chapterDuration(int)const;
  uint32_t chapterPercent(int)const;
  uint32_t chapterResumePosition(int)const;
  void recordChapterPlayback(uint32_t,uint32_t);
  void loadChapterProgress();
  void saveChapterProgress()const;
};
'''
for signature in ('uint32_t Mp3ReaderActivity::chapterDuration(',
                  'uint32_t Mp3ReaderActivity::chapterPercent(',
                  'uint32_t Mp3ReaderActivity::chapterResumePosition(',
                  'void Mp3ReaderActivity::recordChapterPlayback(',
                  'void Mp3ReaderActivity::loadChapterProgress(',
                  'void Mp3ReaderActivity::saveChapterProgress('):
    code += '\n' + method(signature)
code += r'''
int main() {
  Mp3ReaderActivity r;r.loadChapterProgress();
  assert(r.chapterProgress_.size()==3 && r.chapterPercent(0)==0);
  r.recordChapterPlayback(0,25000);
  assert(r.chapterPercent(0)==25 && r.chapterResumePosition(0)==25000);
  // A decoder seek skips the intervening chapters. Only the following frame counts.
  r.recordChapterPlayback(200000,200023);
  assert(r.chapterPercent(0)==25 && r.chapterPercent(1)==0);
  assert(r.chapterResumePosition(1)==100000 && r.chapterResumePosition(2)==200023);
  r.saveChapterProgress();
  assert(files.size()==1 && files.count("/progress/chapters.bin"));
  Mp3ReaderActivity reopened;reopened.loadChapterProgress();
  assert(reopened.chapterPercent(0)==25 && reopened.chapterPercent(1)==0);
  assert(reopened.chapterResumePosition(0)==25000 && reopened.chapterResumePosition(2)==200023);
  // A frame crossing a real chapter boundary completes the previous chapter.
  reopened.recordChapterPlayback(99990,100013);
  assert(reopened.chapterPercent(0)==100 && reopened.chapterResumePosition(0)==0);
  assert(reopened.chapterResumePosition(1)==100013);
  reopened.recordChapterPlayback(0,23); // Replay doesn't erase completion.
  assert(reopened.chapterPercent(0)==100 && reopened.chapterResumePosition(0)==23);
  reopened.saveChapterProgress();
  const auto valid=files["/progress/chapters.bin"];
  for (size_t size=0;size<valid.size();++size) {
    files["/progress/chapters.bin"]={valid.begin(),valid.begin()+size};
    Mp3ReaderActivity truncated;truncated.loadChapterProgress();
    assert(truncated.chapterPercent(0)==0 && truncated.chapterResumePosition(2)==200000);
  }
  files["/progress/chapters.bin"]=valid;
  Mp3ReaderActivity changed;changed.durationMs_++;changed.loadChapterProgress();
  assert(changed.chapterPercent(0)==0);
  changed.durationMs_=300000;changed.tocEntries_[1].startMs++;changed.loadChapterProgress();
  assert(changed.chapterPercent(0)==0);
  files["/progress/chapters.bin"][16+4]=255; // Invalid resume > played.
  files["/progress/chapters.bin"][16+5]=255;
  files["/progress/chapters.bin"][16+6]=255;
  Mp3ReaderActivity invalid;invalid.loadChapterProgress();assert(invalid.chapterPercent(0)==0);
  puts("Chapter persistence, resume, independent skipped chapters, completion, replay and invalid records passed");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-chapter-progress-') as temp:
    cpp=Path(temp)/'test.cpp';cpp.write_text(code);binary=Path(temp)/'test'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-misleading-indentation',
                    '-fsanitize=address,undefined',str(cpp),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
