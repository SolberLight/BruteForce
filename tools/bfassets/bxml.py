"""Binary XML descriptors (``.xmb``, magic ``BXML``).

Follows the game's reader: header and tables at 0x254860, the element loop
at 0x255330, values at 0x254C60, and the compressed token stream at
0x281CC0/0x281BF0/0x281D30. See docs/ASSETFORMATS.md, "Layer 3".
"""

from dataclasses import dataclass, field
import struct

from . import FormatError
from .bxsd import (BOOLEAN, FLOAT, DOUBLE, STRING, TYPE_SIZE, WSTRING, MAX_DEPTH)
from .names import name_hash
from .stream import Reader

TOKEN_START, TOKEN_MARK, TOKEN_ATTR, TOKEN_EMPTY = 0x0, 0x9, 0xA, 0xB
TOKEN_END, TOKEN_VALUE = 0xC, 0xD
RING_WORDS = 512
MAX_BLOCK_WORDS = 0x1200  # the reader's block buffer, 0x404..0x2804
MAX_VALUE_COUNT = 1 << 26

_NUMERIC = {1: "?", 2: "b", 3: "b", 4: "B", 5: "h", 6: "H", 7: "i", 8: "I",
            9: "q", 10: "Q", 11: "f", 12: "d"}


class TokenStream:
    """16-bit LZSS token words, decompressed on demand.

    Blocks are ``u16 total_words, u32 output_words`` (u16 for versions other
    than 1.1) followed by payload words. The first payload word of a block is
    a flag word; bit ``i`` set means the next word is a back-reference
    ``offset = w & 0x1FF, length = (w >> 9) + 2`` into a 512-word ring, clear
    means a literal. Blocks are read from the same cursor as the values, only
    when the decoder needs them.
    """

    def __init__(self, reader, version):
        self.r = reader
        self.version = version
        self.block = []
        self.index = 0
        self.blocks = 0
        self.declared = []
        self.emitted = []
        self.ring = [0] * RING_WORDS
        self.pos = 1
        self.match_offset = self.match_left = 0
        self.flags = self._raw()[0]
        self.bit = 0

    def _load(self):
        total = self.r.u16()
        header = 3 if self.version == 0x0101 else 2
        if not header <= total <= MAX_BLOCK_WORDS:
            raise FormatError(f"token block of {total} words at offset {self.r.pos - 2}")
        words = struct.unpack(f"<{total - 1}H", self.r.read(2 * (total - 1)))
        self.block = (total,) + words
        out = words[0] | (words[1] << 16) if header == 3 else words[0]
        self.declared.append(out)
        self.emitted.append(0)
        self.index = header
        self.pos = 1
        self.match_left = 0
        self.blocks += 1

    def _raw(self):
        new = False
        if self.index >= len(self.block):
            self._load()
            new = True
            if self.index >= len(self.block):
                raise FormatError("empty token block")
        word = self.block[self.index]
        self.index += 1
        return word, new

    def _emit(self, word):
        self.ring[self.pos] = word
        self.pos = (self.pos + 1) % RING_WORDS
        self.emitted[-1] += 1
        return word

    def word(self):
        if self.match_left:
            self.match_left -= 1
            word = self.ring[self.match_offset % RING_WORDS]
            self.match_offset += 1
            return self._emit(word)
        if self.bit == 16:
            self.flags = self._raw()[0]
            self.bit = 0
        is_match = (self.flags >> self.bit) & 1
        self.bit += 1
        word, new = self._raw()
        if new:
            self.flags, self.bit = word, 1
            is_match = word & 1
            word = self._raw()[0]
        if not is_match:
            return self._emit(word)
        self.match_offset = word & 0x1FF
        self.match_left = (word >> 9) + 2
        return self.word()

    @property
    def unread_words(self):
        return len(self.block) - self.index


@dataclass
class Element:
    name: int
    attributes: list = field(default_factory=list)  # [(name, value)]
    children: list = field(default_factory=list)
    value: object = None
    marker: int | None = None  # the preceding kind-9 token's value, if any
    resolved: bool = True


