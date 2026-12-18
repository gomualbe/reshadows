"""Minimal ISO9660 reader/extractor for a PSP UMD image (no dependencies)."""
import os, struct, sys

SECTOR = 2048

def _walk(f, lba, size, prefix):
    f.seek(lba * SECTOR); data = f.read(size); off = 0
    while off < len(data):
        ln = data[off]
        if ln == 0:  # records never cross sectors: skip to the next one
            off = (off // SECTOR + 1) * SECTOR; continue
        elba, = struct.unpack_from('<I', data, off + 2)
        esize, = struct.unpack_from('<I', data, off + 10)
        flags = data[off + 25]; nlen = data[off + 32]
        name = data[off + 33:off + 33 + nlen]
        off += ln
        if name in (b'\0', b'\1'):
            continue
        name = name.decode('ascii', 'replace').split(';')[0]
        path = f'{prefix}/{name}'
        if flags & 2:
            yield from _walk(f, elba, esize, path)
        else:
            yield path, elba, esize

def entries(iso):
    with open(iso, 'rb') as f:
        f.seek(16 * SECTOR); pvd = f.read(SECTOR)
        assert pvd[1:6] == b'CD001', 'not an ISO9660 image'
        rlba, = struct.unpack_from('<I', pvd, 156 + 2)
        rsize, = struct.unpack_from('<I', pvd, 156 + 10)
        yield from list(_walk(f, rlba, rsize, ''))

def extract(iso, out):
    n = 0
    with open(iso, 'rb') as f:
        for path, lba, size in entries(iso):
            dst = os.path.join(out, *path.strip('/').split('/'))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if os.path.exists(dst) and os.path.getsize(dst) == size:
                continue
            f.seek(lba * SECTOR); left = size
            with open(dst, 'wb') as o:
                while left:
                    chunk = f.read(min(left, 1 << 20)); o.write(chunk); left -= len(chunk)
            n += 1
    return n

if __name__ == '__main__':
    print(extract(sys.argv[1], sys.argv[2]), 'files extracted')
