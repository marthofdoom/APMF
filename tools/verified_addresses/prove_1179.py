#!/usr/bin/env python3
"""Prove that Skyrim SE 1.6.1179.0 (GOG) is 1.6.1170.0 with moved addresses, for everything our DLLs use.

Added 2026-12-20. The two Address Libraries share their ids, so an id gives an address PAIR. This script
does not trust the pair: it compares what is AT the two addresses in the two executables, and follows every
reference out of them.

1. FUNCTIONS. Every .pdata function of 1.6.1170, and every Address Library id in .text without one, is
   decoded and compared with its 1.6.1179 twin byte by byte. Nothing is masked and forgotten: where the bytes
   may legitimately differ (a rel32 branch, a RIP displacement, an image-relative disp32, a switch-table
   entry) both targets are resolved and must be the SAME PLACE (see corr()). Every other byte, so every
   structure offset, constant, slot number and stack offset, must be equal.
2. POINTERS. Every absolute pointer either image holds (the .reloc table lists them all: vtables, handler
   tables, RTTI locators) must point to the same place in both.
3. RTTI names. Every TypeDescriptor id must name the same class in both.
4. OUR USE. Every AE id the CommonLib fork names, every row of the spec files, and every id, RVA or function
   the native sources mention is looked up in the results of 1-3. An id passes only when it is a function that
   compared equal, a table whose every slot compared equal, a TypeDescriptor with the same name, or a data
   address that at least one equal function (or equal pointer) references at exactly that address in both.
   Hard-coded raw 1.6.1170 RVAs get their 1.6.1179 value from the containing function.

corr(a, b): `a` (1.6.1170) and `b` (1.6.1179) are the same place when the nearest shared id at or below `a`,
moved to 1.6.1179, plus the same distance, gives `b`; or the nearest shared id above, minus the distance; or
both are import slots of the same dll!function; or (read-only data only) the bytes there are the same string or
constant. Each kind is counted apart.

  prove_1179.py --bin-a <1.6.1170 unpacked> --al-a <versionlib-1-6-1170-0.bin> \\
                --bin-b <1.6.1179 exe> --al-b <versionlib-1-6-1179-0.bin> \\
                --fork <CommonLib fork checkout> --native <native dir> [--native ...] \\
                [--spec spec.json ...] [--map-rva 0x... ...] [--report out.txt]

Needs python3 + capstone. Exit 1 when anything our sources use did not compare equal. Reads only; no game bytes are written
anywhere (the report holds addresses, ids and mnemonics). KEEP THIS FILE IDENTICAL in MFO and APMF.
"""
import argparse
import bisect
import collections
import glob
import json
import multiprocessing
import os
import re
import struct
import sys

import capstone
from capstone import x86

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_verified_addresses import Image, load_addrlib, BASE  # noqa: E402

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
md.detail = True
G = {}


class Img(Image):
    def __init__(self, path):
        super().__init__(path)
        d = self.d
        pe = struct.unpack_from('<I', d, 0x3C)[0]
        dirs = pe + 24 + 112
        self.size = struct.unpack_from('<I', d, pe + 24 + 56)[0]
        ex, sz = struct.unpack_from('<II', d, dirs + 3 * 8)
        self.fn = {}          # begin -> end (chained parts are entries of their own)
        for k in range(0, sz, 12):
            b, e, _u = struct.unpack('<III', self.r(ex + k, 12))
            if b:
                self.fn[b] = e
        rl, rs = struct.unpack_from('<II', d, dirs + 5 * 8)
        self.relocs = set()
        p, end = rl, rl + rs
        while p < end:
            page, blk = struct.unpack('<II', self.r(p, 8))
            if not blk:
                break
            for k in range(8, blk, 2):
                w = struct.unpack('<H', self.r(p + k, 2))[0]
                if w >> 12 == 10:
                    self.relocs.add(page + (w & 0xFFF))
            p += blk
        # .text may be split in two sections of that name
        self.texts = [(va, va + max(vs, 0)) for n, va, vs, ro, rs in self.secs if n.startswith('.text')]

    def sec(self, rva):
        for n, va, vs, ro, rs in self.secs:
            if va <= rva < va + max(vs, rs):
                return n
        return None

    def in_text(self, rva):
        return any(lo <= rva < hi for lo, hi in self.texts)

    def bytes_at(self, rva, n):
        try:
            return self.r(rva, n)
        except ValueError:
            return None


