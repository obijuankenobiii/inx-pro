#!/usr/bin/env python3
"""Audit chart/settings catalogs and exercise the production translation lookup/formatters."""
from pathlib import Path
import ast,json,re,subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
source=(ROOT/'src/system/LanguageManager.cpp').read_text()
web=(ROOT/'src/network/html/LanguageManagerPage.html').read_text()
cards=(ROOT/'src/activity/page/components/widget/StatisticsCards.cpp').read_text()
legacy=(ROOT/'src/activity/page/components/widget/WeeklyStatistics.cpp').read_text()
required=set(re.findall(r'tr\("([^"\\]*(?:\\.[^"\\]*)*)"\)',cards))
required.update(['Daily Reading','Reading Trend','Weekly Goals','Top Books','Bar Chart','Line Chart','Style','Summary',
 'Last 28 days','Last 14 days','Last 7 days','Mon','Tue','Wed','Thu','Fri','Sat','Sun','%uh','%d%%'])
pairs=re.findall(r'\{("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*")\}',source)
mapping={}
for text,key in pairs:mapping.setdefault(ast.literal_eval(text),ast.literal_eval(key))
for text in required:
 assert text in mapping, 'Missing firmware mapping: '+text
 assert f"['{mapping[text]}', '{text}']" in web, 'Missing language-manager field: '+text
assert 'tr("%+.0f%%")' in cards and 'tr("%02u/%02u")' in cards
assert 'LanguageManager::translateText("%d%%")' in legacy
assert 'renderUntranslated(small, bx + 8, ty, shownTitle.c_str()' in cards, 'Book titles must retain their own text'
def function(signature):
 start=source.index(signature);end=source.index('{',start)+1;depth=1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]
array=source[source.index('constexpr FallbackKey kFallbackKeys[]'):source.index('\n};',source.index('constexpr FallbackKey kFallbackKeys[]'))+3]
code='''#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
struct FallbackKey {const char* text;const char* key;};
struct Translation {std::string key,value;};
std::vector<Translation> translations;
std::string activeCode="zz";
struct LanguageManager {static void initialize(){} static const char* translateText(const char*);};
'''+array+'\n'+'\n'.join(function(s) for s in ['const char* findTranslation(', 'const char* findFallbackKey(', 'const char* LanguageManager::translateText('])+'\nint main(){\n'
for text in sorted(required):
 key=mapping[text];value='translated:'+key
 code+=f'translations.push_back({{{json.dumps(key)},{json.dumps(value)}}});\n'
 code+=f'assert(std::string(LanguageManager::translateText({json.dumps(text)}))=={json.dumps(value)});\n'
code+='''
 translations.clear();
 translations.push_back({"statistics.duration_hours_minutes","%u hr %u mn"});
 translations.push_back({"statistics.duration_minutes","%u mn"});
 translations.push_back({"statistics.book_number","Livro %u"});
 translations.push_back({"statistics.date_format","[%02u-%02u]"});
 translations.push_back({"statistics.period_change_format","[%+.0f%%]"});
 translations.push_back({"statistics.goal_percentage_format","[%d%%]"});
 char text[80];
 std::snprintf(text,sizeof(text),LanguageManager::translateText("%uh %um"),2u,5u);assert(std::string(text)=="2 hr 5 mn");
 std::snprintf(text,sizeof(text),LanguageManager::translateText("%um"),25u);assert(std::string(text)=="25 mn");
 std::snprintf(text,sizeof(text),LanguageManager::translateText("Book %u"),6u);assert(std::string(text)=="Livro 6");
 std::snprintf(text,sizeof(text),LanguageManager::translateText("%02u/%02u"),12u,28u);assert(std::string(text)=="[12-28]");
 std::snprintf(text,sizeof(text),LanguageManager::translateText("%+.0f%%"),12.0);assert(std::string(text)=="[+12%]");
 std::snprintf(text,sizeof(text),LanguageManager::translateText("%d%%"),50);assert(std::string(text)=="[50%]");
 activeCode.clear();assert(std::string(LanguageManager::translateText("Top Books"))=="Top Books");
}
'''
with tempfile.TemporaryDirectory(prefix='statistics-translations-') as d:
 p=Path(d);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print(f'{len(required)} statistics widget/settings labels: firmware and web catalogs, production lookup, localized format placeholders and original book titles passed')
