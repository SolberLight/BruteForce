"""Synthetic tests for tools/campaign_save.py; no disc or game save needed."""

from pathlib import Path
import sys

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import campaign_save as cs  # noqa: E402
from bfassets.bxml import (Document, Element, StringId, encode_document,  # noqa: E402
                           parse_document, save_checksum)
from bfassets.bxsd import SchemaSet, parse_schema  # noqa: E402
from test_assets import H, TNS, decl, make_tgz, schema_bytes  # noqa: E402

TITLE = "4d53001e"
LEVELS = [  # key, level id hash, zones, primary objective points, order
    ("tutorial", H("lvl-tutorial"), ["tutorial"], [5000], 1),
    ("m01", H("lvl-m01"), ["M01_a", "M01_b"], [2000, 3000], 3),
    ("e01", H("lvl-e01"), ["E01"], [4000], 9),
]
COUNTER = H("counter")
DEFAULT = H("default")


def schema():
    xs = lambda n: (H("xs"), H(n))  # noqa: E731
    d = lambda n: (H("d"), H(n))  # noqa: E731
    local = lambda n: (None, H(n))  # noqa: E731

    def int_flag(name):
        return decl(0x9, name, None, [decl(0xA, DEFAULT, xs("int")),
                                      decl(0xA, cs.VALUE, xs("int"))])

    def bool_flag(name):
        return decl(0x9, name, None, [decl(0xA, DEFAULT, xs("boolean")),
                                      decl(0xA, cs.VALUE, xs("boolean"))])

    record = [int_flag(cs.BEST_SCORE), int_flag(cs.MAX_SCORE),
              decl(0x9, cs.FLAG_GROUP, None, [bool_flag(b) for b in cs.FLAG_BITS])]
    return schema_bytes([
        decl(0x2, H("id-type"), d("stringid")),
        decl(0x9, H("campaign-bf"), None, [
            decl(0x9, cs.LEVEL, None, [
                decl(0xA, cs.LEVEL_ID, local("id-type")),
                decl(0x9, cs.LEVEL_INFO, None, [decl(0xA, cs.LEVEL_ORDER, xs("int"))]),
                decl(0x9, cs.ZONE, None, [decl(0xA, cs.FILE_NAME, xs("string"))]),
                decl(0x9, cs.PRIMARY_OBJECTIVES, None, [decl(0xA, cs.POINTS, xs("int"))]),
            ]),
        ]),
        decl(0x9, H("gameflags-file"), None, [
            decl(0x9, cs.CAMPAIGN, None, [
                int_flag(COUNTER), int_flag(cs.ORDER_FLAG), int_flag(cs.ZONE_FLAG),
                decl(0x9, cs.LEVEL_RECORDS, None,
                     [decl(0x9, h, None, record) for _, h, _, _, _ in LEVELS]),
            ]),
        ]),
    ])


def names_of(element, out):
    out.add(element.name)
    for name, _ in element.attributes:
        out.add(name)
    for c in element.children:
        names_of(c, out)
    return out


def document(root, header_word=0):
    names = tuple(sorted(names_of(root, set())))
    return Document(0x0101, 7, [(0, TNS)], names, root, 0, [], [], 0, header_word)


def flag(name, value):
    return Element(name, [(DEFAULT, value), (cs.VALUE, value)])


def campaign_doc():
    levels = []
    for _, level_hash, zones, points, order in LEVELS:
        children = [Element(cs.LEVEL_INFO, [(cs.LEVEL_ORDER, order)])]
        children += [Element(cs.ZONE, [(cs.FILE_NAME, z)]) for z in zones]
        children += [Element(cs.PRIMARY_OBJECTIVES, [(cs.POINTS, p)]) for p in points]
        levels.append(Element(cs.LEVEL, [(cs.LEVEL_ID, StringId(level_hash))], children))
    # A multiplayer map: a level with no id, skipped by the tool.
    levels.append(Element(cs.LEVEL, [], [Element(cs.LEVEL_INFO, [(cs.LEVEL_ORDER, -1)]),
                                         Element(cs.ZONE, [(cs.FILE_NAME, "mp1")])]))
    return document(Element(H("campaign-bf"), [], levels))


