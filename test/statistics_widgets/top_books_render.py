#!/usr/bin/env python3
"""Exercise the production Top Books painter with six real ranked records and bounded text/ink."""
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'src/state/Statistics.cpp').read_text()
def function(signature):
 start=source.index(signature);end=source.index('{',start)+1;depth=1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]
with tempfile.TemporaryDirectory(prefix='top-books-render-') as d:
 p=Path(d);(p/'system').mkdir();(p/'state').mkdir();(p/'Epub').mkdir()
 (p/'state/RecentBooks.h').write_text('''#pragma once
#include <string>
#include <vector>
struct RecentBook {std::string cachePath,path,title;};
struct RecentBooks {std::vector<RecentBook> books;const auto& getBooks()const{return books;}};
inline RecentBooks RECENT_BOOKS;
''')
 (p/'Epub/BookMetadataCache.h').write_text('''#pragma once
#include <string>
struct BookMetadataCache {std::string path;struct {std::string title;} coreMetadata;
 explicit BookMetadataCache(std::string p):path(p){} bool load();};
''')
 (p/'system/Fonts.h').write_text('#pragma once\ninline int systemFontIdForPointSize(int p){return p;}\n')
 (p/'system/LanguageManager.h').write_text('#pragma once\nstruct LanguageManager {static const char* translateText(const char* s){return s;}};\n')
 (p/'dates.cpp').write_text('#include <cstdint>\n'+'\n'.join(function(s) for s in ['int64_t civilToDay(', 'uint32_t dayToCivil(', 'int64_t readingDateToDay(', 'uint32_t readingDayToDate(']))
 (p/'GfxRenderer.h').write_text(r'''#pragma once
#include <string>
#include <vector>
#include <cassert>
#include <cstring>
namespace EpdFontFamily {enum Style {REGULAR,BOLD};}
inline unsigned long millis(){return 100000;}
struct Draw {int x,y,font;std::string value;};
struct Text {
 int width=0,height=0;std::vector<Draw> labels,titles;
 int getLineHeight(int font)const{return font*2;}
 int getWidth(int font,const char* s,EpdFontFamily::Style=EpdFontFamily::REGULAR)const{return std::strlen(s)*font;}
 std::string truncate(int font,const char* s,int w,EpdFontFamily::Style=EpdFontFamily::REGULAR)const{return std::string(s).substr(0,w/font);}
 std::string truncateUntranslated(int f,const char* s,int w)const{return truncate(f,s,w);}
 void render(int f,int x,int y,const char* s,bool,EpdFontFamily::Style=EpdFontFamily::REGULAR){
  assert(x>=0&&y>=0&&x+getWidth(f,s)<=width&&y+getLineHeight(f)<=height);labels.push_back({x,y,f,s});
 }
 void renderUntranslated(int f,int x,int y,const char* s,bool ink){render(f,x,y,s,ink);titles.push_back({x,y,f,s});}
};
struct Rectangle {void fill(int,int,int,int,bool,bool=false)const{}};
struct LineRender {enum class Style{Dotted};void render(int,int,int,int,bool,Style)const{}};
class GfxRenderer {public: enum class FillTone{Ink,Gray};int width,height;Text text;Rectangle rectangle;LineRender line;
 GfxRenderer(int w,int h):width(w),height(h){text.width=w;text.height=h;}
 void drawPixel(int x,int y,bool)const{assert(x>=0&&y>=0&&x<width&&y<height);}
};
''')
 (p/'main.cpp').write_text(r'''#include <array>
#include <string>
#include <vector>
#define private public
#include "activity/page/components/widget/WeeklyStatistics.h"
#undef private
#include <GfxRenderer.h>
#include "state/ReadingGoal.h"
#include "state/RecentBooks.h"
#include <Epub/BookMetadataCache.h>
#include <set>
#include <iostream>
ReadingGoal::Status ReadingGoal::status(){return {true,20261223,0,25};}
const std::vector<ReadingHistoryEntry>& getReadingHistory(){static const std::vector<ReadingHistoryEntry> v{{20261223,60000}};return v;}
const std::vector<ReadingHistoryBookEntry>& getReadingHistoryBooks(){
 static const std::vector<ReadingHistoryBookEntry> v{{20261223,60000,"A"},{20261223,120000,"B"},{20261223,180000,"C"},
 {20261223,240000,"D"},{20261223,300000,"E"},{20261223,360000,"F"},{20261223,1000,"G"}};return v;
}
bool loadBookStats(const char* path,BookReadingStats& stats){
 if(std::string(path)=="D")stats.title="Stored D";
 if(std::string(path)=="C")stats.path="/books/Filename C.epub";
 return std::string(path)!="B";
}
bool BookMetadataCache::load(){
 if(path=="E"||path=="B"){coreMetadata.title="Cached "+path;return true;}
 return false;
}
int main(){
 RECENT_BOOKS.books={{"F","/books/F.epub","Recent F"},{"A","/books/Filename A.epub",""}};
 for(auto size:{std::pair<int,int>{684,550},{684,367},{684,330},{684,275},{1216,250}})
 for(bool sample:{false,true})for(bool summary:{false,true})for(bool compact:{false,true}){
  GfxRenderer g(size.first,size.second);WeeklyStatistics widget(g);
  widget.renderCard(0,0,size.first,size.second,sample,compact,HomeTheme::StatisticsStyle::TopBooks,summary);
  assert(g.text.titles.size()==StatisticsChartData::kTopBookCount);
  std::set<int> rows;
  for(const auto& title:g.text.titles)rows.insert(title.y);
  assert(rows.size()==StatisticsChartData::kTopBookCount/2);
  if(!sample){
   const char* expected[]={"Recent F","Cached E","Stored D","Filename C","Cached B","Filename A"};
   for(int i=0;i<StatisticsChartData::kTopBookCount;++i)assert(g.text.titles[i].value==expected[i]);
  }
  for(const auto& label:g.text.labels)assert(label.value!="More space needed");
 }
 std::cout<<"Top Books: ranked titles and previews fit all rows for "<<StatisticsChartData::kTopBookCount<<" books\n";
}
''')
 for metalio in [0,1]:
  exe=p/'render'
  subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
   '-DFREEINK_DEVICE_METALIO_EINK4_PLUS='+str(metalio),'-I'+str(p),'-I'+str(ROOT/'src'),
   str(p/'dates.cpp'),str(p/'main.cpp'),str(ROOT/'src/activity/page/components/widget/StatisticsCards.cpp'),
   str(ROOT/'src/activity/page/components/widget/StatisticsChartData.cpp'),
   str(ROOT/'src/activity/page/components/widget/StatisticsBookTitle.cpp'),'-o',str(exe)],check=True)
  subprocess.run([str(exe)],check=True)
