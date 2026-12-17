"""Rebuild supplemental vocabulary from the sources credited in THIRD_PARTY_NOTICES."""
from pathlib import Path
import hashlib
import struct
import sys

root = Path(__file__).resolve().parents[1]
src = root / 'resources/dictionaries'
out = Path(sys.argv[1])

def lines(name, digest):
    data = (root / '.inputs' / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(name)
    return data.decode('utf8').splitlines()

def checksum(numbers):
    h = 2166136261
    for n in numbers:
        h = ((h ^ n) * 16777619) & 0xffffffff
    return h

def fingerprint(words):
    return checksum(ord(c) for word in words for c in word + '\0')

base = (src / 'it_IT.txt').read_text(encoding='utf8')
old = sorted({line.split()[0].lower() for line in base.splitlines()})
extra = src / 'weero_extra.txt'
if '--prepare' in sys.argv:
    forms = set(lines('forms','1fc0688a5cc60366d9e849580d1fe9f87fe7bf4c8c996f2d2e640ada3610bc03'))
    forms.difference_update(old)
    with extra.open('w', encoding='utf8') as f:
        for line in lines('freq','b23b0c6a3f59c1da1c7caa667b9df5699e95323fee20a05f343c7d7dae73c4be'):
            word, count = line.rsplit(' ', 1)
            if word in forms and word.isalpha() and word.islower() and 5 <= len(word) <= 24:
                print(word, min(5, int(count)), file=f)
    sys.exit()

added = {w:int(n) for w,n in (s.split() for s in extra.read_text(encoding='utf8').splitlines())}
chat = set((src / 'weero_words.txt').read_text(encoding='utf8').split())
for w in chat.difference(old):
    added[w] = 45
words = sorted(set(old).union(added))
ids = {w:i for i,w in enumerate(words,1)}
mapping = [0] + [ids[w] for w in old]
raw = (src / 'it_IT_context.bin').read_bytes()
magic, count, digest, check = struct.unpack_from('<4I',raw)
data = struct.unpack_from(f'<{count*5}I',raw,16)
assert digest == fingerprint(old) and checksum(data) == check
mapped = [mapping[i] for i in data]
assert all(not i or old[i-1] == words[j-1] for i,j in zip(data,mapped))
header = (magic,count,fingerprint(words),checksum(mapped))
(out / 'it_IT_context.bin').write_bytes(struct.pack(f'<{4+len(mapped)}I',*header,*mapped))
with (out / 'it_IT.txt').open('w',encoding='utf8') as f:
    f.write(base.rstrip()+'\n')
    for w,n in sorted(added.items(),key=lambda item:(-item[1],item[0])):
        print(w,n,file=f)
print('Vocabulary',len(words),'chat',len(chat),'remapped contexts',count)
