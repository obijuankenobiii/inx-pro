#!/usr/bin/env python3
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
def box(name, data=b'', extended=False):
    return (struct.pack('>I4sQ',1,name,len(data)+16) if extended else struct.pack('>I4s',len(data)+8,name)) + data
def text(name, value):
    return box(name,box(b'data',struct.pack('>II',1,0)+value.encode()))
def chapters(entries, version=1):
    return box(b'chpl', bytes([version,0,0,0]) + (b'\0'*4 if version==1 else b'') + bytes([len(entries)]) + b''.join(struct.pack('>QB',ms*10000,len(title.encode()))+title.encode() for ms,title in entries))
def parse(output):
    result={'chapters':[]}
    for line in output.splitlines():
        key,value=line.split(' ',1)
        if key=='chapter':
            ms,title=value.split(' ',1);result['chapters'].append((int(ms),json.loads(title)))
        elif key=='cover':result[key]=tuple(map(int,value.split()))
        elif value.startswith('"'):result[key]=json.loads(value)
        else:result[key]=int(value)
    return result
with tempfile.TemporaryDirectory(prefix='inx-m4b-metadata-') as tmp:
    tmp=Path(tmp); binary=tmp/'inspect'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-I'+str(root/'lib/AudioMetadata'),str(Path(__file__).with_name('inspect.cpp')),
                    str(root/'lib/AudioMetadata/Mp4Metadata.cpp'),'-o',str(binary)],check=True)
    def inspect(data):
        fixture=tmp/'fixture.m4b';fixture.write_bytes(data)
        return parse(subprocess.check_output([str(binary),str(fixture)],text=True))
    art=b'\x89PNG\r\n\x1a\n'+b'PNG fixture'
    ilst=text(b'\xa9nam','Embedded title')+text(b'\xa9ART','Author')+text(b'\xa9wrt','Narrator')+text(b'desc','Description')+text(b'\xa9pub','Publisher')+box(b'covr',box(b'data',struct.pack('>II',14,0)+art))
    udta=box(b'meta',b'\0'*4+box(b'ilst',ilst))+chapters([(0,'Opening'),(2224936,'Chapter two'),(3946417,'Finále')])
    fixture=box(b'ftyp',b'M4B ')+box(b'moov',box(b'udta',udta),True)+box(b'mdat',b'audio'+b'chpl'+b'\0'*32)
    result=inspect(fixture)
    assert result['ok'] and result['title']=='Embedded title' and result['publisher']=='Publisher'
    assert result['cover'][1:]==(len(art),1)
    assert result['chapters']==[(0,'Opening'),(2224936,'Chapter two'),(3946417,'Finále')]
    assert result['bytes_read'] < 1024
    assert inspect(box(b'moov',box(b'udta',chapters([(0,'Zero')],0))))['chapters']==[(0,'Zero')]
    assert inspect(struct.pack('>I4s',0,b'moov')+box(b'udta',udta))['ok']
    assert not inspect(struct.pack('>I4s',100,b'moov')+b'bad')['ok']
    assert not inspect(box(b'moov',box(b'udta',chapters([(1000,'Later'),(0,'Earlier')]))))['ok']
    assert not inspect(box(b'moov',box(b'udta',chapters([(0,'Truncated')])[:-2])))['ok']
    assert not inspect(box(b'moov',box(b'udta',box(b'meta',b'\0'*4+box(b'ilst',box(b'covr',box(b'data',b'bad')))))))['ok']
    print('MP4 atom bounds, extended/zero sizes, UTF-8 chapters, timestamps, tags, covr and malformed inputs passed')
    sample_name=os.environ.get('M4B_SAMPLE')
    if sample_name and Path(sample_name).exists():
        sample=Path(sample_name)
        cover=tmp/'embedded-cover.jpg'
        result=parse(subprocess.check_output([str(binary),str(sample),str(cover)],text=True))
        assert result['ok'] and result['title']=='Project Hail Mary' and result['artist']=='Andy Weir'
        assert result['composer']=='Ray Porter' and result['year']=='2021' and result['genre']=='Audiobook'
        assert result['timescale']==44100 and result['timing_runs'] < 10
        assert result['chapter_two_sample']==(2224936*44100//1000//1024)
        assert result['publisher']=='Audible Studios' and result['cover'][1]==59965
        reference=json.loads(subprocess.check_output(['ffprobe','-v','error','-show_chapters','-of','json',str(sample)],text=True))
        expected=[(round(float(c['start_time'])*1000),c['tags']['title']) for c in reference['chapters']]
        assert result['chapters']==expected and len(expected)==30
        assert cover.stat().st_size==59965 and result['bytes_read']<100000
        print('Project Hail Mary: 30 exact chapter titles/timestamps matched ffprobe; title, author, narrator, publisher and 59,965-byte cover verified; metadata bytes read:', result['bytes_read'])
