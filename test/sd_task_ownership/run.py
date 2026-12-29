#!/usr/bin/env python3
"""Exercise production statistics I/O and EPUB stream teardown under contention."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
stats = (root / 'src/state/Statistics.cpp').read_text()
epub = (root / 'lib/Epub/Epub.cpp').read_text()
goal = (root / 'src/state/ReadingGoal.cpp').read_text()


def function(source, signature):
    start = source.index(signature)
    opening = source.index('{', start)
    end = opening + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


code = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "state/Statistics.h"
#include "util/SdIoMutex.h"
static std::recursive_mutex ioMutex;
static thread_local unsigned ioDepth;
static std::atomic<unsigned> unlockedIo{0}, backgroundPumps{0};
namespace SdIoMutex {
void lock() {ioMutex.lock();++ioDepth;}
bool tryLock() {if(!ioMutex.try_lock())return false;++ioDepth;return true;}
void unlock() {assert(ioDepth);--ioDepth;ioMutex.unlock();}
}
static void io() {if(!ioDepth)++unlockedIo;std::this_thread::yield();}
static std::map<std::string,std::vector<uint8_t>> disk;
static bool failWrites;
struct FsFile {
  std::vector<uint8_t>* bytes=nullptr;
  size_t position=0;
  explicit operator bool() const {return bytes!=nullptr;}
  size_t read(void* out,size_t count) {
    io();if(!bytes)return 0;
    count=std::min(count,bytes->size()-position);
    if(count)std::memcpy(out,bytes->data()+position,count);
    position+=count;return count;
  }
  size_t write(const void* data,size_t count) {
    io();if(!bytes || failWrites)return 0;
    bytes->resize(std::max(bytes->size(),position+count));
    if(count)std::memcpy(bytes->data()+position,data,count);
    position+=count;return count;
  }
  bool seek(size_t offset) {io();position=offset;return bytes && offset<=bytes->size();}
  bool sync() {io();return !failWrites;}
  bool close() {if(bytes)io();bytes=nullptr;return true;}
  ~FsFile() {close();}
};
struct FakeSd {
  bool mkdir(const char*) {io();return true;}
  bool openFileForRead(const char*,const char* path,FsFile& file) {
    io();auto found=disk.find(path);if(found==disk.end())return false;
    file.bytes=&found->second;file.position=0;return true;
  }
  bool openFileForWrite(const char*,const char* path,FsFile& file) {
    io();file.bytes=&disk[path];file.bytes->clear();file.position=0;return true;
  }
  bool remove(const char* path) {io();disk.erase(path);return true;}
} SdMan;
namespace SdIoMutex {
bool publishFile(const char* temp,const char* destination) {
  io();disk[destination]=std::move(disk[temp]);disk.erase(temp);return true;
}
}
namespace serialization {
template<class T> bool writePod(FsFile& f,const T& value) {return f.write(&value,sizeof(value))==sizeof(value);}
template<class T> void readPod(FsFile& f,T& value) {f.read(&value,sizeof(value));}
bool writeString(FsFile& f,const std::string& value) {
  uint32_t size=value.size();return writePod(f,size) && f.write(value.data(),size)==size;
}
void readString(FsFile& f,std::string& value) {
  uint32_t size=0;readPod(f,size);assert(size<4096);value.resize(size);f.read(value.data(),size);
}
}
struct Print {};
namespace EpubImagePrefetch {using IoLock=SdIoMutex::Lock;}
struct FakeZipStream {
  enum class Result {More,Done,Error};
  Result pump(Print&,size_t) {io();++backgroundPumps;return Result::More;}
  ~FakeZipStream() {io();}
};
struct ZipFile {using Stream=FakeZipStream;};
struct Epub {
  struct ItemStream {
    enum class Result {More,Done,Error};
    struct Impl {std::unique_ptr<FakeZipStream> stream=std::make_unique<FakeZipStream>();};
    std::unique_ptr<Impl> impl_=std::make_unique<Impl>();
    ~ItemStream();
    Result pump(Print&,size_t);
  };
};
'''
code += stats[stats.index('static const char* STATS_DIR'):stats.index('void loadReadingTimeOfDay()')]
for signature in [
    'void loadReadingTimeOfDay()', 'void saveReadingTimeOfDay()',
    'bool loadGlobalFile(', 'void loadReadingHistoryBooks()', 'void saveReadingHistoryBooks()',
    'std::vector<BookListMetadata> loadBookListMetadata()', 'bool saveBookListMetadata(',
    'bool loadGlobalStats(', 'void saveGlobalStats(', 'void saveReadingHistory()',
]:
    code += function(stats, signature)
code += 'namespace ReadingGoal {\n'
code += goal[goal.index('constexpr uint32_t kMagic'):goal.index('uint32_t makeDateKey(')]
code += function(goal, 'void load()') + function(goal, 'void save()') + function(goal, 'void clear()') + '}\n'
destructor = 'Epub::ItemStream::~ItemStream()'
if destructor + ' = default;' in epub:
    code += destructor + ' = default;\n'
else:
    code += function(epub, destructor)
code += function(epub, 'Epub::ItemStream::Result Epub::ItemStream::pump(')
code += r'''
int main() {
  (void)STATS_FILE_VERSION; // Per-book saves are outside this extracted harness.
  std::atomic<bool> stop{false};
  std::thread background([&] {
    Epub::ItemStream stream;Print sink;
    while(!stop) {stream.pump(sink,4096);std::this_thread::yield();}
  });
  while(!backgroundPumps)std::this_thread::yield();
  for(unsigned round=0;round<100;++round) {
    readingTimeOfDay={{"book",100,200,300}};readingTimeOfDayDirty=true;
    saveReadingTimeOfDay();readingTimeOfDayLoaded=false;loadReadingTimeOfDay();
    assert(readingTimeOfDay.size()==1 && readingTimeOfDay[0].eveningMs==300);
    readingHistoryBooks={{20261228,600,"book"}};readingHistoryBooksDirty=true;
    saveReadingHistoryBooks();readingHistoryBooksLoaded=false;loadReadingHistoryBooks();
    assert(readingHistoryBooks.size()==1 && readingHistoryBooks[0].readingTimeMs==600);
    GlobalReadingStats written{},read{};written.totalPagesRead=42;
    saveGlobalStats(written);assert(loadGlobalFile(read) && read.totalPagesRead==42);
    std::vector<BookListMetadata> books={{"cover.bmp","Title","Description",0.5f}};
    assert(saveBookListMetadata(books));
    auto loadedBooks=loadBookListMetadata();assert(loadedBooks.size()==1 && loadedBooks[0].title=="Title");
    ReadingGoal::storedDateKey=20261228;ReadingGoal::storedReadingTimeMs=1234;ReadingGoal::dirty=true;
    ReadingGoal::save();ReadingGoal::loaded=false;ReadingGoal::load();
    assert(ReadingGoal::storedReadingTimeMs==1234);ReadingGoal::clear();
    {Epub::ItemStream disposable;}
    failWrites=true;readingTimeOfDayDirty=true;saveReadingTimeOfDay();failWrites=false;
    assert(readingTimeOfDayDirty); // Failed saves remain retryable.
  }
  stop=true;background.join();
  assert(ioDepth==0);
  if(unlockedIo) {
    std::fprintf(stderr,"Unsafe filesystem operations without the shared SD lock: %u\n",unlockedIo.load());
    return 1;
  }
  std::puts("SD ownership: statistics read/write/failure paths and EPUB stream teardown serialize with background pumps");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-sd-ownership-') as temp:
    path = Path(temp)
    (path / 'test.cpp').write_text(code)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-pthread',
                    '-fsanitize=address,undefined', '-I' + str(root / 'src'),
                    str(path / 'test.cpp'), '-o', str(path / 'test')], check=True)
    subprocess.run([str(path / 'test')], check=True)