def imports(img):
    """{IAT slot rva: 'dll!name'}"""
    d = img.d
    pe = struct.unpack_from('<I', d, 0x3C)[0]
    p = struct.unpack_from('<I', d, pe + 24 + 112 + 8)[0]
    out = {}
    while True:
        ilt, _t, _f, nm, iat = struct.unpack('<5I', img.r(p, 20))
        if not nm:
            return out
        dll = img.r(nm, 64).split(b'\0')[0].decode().lower()
        k = 0
        while True:
            v = img.u64((ilt or iat) + 8 * k)
            if not v:
                break
            out[iat + 8 * k] = '%s!%s' % (dll, '#%d' % (v & 0xFFFF) if v >> 63 else img.r(v + 2, 200).split(b'\0')[0].decode())
            k += 1
        p += 20


def setup(a):
    A, B = Img(a.bin_a), Img(a.bin_b)
    la = load_addrlib(a.al_a, 2, (1, 6, 1170, 0))
    lb = load_addrlib(a.al_b, 2, (1, 6, 1179, 0))
    shared = {i for i in la if i in lb}
    pairs = collections.defaultdict(set)
    for i in shared:
        pairs[la[i]].add(lb[i])
    ia, ib = imports(A), imports(B)
    bn = collections.defaultdict(set)
    for r, nm in ib.items():
        bn[nm].add(r)
    G['iat'] = {r: bn.get(nm, set()) for r, nm in ia.items()}
    G.update(A=A, B=B, la=la, lb=lb, shared=shared, pairs=pairs, keys=sorted(pairs))


def corr(a, b):
    """'id' (exactly a shared id), 'near' (same distance from the nearest shared id), 'content', or None."""
    A, B, pairs, keys = G['A'], G['B'], G['pairs'], G['keys']
    if a in G['iat']:
        return 'import' if b in G['iat'][a] else None
    if a in pairs:
        if b in pairs[a]:
            return 'id'
    else:
        k = bisect.bisect_right(keys, a) - 1
        if k >= 0 and any(q + (a - keys[k]) == b for q in pairs[keys[k]]):
            return 'near'
        if k + 1 < len(keys) and any(q - (keys[k + 1] - a) == b for q in pairs[keys[k + 1]]):
            return 'near'
    sa, sb = A.sec(a), B.sec(b)
    if sa == sb == '.rdata' and a not in pairs:
        x, y = A.bytes_at(a, 64), B.bytes_at(b, 64)
        if x and y:
            if x[:16] == y[:16] and not any((a & ~7) + o in A.relocs for o in (0, 8)):
                return 'content'
            z = x.split(b'\0')[0]
            if len(z) >= 1 and z == y.split(b'\0')[0] and all(32 <= c < 127 or c in (9, 10, 13) for c in z):
                return 'content'
    return None


def tail_table(x, y, pos, n):
    """The rest of a chunk is a switch table the decoder walked into (its use is in another chunk): every
    dword that differs must be an RVA in .text and the same place in both. Any other difference fails."""
    A = G['A']
    for start in range(max(0, pos - 12), pos + 5):
        if x[:start][pos:] != y[:start][pos:]:
            continue
        p = start
        good = 0
        while p < n:
            if p + 4 <= n:
                ta, tb = struct.unpack_from('<I', x, p)[0], struct.unpack_from('<I', y, p)[0]
                if A.in_text(ta) and corr(ta, tb):
                    good += 1
                    p += 4
                    continue
            if x[p] != y[p]:
                break
            p += 1
        else:
            if good:
                return True
    return False


