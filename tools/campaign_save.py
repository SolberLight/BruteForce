"""Seed Brute Force campaign saves so a test can start at a chosen level.

Commands:
  levels  List the campaign order from the disc's common/campaign-bf.xmb:
          the level keys this tool accepts and each level's zone bundles.
  show    Print the per-level records and campaign counters in a
          game-written or seeded campaign.xmb.
  seed    Copy one game-written campaign save into a new save root and mark
          the levels before a chosen level as completed, so the game's
          Mission Select should offer it. The output folder can be used as
          BRUTEFORCE_SAVE_ROOT for a single run.

What is known about the save, and what is not, is in docs/FINDINGS.md
("Campaign saves and level records"). In short: campaign.xmb is a BXML
gameflags file with one record per level under campaign/#eee5223a/<level>:
best-score (int), max-score (int) and eight completion bools that the game
packs into a byte (sub_00082C10 reads it, sub_00106D10 writes it at the
end of a mission). Bits 0-2 are set by a completion on difficulty 0, 1 or 2.
Which records the menu needs to unlock a level is not yet confirmed. The
header word at 0x0C of a game-written save is not derived yet; by default it
is copied unchanged.

Everything this tool writes is derived from local game data and saves; keep
its output out of the repository.
"""

import argparse
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

import assets  # noqa: E402
import build  # noqa: E402
from bfassets import FormatError  # noqa: E402
from bfassets.bundle import read_member  # noqa: E402
from bfassets.bxml import StringId, encode_document, parse_document  # noqa: E402
from bfassets.bxsd import SchemaSet  # noqa: E402
from bfassets.names import name_hash  # noqa: E402

H = name_hash
CAMPAIGN_MEMBER = "common/campaign-bf.xmb"
SAVE_FILE = "campaign.xmb"

# campaign-bf.xmb
LEVEL = H("level")
LEVEL_ID = 0x046391FD          # attribute holding the level's id (a stringid)
ZONE = H("zone")
FILE_NAME = H("file-name")
PRIMARY_OBJECTIVES = H("primary-objectives")
POINTS = 0xF71C3E99            # objective score attribute; text name unknown

# The gameflags save. Paths as read by sub_00082C10 (0x82C10).
CAMPAIGN = H("campaign")
LEVEL_RECORDS = 0xEEE5223A     # text name unknown
BEST_SCORE = H("best-score")
MAX_SCORE = H("max-score")
FLAG_GROUP = 0xE9F7A818        # text name unknown
FLAG_BITS = (0xE5F46DD4, 0x128BA530, 0xFD0BBEE7, 0x06002363,
             0x1631122C, 0x1EFFF050, 0x094AD261, 0xE9997F6E)
VALUE = H("value")


def load_schemas(data_dir):
    return SchemaSet(s for _, s in assets.load_schemas(data_dir))


def campaign_levels(campaign_root):
    """[(key, level id hash, [zone file names], primary points)] in order.

    The key is the first zone's file name, lower-cased, before any "_"
    (tutorial, m01, e01, ...). Multiplayer maps have no level id and are
    skipped.
    """
    levels = []
    for node in campaign_root.children:
        if node.name != LEVEL:
            continue
        level_id = dict(node.attributes).get(LEVEL_ID)
        if not isinstance(level_id, StringId):
            continue
        zones = [dict(z.attributes)[FILE_NAME] for z in node.children
                 if z.name == ZONE and FILE_NAME in dict(z.attributes)]
        if not zones:
            raise FormatError(f"level #{level_id.hash:08x} has no zone")
        points = sum(dict(o.attributes).get(POINTS, 0) for o in node.children
                     if o.name == PRIMARY_OBJECTIVES)
        levels.append((zones[0].lower().split("_")[0], level_id.hash, zones, points))
    keys = [key for key, *_ in levels]
    if len(set(keys)) != len(keys):
        raise FormatError(f"campaign level keys are not unique: {keys}")
    return levels


def child(node, name, where):
    for c in node.children:
        if c.name == name:
            return c
    raise FormatError(f"{where}: no #{name:08x} element")