@dataclass
class StringId:
    """A ``daxns:stringid`` value: the hash of a name."""
    hash: int


@dataclass
class EnumValue:
    index: int


@dataclass
class Document:
    version: int
    flags: int
    namespaces: list
    names: tuple
    root: Element
    blocks: int
    declared_words: list
    emitted_words: list
    # Header byte 7 and the u32 at 0x0C. The reader at 0x254860 ignores
    # both; disc files hold zero, but game-written saves hold the file's
    # save_checksum, which the save loader checks (docs/ASSETFORMATS.md).
    reserved: int = 0
    header_word: int = 0


class _Decoder:
    def __init__(self, data, schemas):
        self.schemas = schemas
        self.r = Reader(data)
        head = self.r.read(16)
        if head[:4] != b"BXML":
            raise FormatError("missing BXML magic")
        if head[5] * 0.1 + head[4] > 1.1 + 1e-6:
            raise FormatError(f"unsupported BXML version {head[4]}.{head[5]}")
        self.version = (head[4] << 8) | head[5]
        self.flags = head[6]
        self.reserved = head[7]
        self.header_word = int.from_bytes(head[12:16], "little")
        table = int.from_bytes(head[8:12], "little")
        self.namespaces = [(self._name(), self._name()) for _ in range(self.r.leb128())]
        self.r.seek(table)
        count = self.r.leb128()
        if count * 4 > self.r.remaining:
            raise FormatError(f"name table of {count} entries passes the end")
        self.names = struct.unpack(f"<{count}I", self.r.read(4 * count))
        self.default_ns = dict(self.namespaces).get(0)
        self.tokens = TokenStream(self.r, self.version)

    def _name(self):
        # 0x232A40: raw hash when header flag bit 0 is set, else a string.
        if self.flags & 1:
            return self.r.u32()
        length = self.r.leb128()
        return name_hash(self.r.read(length)) if length else 0

    def _name_at(self, token):
        index = token & 0xFFF
        if index >= len(self.names):
            raise FormatError(f"name index {index} outside a {len(self.names)}-entry table")
        return self.names[index]

    def _count(self, token):
        value = token & 0xFFF
        if token & 0x800:
            shift = 11
            while True:
                word = self.tokens.word()
                value |= (word & 0x7FFF) << shift
                shift += 15
                if not word & 0x8000:
                    break
                if shift > 41:
                    raise FormatError("extended count too long")
        return value

    def _value(self, decl, count, where):
        vt = self.schemas.value_type(decl)
        if vt is None:
            raise FormatError(f"{where}: no value type in the schema")
        if vt.code in (STRING, WSTRING):
            if self.flags & 3 and vt.special == "stringid":
                return StringId(self.r.u32())
            if self.flags & 3 and vt.special == "enum":
                return EnumValue(self.r.leb128() - 1)
            raw = self.r.read(self.r.leb128())
            return raw.decode("utf-16-le" if vt.code == WSTRING else "latin-1")
        if count > MAX_VALUE_COUNT:
            raise FormatError(f"{where}: value count {count} too large")
        size = TYPE_SIZE[vt.code]
        raw = self.r.read(count * size)
        fmt = _NUMERIC.get(vt.code)
        if fmt is None:
            return raw
        items = list(struct.unpack(f"<{count}{fmt}", raw))
        if vt.code in (FLOAT, DOUBLE):
            items = [float(x) for x in items]
        if vt.code == BOOLEAN:
            items = [bool(x) for x in items]
        return items[0] if count == 1 and not vt.is_list else items

    def element(self, decl, name, marker, depth):
        if depth > MAX_DEPTH * 4:
            raise FormatError("elements nest too deeply")
        node = Element(name, marker=marker, resolved=decl is not None)
        pending = None
        while True:
            token = self.tokens.word()
            kind = token >> 12
            if kind == TOKEN_END:
                return node
            if kind in (TOKEN_START, TOKEN_EMPTY):
                child_name = self._name_at(token)
                child = self.schemas.member(decl, child_name)
                if child is None:
                    raise FormatError(f"no declaration for element #{child_name:08x}")
                if kind == TOKEN_START:
                    node.children.append(self.element(child, child_name, pending, depth + 1))
                else:
                    node.children.append(Element(child_name, marker=pending))
                pending = None
            elif kind == TOKEN_ATTR:
                attr_name = self._name_at(token)
                attr = self.schemas.member(decl, attr_name)
                if attr is None:
                    raise FormatError(f"no declaration for attribute #{attr_name:08x}")
                node.attributes.append(
                    (attr_name, self._value(attr, 1, f"attribute #{attr_name:08x}")))
            elif kind == TOKEN_VALUE:
                node.value = self._value(decl, self._count(token), f"element #{name:08x}")
            elif kind == TOKEN_MARK:
                pending = self._count(token)
            # The game's loop ignores every other kind.

    def document(self):
        token = self.tokens.word()
        if token >> 12 != TOKEN_START:
            raise FormatError(f"document starts with token {token:#06x}")
        name = self._name_at(token)
        decl = self.schemas.root(self.default_ns, name)
        if decl is None:
            raise FormatError(f"no root declaration for #{name:08x}")
        root = self.element(decl, name, None, 0)
        return Document(self.version, self.flags, self.namespaces, self.names, root,
                        self.tokens.blocks, self.tokens.declared, self.tokens.emitted,
                        self.reserved, self.header_word)


