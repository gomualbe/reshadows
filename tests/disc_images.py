"""python disc_images.py <test_disc>: a small made-up disc, packed in every way the launcher reads, gives the same files."""
import pathlib
import random
import struct
import subprocess
import sys
import tempfile
import zlib

SECTOR = 2048


def record(name, lba, size, folder=False):
    n = 33 + len(name) + (len(name) + 1) % 2
    r = bytes([n, 0]) + struct.pack("<I", lba) + struct.pack(">I", lba) + struct.pack("<I", size) + struct.pack(">I", size)
    r += bytes(7) + bytes([2 if folder else 0, 0, 0]) + struct.pack("<H", 1) + struct.pack(">H", 1) + bytes([len(name)]) + name
    return r.ljust(n, b"\0")


def folder(own, entries):
    b = record(b"\0", own, SECTOR, True) + record(b"\1", 18, SECTOR, True) + b"".join(entries)
    return b.ljust(SECTOR, b"\0")


def iso(files, bad_name=None):
    """/UMD_DATA.BIN and /DIR/<the others>, with the folders in sectors 18 and 19."""
    lba, data, recs = 20, b"", []
    for name, content in files:
        recs.append(record((name + ";1").encode(), lba, len(content)))
        content = content.ljust((len(content) + SECTOR - 1) // SECTOR * SECTOR, b"\0")
        data += content
        lba += len(content) // SECTOR
    if bad_name:
        recs.append(record(bad_name, 20, 10))
    root = folder(18, [recs[0], record(b"DIR", 19, SECTOR, True)])
    pvd = (b"\1CD001\1".ljust(156, b"\0") + record(b"\0", 18, SECTOR, True)).ljust(SECTOR, b"\0")
    return bytes(16 * SECTOR) + pvd + bytes(SECTOR) + root + folder(19, recs[1:]) + data


def deflate(b):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(b) + c.flush()


def lz4(b):
    """A plain LZ4 block: greedy matches found by their first four bytes."""
    def count(n):
        out = b""
        while n >= 255:
            out, n = out + b"\xff", n - 255
        return out + bytes([n])

    out, seen, i, start = b"", {}, 0, 0
    while i < len(b) - 12:
        at, seen[b[i:i + 4]] = seen.get(b[i:i + 4]), i
        if at is None:
            i += 1
            continue
        n = 4
        while i + n < len(b) - 5 and b[at + n] == b[i + n]:
            n += 1
        lit = b[start:i]
        out += bytes([min(len(lit), 15) << 4 | min(n - 4, 15)]) + (count(len(lit) - 15) if len(lit) > 14 else b"") + lit
        out += struct.pack("<H", i - at) + (count(n - 19) if n > 18 else b"")
        i += n
        start = i
    lit = b[start:]
    return out + bytes([min(len(lit), 15) << 4]) + (count(len(lit) - 15) if len(lit) > 14 else b"") + lit


def cso(image, magic=b"CISO", version=1, block=2048, align=0, pack=(deflate,)):
    blocks = [image[i:i + block] for i in range(0, len(image), block)]
    pos, index, body = 24 + 4 * (len(blocks) + 1), [], b""
    for i, b in enumerate(blocks):
        pad = -pos % (1 << align)
        pos, body = pos + pad, body + bytes(pad)
        how = pack[i % len(pack)]
        p = how(b)
        stored = len(p) >= len(b)
        p = b if stored else p
        mark = stored if version < 2 else not stored and how is lz4
        index.append(pos >> align | mark << 31)
        pos, body = pos + len(p), body + p
    pad = -pos % (1 << align)
    index.append((pos + pad) >> align)
    return struct.pack("<4sIQIBBH", magic, 24, len(image), block, version, align, 0) + struct.pack(f"<{len(index)}I", *index) + body + bytes(pad)


def chd(sectors, unit, per_hunk):
    """Version 5, not compressed: the map is a list of hunk numbers in the file."""
    data = b"".join(s.ljust(unit, b"\0") for s in sectors)
    size, hunk = len(data), unit * per_hunk
    data = data.ljust((size + hunk - 1) // hunk * hunk, b"\0")
    hunks = len(data) // hunk
    first = (124 + 4 * hunks + hunk - 1) // hunk
    head = b"MComprHD" + struct.pack(">II4IQQQII", 124, 5, 0, 0, 0, 0, size, 124, 0, hunk, unit) + bytes(60)
    return (head + struct.pack(f">{hunks}I", *range(first, first + hunks))).ljust(first * hunk, b"\0") + data


def fnv(b):
    h = 2166136261
    for x in b:
        h = (h ^ x) * 16777619 & 0xFFFFFFFF
    return h


def main():
    rng = random.Random(1)
    files = [("UMD_DATA.BIN", b"ULES-01237|made up"), ("TEXT.TXT", b"the quick brown fox. " * 3000),
             ("NOISE.BIN", rng.randbytes(50001)), ("EMPTY.BIN", b""), ("ZERO.BIN", bytes(40000))]
    want = [f"/UMD_DATA.BIN {len(files[0][1])} {fnv(files[0][1]):08x}", "/DIR/"]
    want += [f"/DIR/{n} {len(b)} {fnv(b):08x}" for n, b in files[1:]] + ["end"]
    image = iso(files)
    sectors = [image[i:i + SECTOR] for i in range(0, len(image), SECTOR)]
    good = {
        "plain.iso": image,
        "v1.cso": cso(image),
        "v1-aligned.cso": cso(image, align=4, block=16384),
        "v2.cso": cso(image, version=2, block=4096, pack=(deflate, lz4)),
        "lz4.zso": cso(image, magic=b"ZISO", pack=(lz4,)),
        "wrong-name.iso": cso(image),
        "dvd.chd": chd(sectors, 2048, 2),
        "cd.chd": chd(sectors, 2448, 8),
        "cd-raw.chd": chd([bytes(16) + s for s in sectors], 2448, 8),
    }
    v1 = good["v1.cso"]
    bad = {
        "empty.iso": b"",
        "text.iso": b"not a disc" * 9000,
        "cut.iso": image[:-60000],
        "cut.cso": v1[:-60000],
        "short-index.cso": v1[:100],
        "bad-block.cso": v1[:-40000] + bytes(40000),
        "no-block-size.cso": v1[:16] + bytes(4) + v1[20:],
        "huge.cso": v1[:8] + b"\xff" * 8 + v1[16:],
        "bad.zso": good["lz4.zso"][:-60000] + b"\xff" * 60000,
        "cut.chd": good["dvd.chd"][:-60000],
        "head.chd": good["dvd.chd"][:60],
        "climbs.iso": iso(files, b"..\\X"),
        "climbs2.iso": iso(files, b"../X"),
        "loop.iso": image[:19 * SECTOR] + folder(19, [record(b"DIR", 19, SECTOR, True)]) + image[20 * SECTOR:],
    }
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, content in {**good, **bad}.items():
            path = pathlib.Path(tmp) / name
            path.write_bytes(content)
            r = subprocess.run([sys.argv[1], str(path)], capture_output=True, text=True, timeout=60)
            lines = r.stdout.splitlines()
            ok = r.returncode == 0 and (lines == want if name in good else lines[-1:] == ["unreadable"])
            failed += not ok
            print("ok  " if ok else "FAIL", name, "" if ok else (r.returncode, lines))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