def gameflag(node, where):
    """The 'value' attribute index of a gameflag leaf element."""
    for i, (name, _) in enumerate(node.attributes):
        if name == VALUE:
            return i
    raise FormatError(f"{where}: gameflag without a value attribute")


def get_flag(node, where):
    return node.attributes[gameflag(node, where)][1]


def set_flag(node, value, where):
    i = gameflag(node, where)
    old = node.attributes[i][1]
    if type(old) is not type(value):
        raise FormatError(f"{where}: value {value!r} does not match the type of {old!r}")
    node.attributes[i] = (VALUE, value)


def level_record(save_root, level_hash):
    records = child(child(save_root, CAMPAIGN, "save"), LEVEL_RECORDS, "campaign")
    return child(records, level_hash, f"level records (#{level_hash:08x})")


def read_record(save_root, level_hash):
    record = level_record(save_root, level_hash)
    where = f"level #{level_hash:08x}"
    flags = child(record, FLAG_GROUP, where)
    byte = 0
    for bit, name in enumerate(FLAG_BITS):
        if get_flag(child(flags, name, where), where):
            byte |= 1 << bit
    return (get_flag(child(record, BEST_SCORE, where), where),
            get_flag(child(record, MAX_SCORE, where), where), byte)


def complete_level(save_root, level_hash, difficulty, score):
    """Record a completion as sub_00106D10 would: keep the higher best score
    and set the completion bit for the difficulty (0, 1 or 2)."""
    record = level_record(save_root, level_hash)
    where = f"level #{level_hash:08x}"
    best = child(record, BEST_SCORE, where)
    set_flag(best, max(get_flag(best, where), score), where)
    flags = child(record, FLAG_GROUP, where)
    set_flag(child(flags, FLAG_BITS[difficulty], where), True, where)


def parse_path(text):
    """'campaign/#f8ea029f' -> hashes; '#xxxxxxxx' is a raw hash."""
    out = []
    for part in text.strip("/").split("/"):
        out.append(int(part[1:], 16) if part.startswith("#") else H(part))
    return out


def parse_value(text, old):
    if isinstance(old, bool):
        if text.lower() not in ("0", "1", "true", "false"):
            raise FormatError(f"expected a boolean, got {text!r}")
        return text.lower() in ("1", "true")
    kind = int if isinstance(old, int) else float if isinstance(old, float) else None
    if kind is None:
        raise FormatError(f"cannot set a {type(old).__name__} gameflag")
    try:
        return kind(text, 0) if kind is int else kind(text)
    except ValueError:
        raise FormatError(f"expected {kind.__name__}, got {text!r}") from None


def apply_set(save_root, assignment):
    path_text, sep, value_text = assignment.partition("=")
    if not sep:
        raise FormatError(f"--set needs PATH=VALUE, got {assignment!r}")
    node = save_root
    for name in parse_path(path_text):
        node = child(node, name, path_text)
    set_flag(node, parse_value(value_text, get_flag(node, path_text)), path_text)


def default_saves():
    return build.data_paths(build.data_dir())["saves"]


def find_slot(udata, slot):
    if slot:
        path = udata / slot
        if not (path / SAVE_FILE).is_file():
            raise FormatError(f"{path} holds no {SAVE_FILE}")
        return path
    slots = sorted(p for p in udata.iterdir() if (p / SAVE_FILE).is_file())
    if not slots:
        raise FormatError(f"no campaign save under {udata}; start a campaign once first")
    return slots[0]


def cmd_levels(args):
    campaign = parse_document(read_member(args.data / "common.tgz", CAMPAIGN_MEMBER),
                              load_schemas(args.data))
    for index, (key, level_hash, zones, points) in enumerate(campaign_levels(campaign.root)):
        print(f"{index:2}  {key:<9} #{level_hash:08x}  {points:6}  {' '.join(zones)}")
    return 0