def save_doc(header_word=0x0FF0DF8B):
    records = [Element(h, [], [flag(cs.BEST_SCORE, 0), flag(cs.MAX_SCORE, 0),
                               Element(cs.FLAG_GROUP, [], [flag(b, False) for b in cs.FLAG_BITS])])
               for _, h, _, _, _ in LEVELS]
    campaign = Element(cs.CAMPAIGN, [], [flag(COUNTER, 1), flag(cs.ORDER_FLAG, 1),
                                         flag(cs.ZONE_FLAG, H("tutorial")),
                                         Element(cs.LEVEL_RECORDS, [], records)])
    return document(Element(H("gameflags-file"), [], [campaign]), header_word)


@pytest.fixture
def schemas():
    return SchemaSet([parse_schema(schema())])


@pytest.fixture
def layout(tmp_path, schemas):
    data = tmp_path / "data"
    data.mkdir()
    make_tgz(data / "common.tgz", [
        ("common/schemas/synthetic.xsb", schema()),
        (cs.CAMPAIGN_MEMBER, encode_document(campaign_doc(), schemas)),
    ])
    saves = tmp_path / "saves"
    slot = saves / "UDATA" / TITLE / "11075D0E9547"
    slot.mkdir(parents=True)
    (slot / cs.SAVE_FILE).write_bytes(encode_document(save_doc(), schemas))
    (slot / "SaveMeta.xbx").write_bytes(b"meta")
    other = saves / "UDATA" / TITLE / "11075D0E9548"
    other.mkdir()
    (other / cs.SAVE_FILE).write_bytes(b"not copied")
    (saves / "UDATA" / TITLE / "TitleMeta.xbx").write_bytes(b"title")
    tdata = saves / "TDATA" / TITLE
    tdata.mkdir(parents=True)
    (tdata / "global-gameflags.xmb").write_bytes(b"global")
    return data, saves


def seeded_bytes(out):
    return (out / "UDATA" / TITLE / "11075D0E9547" / cs.SAVE_FILE).read_bytes()


def seeded(out, schemas):
    return parse_document(seeded_bytes(out), schemas)


def test_campaign_levels_in_order_with_keys_and_points():
    levels = cs.campaign_levels(campaign_doc().root)
    assert [(k, z, p, o) for k, _, z, p, o in levels] == [
        ("tutorial", ["tutorial"], 5000, 1), ("m01", ["M01_a", "M01_b"], 5000, 3),
        ("e01", ["E01"], 4000, 9)]


def test_seed_completes_the_levels_before_the_target(layout, tmp_path, schemas, capsys):
    data, saves = layout
    out = tmp_path / "seed"
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(out),
                    "--next", "e01"]) == 0
    assert ("completed tutorial, m01; next is e01 (difficulty 1, start zone E01 (order 9)"
            in capsys.readouterr().out)
    doc = seeded(out, schemas)
    assert start_fields(doc) == (H("E01"), 9)
    assert doc.header_word == save_checksum(seeded_bytes(out))
    records = {k: cs.read_record(doc.root, h) for k, h, _, _, _ in LEVELS}
    assert records == {"tutorial": (5000, 0, 0b010), "m01": (5000, 0, 0b010),
                       "e01": (0, 0, 0)}
    udata = out / "UDATA" / TITLE
    assert sorted(p.name for p in udata.iterdir()) == ["11075D0E9547", "TitleMeta.xbx"]
    assert (udata / "11075D0E9547" / "SaveMeta.xbx").read_bytes() == b"meta"
    assert (out / "TDATA" / TITLE / "global-gameflags.xmb").read_bytes() == b"global"


def test_seed_options(layout, tmp_path, schemas):
    data, saves = layout
    out = tmp_path / "seed"
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(out),
                    "--next", "m01", "--difficulty", "2", "--header-word", "zero",
                    "--set", "campaign/#%08x=7" % COUNTER]) == 0
    doc = seeded(out, schemas)
    assert doc.header_word == 0
    assert cs.read_record(doc.root, LEVELS[0][1]) == (5000, 0, 0b100)
    keep = tmp_path / "keep"
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(keep),
                    "--next", "m01", "--header-word", "keep"]) == 0
    assert seeded(keep, schemas).header_word == 0x0FF0DF8B
    counter = cs.child(cs.child(doc.root, cs.CAMPAIGN, ""), COUNTER, "")
    assert cs.get_flag(counter, "") == 7