def parse_document(data, schemas, strict=True):
    """Decode a BXML file against a SchemaSet.

    With ``strict``, every byte and every token word must be consumed, and
    each block must emit exactly the word count its header declares.
    """
    decoder = _Decoder(data, schemas)
    doc = decoder.document()
    if strict:
        if decoder.r.remaining:
            raise FormatError(f"{decoder.r.remaining} bytes left after the document")
        if decoder.tokens.unread_words:
            raise FormatError(f"{decoder.tokens.unread_words} token words left unread")
        if doc.declared_words != doc.emitted_words:
            raise FormatError(
                f"block word counts {doc.declared_words} != emitted {doc.emitted_words}")
    return doc


# --- writing -----------------------------------------------------------------

def _leb128(value):
    if value < 0:
        raise FormatError(f"negative LEB128 value {value}")
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


def _count_words(kind, value):
    """Token words for an extended count (the inverse of _Decoder._count)."""
    if value < 0x800:
        return [(kind << 12) | value]
    # The reader ORs each continuation into the value from bit 11, so bit 11
    # of any count of 0x800 or more is always set.
    if not value & 0x800:
        raise FormatError(f"count {value:#x} cannot be encoded (bit 11 clear)")
    words = [(kind << 12) | (value & 0xFFF)]
    rest = value >> 11
    while True:
        chunk = rest & 0x7FFF
        rest >>= 15
        words.append(chunk | (0x8000 if rest else 0))
        if not rest:
            return words


