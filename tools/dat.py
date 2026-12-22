"""Read and write the string databases in Data/Lang/<language>/*.dat.

The files are GDBM hash databases with their own magic number. Keys keep their hash and
their bucket when a file is written again; only the stored values and their positions change.
"""
import struct
from pathlib import Path

MAGIC = 0xFADEDBAD
BLOCK = 1024
HEAD = struct.Struct("<8I")
ENTRY = struct.Struct("<5I")  # hash, stamp, position, key size, value size
FIRST, FREE = 60, 0xFFFFFFFF


def _layout(data):
    magic, block, directory, size, bits, bucket, elements, _ = HEAD.unpack_from(data)
    if magic != MAGIC or block != BLOCK or bucket != BLOCK or FIRST + elements * ENTRY.size > bucket:
        raise ValueError("not a supported string database")
    pointers = struct.unpack_from("<%dI" % (size // 4), data, directory)
    return directory, size, elements, pointers


def _entries(data):
    _, _, elements, pointers = _layout(data)
    for start in dict.fromkeys(pointers):
        used = 0
        for i in range(elements):
            at = start + FIRST + i * ENTRY.size
            code, stamp, position, keys, values = ENTRY.unpack_from(data, at)
            if code == FREE:
                continue
            used += 1
            if position + keys + values > len(data):
                raise ValueError("entry points outside the file")
            yield at, data[position:position + keys], data[position + keys:position + keys + values]
        if used != struct.unpack_from("<I", data, start + 56)[0]:
            raise ValueError("bucket count differs")


def read(data):
    """Return {key: value} as stored, with the final NUL of both."""
    result = {}
    for _, key, value in _entries(data):
        if key in result:
            raise ValueError("duplicate key %r" % key)
        result[key] = value
    return result


def write(data, changes):
    """Return a compact copy of the database `data` with the values in `changes` replaced."""
    directory, size, _, pointers = _layout(data)
    buckets = list(dict.fromkeys(pointers))
    if directory != BLOCK or size != BLOCK:
        raise ValueError("unexpected directory")
    moved = {old: 2 * BLOCK + i * BLOCK for i, old in enumerate(buckets)}
    out = bytearray(data[:2 * BLOCK])
    for old in buckets:
        out += data[old:old + BLOCK]
    struct.pack_into("<%dI" % len(pointers), out, directory, *(moved[p] for p in pointers))
    left = dict(changes)
    for at, key, value in list(_entries(data)):
        value = left.pop(key, value)
        old = at // BLOCK * BLOCK if at // BLOCK * BLOCK in moved else next(b for b in buckets if b <= at < b + BLOCK)
        new = moved[old] + at - old
        code, stamp, _, _, _ = ENTRY.unpack_from(data, at)
        ENTRY.pack_into(out, new, code, stamp, len(out), len(key), len(value))
        out += key + value
    if left:
        raise ValueError("unknown keys: %s" % sorted(left)[:5])
    for new in moved.values():
        struct.pack_into("<I", out, new, 0)  # no free space is recorded
    out += bytes(-len(out) % BLOCK)
    struct.pack_into("<I", out, 28, len(out))
    struct.pack_into("<I", out, 36, 0)
    return bytes(out)


def load(path):
    return read(Path(path).read_bytes())