def compare(fa, fb, n):
    """-> (ok, reason, refs) ; refs = [(a_target, b_target, corr kind)]"""
    A, B = G['A'], G['B']
    x, y = A.bytes_at(fa, n), B.bytes_at(fb, n)
    if x is None or y is None:
        return False, 'not file-backed', []
    refs, tables = [], []   # tables: (start offset, kind)
    pos = 0
    lim = n
    size = A.size

    def ref(ta, tb, what):
        k = 'self' if fa <= ta < fa + n and ta - fa == tb - fb else corr(ta, tb)
        refs.append((ta, tb, k))
        return None if k else '%s: 0x%X -> 0x%X, expected the same place' % (what, ta, tb)

    while pos < lim:
        ins = next(md.disasm(x[pos:pos + 16], fa + pos, 1), None)
        if ins is None:
            # not code (data between functions): must be equal outright
            if x[pos:lim] != y[pos:lim] and not tail_table(x, y, pos, lim):
                return False, '+0x%X undecodable and different' % pos, refs
            break
        L = ins.size
        ba, bb = x[pos:pos + L], y[pos:pos + L]
        dlo = dhi = 0
        rip = [o for o in ins.operands if o.type == x86.X86_OP_MEM and o.mem.base == x86.X86_REG_RIP]
        if rip:                      # always a disp32 (capstone reports disp_size 2 behind a 66 prefix)
            dlo, dhi = ins.disp_offset, ins.disp_offset + 4
            da, db = struct.unpack('<i', ba[dlo:dhi])[0], struct.unpack('<i', bb[dlo:dhi])[0]
            if ba[:dlo] == bb[:dlo] and ba[dhi:] == bb[dhi:]:
                e = ref(fa + pos + L + da, fb + pos + L + db, '+0x%X %s rip data' % (pos, ins.mnemonic))
                if e:
                    return False, e, refs
                pos += L
                continue
            return False, '+0x%X: %s %s differs' % (pos, ins.mnemonic, ins.op_str), refs
        if ins.group(capstone.CS_GRP_BRANCH_RELATIVE) and ins.imm_size == 4:
            dlo, dhi = ins.imm_offset, ins.imm_offset + 4
            da, db = struct.unpack('<i', ba[dlo:dhi])[0], struct.unpack('<i', bb[dlo:dhi])[0]
            if ba[:dlo] == bb[:dlo]:
                e = ref(fa + pos + L + da, fb + pos + L + db, '+0x%X %s' % (pos, ins.mnemonic))
                if e:
                    return False, e, refs
                pos += L
                continue
            return False, '+0x%X: %s differs' % (pos, ins.mnemonic), refs
        mem = [o for o in ins.operands if o.type == x86.X86_OP_MEM]
        d4 = bool(mem) and ins.disp_offset and ins.disp_offset + 4 <= L and \
            struct.unpack('<i', ba[ins.disp_offset:ins.disp_offset + 4])[0] == mem[0].mem.disp
        if d4 and 0x1000 <= mem[0].mem.disp < size and mem[0].mem.index:
            # image-relative ([imagebase + index*scale + rva]): a switch table or a static array
            dlo, dhi = ins.disp_offset, ins.disp_offset + 4
            da, db = struct.unpack('<i', ba[dlo:dhi])[0], struct.unpack('<i', bb[dlo:dhi])[0]
            if fa <= da < fa + n and A.in_text(da):
                off = da - fa
                if ba[:dlo] != bb[:dlo] or ba[dhi:] != bb[dhi:] or db - fb != off:
                    return False, '+0x%X: switch table moved inside the function' % pos, refs
                lim = min(lim, off)
                tables.append((off, 'rva32' if mem[0].mem.scale == 4 else 'idx8'))
                pos += L
                continue
        if ba != bb:
            if d4 and ba[:ins.disp_offset] == bb[:ins.disp_offset] and \
                    ba[ins.disp_offset + 4:] == bb[ins.disp_offset + 4:]:
                da = struct.unpack('<i', ba[ins.disp_offset:ins.disp_offset + 4])[0]
                db = struct.unpack('<i', bb[ins.disp_offset:ins.disp_offset + 4])[0]
                if 0x1000 <= da < size and corr(da, db):
                    refs.append((da, db, corr(da, db)))
                    pos += L
                    continue
            if tail_table(x, y, pos, lim):
                break
            return False, '+0x%X: %s %s differs' % (pos, ins.mnemonic, ins.op_str), refs
        pos += L
    # switch tables: every dword is an RVA inside the function (same offset both sides) or equal data
    if tables:
        tables.sort()
        p = tables[0][0]
        while p < n:
            kinds = [k for o, k in tables if o <= p]
            if kinds[-1] == 'rva32' and p + 4 <= n:
                ta, tb = struct.unpack_from('<I', x, p)[0], struct.unpack_from('<I', y, p)[0]
                if fa <= ta < fa + n and ta - fa == tb - fb:
                    p += 4
                    continue
            if x[p] != y[p]:
                return False, '+0x%X: switch table entry differs' % p, refs
            p += 1
    return True, '', refs