class _Encoder:
    def __init__(self, schemas, flags):
        self.schemas = schemas
        self.flags = flags
        self.index = {}
        self.items = []  # (token word, value bytes read right after it)

    def _name_index(self, name):
        try:
            return self.index[name]
        except KeyError:
            raise FormatError(f"name #{name:08x} is not in the name table") from None

    def _token(self, kind, name):
        self.items.append(((kind << 12) | self._name_index(name), b""))

    def _counted(self, kind, value, data=b""):
        words = _count_words(kind, value)
        self.items.extend((w, b"") for w in words[:-1])
        self.items.append((words[-1], data))

    def _value(self, decl, value, where):
        vt = self.schemas.value_type(decl)
        if vt is None:
            raise FormatError(f"{where}: no value type in the schema")
        if vt.code in (STRING, WSTRING):
            if self.flags & 3 and vt.special == "stringid":
                if not isinstance(value, StringId):
                    raise FormatError(f"{where}: expected a StringId")
                return 1, struct.pack("<I", value.hash)
            if self.flags & 3 and vt.special == "enum":
                if not isinstance(value, EnumValue):
                    raise FormatError(f"{where}: expected an EnumValue")
                return 1, _leb128(value.index + 1)
            raw = value.encode("utf-16-le" if vt.code == WSTRING else "latin-1")
            return 1, _leb128(len(raw)) + raw
        size = TYPE_SIZE[vt.code]
        if isinstance(value, (bytes, bytearray)):
            return len(value) // size, bytes(value)
        items = list(value) if isinstance(value, (list, tuple)) else [value]
        fmt = _NUMERIC[vt.code]
        if vt.code == BOOLEAN:
            items = [bool(x) for x in items]
        return len(items), struct.pack(f"<{len(items)}{fmt}", *items)

    def element(self, decl, node, depth):
        if depth > MAX_DEPTH * 4:
            raise FormatError("elements nest too deeply")
        for attr_name, value in node.attributes:
            attr = self.schemas.member(decl, attr_name)
            if attr is None:
                raise FormatError(f"no declaration for attribute #{attr_name:08x}")
            count, data = self._value(attr, value, f"attribute #{attr_name:08x}")
            if count != 1:
                raise FormatError(f"attribute #{attr_name:08x} holds {count} values")
            self._token(TOKEN_ATTR, attr_name)
            self.items[-1] = (self.items[-1][0], data)
        if node.value is not None:
            count, data = self._value(decl, node.value, f"element #{node.name:08x}")
            self._counted(TOKEN_VALUE, count, data)
        for child in node.children:
            child_decl = self.schemas.member(decl, child.name)
            if child_decl is None:
                raise FormatError(f"no declaration for element #{child.name:08x}")
            if child.marker is not None:
                self._counted(TOKEN_MARK, child.marker)
            self._token(TOKEN_START, child.name)
            self.element(child_decl, child, depth + 1)
        self.items.append((TOKEN_END << 12, b""))


MAX_MATCH = 129


def _matches(words, start):
    """Greedy LZSS parse of a block starting at words[start].

    Yields (is_match, word, tokens covered) until the caller stops. The ring
    position starts at 1 in each block, so block word j lives in ring slot
    (1 + j) % 512 until 512 later words overwrite it; a match may overlap
    the words it produces, as the decoder copies one word at a time.
    """
    heads = {}
    i = start
    while i < len(words):
        best_len = best_j = 0
        if i + 1 < len(words):
            for j in reversed(heads.get((words[i], words[i + 1]), ())):
                if i - j > RING_WORDS - 1:
                    break
                n = 0
                while n < MAX_MATCH and i + n < len(words) and words[j + n] == words[i + n]:
                    n += 1
                if n > best_len:
                    best_len, best_j = n, j
                    if n == MAX_MATCH:
                        break
        step = best_len if best_len >= 2 else 1
        if step > 1:
            yield True, ((1 + best_j - start) % RING_WORDS) | ((step - 2) << 9), step
        else:
            yield False, words[i], 1
        for k in range(i, i + step):
            if k + 1 < len(words):
                heads.setdefault((words[k], words[k + 1]), []).append(k)
        i += step


def _pack_blocks(items, version, max_block_words, compress=True):
    """LZSS blocks, each followed by the values read inside it."""
    header = 3 if version == 0x0101 else 2
    room = max_block_words - header
    if room < 2:
        raise FormatError(f"block limit {max_block_words} holds no token")
    words = [w for w, _ in items]
    out = bytearray()
    i = 0
    while i < len(items):
        parsed = (_matches(words, i) if compress
                  else ((False, w, 1) for w in words[i:]))
        payload, covered = [], 0
        for n, (is_match, word, span) in enumerate(parsed):
            extra = 2 if n % 16 == 0 else 1
            if header + len(payload) + extra > max_block_words:
                break
            if n % 16 == 0:
                payload.append(0)
                flag_at = len(payload) - 1
            if is_match:
                payload[flag_at] |= 1 << (n % 16)
            payload.append(word)
            covered += span
        if not covered:
            raise FormatError(f"block limit {max_block_words} holds no token")
        out += struct.pack("<H", header + len(payload))
        out += struct.pack("<I" if header == 3 else "<H", covered)
        out += struct.pack(f"<{len(payload)}H", *payload)
        for _, data in items[i:i + covered]:
            out += data
        i += covered
    return bytes(out)