def cmd_show(args):
    schemas = load_schemas(args.data)
    campaign = parse_document(read_member(args.data / "common.tgz", CAMPAIGN_MEMBER), schemas)
    save = parse_document(args.save.read_bytes(), schemas)
    print(f"header word 0x0C: {save.header_word:#010x}")
    top = child(save.root, CAMPAIGN, "save")
    for node in top.children:
        if any(name == VALUE for name, _ in node.attributes):
            print(f"campaign/#{node.name:08x} = {get_flag(node, 'campaign')}")
    print("level      best-score  max-score  flags")
    for key, level_hash, _, _ in campaign_levels(campaign.root):
        best, most, byte = read_record(save.root, level_hash)
        print(f"{key:<9} {best:11} {most:10}  {byte:08b}")
    return 0


def cmd_seed(args):
    schemas = load_schemas(args.data)
    campaign = parse_document(read_member(args.data / "common.tgz", CAMPAIGN_MEMBER), schemas)
    levels = campaign_levels(campaign.root)
    keys = [key for key, *_ in levels]
    if args.next not in keys:
        raise FormatError(f"unknown level {args.next!r}; choose one of {', '.join(keys)}")
    source = Path(args.source)
    udata, tdata = source / "UDATA" / build.TITLE_ID, source / "TDATA" / build.TITLE_ID
    slot = find_slot(udata, args.slot)
    out = Path(args.out)
    if out.exists() and any(out.iterdir()):
        raise FormatError(f"{out} is not empty")

    save = parse_document((slot / SAVE_FILE).read_bytes(), schemas)
    done = keys[:keys.index(args.next)]
    for key, level_hash, _, points in levels:
        if key in done:
            complete_level(save.root, level_hash, args.difficulty, max(points, 1))
    for assignment in args.set or ():
        apply_set(save.root, assignment)
    if args.header_word == "zero":
        save.header_word = 0
    encoded = encode_document(save, schemas)
    if parse_document(encoded, schemas).root != save.root:
        raise FormatError("the seeded save does not decode to the edited tree")

    # The title files and the one slot; other slots stay behind, so the
    # game's load list holds only this save.
    out_udata = out / "UDATA" / build.TITLE_ID
    out_udata.mkdir(parents=True, exist_ok=True)
    for item in udata.iterdir():
        if item.is_file():
            shutil.copy2(item, out_udata / item.name)
    shutil.copytree(slot, out_udata / slot.name)
    (out_udata / slot.name / SAVE_FILE).write_bytes(encoded)
    if tdata.is_dir():
        shutil.copytree(tdata, out / "TDATA" / build.TITLE_ID)
    print(f"seeded {slot.name}: completed {', '.join(done) or 'nothing'}; "
          f"next is {args.next} (difficulty {args.difficulty}, "
          f"header word {save.header_word:#010x})")
    print(f"save root: {out}")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--data", type=Path, default=assets.DEFAULT_DATA,
                        help="directory holding the disc's data\\*.tgz bundles")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("levels", help="list the campaign levels and their zones")
    show = sub.add_parser("show", help="print the level records of a campaign.xmb")
    show.add_argument("save", type=Path)
    seed = sub.add_parser("seed", help="write a save root that starts at a chosen level")
    seed.add_argument("--next", required=True, metavar="LEVEL",
                      help="the level to make the next one; every earlier level is completed")
    seed.add_argument("--out", required=True, type=Path, help="new or empty save root")
    seed.add_argument("--from", dest="source", type=Path, default=None,
                      help="save root holding a game-written campaign save "
                           "(default: the data folder's saves)")
    seed.add_argument("--slot", help="save folder name under UDATA (default: the first)")
    seed.add_argument("--difficulty", type=int, choices=(0, 1, 2), default=1,
                      help="difficulty code whose completion bit is set (default 1)")
    seed.add_argument("--header-word", choices=("keep", "zero"), default="keep",
                      help="the unexplained header word at 0x0C (default: keep)")
    seed.add_argument("--set", action="append", metavar="PATH=VALUE",
                      help="also set a gameflag, for example campaign/#f8ea029f=3")
    args = parser.parse_args(argv)
    if args.command == "seed" and args.source is None:
        args.source = default_saves()
    try:
        return {"levels": cmd_levels, "show": cmd_show, "seed": cmd_seed}[args.command](args)
    except (FormatError, FileNotFoundError, KeyError, build.BuildError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
