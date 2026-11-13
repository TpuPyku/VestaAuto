"""The protobuf wire format, the little Android Auto needs: varints, the field kinds, reading a message's fields."""


def varint(n):
    if n < 0:
        n += 1 << 64   # int32 / int64 negatives: ten bytes
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def _key(field, wire):
    return varint(field << 3 | wire)


def uint(field, n):
    return _key(field, 0) + varint(n)


def boolean(field, v):
    return uint(field, 1 if v else 0)


def sub(field, data):
    return _key(field, 2) + varint(len(data)) + data


def string(field, s):
    return sub(field, s.encode())


def _read_varint(data, i):
    n = shift = 0
    while True:
        b = data[i]
        i += 1
        n |= (b & 0x7F) << shift
        shift += 7
        if b < 0x80:
            return n, i


def read(data):
    """The fields of a message: (number, value) - an int for varints, bytes for the rest."""
    i = 0
    while i < len(data):
        key, i = _read_varint(data, i)
        field, wire = key >> 3, key & 7
        if wire == 0:
            v, i = _read_varint(data, i)
        elif wire == 2:
            n, i = _read_varint(data, i)
            v, i = data[i:i + n], i + n
        else:   # 1: fixed64, 5: fixed32
            n = 8 if wire == 1 else 4
            v, i = data[i:i + n], i + n
        yield field, v