def one(job):
    fa, fb, n, nb, ident = job
    if fb is None:
        return fa, None, n, False, 'no 1.6.1179 twin', []
    if nb is not None and nb != n:
        ok, why, refs = False, 'length 0x%X -> 0x%X' % (n, nb), []
    else:
        ok, why, refs = compare(fa, fb, n)
    return fa, fb, n, ok, why, refs


def functions():
    A, B, pairs, keys = G['A'], G['B'], G['pairs'], G['keys']
    jobs = []
    starts = sorted(set(A.fn) | {k for k in keys if A.in_text(k)})
    fns = sorted(A.fn)
    for idx, s in enumerate(starts):
        k = bisect.bisect_right(fns, s) - 1
        if s not in A.fn and k >= 0 and s < A.fn[fns[k]]:
            continue                                   # an id inside a function: covered by that function
        # the twin
        if s in pairs:
            tb = sorted(pairs[s])
            tb = tb[0] if len(tb) == 1 else min(tb)
        else:                                          # no id: same distance from the nearest id either side
            j = bisect.bisect_right(keys, s) - 1
            c = [q + s - keys[j] for q in pairs[keys[j]]] if j >= 0 else []
            if j + 1 < len(keys):
                c += [q - (keys[j + 1] - s) for q in pairs[keys[j + 1]]]
            c = [q for q in c if q in B.fn]
            tb = c[0] if c else None
        if s in A.fn:
            n = A.fn[s] - s
            nb = B.fn[tb] - tb if tb in B.fn else None
        else:                                          # a leaf: up to the next start, padding trimmed
            e = starts[idx + 1] if idx + 1 < len(starts) else s + 16
            e = min(e, s + 0x4000)
            b = A.bytes_at(s, e - s) or b''
            n = len(b.rstrip(b'\xCC')) or 1
            nb = None
        jobs.append((s, tb, n, nb, s in pairs))
    return jobs


# Files whose tables hold a 1.5.97 id column as plain integers.
SE_COLUMNS = ('core/BehaviorTreeCatalog', 'core/ProjectileAim')
# Integers in our sources that happen to be a shared id but are constants.
NOT_IDS = {262144}


