#!/usr/bin/env python3
"""Which combat items ask Harbinger's ch.17 deny when the combat AI picks one?

The combat AI picks an item for a hand from its CombatInventoryItem objects. Each candidate is asked
`CheckShouldEquip` (vtable slot 0x0F), and a NO there is the only answer that keeps the item out of the plan.
A class whose slot 0x0F no Harbinger seat answers is a road on which a denied item is still chosen, and only the
equip sink refuses it, again and again (field 2026-12-22: a denied staff, 399 refusals, a follower who stood still).

This walks the RTTI of each executable, lists every CONCRETE class that derives from CombatInventoryItem and
checks it against the one table in Docs/HOOK-SITE-COVERAGE.md ("Combat item roads"). It FAILS (exit 1) when
  - a concrete class matches no table row, or more than one, or a row's class count is not what the executable has;
  - a row names a seat file whose registration list (SEAT_LIST below) does not hold that class's vtable symbol
    exactly once, or that list holds a symbol twice or a symbol of no class;
  - a row says it asks ch.17 and the seat's registered thunk does not call the reader;
  - a registered vtable has no VerifiedAddresses.h row on that runtime, or the row's address is not the vtable the
    RTTI walk found (the seat then refuses itself there, so the deny is absent on that runtime: printed).

  python3 tools/item_road_census.py --bin 1.6.1170=<exe> --bin 1.5.97=<exe> --bin 1.7.104=<exe> --bin 1.6.1179=<exe> \\
      [--list]      print every class with its vtable and its slot 0x0F function

Needs the executables (gitignored, see Docs/VERIFIED-ADDRESSES.md), so CI does not run it: run it by hand when a
seat's vtable list, the table or the supported runtimes change. Python 3 and nothing else.
"""
import argparse
import pathlib
import re
import struct
import sys

BASE = 0x140000000
ROOT = pathlib.Path(__file__).resolve().parent.parent
DOC = ROOT / 'Docs' / 'HOOK-SITE-COVERAGE.md'
CORE = ROOT / 'native' / 'core'
BEGIN, END = '<!-- ITEM-ROADS BEGIN (read by tools/item_road_census.py) -->', '<!-- ITEM-ROADS END -->'
BASE_CLASS = '.?AVCombatInventoryItem@@'
NAME = re.compile(rb'\.\?AV[\x21-\x7e]{1,200}\0')
SLOT = 0x0F
# The base class's pure slots. All three hold _purecall on every build, which is how the abstract classes are told.
PURE_SLOTS = (0x02, 0x0B, 0x0D)
NSLOTS = 0x13


class Image:
    """The file mapped at its RVAs."""

    def __init__(self, path):
        d = open(path, 'rb').read()
        pe = struct.unpack_from('<I', d, 0x3C)[0]
        nsec, optsz = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
        size = struct.unpack_from('<I', d, pe + 24 + 56)[0]
        m = bytearray(size)
        self.sec = {}
        for i in range(nsec):
            h = pe + 24 + optsz + 40 * i
            name = d[h:h + 8].rstrip(b'\0').decode('latin1')
            vs, va, rs, ro = struct.unpack_from('<4I', d, h + 8)
            n = min(rs, max(0, size - va))
            m[va:va + n] = d[ro:ro + n]
            self.sec.setdefault(name, (va, va + max(vs, rs)))
        self.m = bytes(m[:size])

    def u32(self, r):
        return struct.unpack_from('<I', self.m, r)[0]

    def u64(self, r):
        return struct.unpack_from('<Q', self.m, r)[0]


def item_classes(img):
    """{class name: (vtable rva, [slot rvas])} for every primary vtable of a CombatInventoryItem subclass, the base too."""
    names = {m.start() - 0x10: m.group()[:-1].decode('latin1') for m in NAME.finditer(img.m)}
    lo, hi = img.sec['.rdata']
    hi = min(hi, len(img.m))
    cols = {}
    for r in range(lo, hi - 24, 4):
        sig, off, _cd, td, chd, me = struct.unpack_from('<6I', img.m, r)
        if sig != 1 or me != r or td not in names or off != 0:
            continue
        n, arr = img.u32(chd + 8), img.u32(chd + 12)
        bases = [names.get(img.u32(img.u32(arr + 4 * i))) for i in range(n)]
        if BASE_CLASS in bases:
            cols[BASE + r] = names[td]
    out = {}
    for r in range(lo, hi - 8, 8):
        q = img.u64(r)
        if q in cols:
            vt = r + 8
            slots = [img.u64(vt + 8 * i) - BASE for i in range(NSLOTS)]
            if cols[q] in out:
                sys.exit('two primary vtables for %s' % cols[q])
            out[cols[q]] = (vt, slots)
    return out


