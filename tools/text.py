"""How Chinese text is stored for the game: GB2312 bytes, both of them 0xA1 or higher."""

# Characters whose usual code point differs from the one Python assigns to the GB2312 position.
SAME = {"—": "―", "·": "・"}


def encode(text):
    out = bytearray()
    for ch in text:
        if ord(ch) < 0x80:
            out.append(ord(ch))
            continue
        code = SAME.get(ch, ch).encode("gb2312")
        if len(code) != 2 or min(code) < 0xA1:
            raise UnicodeEncodeError("gb2312", ch, 0, 1, "not a two-byte character")
        out += code
    return bytes(out)


def decode(data):
    back = {v: k for k, v in SAME.items()}
    return "".join(back.get(ch, ch) for ch in data.decode("gb2312"))