def start_fields(doc):
    top = cs.child(doc.root, cs.CAMPAIGN, "")
    return (cs.get_flag(cs.child(top, cs.ZONE_FLAG, ""), "") & 0xFFFFFFFF,
            cs.get_flag(cs.child(top, cs.ORDER_FLAG, ""), ""))


def test_seed_start_zone_options(layout, tmp_path, schemas):
    data, saves = layout
    later = tmp_path / "later"
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(later),
                    "--next", "m01", "--start-zone", "m01_B"]) == 0
    assert start_fields(seeded(later, schemas)) == (H("M01_b"), 3)
    keep = tmp_path / "keep"
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(keep),
                    "--next", "e01", "--start-zone", "keep"]) == 0
    assert start_fields(seeded(keep, schemas)) == (H("tutorial"), 1)


def test_set_start_stores_a_high_hash_as_a_signed_int():
    doc = save_doc()
    zone = next(f"z{i}" for i in range(100) if H(f"z{i}") & 0x80000000)
    cs.set_start(doc.root, zone, 17)
    top = cs.child(doc.root, cs.CAMPAIGN, "")
    assert cs.get_flag(cs.child(top, cs.ZONE_FLAG, ""), "") == H(zone) - (1 << 32)
    assert start_fields(doc) == (H(zone), 17)


def test_complete_level_keeps_a_higher_best_score(schemas):
    doc = save_doc()
    level = LEVELS[1][1]
    cs.complete_level(doc.root, level, 0, 100)
    cs.complete_level(doc.root, level, 2, 50)
    assert cs.read_record(doc.root, level) == (100, 0, 0b101)


@pytest.mark.parametrize("args, message", [
    (["--next", "m99"], "unknown level"),
    (["--next", "m01", "--set", "campaign/#%08x=yes" % COUNTER], "expected int"),
    (["--next", "m01", "--set", "campaign"], "PATH=VALUE"),
    (["--next", "m01", "--slot", "missing"], "holds no"),
    (["--next", "m01", "--start-zone", "E01"], "not a zone of m01"),
])
def test_seed_rejects_bad_input(layout, tmp_path, capsys, args, message):
    data, saves = layout
    out = tmp_path / "seed"
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(out)]
                   + args) == 2
    assert message in capsys.readouterr().err
    assert not out.exists()


def test_seed_refuses_a_non_empty_output(layout, tmp_path, capsys):
    data, saves = layout
    out = tmp_path / "seed"
    out.mkdir()
    (out / "keep").write_text("x")
    assert cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(out),
                    "--next", "m01"]) == 2
    assert "not empty" in capsys.readouterr().err
    assert sorted(p.name for p in out.iterdir()) == ["keep"]


def test_show_prints_records(layout, tmp_path, capsys):
    data, saves = layout
    out = tmp_path / "seed"
    cs.main(["--data", str(data), "seed", "--from", str(saves), "--out", str(out),
             "--next", "m01"])
    capsys.readouterr()
    save = out / "UDATA" / TITLE / "11075D0E9547" / cs.SAVE_FILE
    assert cs.main(["--data", str(data), "show", str(save)]) == 0
    text = capsys.readouterr().out
    expected = save_checksum(save.read_bytes())
    assert f"header word 0x0C: {expected:#010x} (checksum matches)" in text
    lines = text.splitlines()
    table = lines[next(i for i, line in enumerate(lines) if line.startswith("level")) + 1:]
    rows = {line.split()[0]: line.split()[1:] for line in table}
    assert rows == {"tutorial": ["5000", "0", "00000010"], "m01": ["0", "0", "00000000"],
                    "e01": ["0", "0", "00000000"]}
    assert f"campaign/#{COUNTER:08x} = 1" in text
    assert f"campaign/#{cs.ZONE_FLAG:08x} = {H('M01_a')} (zone M01_a)" in text
    kept = tmp_path / "kept.xmb"
    kept.write_bytes(save.read_bytes()[:12] + bytes(4) + save.read_bytes()[16:])
    assert cs.main(["--data", str(data), "show", str(kept)]) == 0
    assert f"0x00000000 (checksum expected {expected:#010x})" in capsys.readouterr().out