def split_abstract(classes):
    pure = {classes[BASE_CLASS][1][i] for i in PURE_SLOTS}
    if len(pure) != 1:
        sys.exit('the base class pure slots do not share one function: %s' % sorted(map(hex, pure)))
    pure = pure.pop()
    concrete = {n: v for n, v in classes.items() if pure not in v[1]}
    return concrete, sorted(set(classes) - set(concrete))


def kind_of(name):
    """(kind, caster) -- `Staff`, `Offensive` for the templates; `Melee`, '' for the plain classes."""
    m = re.fullmatch(r'\.\?AV\?\$CombatInventoryItemMagicT@VCombatInventoryItem(\w+)@@VCombatMagicCaster(\w+)@@@@', name)
    if m:
        return m.group(1), m.group(2)
    m = re.fullmatch(r'\.\?AVCombatInventoryItem(\w+)@@', name)
    return (m.group(1), '') if m else (name, '')


def symbol_of(kind, caster):
    if caster:
        return 'VTABLE_CombatInventoryItemMagicT_CombatInventoryItem%s_CombatMagicCaster%s_[0]' % (kind, caster)
    return 'VTABLE_CombatInventoryItem%s[0]' % kind


def row_label(kind, caster):
    """The VerifiedAddresses.h label (tools/verified_addresses/spec.json `seat`)."""
    return 'CombatInventoryItemMagicT.%s%s' % (kind, caster) if caster else 'CombatInventoryItem%s' % kind


def read_table():
    text = DOC.read_text(encoding='utf-8')
    if BEGIN not in text or END not in text:
        sys.exit('%s has no combat item roads table' % DOC)
    rows = {}
    for line in text.split(BEGIN, 1)[1].split(END, 1)[0].splitlines():
        cells = [c.strip() for c in line.strip().strip('|').split('|')]
        if not line.strip().startswith('|') or len(cells) < 5 or cells[0] == 'Item class' or set(cells[0]) <= set('-:'):
            continue
        if cells[0] in rows:
            sys.exit('two table rows for %s' % cells[0])
        seat = re.search(r'`(\w+\.cpp)`', cells[2])
        rows[cells[0]] = {'count': int(cells[1]), 'seat': seat.group(1) if seat else None, 'asks': cells[3].lower() == 'yes'}
    return rows


def code(path):
    """The file without comments (a symbol named in a comment is not a registration)."""
    s = path.read_text(encoding='utf-8')
    return re.sub(r'//[^\n]*|/\*.*?\*/', '', s, flags=re.S)   # whichever opens first (a `core/*.cpp` in a line comment)


def verified_rows():
    text = (ROOT / 'native' / 'VerifiedAddresses.h').read_text(encoding='utf-8')
    out = {}
    for m in re.finditer(r'kRows_(\d+)_(\d+)_(\d+)\[\] = \{(.*?)\n\t\};', text, re.S):
        rows = dict((lab, int(rva, 16)) for rva, lab in
                    re.findall(r'\{ \d+, (0x[0-9A-F]+), 0x0, 0, \{[^}]*\}, "([^"]+)" \}', m.group(4)))
        out['.'.join(m.group(1, 2, 3))] = rows
    return out


def body_of(src, signature):
    """The text of the function whose definition starts with `signature` (brace matching)."""
    i = src.find(signature)
    if i < 0:
        return ''
    i = src.index('{', i)
    depth = 0
    for j in range(i, len(src)):
        depth += {'{': 1, '}': -1}.get(src[j], 0)
        if depth == 0:
            return src[i:j + 1]
    return ''


# The array each seat file installs from. A symbol anywhere else in the file is not a registration (APMF-B347).
SEAT_LIST = {'EquipGate.cpp': 'const REL::VariantID kVtables[]', 'HandBlock.cpp': 'constexpr ClassSpec kClasses[]',
             'PotionAllowance.cpp': 'REL::VariantID kVtables[]'}


def registered(seat):
    """{vtable symbol: how often it stands in the seat file's registration list}"""
    body = body_of(code(CORE / seat), SEAT_LIST[seat])
    out = {}
    for s in re.findall(r'VTABLE_\w+\[\d+\]', body):
        out[s] = out.get(s, 0) + 1
    return out


