# Sends an app folder to the installer payload: send.py <ps5-ip> <folder>
# Protocol per file: "<size> <crc32> <path>\n"; the console answers "have" or "send", then takes the bytes.
import socket, sys, time, zlib
from pathlib import Path

host, root = sys.argv[1], Path(sys.argv[2])
for _ in range(50):
    try:
        s = socket.create_connection((host, 9197), 5)
        break
    except OSError:
        time.sleep(.2)
else:
    sys.exit('the installer never answered on port 9197')
s.settimeout(120)
answers = s.makefile('rb')
# eboot.bin last, so a broken transfer never leaves a new program with old data.
for f in sorted((p for p in root.rglob('*') if p.is_file()), key=lambda p: (p.name == 'eboot.bin', p.stat().st_size)):
    crc = 0
    with f.open('rb') as d:
        while b := d.read(1 << 20): crc = zlib.crc32(b, crc)
    s.sendall(f'{f.stat().st_size} {crc} {f.relative_to(root).as_posix()}\n'.encode())
    a = answers.readline().strip()
    if a == b'send':
        with f.open('rb') as d: s.sendfile(d)
        a = answers.readline().strip()
    if a not in (b'have', b'done'): sys.exit(f'{f.name}: {a.decode()}')
s.sendall(b'0 0 .\n')
print(answers.readline().decode().strip())