def _build_save_tables():
    # The game's table at 0x3BC150: reflected CRC-32 (0xEDB88320) built with
    # an arithmetic right shift, so most entries below 0x80 differ from the
    # standard table in their top byte.
    table = []
    for i in range(256):
        c = i
        for _ in range(8):
            low = c & 1
            c = (c >> 1) | (c & 0x80000000)
            if low:
                c ^= 0xEDB88320
        table.append(c)
    # The byte map at 0x3BC550 is indexed by a sign-extended byte: 0x00-0x7F
    # lower-case ASCII, 0x80-0xFF read the 128 bytes before it, the last
    # 32 entries of the table.
    tail = b"".join(struct.pack("<I", v) for v in table[0xE0:])
    fold = bytes(c + 32 if 0x41 <= c <= 0x5A else c for c in range(0x80)) + tail
    return table, fold


_SAVE_TABLE, _SAVE_FOLD = _build_save_tables()


def save_checksum(data):
    """The u32 the save loader expects at 0x0C of a game-written BXML save.

    sub_0023A0C0 reads the 16-byte header, zeroes the word at 0x0C and runs
    a CRC over the header and the rest of the file; sub_0023A280 rejects the
    file unless the result equals the stored word.
    """
    if len(data) < 16:
        raise FormatError("BXML header is truncated")
    crc = 0xFFFFFFFF
    for i, b in enumerate(data):
        if 12 <= i < 16:
            b = 0
        crc = (crc >> 8) ^ _SAVE_TABLE[(_SAVE_FOLD[b] ^ crc) & 0xFF]
    return crc ^ 0xFFFFFFFF


def seal(data):
    """Return BXML bytes with save_checksum written at 0x0C."""
    data = bytearray(data)
    data[12:16] = struct.pack("<I", save_checksum(data))
    return bytes(data)


def encode_document(doc, schemas, max_block_words=MAX_BLOCK_WORDS, compress=True):
    """Write a Document as BXML that parse_document reads back unchanged.

    Tokens are compressed with a greedy LZSS parse (``compress=False``
    stores only literals); the game's decoder at 0x281D30 accepts either.
    The parse differs from the game's encoder, so the bytes usually differ
    from a game-written file even when the tree is the same. Within an
    element, attributes are written before the value and the children;
    Element keeps those apart, so a source with another order re-encodes to
    the same tree but not the same bytes. Header byte 7 and the word at
    0x0C are copied from the Document.
    """
    if not doc.flags & 1:
        raise FormatError("namespace names stored as strings cannot be re-encoded")
    if doc.version != 0x0101 and max_block_words > 0xFFFF:
        raise FormatError("block limit too large for a 16-bit word count")
    enc = _Encoder(schemas, doc.flags)
    for i, name in enumerate(doc.names):
        enc.index.setdefault(name, i)
    default_ns = dict(doc.namespaces).get(0)
    decl = schemas.root(default_ns, doc.root.name)
    if decl is None:
        raise FormatError(f"no root declaration for #{doc.root.name:08x}")
    enc._token(TOKEN_START, doc.root.name)
    enc.element(decl, doc.root, 0)

    spaces = _leb128(len(doc.namespaces)) + b"".join(
        struct.pack("<II", prefix, uri) for prefix, uri in doc.namespaces)
    table_offset = 16 + len(spaces)
    head = (b"BXML" + bytes([doc.version >> 8, doc.version & 0xFF, doc.flags, doc.reserved])
            + struct.pack("<II", table_offset, doc.header_word))
    names = _leb128(len(doc.names)) + struct.pack(f"<{len(doc.names)}I", *doc.names)
    return head + spaces + names + _pack_blocks(enc.items, doc.version, max_block_words,
                                                compress)
