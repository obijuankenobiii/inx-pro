#include <Mp4Metadata.h>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
struct Input { FILE* file; uint64_t readBytes = 0; };
static int readAt(int64_t offset, void* bytes, size_t size, void* token) {
  auto& input = *static_cast<Input*>(token);
  input.readBytes += size;
  return fseeko(input.file, offset, SEEK_SET) || fread(bytes,1,size,input.file) != size;
}
int main(int argc, char** argv) {
  if (argc < 2) return 2;
  Input input{fopen(argv[1],"rb")}; if (!input.file) return 2;
  fseeko(input.file,0,SEEK_END); const auto size=ftello(input.file);
  mp4_metadata::Result result;
  const bool ok=mp4_metadata::read(readAt,&input,size,result);
  std::cout << "ok " << ok << "\nbytes_read " << input.readBytes << '\n';
  if (!ok) { fclose(input.file); return 0; }
  std::cout << "timescale " << result.timing.timescale << "\ntiming_runs " << result.timing.runs.size() << '\n';
  if (result.timing.valid()) std::cout << "chapter_two_sample " << result.timing.sampleAt(2224936) << '\n';
  const auto& m=result.metadata;
  const auto field=[](const char* key,const std::string& value) { std::cout << key << ' ' << std::quoted(value) << '\n'; };
  field("title",m.title);field("artist",m.artist);field("composer",m.composer);field("album",m.album);
  field("year",m.year);field("genre",m.genre);field("publisher",m.publisher);
  std::cout << "description_bytes " << m.description.size() << "\ncomment_bytes " << m.comment.size() << '\n';
  std::cout << "cover " << result.cover.offset << ' ' << result.cover.bytes << ' ' << result.cover.png << '\n';
  for (const auto& chapter:m.chapters) std::cout << "chapter " << chapter.startMs << ' ' << std::quoted(chapter.title) << '\n';
  if (argc>2 && result.cover.bytes) {
    FILE* out=fopen(argv[2],"wb"); if (!out) return 2;
    unsigned char bytes[2048]; auto left=result.cover.bytes;
    fseeko(input.file,result.cover.offset,SEEK_SET);
    while (left) { const auto count=std::min<size_t>(sizeof(bytes),left); if (fread(bytes,1,count,input.file)!=count || fwrite(bytes,1,count,out)!=count) return 2; left-=count; }
    fclose(out);
  }
  fclose(input.file);
}