def reader_calls():
    """{seat file: does the thunk it registers reach the ch.17 reader?}"""
    hb, eg = code(CORE / 'HandBlock.cpp'), code(CORE / 'EquipGate.cpp')
    hand = ('write_vfunc(kCheckShouldEquip, &CheckShouldEquipThunk)' in hb and
            'AfterHandBlock(' in body_of(hb, 'bool CheckShouldEquipThunk(') and
            'DeclaredSetAnswer(' in body_of(hb, 'bool AfterHandBlock('))
    gate = ('InstallOnVtables(kVtables, kCheckShouldEquip, &EquipGateThunk' in eg and
            'handblock::SelectionDenied(' in body_of(eg, 'bool EquipGateThunk(') and
            'DeclaredSetAnswer(' in body_of(hb, 'bool SelectionDenied('))
    return {'HandBlock.cpp': hand, 'EquipGate.cpp': gate}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--bin', action='append', required=True, metavar='RUNTIME=EXE')
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()

    table, verified, asks, errors = read_table(), verified_rows(), reader_calls(), []
    seats = {r['seat']: registered(r['seat']) for r in table.values() if r['seat']}
    for seat, syms in seats.items():
        if not syms:
            errors.append('%s: its registration list (%s) was not found' % (seat, SEAT_LIST[seat]))
        for s, n in syms.items():
            if n != 1:
                errors.append('%s: its registration list holds RE::%s %d times' % (seat, s, n))
    for item, r in table.items():
        if r['asks'] and not asks.get(r['seat']):
            errors.append('table: %s says it asks ch.17, but the thunk %s registers does not call the reader' % (item, r['seat']))

    left = {seat: set(syms) for seat, syms in seats.items()}   # symbols no class of any executable used
    for spec in a.bin:
        rt, exe = spec.split('=', 1)
        concrete, abstract = split_abstract(item_classes(Image(exe)))
        rows, count, absent = verified.get(rt), {}, []
        if rows is None:
            errors.append('%s: VerifiedAddresses.h has no table for it: every seat refuses there' % rt)
            rows = {}
        print('== %s: %d concrete combat item classes (%d abstract)' % (rt, len(concrete), len(abstract)))
        for name, (vt, slots) in sorted(concrete.items(), key=lambda kv: kind_of(kv[0])):
            kind, caster = kind_of(name)
            count[kind] = count.get(kind, 0) + 1
            row = table.get(kind)
            state = 'NO TABLE ROW'
            if row is None:
                errors.append('%s: %s (vtable 0x%X) has no row in the combat item roads table' % (rt, name, vt))
            elif row['seat'] is None:
                state = 'no seat'
            else:
                state = 'seat %s, asks ch.17: %s' % (row['seat'], 'yes' if row['asks'] else 'no')
                left[row['seat']].discard(symbol_of(kind, caster))
                if symbol_of(kind, caster) not in seats[row['seat']]:
                    errors.append('%s: %s does not register RE::%s' % (rt, row['seat'], symbol_of(kind, caster)))
                have = rows.get(row_label(kind, caster))
                if have != vt:
                    state = 'SEAT REFUSED HERE'
                    absent.append(kind + caster)
                    errors.append('%s: %s: VerifiedAddresses.h %s, the RTTI walk found the vtable at 0x%X' %
                                  (rt, row_label(kind, caster), 'has no row' if have is None else 'says 0x%X' % have, vt))
            if a.list:
                print('  0x%07X  0x0F=0x%06X  %-28s %s' % (vt, slots[SLOT], kind + ('<' + caster + '>' if caster else ''), state))
        for kind, row in table.items():
            n = count.get(kind, 0)
            print('  %-15s x%-3d %-22s asks ch.17: %s' % (kind, n, row['seat'] or 'no seat', 'yes' if row['asks'] else 'no'))
            if n != row['count']:
                errors.append('%s: the table says %d %s classes, the executable has %d' % (rt, row['count'], kind, n))
        print('  seats refused on this runtime: %s' % (', '.join(absent) if absent else 'none'))

    for seat, syms in left.items():
        for s in sorted(syms):
            errors.append('%s: its registration list holds RE::%s, which is no concrete combat item class of its rows' % (seat, s))

    for e in errors:
        print('FAIL ' + e)
    print('item_road_census: %s' % ('FAIL (%d)' % len(errors) if errors else 'PASS'))
    return 1 if errors else 0


if __name__ == '__main__':
    sys.exit(main())
