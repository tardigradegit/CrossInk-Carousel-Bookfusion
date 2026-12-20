"""Check the S31 application and, in CI, CrossPoint's Plus flash layout."""
import functools
import hashlib
import operator
from pathlib import Path
import struct
import sys


def check(path):
    data = path.read_bytes()
    assert 24 < len(data) <= 0x7B0000
    assert data[0] == 0xE9 and 0 < data[1] <= 16 and data[23] == 1
    assert data[12:14] == b"\x20\x00"  # ESP32-S31
    assert data[32:36] == b"\x32\x54\xcd\xab"
    assert b"CROSSPOINT-BOARD-V1:metalio_eink4_plus;" in data
    pos, checksum = 24, 0xEF
    for _ in range(data[1]):
        size = struct.unpack_from("<I", data, pos + 4)[0]
        pos += 8
        assert pos + size <= len(data) - 33
        checksum = functools.reduce(operator.xor, data[pos:pos + size], checksum)
        pos += size
    assert (pos | 15) == len(data) - 33 and checksum == data[-33]
    assert hashlib.sha256(data[:-32]).digest() == data[-32:]
    print(path.name, len(data), hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Run without optimization to enable validation")
    check(Path(sys.argv[1]))
    if len(sys.argv) > 2:
        table = Path(sys.argv[2]).read_bytes()
        # From crosspoint-tools/src/lib/flasher.test.mjs, Metalio Plus fixture.
        assert table[0xc0:0xe0].hex() == "ebebffffffffffffffffffffffffffff298d50d042b7ca2ec37b17926846ad57"
        assert hashlib.md5(table[:0xc0]).digest() == table[0xd0:0xe0]
