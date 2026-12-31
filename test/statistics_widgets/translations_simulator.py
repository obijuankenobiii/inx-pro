#!/usr/bin/env python3
"""Render all new chart styles using an installed language package and saved language selection."""
from pathlib import Path
import importlib.util,json,struct,tempfile
from PIL import Image
spec=importlib.util.spec_from_file_location('statistics_capture',Path(__file__).with_name('simulator.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
m.args.output=Path('/tmp/inx-statistics-translations');m.args.output.mkdir(exist_ok=True)
translations={
 'statistics.daily_reading':'Leitura diária','statistics.reading_trend':'Tendência de leitura',
 'statistics.weekly_goals':'Metas semanais','statistics.top_books':'Livros principais',
 'statistics.current_daily_goal':'Meta diária','statistics.set_daily_goal':'Defina uma meta diária',
 'statistics.last_28_days':'Últimos 28 dias','statistics.last_14_days':'Últimos 14 dias',
 'statistics.last_7_days':'Últimos 7 dias','statistics.previous_period':'vs período anterior',
 'statistics.duration_hours_minutes':'%uh %umin','statistics.duration_hours':'%uh',
 'statistics.duration_minutes':'%umin','statistics.period_change_format':'%+.0f %%',
 'statistics.date_format':'%02u.%02u','statistics.goal_percentage_format':'%d %%',
 'calendar.mon':'Seg','calendar.tue':'Ter','calendar.wed':'Qua','calendar.thu':'Qui',
 'calendar.fri':'Sex','calendar.sat':'Sáb','calendar.sun':'Dom',
 'statistics.unavailable':'Estatísticas indisponíveis','statistics.no_book_reading':'Nenhuma leitura registrada',
 'statistics.more_space':'Mais espaço necessário','home.untitled_book':'Livro sem título',
 'statistics.book_number':'Livro %u',
}
with tempfile.TemporaryDirectory(prefix='inx-statistics-language-sd-') as directory:
 sd=Path(directory);m.seed(sd)
 english=m.capture(sd,'english-reading',[2,3,0,0],actions='4500:QUIT',shot_ms=4000)
 englishBooks=m.capture(sd,'english-goals-books',[4,5,0,0],actions='4500:QUIT',shot_ms=4000)
 settings=sd/'.system/settings.bin';data=settings.read_bytes();position=2
 assert data[0]==1 and data[1]>=39
 for index in range(38):
  position+=4+struct.unpack_from('<I',data,position)[0] if index in [5,7,8,13,37] else 1
 end=position+4+struct.unpack_from('<I',data,position)[0]
 settings.write_bytes(data[:position]+m.string('pt-widget-test')+data[end:])
 folder=sd/'.system/lang/pt-widget-test';folder.mkdir(parents=True)
 (folder/'translate.yml').write_text('name: "Português widget test"\ntranslations:\n'+''.join('  '+json.dumps(k)+': '+json.dumps(v,ensure_ascii=False)+'\n' for k,v in translations.items()))
 translated=m.capture(sd,'translated-reading',[2,3,0,0],actions='4500:QUIT',shot_ms=4000)
 translatedBooks=m.capture(sd,'translated-goals-books',[4,5,0,0],actions='4500:QUIT',shot_ms=4000)
 assert Image.open(english).tobytes()!=Image.open(translated).tobytes()
 assert Image.open(englishBooks).tobytes()!=Image.open(translatedBooks).tobytes()
 # Persisted language selection must survive the simulator's normal load/save.
 assert b'pt-widget-test' in settings.read_bytes()
 print('SDL: all four new chart styles render with the installed language package; translated captures saved to',m.args.output)
