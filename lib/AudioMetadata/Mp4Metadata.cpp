#include "Mp4Metadata.h"
#include <cstring>
#include <algorithm>
#include <limits>
#include <utility>

namespace mp4_metadata {
namespace {
constexpr uint32_t tag(char a, char b, char c, char d) {
  return uint32_t(uint8_t(a)) << 24 | uint32_t(uint8_t(b)) << 16 | uint32_t(uint8_t(c)) << 8 | uint8_t(d);
}
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
struct Atom { uint64_t data = 0, end = 0; uint32_t type = 0; };
class Parser {
 public:
  Parser(Read reader, void* context, Result& result) : reader_(reader), context_(context), result_(result) {}
  bool walk(uint64_t start, uint64_t end, unsigned depth = 0, bool items = false) {
    if (depth > 8) return false;
    while (start < end) {
      Atom atom;
      if (++atoms_ > 65536 || !header(start, end, atom)) return false;
      if (items) {
        if (!item(atom)) return false;
      } else if (atom.type == tag('m','o','o','v') || atom.type == tag('u','d','t','a')) {
        if (!walk(atom.data, atom.end, depth + 1)) return false;
      } else if (atom.type == tag('t','r','a','k') && !result_.timing.valid()) {
        Timing timing;
        uint32_t handler = 0;
        if (!track(atom.data, atom.end, timing, handler, 0)) return false;
        if (handler == tag('s','o','u','n') && timing.valid()) result_.timing = std::move(timing);
      } else if (atom.type == tag('m','e','t','a')) {
        if (atom.end - atom.data < 4 || !walk(atom.data + 4, atom.end, depth + 1)) return false;
      } else if (atom.type == tag('i','l','s','t')) {
        if (!walk(atom.data, atom.end, depth + 1, true)) return false;
      } else if (atom.type == tag('c','h','p','l')) {
        if (!chapters(atom)) return false;
      }
      start = atom.end;
    }
    return true;
  }
 private:
  Read reader_;
  void* context_;
  Result& result_;
  unsigned atoms_ = 0;
  bool bytes(uint64_t offset, void* output, size_t size) {
    return offset <= uint64_t(INT64_MAX) && reader_(static_cast<int64_t>(offset), output, size, context_) == 0;
  }
  bool header(uint64_t at, uint64_t end, Atom& atom) {
    uint8_t b[16];
    if (at > end || end - at < 8 || !bytes(at, b, 8)) return false;
    uint64_t size = be32(b); unsigned headerSize = 8;
    if (size == 1) {
      if (end - at < 16 || !bytes(at + 8, b + 8, 8)) return false;
      size = be64(b + 8); headerSize = 16;
    } else if (size == 0) size = end - at;
    if (size < headerSize || size > end - at) return false;
    atom = {at + headerSize, at + size, be32(b + 4)};
    return true;
  }
  bool track(uint64_t at, uint64_t end, Timing& timing, uint32_t& handler, unsigned depth) {
    if (depth > 5) return false;
    while (at < end) {
      Atom a;
      if (++atoms_ > 65536 || !header(at, end, a)) return false;
      if (a.type == tag('m','d','i','a') || a.type == tag('m','i','n','f') || a.type == tag('s','t','b','l')) {
        if (!track(a.data, a.end, timing, handler, depth + 1)) return false;
      } else if (a.type == tag('h','d','l','r')) {
        uint8_t b[12]; if (a.end-a.data < 12 || !bytes(a.data,b,12)) return false;
        handler = be32(b+8);
      } else if (a.type == tag('m','d','h','d')) {
        uint8_t b[24]; if (a.end-a.data < 4 || !bytes(a.data,b,4) || b[0]>1) return false;
        const unsigned offset=b[0] ? 20 : 12;
        if (a.end-a.data < offset+4 || !bytes(a.data,b,offset+4)) return false;
        timing.timescale=be32(b+offset);
      } else if (a.type == tag('s','t','t','s')) {
        uint8_t b[8]; if (a.end-a.data < 8 || !bytes(a.data,b,8)) return false;
        const uint32_t count=be32(b+4);
        if (count>4096 || count>(a.end-a.data-8)/8) return false;
        timing.runs.clear(); timing.runs.reserve(count);
        for (unsigned i=0;i<count;++i) {
          if (!bytes(a.data+8+uint64_t(i)*8,b,8)) return false;
          const auto samples=be32(b), ticks=be32(b+4);
          if (!samples || !ticks) return false;
          timing.runs.push_back({samples,ticks});
        }
      }
      at=a.end;
    }
    return true;
  }
  std::string* field(uint32_t type) {
    auto& m = result_.metadata;
    switch (type) {
      case tag('\xa9','n','a','m'): return &m.title;
      case tag('\xa9','A','R','T'): case tag('a','A','R','T'): return &m.artist;
      case tag('\xa9','w','r','t'): return &m.composer;
      case tag('\xa9','a','l','b'): return &m.album;
      case tag('\xa9','d','a','y'): return &m.year;
      case tag('\xa9','c','m','t'): return &m.comment;
      case tag('\xa9','g','e','n'): return &m.genre;
      case tag('d','e','s','c'): case tag('l','d','e','s'): case tag('\xa9','d','e','s'): return &m.description;
      case tag('\xa9','p','u','b'): return &m.publisher;
      default: return nullptr;
    }
  }
  bool item(const Atom& parent) {
    auto* text = field(parent.type);
    const bool cover = parent.type == tag('c','o','v','r');
    if (!text && !cover) return true;
    for (uint64_t at = parent.data; at < parent.end;) {
      Atom data;
      if (++atoms_ > 65536 || !header(at, parent.end, data)) return false;
      at = data.end;
      if (data.type != tag('d','a','t','a')) continue;
      if (data.end - data.data < 8) return false;
      uint8_t info[8]; if (!bytes(data.data, info, 8)) return false;
      const uint32_t kind = be32(info) & 0xffffff;
      const uint64_t size = data.end - data.data - 8;
      if (cover && size >= 8 && size <= 8u * 1024u * 1024u) {
        uint8_t signature[8]; if (!bytes(data.data + 8, signature, 8)) return false;
        const bool jpeg = signature[0] == 0xff && signature[1] == 0xd8;
        const bool png = std::memcmp(signature, "\x89PNG\r\n\x1a\n", 8) == 0;
        if ((jpeg || png) && !result_.cover.bytes) result_.cover = {data.data + 8, uint32_t(size), png};
      } else if (text && kind == 1 && size <= 65536) {
        std::string value(static_cast<size_t>(size), '\0');
        if (size && !bytes(data.data + 8, value.data(), value.size())) return false;
        while (!value.empty() && value.back() == '\0') value.pop_back();
        if (text->empty()) *text = std::move(value);
      }
    }
    return true;
  }
  bool chapters(const Atom& atom) {
    uint8_t full[4];
    if (atom.end - atom.data < 4 || !bytes(atom.data, full, 4) || full[0] > 1) return false;
    uint64_t at = atom.data + (full[0] == 1 ? 8 : 4);
    uint8_t count;
    if (at >= atom.end || !bytes(at++, &count, 1)) return false;
    std::vector<AudioChapter> parsed;
    parsed.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
      uint8_t header[9];
      if (atom.end - at < sizeof(header) || !bytes(at, header, sizeof(header))) return false;
      at += sizeof(header);
      const uint64_t ms = be64(header) / 10000; // Nero chpl uses 100 ns units
      if (ms > UINT32_MAX || (i && ms < parsed.back().startMs) || header[8] > atom.end - at) return false;
      std::string title(header[8], '\0');
      if (!title.empty() && !bytes(at, title.data(), title.size())) return false;
      at += title.size();
      parsed.push_back({static_cast<uint32_t>(ms), std::move(title)});
    }
    if (result_.metadata.chapters.empty()) result_.metadata.chapters = std::move(parsed);
    return true;
  }
};
}
uint32_t Timing::sampleAt(uint32_t milliseconds) const {
  uint64_t ticks=uint64_t(milliseconds)*timescale/1000, sample=0;
  for (const auto& run:runs) {
    const uint64_t duration=uint64_t(run.samples)*run.ticksPerSample;
    if (ticks<duration) return static_cast<uint32_t>(std::min<uint64_t>(UINT32_MAX,sample+ticks/run.ticksPerSample));
    ticks-=duration; sample+=run.samples;
  }
  return static_cast<uint32_t>(std::min<uint64_t>(UINT32_MAX,sample ? sample-1 : 0));
}
uint32_t Timing::millisecondsAt(uint32_t sample) const {
  uint64_t ticks=0;
  for (const auto& run:runs) {
    const uint32_t count=std::min(sample,run.samples);
    ticks+=uint64_t(count)*run.ticksPerSample; sample-=count;
    if (!sample) break;
  }
  return timescale ? static_cast<uint32_t>(std::min<uint64_t>(UINT32_MAX,ticks*1000/timescale)) : UINT32_MAX;
}
bool read(Read reader, void* context, uint64_t fileBytes, Result& result) {
  result = {};
  if (!reader || fileBytes > uint64_t(INT64_MAX)) return false;
  Result parsed;
  Parser parser(reader, context, parsed);
  if (!parser.walk(0, fileBytes)) return false;
  result = std::move(parsed);
  return true;
}
}