def main():
    ap = argparse.ArgumentParser()
    for o in ('--bin-a', '--al-a', '--bin-b', '--al-b', '--fork'):
        ap.add_argument(o, required=True)
    ap.add_argument('--native', action='append', required=True)
    ap.add_argument('--spec', action='append', default=[])
    ap.add_argument('--map-rva', nargs='*', default=[])
    ap.add_argument('--report')
    ap.add_argument('--jobs', type=int, default=8)
    a = ap.parse_args()
    setup(a)
    A, B, la, lb, shared, pairs = (G[k] for k in ('A', 'B', 'la', 'lb', 'shared', 'pairs'))
    out = []

    def say(s):
        print(s)
        out.append(s)

    say('ids: 1.6.1170 %d, 1.6.1179 %d, shared %d' % (len(la), len(lb), len(shared)))

    # ---- 1. functions
    jobs = functions()
    res = {}
    seen_data = collections.Counter()
    kinds = collections.Counter()
    with multiprocessing.Pool(a.jobs) as pool:
        for fa, fb, n, ok, why, refs in pool.imap_unordered(one, jobs, chunksize=200):
            res[fa] = (fb, n, ok, why)
            if ok:
                for ta, tb, k in refs:
                    kinds[k] += 1
                    seen_data[(ta, tb)] += 1
    bad = {f: r for f, r in res.items() if not r[2]}
    say('functions compared: %d (.pdata %d, leaf ids %d); equal %d, NOT equal %d' % (
        len(res), sum(1 for f in res if f in A.fn), sum(1 for f in res if f not in A.fn), len(res) - len(bad), len(bad)))
    say('references followed out of the equal functions: %s' % dict(kinds))

    # ---- 2. pointers
    pk = collections.Counter()
    ptr_bad = {}
    ptr_ok = set()
    keys = G['keys']
    for p in sorted(A.relocs):
        ta = A.u64(p) - BASE
        j = bisect.bisect_right(keys, p) - 1
        cand = set()
        if j >= 0:
            cand |= {q + p - keys[j] for q in pairs[keys[j]]}
        if j + 1 < len(keys):
            cand |= {q - (keys[j + 1] - p) for q in pairs[keys[j + 1]]}
        cand = [q for q in cand if q in B.relocs]
        k = None
        for q in sorted(cand):
            tb = B.u64(q) - BASE
            k = corr(ta, tb)
            if k:
                break
        if k:
            pk[k] += 1
            ptr_ok.add(p)
            seen_data[(ta, tb)] += 1
        else:
            ptr_bad[p] = (ta, [hex(B.u64(q) - BASE) for q in cand])
    say('absolute pointers (.reloc): %d; same place %d %s, NOT %d' % (len(A.relocs), len(ptr_ok), dict(pk), len(ptr_bad)))

    fstarts = sorted(res)

    def owner(rva):
        k = bisect.bisect_right(fstarts, rva) - 1
        if k >= 0 and rva < fstarts[k] + res[fstarts[k]][1]:
            return fstarts[k]
        return None

    byrva = collections.defaultdict(list)
    for i in shared:
        byrva[la[i]].append(i)
    data_ok = {ta for (ta, tb) in seen_data if tb in pairs.get(ta, ())}

    def judge(i):
        """-> (class, ok, detail) for an AE id"""
        if i not in la:
            return 'absent-in-1170', None, 'the id is in neither our 1.6.1170 library nor used there'
        if i not in lb:
            return 'absent-in-1179', False, 'present on 1.6.1170 only'
        ra, rb = la[i], lb[i]
        if A.in_text(ra):
            f = owner(ra)
            if f is None:
                return 'text', False, 'no compared function holds it'
            fb, n, ok, why = res[f]
            if ok and rb - fb == ra - f:
                return 'function', True, ''
            return 'function', False, why or 'moved inside its function'
        if A.sec(ra) != B.sec(rb):
            return 'data', False, 'section differs'
        # a TypeDescriptor?
        x, y = A.bytes_at(ra + 0x10, 200), B.bytes_at(rb + 0x10, 200)
        if x and x.startswith(b'.?A'):
            s = x.split(b'\0')[0] == (y or b'').split(b'\0')[0]
            return 'rtti', s, '' if s else 'names differ'
        if ra in A.relocs:                             # a pointer table: slots up to the next id that starts one
            n = 0
            p = ra
            while p in A.relocs and (p == ra or p not in pairs):
                if p not in ptr_ok:
                    return 'table', False, 'slot %d: 0x%X vs %s' % (n, ptr_bad[p][0], ptr_bad[p][1])
                n += 1
                p += 8
                if A.in_text(A.u64(ra) - BASE) and p in A.relocs and not A.in_text(A.u64(p) - BASE):
                    break                              # the next vtable's RTTI locator
            col = ra - 8
            if col in A.relocs and col not in ptr_ok and A.sec(ra) == '.rdata':
                return 'table', False, 'RTTI locator differs'
            return 'table', True, '%d slots' % n
        if ra in data_ok:
            return 'data (referenced)', True, ''
        return 'data (no equal reference found)', None, ''

    # ---- 4. what we use
    fork_ids = {}
    for p in glob.glob(a.fork + '/include/**/*.h', recursive=True) + glob.glob(a.fork + '/src/**/*.cpp', recursive=True):
        s = re.sub(r'//[^\n]*', '', open(p, errors='replace').read())
        for m in re.finditer(r'(?:RELOCATION_ID|RelocationID|VariantID)\s*[({]\s*(\d+)\s*,\s*(\d+)', s):
            fork_ids.setdefault(int(m.group(2)), os.path.basename(p))
        for m in re.finditer(r'\bREL::ID\s*[({]\s*(\d+)', s):
            fork_ids.setdefault(int(m.group(1)), os.path.basename(p))
    fork_ids.pop(0, None)
    use = {}
    specs = [json.load(open(sp)) for sp in a.spec]
    se_ids = set()                                     # ids our sources use on 1.5.97: the integer scan below also reads those columns
    for d in specs:
        for row in d['rows']:
            for f in ('ids', 'target', 'global'):
                se_ids.add((row.get(f) or {}).get('1.5.97'))
    for d in specs:
        for row in d['rows']:
            for f in ('ids', 'target', 'global'):
                v = (row.get(f) or {}).get('1.6.1170')
                if v:
                    use.setdefault(v, row['seat'])
    native = []
    for nd in a.native:
        for p in sorted(glob.glob(nd + '/**/*', recursive=True)):
            if p.endswith(('.cpp', '.h')) and 'VerifiedAddresses' not in p and 'imgui_impl' not in p:
                native.append((os.path.relpath(p, nd), open(p, errors='replace').read()))
    for name, s in native:
        code = re.sub(r'//[^\n]*|/\*.*?\*/', ' ', s, flags=re.S)
        for m in re.finditer(r'(?:RELOCATION_ID|RelocationID|VariantID|\bID)\b[^\n;(){]{0,40}[({]\s*(\d{4,6})(?:\s*,\s*(\d{4,6}))?', code):
            use.setdefault(int(m.group(2) or m.group(1)), name)
            if m.group(2):
                se_ids.add(int(m.group(1)))
        for m in re.finditer(r'\bk\w*AE\w*\s*[={]+\s*(\d{4,6})\b', code):
            use.setdefault(int(m.group(1)), name)
        for m in re.finditer(r'(?<![\w.])(\d{5,6})(?![\w.])', code):   # id tables ({ 38606, "AiCommand" }): any integer that is an id
            if int(m.group(1)) in shared:
                use.setdefault(int(m.group(1)), name + ' (bare integer)')

    def table(title, ids):
        c = collections.Counter()
        fails = []
        for i in sorted(ids):
            k, ok, why = judge(i)
            c[(k, {True: 'equal', False: 'NOT EQUAL', None: 'undecided'}[ok])] += 1
            if not ok:
                fails.append((i, k, ok, why, ids[i]))
        say('')
        say('%s: %d ids' % (title, len(ids)))
        for (k, v), n in sorted(c.items()):
            say('  %-34s %-10s %d' % (k, v, n))
        return fails

    f1 = table('AE ids our sources and spec rows name', use)
    f2 = table('AE ids the CommonLib fork names', fork_ids)
    named = '\n'.join(s for _, s in native)
    fail = False
    se_only, budget = [], []
    for i, k, ok, why, where in f1:
        if ok is None and where.endswith('(bare integer)'):
            (se_only if i in se_ids or where.startswith(SE_COLUMNS) else budget).append((i, where))
            continue
        say('  OURS  id %d (%s): %s %s  <-- FAIL' % (i, where, k, why))
        fail = True
    say('  integers that are 1.5.97 ids in our sources, not 1.6 ones (no verdict needed): %d' % len(se_only))
    for i, where in budget:
        ok = i in NOT_IDS
        say('  integer %d (%s): %s' % (i, where, 'a plain constant, not an id' if ok else 'UNEXPLAINED  <-- FAIL'))
        fail |= not ok

    # ---- 5. every hooked / read slot our rows name, one by one: the pointer in it must go to the same function
    say('')
    ns = nf = 0
    for d in specs:
        for row in d['rows']:
            if row['kind'] != 'vtable' or '1.6.1170' not in row['ids']:   # (some rows exist on 1.5.97 only)
                continue
            v = la[row['ids']['1.6.1170']]
            w = lb[row['ids']['1.6.1179'] if '1.6.1179' in row['ids'] else row['ids']['1.6.1170']]
            for sl in row.get('slots', []):
                o = int(str(sl), 0) * 8
                ns += 1
                ta, tb = A.u64(v + o) - BASE, B.u64(w + o) - BASE
                f = owner(ta)
                good = v + o in ptr_ok and f is not None and res[f][2] and res[f][0] + ta - f == tb
                if not good:
                    nf += 1
                    say('  SLOT  %s %s: 0x%X -> 0x%X  <-- FAIL' % (row['seat'], sl, ta, tb))
    say('vtable slots our rows name: %d, holding the same (equal) function on both builds: %d' % (ns, ns - nf))
    fail |= nf > 0

    # ---- 6. raw RVAs: every one recorded in spec.json sits in an equal function; every pair our code carries is the mapped one
    def map_rva(v):
        f = owner(v)
        if f is not None:
            return ({res[f][0] + v - f}, 'function') if res[f][2] else (set(), 'function differs')
        return {t2 for (t1, t2) in seen_data if t1 == v}, 'data'
    nr = rf = 0
    for d in specs:
        for row in d.get('raw_rvas', []):
            nr += 1
            to, how = map_rva(int(row['rva'], 0))
            if len(to) != 1:
                rf += 1
                say('  RAW   %s %s: %s  <-- FAIL' % (row['seat'], row['rva'], how))
    say('raw 1.6.1170 RVAs recorded in raw_rvas: %d, inside an equal function: %d' % (nr, nr - rf))
    fail |= rf > 0
    np_ = pf = 0
    src = dict(native)
    for d in specs:
        for row in d.get('raw_pairs_1_6_1179', []):
            np_ += 1
            x, y = int(row['rva'], 0), int(row['rva_1_6_1179'], 0)
            to, how = map_rva(x)
            text = src.get(row['file'], '')
            have = all(re.search(r'0x0*%X\b' % v, text, re.I) for v in (x, y))
            if to != {y} or not have:
                pf += 1
                say('  PAIR  %s 0x%X -> 0x%X: engine says %s, both in %s: %s  <-- FAIL' % (row['source'], x, y, [hex(t) for t in to], row['file'], have))
    say('raw pairs our sources carry (1.6.1170 -> 1.6.1179): %d, each the mapped address and present in its source: %d' % (np_, np_ - pf))
    fail |= pf > 0
    say('')
    for i, k, ok, why, where in f2:
        if k != 'absent-in-1170':
            say('  FORK  id %d (%s) 1170 0x%X 1179 0x%X: %s %s' % (i, where, la.get(i, 0), lb.get(i, 0), k, why))
    say('  (fork ids absent from the 1.6.1170 library, fatal there too: %d)' % sum(1 for x in f2 if x[1] == 'absent-in-1170'))

    # ---- the differing functions / pointers against every number our sources mention, comments included
    say('')
    say('functions that are NOT equal (1.6.1170 rva, ids, 1.6.1179 rva, why):')
    mention = collections.defaultdict(set)
    for name, s in native:
        for m in re.finditer(r'0x(?:14)?0*([0-9A-Fa-f]{5,7})\b|(?<![\w.])(\d{4,6})(?![\w.])', s):
            v = int(m.group(1), 16) if m.group(1) else -int(m.group(2))
            mention[v].add('%s:%d' % (name, s.count('\n', 0, m.start()) + 1))
    hits = 0
    mk = sorted(v for v in mention if v > 0)
    for f in sorted(bad):
        fb, n, ok, why = bad[f]
        ids = sorted(byrva.get(f, []))
        say('  0x%X %s -> %s: %s' % (f, ids, hex(fb) if fb else None, why))
        who = set()
        for v in mk[bisect.bisect_left(mk, f):bisect.bisect_left(mk, f + n)]:
            who |= {'0x%X %s' % (v, w) for w in mention[v]}
        for i in ids:
            who |= {'id %d %s' % (i, w) for w in mention.get(-i, ())}
        if who:
            hits += 1
            say('      MENTIONED: ' + '; '.join(sorted(who)[:6]))
    say('  -> %d of the %d differing functions are mentioned anywhere in our sources (comments included)' % (hits, len(bad)))
    say('')
    say('pointers that do NOT point to the same place (slot, target 1.6.1170, candidates 1.6.1179):')
    for p in sorted(ptr_bad):
        k = bisect.bisect_right(keys, p) - 1
        o = owner(ptr_bad[p][0])
        say('  0x%X (id %s +0x%X) -> 0x%X%s %s' % (p, sorted(byrva.get(keys[k], []))[:2], p - keys[k], ptr_bad[p][0],
                                                   '' if o is None or res[o][2] else ' [differing function]', ptr_bad[p][1]))

    if a.map_rva:
        say('')
        say('raw 1.6.1170 RVAs our code holds -> 1.6.1179:')
        for r in a.map_rva:
            v = int(r, 0)
            f = owner(v)
            if f is not None:
                fb, n, ok, why = res[f]
                say('  0x%X = 0x%X +0x%X %s -> %s  (%s)' % (v, f, v - f, byrva.get(f, ''), hex(fb + v - f), 'function equal' if ok else why))
                fail |= not ok
            else:
                tb = {t2 for (t1, t2) in seen_data if t1 == v}
                say('  0x%X data -> %s  (%d references from equal functions)' % (v, [hex(t) for t in tb], sum(c for (t1, _), c in seen_data.items() if t1 == v)))
                fail |= len(tb) != 1
    say('')
    say('VERDICT: %s' % ('FAIL' if fail else 'PASS: nothing our sources use differs between 1.6.1170.0 and 1.6.1179.0'))
    if a.report:
        open(a.report, 'w').write('\n'.join(out) + '\n')
    sys.exit(1 if fail else 0)


if __name__ == '__main__':
    main()
