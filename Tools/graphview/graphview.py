#!/usr/bin/env python3
"""graphview: turn AgentGraphExport Markdown graph exports into one self-contained HTML viewer.

Usage:
    py -3 graphview.py <input.md|dir> [-o out.html|outdir] [--title T]
    py -3 graphview.py --selftest

The grammar parsed here is derived from the plugin's emitter, see README.md for file:line references.
Python 3, standard library only.
"""
import argparse
import html
import json
import os
import re
import sys
import zlib

sys.setrecursionlimit(20000)
HERE = os.path.dirname(os.path.abspath(__file__))

# --------------------------------------------------------------------------------------
# Text scanning helpers. Everything works on a per-string "mask": for each char its bracket
# depth and whether it sits inside a quote, so top-level searches are cheap and safe.
# --------------------------------------------------------------------------------------


def _quote_open(s, i):
    """A single quote opens a quoted run only in positions where the exporter prints one ('Name')."""
    prev = s[i - 1] if i > 0 else ' '
    if prev not in ' (,=[{':
        return False
    j = s.find("'", i + 1)
    if j < 0:
        return False
    nxt = s[j + 1] if j + 1 < len(s) else ' '
    return nxt in " ,)(]}.=|:"


def mask(s):
    n = len(s)
    depth = [0] * n
    quoted = [False] * n
    d = 0
    i = 0
    inq = None
    while i < n:
        c = s[i]
        if inq:
            quoted[i] = True
            depth[i] = d
            if c == '\\' and inq == '"' and i + 1 < n:
                quoted[i + 1] = True
                depth[i + 1] = d
                i += 2
                continue
            if c == inq:
                inq = None
            i += 1
            continue
        if c == '"' or (c == "'" and _quote_open(s, i)):
            inq = c
            quoted[i] = True
            depth[i] = d
        elif c in '([{':
            depth[i] = d
            d += 1
        elif c in ')]}':
            d = max(0, d - 1)
            depth[i] = d
        else:
            depth[i] = d
        i += 1
    return depth, quoted


def split_top(s, sep, dq=None):
    """Split on a (possibly multi char) separator that sits at bracket depth 0 outside quotes."""
    d, q = dq or mask(s)
    parts = []
    last = 0
    i = 0
    n = len(s)
    L = len(sep)
    while i < n:
        if d[i] == 0 and not q[i] and s.startswith(sep, i):
            parts.append(s[last:i])
            i += L
            last = i
        else:
            i += 1
    parts.append(s[last:])
    return parts


def top_positions(s, ch, dq=None):
    d, q = dq or mask(s)
    return [i for i, c in enumerate(s) if c == ch and d[i] == 0 and not q[i]]


def find_top_eq(s, dq=None):
    """First top level '=' that is an assignment (not <=, >=, ==, !=)."""
    d, q = dq or mask(s)
    n = len(s)
    for i, c in enumerate(s):
        if c == '=' and d[i] == 0 and not q[i]:
            if i > 0 and s[i - 1] in '<>!=':
                continue
            if i + 1 < n and s[i + 1] == '=':
                continue
            return i
    return -1


def match_close(s, start, dq=None):
    """Index of the bracket closing the one at `start`, or -1."""
    d, q = dq or mask(s)
    for j in range(start + 1, len(s)):
        if s[j] in ')]}' and not q[j] and d[j] == d[start]:
            return j
    return -1


def top_groups(s, dq=None):
    d, q = dq or mask(s)
    groups = []
    i = 0
    n = len(s)
    while i < n:
        if s[i] == '(' and d[i] == 0 and not q[i]:
            j = match_close(s, i, (d, q))
            if j < 0:
                break
            groups.append((i, j))
            i = j + 1
        else:
            i += 1
    return groups


# --------------------------------------------------------------------------------------
# Pin types
# --------------------------------------------------------------------------------------

NUM_RE = re.compile(r'^-?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?f?$')
VECNUM_RE = re.compile(r'^-?[\d.]+(?:\s*,\s*-?[\d.]+){1,3}$')
REF_RE = re.compile(r'^([nt]\d+)(\..+)?$', re.S)
BOOL_LITS = {'true', 'false', 'True', 'False'}
STRONG_EXCLUDE = (None, 'any', 'num')

SYNONYM = {
    'double': 'real', 'float': 'real', 'real': 'real', 'int': 'int', 'int32': 'int', 'int64': 'int', 'byte': 'int',
    'bool': 'bool', 'boolean': 'bool', 'vector': 'vec', 'vector2d': 'vec', 'rotator': 'rot', 'quat': 'quat',
    'transform': 'xf', 'name': 'name', 'string': 'str', 'text': 'str', 'object': 'obj', 'class': 'obj',
    'rigelementkey': 'key', 'linearcolor': 'vec', 'color': 'vec',
}


def type_from_decl(decl):
    """Pin type from a `_summary.md` variable type such as 'double', 'Vector', 'E_Foo', 'Array<int>'."""
    d = decl.strip()
    if d.startswith(('Array<', 'Set<', 'Map<')):
        return 'any'
    low = d.lower()
    if low in SYNONYM:
        return SYNONYM[low]
    if d.startswith('E_') or d.startswith('E') and d[1:2].isupper() and low not in SYNONYM and False:
        return 'enum'
    if d.startswith('E_'):
        return 'enum'
    if d and (d[0].isupper() or d.endswith('_C')):
        return 'obj'
    return 'any'


def lit_type(text):
    """Pin type guessed from the shape of a literal."""
    t = text.strip()
    if t in BOOL_LITS:
        return 'bool'
    if NUM_RE.match(t):
        return 'num'
    if VECNUM_RE.match(t):
        return 'vec' if t.count(',') == 2 else ('quat' if t.count(',') == 3 else 'any')
    if len(t) >= 2 and t[0] == '"' and t[-1] == '"':
        return 'name'
    if t.startswith('(') and t.endswith(')'):
        keys = set(re.findall(r'(?:^|[(,])\s*([A-Za-z_][\w ]*)=', t))
        if {'Pitch', 'Yaw', 'Roll'} <= keys and 'X' not in keys:
            return 'rot'
        if {'X', 'Y', 'Z', 'W'} <= keys and 'Rotation' not in keys:
            return 'quat'
        if {'X', 'Y', 'Z'} <= keys and 'Rotation' not in keys:
            return 'vec'
        if 'Rotation' in keys and 'Translation' in keys:
            return 'xf'
        if 'Type' in keys and 'Name' in keys:
            return 'key'
        return 'any'
    if t == 'None':
        return 'obj'
    if re.match(r'^[A-Za-z_][\w]*$', t):
        return 'enum'
    return 'any'


def fmt_value(text):
    """Short display text for a literal (full text is kept separately)."""
    t = text.strip()
    m = re.match(r'^\(Type=(\w+),\s*Name="?([^")]*)"?\)$', t)
    if m:
        return '%s · %s' % (m.group(1), m.group(2))
    m = re.match(r'^\(X=([^,]+),\s*Y=([^,]+),\s*Z=([^,)]+)\)$', t)
    if m:
        return '%s, %s, %s' % m.groups()
    if len(t) >= 2 and t[0] == '"' and t[-1] == '"':
        return t[1:-1]
    return t


def K(ins=(), outs=(), tmpl=None, dflt=None, out_type=None):
    return {'in': list(ins), 'out': list(outs), 'tmpl': tmpl, 'dflt': dflt, 'out_type': out_type}


_TM = ['A', 'B', 'Result']
# Known node signatures (verified Control Rig names, see the vault note unreal-control-rig-node-adlari.md).
KNOWN = {
    'Forwards Solve': K(outs=[('Execute', 'exec')]),
    'Get Transform': K([('Item', 'key'), ('Space', 'enum'), ('Initial', 'bool')], [('Transform', 'xf')]),
    'Set Transform': K([('Item', 'key'), ('Space', 'enum'), ('Initial', 'bool'), ('Value', 'xf'),
                        ('Weight', 'real'), ('Propagate to Children', 'bool')]),
    'Break': K([('Struct', 'any')], [('Translation', 'vec'), ('Rotation', 'quat'), ('Scale3D', 'vec')]),
    'Break Transform': K([('Struct', 'xf')], [('Translation', 'vec'), ('Rotation', 'quat'), ('Scale3D', 'vec')]),
    'Transform Location': K([('Transform', 'xf'), ('Location', 'vec')], [('Result', 'vec')]),
    'Rotate Vector': K([('Transform', 'xf'), ('Vector', 'vec')], [('Result', 'vec')]),
    'Angle Between': K([('A', 'vec'), ('B', 'vec')], [('Result', 'real')]),
    'Degrees': K([('Value', 'real')], [('Result', 'real')]),
    'Radians': K([('Value', 'real')], [('Result', 'real')]),
    'Unit': K([('Value', 'any')], [('Result', 'any')], tmpl=['Value', 'Result'], dflt='vec'),
    'Length': K([('Value', 'vec')], [('Result', 'real')]),
    'From Two Vectors': K([('A', 'vec'), ('B', 'vec')], [('Result', 'quat')]),
    'Subtract': K([('A', 'any'), ('B', 'any')], [('Result', 'any')], tmpl=_TM),
    'Add': K([('A', 'any'), ('B', 'any')], [('Result', 'any')], tmpl=_TM),
    'Multiply': K([('A', 'any'), ('B', 'any')], [('Result', 'any')], tmpl=_TM),
    'Divide': K([('A', 'any'), ('B', 'any')], [('Result', 'any')], tmpl=_TM),
    'Maximum': K([('A', 'any'), ('B', 'any')], [('Result', 'any')], tmpl=_TM, dflt='real'),
    'Minimum': K([('A', 'any'), ('B', 'any')], [('Result', 'any')], tmpl=_TM, dflt='real'),
    'Clamp': K([('Value', 'any'), ('Minimum', 'any'), ('Maximum', 'any')], [('Result', 'any')],
               tmpl=['Value', 'Minimum', 'Maximum', 'Result'], dflt='real'),
    'Branch': K([('Condition', 'bool')]),
    'Less': K([('A', 'any'), ('B', 'any')], [('Result', 'bool')], tmpl=['A', 'B']),
    'Greater': K([('A', 'any'), ('B', 'any')], [('Result', 'bool')], tmpl=['A', 'B']),
    'If': K([('Condition', 'bool'), ('True', 'any'), ('False', 'any')], [('Result', 'any')], tmpl=['True', 'False', 'Result']),
}
OPS = {
    'AND': ('bool', 'bool'), 'OR': ('bool', 'bool'), 'XOR': ('bool', 'bool'), 'NAND': ('bool', 'bool'), 'NOR': ('bool', 'bool'),
    '<': ('cmp', 'bool'), '<=': ('cmp', 'bool'), '>': ('cmp', 'bool'), '>=': ('cmp', 'bool'),
    '==': ('cmp', 'bool'), '!=': ('cmp', 'bool'), '+': ('arith', None), '-': ('arith', None),
    '*': ('arith', None), '/': ('arith', None), '%': ('arith', None),
}
OP_RE = re.compile(r'(?<=\s)(AND|OR|XOR|NAND|NOR|<=|>=|==|!=|<|>|\+|-|\*|/|%)(?=\s)')
POSE_ARG_RE = re.compile(r'(Pose|Poses \d+|Source)$', re.I)
POSE_HEAD_RE = re.compile(r"^(Use cached pose\b|Input Pose\b|Slot\b|StateMachine\[|LinkedAnimLayer\[)|\bPose$")
CIRCLED = '①②③④⑤⑥⑦⑧⑨⑩⑪⑫⑬⑭⑮⑯⑰⑱⑲⑳'
KEY_RE = re.compile(r'^[A-Za-z0-9_ ]{1,40}$')
PRIMITIVE_KEYSETS = [{'X', 'Y', 'Z'}, {'X', 'Y', 'Z', 'W'}, {'Pitch', 'Yaw', 'Roll'}, {'R', 'G', 'B', 'A'}, {'R', 'G', 'B'},
                     {'Rotation', 'Translation', 'Scale3D'}, {'Type', 'Name'}, {'Min', 'Max'}]


def known_for(title):
    t = title.strip()
    if t in KNOWN:
        return KNOWN[t]
    base = re.sub(r'\s*\(.*\)$', '', t)
    return KNOWN.get(base)


# --------------------------------------------------------------------------------------
# Expression parser -> AST tuples
#   ('lit', text, type)  ('ref', id, path)  ('ident', name)  ('struct', [(key, ast)], src)
#   ('op', op, [ast])    ('not', ast)       ('multi', [ast])  ('post', ast, path)
#   ('call', head, [(name|None, ast)], settings_src|None, post|None)  ('bracket', head, arg)
# --------------------------------------------------------------------------------------


def parse_args(src):
    out = []
    dq = mask(src)
    parts = split_top(src, ',', dq)
    if len(parts) == 1 and not parts[0].strip():
        return out
    for p in parts:
        eq = find_top_eq(p)
        if eq >= 0:
            name, val = p[:eq].strip(), p[eq + 1:].strip()
        else:
            name, val = None, p.strip()
        # "Translation=0.0,0.0,0.0, Rotation=..." : numeric tail items continue a named numeric value.
        if name is None and out and out[-1][0] is not None and NUM_RE.match(val):
            prev = out[-1][1]
            if (NUM_RE.match(prev) or VECNUM_RE.match(prev)) and prev.count(',') < 3:
                out[-1][1] = prev + ',' + val
                continue
        out.append([name, val])
    return [(n, parse_expr(v)) for n, v in out]


def parse_paren(inner, src):
    parts = split_top(inner, ',')
    fields = []
    ok = bool(inner.strip())
    for p in parts:
        eq = find_top_eq(p)
        if eq < 0 or not KEY_RE.match(p[:eq]):
            ok = False
            break
        fields.append((p[:eq].strip(), p[eq + 1:]))
    if ok:
        return ('struct', [(k, parse_expr(v)) for k, v in fields], src)
    dq = mask(inner)
    ops = [m for m in OP_RE.finditer(inner) if dq[0][m.start()] == 0 and not dq[1][m.start()]]
    if ops:
        op = ops[0].group(1)
        cuts = [m for m in ops if m.group(1) == op]
        operands = []
        last = 0
        for m in cuts:
            operands.append(inner[last:m.start()])
            last = m.end()
        operands.append(inner[last:])
        return ('op', op, [parse_expr(o) for o in operands])
    if len(parts) > 1:
        return ('lit', src, lit_type(src))
    return parse_expr(inner)


def parse_expr(s):
    s = s.strip()
    if s == '':
        return ('lit', '', None)
    dq = mask(s)
    multi = split_top(s, ' | ', dq)
    if len(multi) > 1:
        return ('multi', [parse_expr(p) for p in multi])
    if s.startswith('NOT '):
        return ('not', parse_expr(s[4:]))
    if s in BOOL_LITS or NUM_RE.match(s) or VECNUM_RE.match(s):
        return ('lit', s, lit_type(s))
    if len(s) >= 2 and s[0] == '"' and s[-1] == '"' and dq[0][-1] == 0 and mask(s[1:-1])[1] == [False] * (len(s) - 2):
        return ('lit', s, 'name')
    m = REF_RE.match(s)
    if m:
        return ('ref', m.group(1), (m.group(2) or '')[1:])
    if s[0] == '(':
        j = match_close(s, 0, dq)
        if j > 0:
            rest = s[j + 1:]
            if rest == '' or rest.startswith('.'):
                node = parse_paren(s[1:j], s[:j + 1])
                return ('post', node, rest[1:]) if rest else node
    groups = top_groups(s, dq)
    for a, b in reversed(groups):
        rest = s[b + 1:]
        if not s[:a].strip():
            continue
        if rest == '' or rest.startswith('.') or rest.startswith('{Settings:'):
            settings = None
            post = None
            if rest.startswith('{Settings:'):
                k = match_close(rest, 0)
                if k < 0:
                    settings, rest = rest[len('{Settings:'):], ''
                else:
                    settings, rest = rest[len('{Settings:'):k], rest[k + 1:]
            if rest.startswith('.'):
                post = rest[1:]
            return ('call', s[:a].strip(), parse_args(s[a + 1:b]), settings, post)
    mb = re.match(r'^([A-Za-z][\w ]*)\[(.*)\]$', s, re.S)
    if mb:
        return ('bracket', mb.group(1), mb.group(2))
    return ('ident', s)


def is_const(ast, vn=frozenset()):
    if ast[0] == 'lit':
        return True
    if ast[0] == 'ident':
        return ast[1] not in vn and ast[1].rpartition('.')[0] not in vn
    if ast[0] == 'struct':
        return all(is_const(v, vn) for _, v in ast[1])
    return False


def lit_src(ast):
    if ast[0] == 'lit':
        return ast[1]
    if ast[0] == 'struct':
        return ast[2]
    return ''


def struct_primitive(ast):
    keys = {k for k, _ in ast[1]}
    return any(keys == ks for ks in PRIMITIVE_KEYSETS) or any(k.isdigit() for k in keys)


def count_leaves(ast):
    if ast[0] == 'struct':
        return sum(count_leaves(v) for _, v in ast[1])
    return 1


# --------------------------------------------------------------------------------------
# Graph builder
# --------------------------------------------------------------------------------------


class Builder:
    def __init__(self, variables=None, varnames=None):
        self.nodes = []
        self.byid = {}
        self.links = []
        self.sections = []
        self.cur_sec = 0
        self.vars = variables or {}  # name -> (type, default)
        self.varnames = set(self.vars) | set(varnames or [])
        self.alias = {}  # export id (n3, t1) -> (node id, pin|None)
        self.temps = {}  # t1 -> source
        self.cache_nodes = {}
        self.auto = 0
        self.raw = []
        self.warnings = 0
        self.title = ''
        self.kind = 'Graph'

    # -- structure ---------------------------------------------------------------
    def section(self, name):
        if name in self.sections:
            self.cur_sec = self.sections.index(name)
        else:
            self.sections.append(name)
            self.cur_sec = len(self.sections) - 1
        return self.cur_sec

    def new(self, title, kind='pure', sub='', nid=None, parent=None, sid=None):
        if nid is None:
            self.auto += 1
            nid = 'p%d' % self.auto
        if not self.sections:
            self.section(self.title or 'Graph')
        n = {'id': nid, 't': title, 's': sub, 'k': kind, 'i': [], 'o': [], 'sec': self.cur_sec, 'st': [],
             'kids': [], 'sid': sid or '', 'tmpl': None, 'dflt': None}
        self.nodes.append(n)
        self.byid[nid] = n
        if parent is not None:
            parent['kids'].append(nid)
        return n

    @staticmethod
    def pin(n, side, name, typ=None):
        pins = n[side]
        for p in pins:
            if p['n'] == name:
                if typ and p['t'] in STRONG_EXCLUDE:
                    p['t'] = typ
                return p
        p = {'n': name, 't': typ or 'any'}
        pins.append(p)
        return p

    def link(self, a, ap, b, bp, typ=None, dashed=False):
        self.links.append({'a': a, 'ap': ap, 'b': b, 'bp': bp, 't': typ, 'd': dashed})

    # -- sources -------------------------------------------------------------------
    def eval(self, ast, parent=None, pose=False):
        """Returns ('lit', text, type) | ('link', nid, pin) | ('multi', [sources])."""
        k = ast[0]
        if k == 'lit':
            return ('lit', ast[1], ast[2])
        if k == 'multi':
            return ('multi', [self.eval(a, parent, pose) for a in ast[1]])
        if k == 'ref':
            return self.eval_ref(ast)
        if k == 'ident':
            return self.eval_ident(ast[1], parent)
        if k == 'bracket':
            return self.eval_bracket(ast, parent, pose)
        if k == 'not':
            n = self.new('NOT', 'pure', parent=parent)
            n['tmpl'] = ['A']
            self.pin(n, 'o', 'Result', 'bool')
            self.pin(n, 'i', 'A', 'bool')
            self.connect(n, 'A', ast[1])
            return ('link', n['id'], 'Result')
        if k == 'op':
            return self.eval_op(ast, parent)
        if k == 'struct':
            return self.eval_struct_value(ast, parent)
        if k == 'post':
            src = self.eval(ast[1], parent, pose)
            if src[0] == 'link':
                return ('link', src[1], ast[2])
            return src
        if k == 'call':
            return self.eval_call(ast, parent, pose)
        return ('lit', str(ast), 'any')

    def eval_ref(self, ast):
        rid, path = ast[1], ast[2]
        if rid.startswith('t'):
            src = self.temps.get(rid)
            if src is None:
                return ('lit', rid + ('.' + path if path else ''), 'any')
            if path and src[0] == 'link':
                return ('link', src[1], path)
            return src
        if rid in self.byid:
            return ('link', rid, path or 'Value')
        return ('lit', rid + ('.' + path if path else ''), 'any')

    def var_node(self, name, parent):
        n = self.new(name, 'var', parent=parent)
        typ = self.vars.get(name, (None, None))[0]
        self.pin(n, 'o', 'Value', typ or 'any')
        return n

    def eval_ident(self, name, parent):
        if name in self.varnames:
            return ('link', self.var_node(name, parent)['id'], 'Value')
        head, dot, tail = name.rpartition('.')
        if dot and head in self.varnames and re.match(r'^[\w ?]+$', tail):
            g = self.new('Get ' + tail, 'pure', parent=parent)
            src = self.eval_ident(head, g)
            self.pin(g, 'i', 'Target', 'obj')
            self.attach(g, 'Target', src)
            self.pin(g, 'o', tail)
            return ('link', g['id'], tail)
        return ('lit', name, lit_type(name))

    def eval_bracket(self, ast, parent, pose):
        head, arg = ast[1].strip(), ast[2]
        if head == 'StateMachine':
            n = self.new('State Machine', 'anim', sub=arg, parent=parent)
        elif head == 'LinkedAnimLayer':
            n = self.new('Linked Anim Layer', 'anim', sub=arg, parent=parent)
        else:
            n = self.new(head, 'anim' if pose else 'pure', sub=arg, parent=parent)
        self.pin(n, 'o', 'Pose', 'pose')
        return ('link', n['id'], 'Pose')

    def eval_op(self, ast, parent):
        op, operands = ast[1], ast[2]
        kind, outt = OPS[op]
        src = None
        for idx in range(1, len(operands)):
            n = self.new(op, 'pure', parent=parent)
            self.pin(n, 'i', 'A')
            self.pin(n, 'i', 'B')
            self.pin(n, 'o', 'Result')
            if kind == 'bool':
                for p in ('A', 'B'):
                    self.pin(n, 'i', p, 'bool')
                self.pin(n, 'o', 'Result', 'bool')
                n['tmpl'] = ['A', 'B', 'Result']
            elif kind == 'cmp':
                n['tmpl'] = ['A', 'B']
                self.pin(n, 'o', 'Result', 'bool')
            else:
                n['tmpl'] = ['A', 'B', 'Result']
            if idx == 1:
                self.connect(n, 'A', operands[0])
            else:
                self.attach(n, 'A', src)
            self.connect(n, 'B', operands[idx])
            src = ('link', n['id'], 'Result')
        return src or self.eval(operands[0], parent)

    def eval_struct_value(self, ast, parent):
        """A struct used as a value that is not an argument of a call: const -> literal, else a Make node."""
        if is_const(ast, self.varnames):
            return ('lit', lit_src(ast), lit_type(lit_src(ast)))
        keys = {k for k, _ in ast[1]}
        title = 'Make Vector' if keys <= {'X', 'Y', 'Z'} else 'Make Struct'
        n = self.new(title, 'pure', parent=parent)
        self.flatten(n, '', ast)
        self.pin(n, 'o', 'Result', lit_type(ast[2]) if keys <= {'X', 'Y', 'Z'} else 'any')
        if keys <= {'X', 'Y', 'Z'}:
            n['o'][0]['t'] = 'vec'
        return ('link', n['id'], 'Result')

    def eval_call(self, ast, parent, pose):
        _, head, args, settings, post = ast
        # Target.Function(...)
        target = None
        mt = re.match(r'^(.+?)\.([A-Za-z_]\w*)$', head, re.S)
        if mt and not re.search(r'\d$', mt.group(1)) and not head.startswith(('Use cached', 'Slot ')):
            target, head = mt.group(1), mt.group(2)
        title, sub = head, ''
        mq = re.match(r"^(.*?)\s*'(.*)'\s*$", head)
        if mq:
            title, sub = mq.group(1).strip(), mq.group(2)
        elif head.startswith('LinkedAnimLayer['):
            title, sub = 'Linked Anim Layer', head[len('LinkedAnimLayer['):].rstrip(']')
        elif pose and ' - ' in head:
            title, sub = [x.strip() for x in head.split(' - ', 1)]
        if title == 'Select' and not pose:
            return self.eval_select(args, parent)
        kind = 'anim' if pose else 'pure'
        n = self.new(title, kind, sub=sub, parent=parent)
        if settings:
            n['st'] = [x.strip() for x in split_top(settings, ',') if x.strip()]
        kn = known_for(title)
        if kn:
            n['tmpl'] = list(kn['tmpl']) if kn['tmpl'] else None
            n['dflt'] = kn['dflt']
            for on, ot in kn['out']:
                self.pin(n, 'o', on, ot)
        if target is not None:
            self.pin(n, 'i', 'Target', 'obj')
            self.attach(n, 'Target', self.eval(parse_expr(target), n))
        if title.startswith('Use cached pose') and sub:
            c = self.cache_node(sub)
            self.pin(n, 'i', 'Cache', 'pose')
            self.link(c['id'], 'Cached', n['id'], 'Cache', 'pose', True)
            self.pin(c, 'o', 'Cached', 'pose')
        self.apply_args(n, title, args, pose)
        # output pin
        outs = kn['out'] if kn else []
        if pose:
            outname = 'Pose'
            self.pin(n, 'o', 'Pose', 'pose')
        elif post:
            first = post.split('.')[0]
            names = [o[0] for o in outs]
            if outs and first not in names and len(outs) == 1:
                outname = outs[0][0] + '.' + post
            else:
                outname = post
            ty = None
            for on, ot in outs:
                if on == first:
                    ty = ot if first == outname else None
            if ty is None and re.search(r'\.(X|Y|Z|W|R|G|B|A|Pitch|Yaw|Roll)$', outname):
                ty = 'real'
            self.pin(n, 'o', outname, ty)
        else:
            outname = outs[0][0] if outs else ('Return Value' if target is not None else 'Result')
            self.pin(n, 'o', outname, outs[0][1] if outs else (kn['out_type'] if kn else None))
        return ('link', n['id'], outname)

    def eval_select(self, args, parent):
        n = self.new('Select', 'pure', parent=parent)
        for idx, (nm, a) in enumerate(args):
            if idx == 0:
                self.pin(n, 'i', 'Index')
                self.connect(n, 'Index', a)
                continue
            if nm is None and a[0] == 'ident' and ':' in a[1]:
                nm, rest = a[1].split(':', 1)
                a = parse_expr(rest)
            elif nm is None and a[0] == 'lit' and ':' in a[1]:
                nm, rest = a[1].split(':', 1)
                a = parse_expr(rest)
            nm = (nm or 'Option %d' % idx).strip()
            self.pin(n, 'i', nm)
            self.connect(n, nm, a)
        self.pin(n, 'o', 'Result')
        n['tmpl'] = [p['n'] for p in n['i'] if p['n'] != 'Index'] + ['Result']
        return ('link', n['id'], 'Result')

    def cache_node(self, name):
        if name not in self.cache_nodes:
            cur = self.cur_sec
            n = self.new('Save cached pose', 'cache', sub=name)
            self.pin(n, 'i', 'Pose', 'pose')
            self.pin(n, 'o', 'Cached', 'pose')
            self.cache_nodes[name] = n
        return self.cache_nodes[name]

    # -- argument handling ---------------------------------------------------------
    def apply_args(self, n, title, args, pose):
        kn = known_for(title)
        pos_names = [p[0] for p in kn['in']] if kn else []
        pos = 0
        letters = 'ABCDEFGH'
        unnamed = sum(1 for a in args if a[0] is None)
        for nm, a in args:
            is_pose_arg = pose and (nm == '' or (nm is not None and POSE_ARG_RE.search(nm)) or self.posey(a))
            if nm is None or nm == '':
                if is_pose_arg:
                    pname = nm if nm else 'Pose'
                    if nm == '' and any(p['n'] == 'Pose' for p in n['i']):
                        pname = 'Pose %d' % (len(n['i']) + 1)
                elif pos < len(pos_names):
                    pname = pos_names[pos]
                elif unnamed == 1:
                    pname = 'Value'
                else:
                    pname = letters[pos] if pos < len(letters) else 'In %d' % (pos + 1)
                if nm is None:
                    pos += 1
            else:
                pname = nm
            typ = None
            if kn:
                for kn_name, kn_t in kn['in']:
                    if kn_name == pname:
                        typ = kn_t
            if is_pose_arg:
                typ = 'pose'
            self.pin(n, 'i', pname, typ)
            self.connect(n, pname, a, pose=is_pose_arg)

    @staticmethod
    def posey(ast):
        if ast[0] == 'call':
            return bool(POSE_HEAD_RE.search(ast[1]))
        if ast[0] == 'bracket':
            return ast[1] in ('StateMachine', 'LinkedAnimLayer')
        return False

    def connect(self, n, pname, ast, pose=False):
        """Wire the value of `ast` into input pin `pname` of node `n` (flattening struct literals)."""
        if ast[0] == 'struct':
            if is_const(ast, self.varnames) and (struct_primitive(ast) or count_leaves(ast) > 6):
                self.set_literal(n, pname, lit_src(ast))
            else:
                self.flatten(n, pname, ast)
            return
        if ast[0] == 'lit' and ast[1] == '' and not pose:
            self.pin(n, 'i', pname)
            return
        src = self.eval(ast, n, pose)
        self.attach(n, pname, src)

    def flatten(self, n, prefix, ast):
        total = count_leaves(ast)
        for k, v in ast[1]:
            path = '%s.%s' % (prefix, k) if prefix else k
            if v[0] == 'struct':
                if is_const(v, self.varnames) and (struct_primitive(v) or count_leaves(v) > 6):
                    self.set_literal(n, path, lit_src(v))
                else:
                    self.flatten(n, path, v)
            elif total > 24 and is_const(v, self.varnames):
                continue
            else:
                self.connect(n, path, v)

    def set_literal(self, n, pname, text):
        p = self.pin(n, 'i', pname)
        p['v'] = fmt_value(text)
        if p['v'] != text:
            p['vf'] = text
        lt = lit_type(text)
        if p['t'] in STRONG_EXCLUDE:
            p['t'] = lt

    def attach(self, n, pname, src):
        p = self.pin(n, 'i', pname)
        if src[0] == 'lit':
            if src[1] != '':
                text = src[1]
                p['v'] = fmt_value(text)
                if p['v'] != text:
                    p['vf'] = text
                if p['t'] in STRONG_EXCLUDE:
                    p['t'] = src[2] or 'any'
        elif src[0] == 'link':
            self.link(src[1], src[2], n['id'], pname)
            self.pin(self.byid[src[1]], 'o', src[2])
        elif src[0] == 'multi':
            for s in src[1]:
                self.attach(n, pname, s)

    # -- statements ----------------------------------------------------------------
    def statement_shell(self, nid, title, kind):
        n = self.new(title, kind, nid=nid, sid=nid)
        self.alias[nid] = (nid, None)
        return n

    def exec_links(self, n, exec_text):
        for m in re.finditer(r'\s*([^>]*?)->\s*(n\d+(?:\s*,\s*n\d+)*)', exec_text):
            pname = m.group(1).strip() or 'Execute'
            self.pin(n, 'o', pname, 'exec')
            for t in re.split(r'\s*,\s*', m.group(2)):
                tn = self.byid.get(t)
                if tn is None:
                    continue
                if not any(p['n'] == 'Execute' for p in tn['i']):
                    tn['i'].insert(0, {'n': 'Execute', 't': 'exec'})
                self.link(n['id'], pname, t, 'Execute', 'exec')


# --------------------------------------------------------------------------------------
# File parsing
# --------------------------------------------------------------------------------------

VAR_RE = re.compile(r'^- (.+?): (.+?)(?: = (.*))?$')


def parse_summary_vars(text):
    """Variables and component names from a `_summary.md`."""
    vars_, comps = {}, []
    sec = None
    for line in text.splitlines():
        if line.startswith('## '):
            sec = line[3:].strip()
            continue
        if sec == 'Variables':
            m = VAR_RE.match(line)
            if m:
                vars_[m.group(1).strip()] = (type_from_decl(m.group(2)), m.group(3) or '')
        elif sec == 'Components':
            m = re.match(r'^- ([^()]+?) \(', line)
            if m:
                comps.append(m.group(1).strip())
    for c in comps:
        vars_.setdefault(c, ('obj', ''))
    return vars_


def words_top(seg):
    d, q = mask(seg)
    words = []
    start = None
    for i, c in enumerate(seg):
        ws = c.isspace() and d[i] == 0 and not q[i]
        if ws:
            if start is not None:
                words.append(seg[start:i])
                start = None
        elif start is None:
            start = i
    if start is not None:
        words.append(seg[start:])
    merged = []
    for w in words:
        if merged and (merged[-1].endswith(',') or merged[-1] == '|' or w == '|'):
            merged[-1] += ' ' + w
        else:
            merged.append(w)
    return merged


def split_value_name(seg, varnames):
    words = words_top(seg)
    if not words:
        return '', ''
    if len(words) == 1:
        return '', words[0]
    for k in range(len(words) - 1, 0, -1):
        if ' '.join(words[:k]) in varnames:
            return ' '.join(words[:k]), ' '.join(words[k:])
    idx = -1
    for i, w in enumerate(words[:-1]):
        if re.search(r'[().,\[\]{}"\'|:]', w):
            idx = i
    k = idx + 1 if idx >= 0 else 1
    return ' '.join(words[:k]), ' '.join(words[k:])


def split_bp_inputs(s, varnames):
    """`Name=value Other Name=value` (space separated, names may contain spaces) -> [(name, value)]."""
    s = s.strip()
    if not s:
        return []
    d, q = mask(s)
    eqs = []
    for i, c in enumerate(s):
        if c == '=' and d[i] == 0 and not q[i]:
            if i > 0 and s[i - 1] in '<>!=':
                continue
            if i + 1 < len(s) and s[i + 1] == '=':
                continue
            eqs.append(i)
    if not eqs:
        return None
    pairs = []
    name = s[:eqs[0]].strip()
    for k, e in enumerate(eqs):
        if k + 1 < len(eqs):
            val, nxt = split_value_name(s[e + 1:eqs[k + 1]], varnames)
        else:
            val, nxt = s[e + 1:], None
        pairs.append((name, val.strip()))
        name = nxt
    return pairs


def split_stmt(rest):
    """`body | exec` (Rig) or `title | inputs | exec` (Blueprint). Returns the list of top level parts."""
    d = mask(rest)
    bars = top_positions(rest, '|', d)
    return bars


class Doc:
    pass


def parse_graph(text, variables=None, extra_names=None, title_hint=''):
    """Parse the graph part of an export into a Builder."""
    b = Builder(variables, extra_names)
    b.title = title_hint
    lines = text.splitlines()
    records = []
    mode = 'plain'
    sec_open = False
    for ln, raw in enumerate(lines, 1):
        line = raw.rstrip()
        if not line.strip() or line.startswith('[summary]'):
            continue
        mh = re.match(r'^(#{1,6})\s+(.*)$', line)
        if mh:
            lvl, htxt = len(mh.group(1)), mh.group(2).strip()
            if lvl == 1:
                mk = re.match(r'^(\w+):\s*(.*)$', htxt)
                if mk:
                    b.kind, b.title = mk.group(1), mk.group(2)
                else:
                    b.title = b.title or htxt
            elif htxt.lower().startswith('cached poses'):
                mode = 'cached'
            else:
                mode = 'plain'
                records.append(('section', htxt, ln))
                sec_open = True
            continue
        records.append(('line', line, ln))
    # pass 1: statement shells
    stmts = {}
    parsed = []
    cur = 'sec0'
    for rec in records:
        if rec[0] == 'section':
            parsed.append(rec)
            continue
        line, ln = rec[1], rec[2]
        m = re.match(r'^- (n\d+): (.*)$', line)
        mb = re.match(r'^- (n\d+) (.*)$', line) if not m else None
        if m:
            parsed.append(('rig', m.group(1), m.group(2), ln, line))
        elif mb:
            parsed.append(('bp', mb.group(1), mb.group(2), ln, line))
        else:
            parsed.append(('other', line, ln))
    # create shells in the right section
    sec_stack = None
    for rec in parsed:
        if rec[0] == 'section':
            sec_stack = b.section(rec[1])
        elif rec[0] in ('rig', 'bp'):
            if not b.sections:
                b.section(b.title or 'Graph')
            kind_guess = 'exec'
            node = b.new('?', kind_guess, nid=rec[1], sid=rec[1])
            b.alias[rec[1]] = (rec[1], None)
            node['sec'] = b.cur_sec
    # pass 2: build
    cached_mode = False
    for rec in parsed:
        if rec[0] == 'section':
            b.section(rec[1])
            continue
        try:
            if rec[0] == 'rig':
                build_rig_stmt(b, rec)
            elif rec[0] == 'bp':
                build_bp_stmt(b, rec)
            else:
                build_other(b, rec[1], rec[2])
        except Exception as e:  # never crash on unknown syntax
            b.warnings += 1
            raw_node(b, rec[-1] if rec[0] in ('rig', 'bp') else rec[1], 'parse error: %s' % e, rec[0] in ('rig', 'bp') and rec[1] or None)
    finalize(b)
    return b


def raw_node(b, text, why='', nid=None):
    if nid and nid in b.byid:
        n = b.byid[nid]
        n['t'] = 'raw'
        n['k'] = 'raw'
        n['i'] = []
        n['o'] = []
        n['kids'] = []
    else:
        n = b.new('raw', 'raw')
    n['raw'] = text
    n['why'] = why
    b.raw.append(text if not why else '%s  [%s]' % (text, why))
    return n


def build_other(b, line, ln):
    s = line.strip()
    if not b.sections:
        b.section(b.title or 'Graph')
    m = re.match(r'^- comment:\s*(.*)$', s)
    if m:
        n = b.new('Comment', 'comment')
        n['raw'] = m.group(1)
        return
    m = re.match(r'^Output pose = (.*)$', s)
    if m:
        b.section('Output pose')
        sink = b.new('Output Pose', 'sink')
        b.pin(sink, 'i', 'Result', 'pose')
        b.connect(sink, 'Result', parse_expr(m.group(1)), pose=True)
        return
    m = re.match(r"^- '(.*?)' = (.*)$", s)
    if m:
        name = m.group(1)
        b.section('Cache: ' + name)
        c = b.cache_node(name)
        c['sec'] = b.cur_sec
        b.connect(c, 'Pose', parse_expr(m.group(2)), pose=True)
        return
    m = re.match(r'^- (t\d+) = (.*)$', s)
    if m:
        src = b.eval(parse_expr(m.group(2)))
        b.temps[m.group(1)] = src
        if src[0] == 'link':
            b.alias[m.group(1)] = (src[1], src[2])
        return
    if s.startswith('- ') or s.startswith('Output pose'):
        raw_node(b, s, 'unrecognised line')
    # anything else (prose, tables) is ignored on purpose


def apply_title_kind(n, title):
    n['t'] = title
    low = title.lower()
    if low.startswith('event ') or low.startswith('custom event') or low in ('forwards solve', 'backwards solve', 'begin execute', 'construction event', 'prepare for execution'):
        n['k'] = 'event'
    elif low.startswith('set '):
        n['k'] = 'set'
    elif low.startswith('call ') or low.startswith('cast to'):
        n['k'] = 'call'
    else:
        n['k'] = 'exec'


def build_rig_stmt(b, rec):
    _, nid, rest, ln, line = rec
    n = b.byid[nid]
    bars = split_stmt(rest)
    if bars:
        body, execs = rest[:bars[-1]], rest[bars[-1] + 1:]
    else:
        body, execs = rest, ''
    body = body.strip()
    gref = None
    mg = re.search(r'\s*\[graph:\s*([^\]]*)\]\s*$', body)
    if mg:
        gref = mg.group(1).strip()
        body = body[:mg.start()].strip()
    mset = re.match(r'^Set (.+?) = (.*)$', body, re.S)
    mset0 = re.match(r'^Set (.+?)\(\)$', body)
    if mset:
        apply_title_kind(n, 'Set ' + mset.group(1))
        n['k'] = 'set'
        var = mset.group(1).strip()
        n['s'] = ''
        vt = b.vars.get(var, (None, None))[0]
        b.pin(n, 'i', var, vt)
        b.connect(n, var, parse_expr(mset.group(2)))
    elif mset0:
        apply_title_kind(n, 'Set ' + mset0.group(1))
        n['k'] = 'set'
    else:
        ast = parse_expr(body) if body.endswith(')') else ('ident', body)
        if ast[0] == 'call' and not ast[4]:
            title = ast[1]
            apply_title_kind(n, title)
            if ast[3]:
                n['st'] = [x.strip() for x in split_top(ast[3], ',') if x.strip()]
            kn = known_for(title)
            if kn:
                n['dflt'] = kn['dflt']
                for on, ot in kn['out']:
                    b.pin(n, 'o', on, ot)
            b.apply_args(n, title, ast[2], False)
        else:
            apply_title_kind(n, re.sub(r'\(\)$', '', body))
    if gref:
        n['g'] = gref
        n['k'] = 'call' if n['k'] not in ('event',) else n['k']
    b.exec_links(n, execs)


def build_bp_stmt(b, rec):
    _, nid, rest, ln, line = rec
    n = b.byid[nid]
    bars = split_stmt(rest)
    if len(bars) >= 2:
        title, inputs, execs = rest[:bars[0]], rest[bars[0] + 1:bars[-1]], rest[bars[-1] + 1:]
    elif len(bars) == 1:
        title, inputs, execs = rest[:bars[0]], rest[bars[0] + 1:], ''
    else:
        mm = re.match(r'^(.*?) \|(.*) \|(.*)$', rest)
        if mm:
            title, inputs, execs = mm.groups()
        else:
            title, inputs, execs = rest, '', ''
    apply_title_kind(n, title.strip())
    pairs = split_bp_inputs(inputs, b.varnames)
    if pairs is None:
        if inputs.strip():
            raise ValueError('inputs not understood')
        pairs = []
    kn = known_for(title.strip())
    for name, val in pairs:
        ast = parse_expr(val)
        typ = None
        if kn:
            typ = next((t for kn_name, t in kn['in'] if kn_name == name), None)
        b.pin(n, 'i', name, typ)
        b.connect(n, name, ast)
    b.exec_links(n, execs)


# --------------------------------------------------------------------------------------
# Finalisation: kinds, type propagation, tags
# --------------------------------------------------------------------------------------


def strong(t):
    return t not in STRONG_EXCLUDE


def finalize(b):
    # events: statements with no incoming exec that start a chain
    incoming = {l['b'] for l in b.links if l['t'] == 'exec'}
    outgoing = {l['a'] for l in b.links if l['t'] == 'exec'}
    for n in b.nodes:
        if n['k'] == 'exec' and n['sid'] and n['id'] not in incoming and n['id'] in outgoing:
            n['k'] = 'event'
        if n['k'] == 'exec' and n['sid'] and n['t'] == '?':
            n['t'] = n['sid']
    # drop empty parent pins of flattened structs ("A" next to "A.X")
    linked_in = {(l['b'], l['bp']) for l in b.links}
    for n in b.nodes:
        names = [p['n'] for p in n['i']]
        n['i'] = [p for p in n['i'] if not (p.get('v') is None and (n['id'], p['n']) not in linked_in
                                            and any(x.startswith(p['n'] + '.') for x in names))]
    # exec pins always typed
    for n in b.nodes:
        for side in ('i', 'o'):
            for p in n[side]:
                if p['n'] in ('Execute',) and p['t'] == 'any' and n['sid']:
                    p['t'] = 'exec'
    # type propagation
    def pin_of(nid, side, name):
        n = b.byid[nid]
        for p in n[side]:
            if p['n'] == name:
                return p
        return b.pin(n, side, name)

    for _ in range(10):
        changed = False
        for l in b.links:
            if l['t'] == 'exec':
                continue
            sp, dp = pin_of(l['a'], 'o', l['ap']), pin_of(l['b'], 'i', l['bp'])
            if strong(sp['t']) and not strong(dp['t']):
                dp['t'] = sp['t']
                changed = True
            elif strong(dp['t']) and not strong(sp['t']):
                sp['t'] = dp['t']
                changed = True
        for n in b.nodes:
            grp = n.get('tmpl')
            if not grp:
                continue
            pins = [p for p in n['i'] + n['o'] if p['n'] in grp]
            known = {p['t'] for p in pins if strong(p['t'])}
            if len(known) == 1:
                t = next(iter(known))
                for p in pins:
                    if not strong(p['t']):
                        p['t'] = t
                        changed = True
        if not changed:
            break
    # defaults for template nodes that learned nothing, then one more pass
    for n in b.nodes:
        grp = n.get('tmpl')
        if grp and n.get('dflt'):
            pins = [p for p in n['i'] + n['o'] if p['n'] in grp]
            if not any(strong(p['t']) for p in pins):
                for p in pins:
                    p['t'] = n['dflt']
    for l in b.links:
        if l['t'] == 'exec':
            continue
        sp, dp = pin_of(l['a'], 'o', l['ap']), pin_of(l['b'], 'i', l['bp'])
        l['t'] = sp['t'] if strong(sp['t']) else (dp['t'] if strong(dp['t']) else ('pose' if l.get('d') else 'any'))
    for n in b.nodes:
        for side in ('i', 'o'):
            for p in n[side]:
                if p['t'] == 'num':
                    p['t'] = 'real'
    for l in b.links:
        if l['t'] == 'num':
            l['t'] = 'real'
    # tags for duplicate titles of anonymous nodes
    groups = {}
    for n in b.nodes:
        if not n['sid']:
            groups.setdefault((n['t'], n['s']), []).append(n)
    for key, lst in groups.items():
        if len(lst) > 1:
            for idx, n in enumerate(lst):
                n['tag'] = CIRCLED[idx] if idx < len(CIRCLED) else '#%d' % (idx + 1)
    # temps alias -> root nodes
    for nm, src in b.temps.items():
        if src[0] == 'link':
            b.alias[nm] = (src[1], src[2])
    # statement shells never filled
    for n in b.nodes:
        if n['t'] == '?':
            n['t'] = n['sid'] or 'node'


# --------------------------------------------------------------------------------------
# Lesson
# --------------------------------------------------------------------------------------


def label_of(n):
    s = n['t'] + (' ' + n['tag'] if n.get('tag') else '')
    if n['sid'] and n['k'] not in ('raw',):
        s += ' (%s)' % n['sid']
    return s


def descendants(b, nid):
    out = []
    for k in b.byid[nid]['kids']:
        out.append(k)
        out.extend(descendants(b, k))
    return out


def resolve_selector(b, tok):
    tok = tok.strip()
    if not tok:
        return []
    if '/' not in tok:
        a = b.alias.get(tok)
        return [a[0]] if a else None
    base, _, sel = tok.partition('/')
    a = b.alias.get(base.strip())
    if not a:
        return None
    root = a[0]
    sel = sel.strip()
    if sel == '*':
        return [root] + descendants(b, root)
    m = re.match(r'^(.*?)(?:\[(\d+)\])?$', sel)
    title, k = m.group(1).strip().lower(), int(m.group(2) or 1)
    seen = 0
    order = descendants(b, root)
    for nid in order:
        n = b.byid[nid]
        if n['t'].lower() == title or label_of(n).lower() == title:
            seen += 1
            if seen == k:
                return [nid] + descendants(b, nid)
    return None


def parse_lesson(text, b):
    steps = []
    cur = None
    key = None
    problems = []
    for raw in text.splitlines():
        line = raw.rstrip()
        m = re.match(r'^##\s*Step:\s*(.*)$', line)
        if m:
            cur = {'h': m.group(1).strip(), 'why': '', 'nodes': [], 'set': [], 'note': '', 'table': ''}
            steps.append(cur)
            key = None
            continue
        if cur is None or not line.strip():
            continue
        mk = re.match(r'^(why|nodes|set|note|table):\s*(.*)$', line)
        if mk:
            key, val = mk.group(1), mk.group(2)
            if key == 'nodes':
                val = re.sub(r'\s+#\s.*$', '', val)
                cur['nodes'] += [p for p in re.split(r',', val) if p.strip()]
            elif key == 'set':
                cur['set'].append(val.strip())
            else:
                cur[key] = (cur[key] + ' ' + val).strip() if cur[key] else val.strip()
        elif key:
            if key == 'set':
                cur['set'][-1] += ' ' + line.strip()
            elif key == 'nodes':
                cur['nodes'] += [p for p in line.split(',') if p.strip()]
            else:
                cur[key] += ' ' + line.strip()
    seen = set()
    out = []
    for si, st in enumerate(steps):
        ids = []
        for piece in st['nodes']:
            if '/' in piece:
                toks = [piece]
            else:
                toks = piece.split()
            for tok in toks:
                r = resolve_selector(b, tok)
                if r is None:
                    problems.append('step %d: selector "%s" not found' % (si + 1, tok.strip()))
                    continue
                ids.extend(r)
        new = []
        for i in ids:
            if i not in seen and i not in new:
                new.append(i)
        ghosts = []
        links = []
        if new:
            newset = set(new)
            for idx, l in enumerate(b.links):
                if l['a'] in newset or l['b'] in newset:
                    other = l['b'] if l['a'] in newset else l['a']
                    if other in newset or other in seen:
                        links.append(idx)
                        if other not in newset and other not in ghosts:
                            ghosts.append(other)
        seen.update(new)
        out.append({'h': st['h'], 'why': st['why'], 'new': new, 'ghost': ghosts, 'links': links,
                    'set': st['set'], 'note': st['note'], 'table': st['table']})
    return out, problems


# --------------------------------------------------------------------------------------
# Model -> JSON -> HTML
# --------------------------------------------------------------------------------------


def split_document(text):
    """Separate the graph part, the optional `# Variables` part and the optional `# Lesson` part."""
    graph, variables, lesson = [], [], []
    cur = graph
    for line in text.splitlines():
        m = re.match(r'^#\s+(.*)$', line)
        if m and m.group(1).strip().lower() == 'lesson':
            cur = lesson
            continue
        if m and m.group(1).strip().lower() == 'variables':
            cur = variables
            continue
        if m and cur is not graph:
            cur = graph
        cur.append(line)
    return '\n'.join(graph), '\n'.join(variables), '\n'.join(lesson)


def vars_from_block(block):
    out = {}
    for line in block.splitlines():
        m = VAR_RE.match(line.strip())
        if m:
            out[m.group(1).strip()] = (type_from_decl(m.group(2)), m.group(3) or '')
    return out


def find_summary(path):
    d = os.path.dirname(os.path.abspath(path))
    if os.path.basename(d) == 'graphs':
        s = os.path.join(os.path.dirname(d), '_summary.md')
        if os.path.isfile(s):
            with open(s, encoding='utf-8', errors='replace') as f:
                return f.read()
    return ''


def build_model(text, path='', title=None):
    gtext, vtext, ltext = split_document(text)
    variables = {}
    summary = find_summary(path) if path else ''
    if summary:
        variables.update(parse_summary_vars(summary))
    variables.update(vars_from_block(vtext))
    base = os.path.splitext(os.path.basename(path))[0] if path else 'graph'
    b = parse_graph(gtext, variables, None, base)
    if title:
        b.title = title
    steps, problems = ([], [])
    if ltext.strip():
        steps, problems = parse_lesson(ltext, b)
    nodes = []
    for n in b.nodes:
        o = {'id': n['id'], 't': n['t'], 'k': n['k'], 'sec': n['sec'],
             'i': [[p['n'], p['t'], p.get('v'), p.get('vf')] for p in n['i']],
             'o': [[p['n'], p['t']] for p in n['o']]}
        if n['s']:
            o['s'] = n['s']
        if n.get('tag'):
            o['tag'] = n['tag']
        if n['sid']:
            o['sid'] = n['sid']
        if n['st']:
            o['st'] = n['st']
        if n.get('raw') is not None:
            o['raw'] = n['raw']
        if n.get('g'):
            o['g'] = n['g']
        o['lbl'] = label_of(n)
        nodes.append(o)
    links = [[l['a'], l['ap'], l['b'], l['bp'], l['t'] or 'any', 1 if l['d'] else 0] for l in b.links]
    h = zlib.crc32(('|'.join('%s:%s' % (n['id'], n['t']) for n in b.nodes)).encode('utf-8')) & 0xffffffff
    vlist = [[k, v[0], v[1]] for k, v in variables.items()] if steps else []
    model = {
        'title': title or ('%s: %s' % (b.kind, b.title) if b.title else base),
        'kind': b.kind, 'name': b.title or base,
        'sections': b.sections or [b.title or 'Graph'],
        'nodes': nodes, 'links': links, 'steps': steps, 'vars': vlist,
        'hash': '%08x' % h, 'raw': b.raw, 'problems': problems,
    }
    stats = {'nodes': len(nodes), 'links': len(links), 'raw': len(b.raw), 'steps': len(steps)}
    return model, stats


def render_html(model, title=None):
    with open(os.path.join(HERE, 'viewer_template.html'), encoding='utf-8') as f:
        tpl = f.read()
    data = json.dumps(model, ensure_ascii=False, separators=(',', ':'))
    data = data.replace('</', '<\\/').replace('<!--', '<\\!--').replace('\u2028', '\\u2028').replace('\u2029', '\\u2029')
    t = html.escape(title or model['title'])
    return tpl.replace('__TITLE__', t).replace('__DATA__', data)


def convert_file(path, out_path=None, title=None):
    with open(path, encoding='utf-8', errors='replace') as f:
        text = f.read()
    model, stats = build_model(text, path, title)
    out_path = out_path or os.path.splitext(path)[0] + '.html'
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(render_html(model, title))
    return out_path, stats, model


def collect_md(root):
    files = []
    for dp, dn, fn in os.walk(root):
        for f in fn:
            if f.lower().endswith('.md'):
                files.append(os.path.join(dp, f))
    graphs = [f for f in files if os.path.basename(os.path.dirname(f)) == 'graphs']
    if graphs:
        return sorted(graphs)
    return sorted(f for f in files if not os.path.basename(f).startswith('_') and os.path.basename(f).lower() != 'readme.md')


def convert_dir(root, outdir):
    from urllib.parse import quote
    files = collect_md(root)
    rows = []
    for f in files:
        rel = os.path.relpath(f, root)
        out = os.path.join(outdir, os.path.splitext(rel)[0] + '.html')
        try:
            _, stats, model = convert_file(f, out)
            rows.append((rel, os.path.relpath(out, outdir), stats, model['title'], None))
        except Exception as e:  # keep going, report at the end
            rows.append((rel, None, {'nodes': 0, 'links': 0, 'raw': 0}, '', str(e)))
    # index.html
    groups = {}
    for rel, out, st, ttl, err in rows:
        parts = rel.replace('\\', '/').split('/')
        grp = '/'.join(parts[:-2]) if len(parts) > 2 and parts[-2] == 'graphs' else '/'.join(parts[:-1])
        groups.setdefault(grp or '.', []).append((rel, out, st, ttl, err))
    esc = html.escape
    body = []
    for grp in sorted(groups):
        body.append('<h2>%s</h2><ul>' % esc(grp))
        for rel, out, st, ttl, err in groups[grp]:
            name = os.path.splitext(os.path.basename(rel))[0]
            if out:
                body.append('<li><a href="%s">%s</a><span>%d node, %d kablo%s</span></li>' % (
                    quote(out.replace('\\', '/')), esc(name), st['nodes'], st['links'],
                    (', %d satır çözülemedi' % st['raw']) if st['raw'] else ''))
            else:
                body.append('<li>%s<span>hata: %s</span></li>' % (esc(name), esc(err or '')))
        body.append('</ul>')
    page = INDEX_TPL.replace('__ROOT__', esc(os.path.abspath(root))).replace('__BODY__', '\n'.join(body))
    os.makedirs(outdir, exist_ok=True)
    with open(os.path.join(outdir, 'index.html'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(page)
    return rows


INDEX_TPL = """<!doctype html>
<html lang="tr"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Graf listesi</title>
<style>
:root{color-scheme:dark;--bg:#1b1c1e;--panel:#2a2b2f;--edge:#3a3c41;--ink:#e8e8ea;--mute:#a3a5ab;--acc:#ff8a1f}
*{box-sizing:border-box;min-width:0}
body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.5 Roboto,"Segoe UI",system-ui,sans-serif;padding:24px max(16px,4vw);overflow-x:clip}
h1{margin:0 0 4px;font-size:30px}h2{font-size:16px;margin:22px 0 6px;color:var(--acc);overflow-wrap:anywhere}
p{color:var(--mute);margin:0}ul{list-style:none;margin:0;padding:0;display:grid;gap:4px}
li{display:flex;gap:12px;justify-content:space-between;background:var(--panel);border:1px solid var(--edge);border-radius:6px;padding:8px 12px}
li a{color:#fff;overflow-wrap:anywhere}li span{color:var(--mute);font-size:14px;text-align:right}
</style></head><body><h1>Graf listesi</h1><p>Kaynak: __ROOT__</p>
__BODY__
</body></html>
"""

# --------------------------------------------------------------------------------------
# Self test
# --------------------------------------------------------------------------------------


def _model(text, variables=None):
    return parse_graph(text, variables, None, 'test')


def selftest():
    def nodes_titled(b, t):
        return [n for n in b.nodes if n['t'] == t]

    def has_link(b, a_title, ap, b_title, bp):
        for l in b.links:
            if b.byid[l['a']]['t'] == a_title and l['ap'] == ap and b.byid[l['b']]['t'] == b_title and l['bp'] == bp:
                return True
        return False

    # 1 nested call + positional pin names + literal default
    b = _model('# RigGraph: T\n## Forwards Solve\n- n1: Foo(A=Subtract(Get Transform(Item=(Type=Bone,Name="hand_r"), Space=GlobalSpace), 2)) | -> n1\n')
    assert nodes_titled(b, 'Subtract') and nodes_titled(b, 'Get Transform'), 'nested call nodes'
    assert has_link(b, 'Subtract', 'Result', 'Foo', 'A'), 'subtract -> foo.A'
    assert has_link(b, 'Get Transform', 'Transform', 'Subtract', 'A'), 'positional arg uses A'
    gt = nodes_titled(b, 'Get Transform')[0]
    item = [p for p in gt['i'] if p['n'] == 'Item'][0]
    assert item['t'] == 'key' and item['v'] == 'Bone · hand_r', 'struct literal is a default value, no extra node'
    assert len(b.nodes) == 3, 'struct literal creates no node (got %d)' % len(b.nodes)

    # 2 nX.Pin link
    b = _model('# RigGraph: T\n## A\n- n1: Call F(X=1) [graph: F] | -> n2\n- n2: Set V = n1.Offset.Z |\n')
    assert has_link(b, 'Call F', 'Offset.Z', 'Set V', 'V'), 'n1.Offset.Z link'
    assert b.byid['n1']['g'] == 'F'

    # 3 temps are reusable nodes
    b = _model('# RigGraph: T\n## A\n- t1 = Break Transform(Get Transform(Item=(Type=Bone,Name="x"), Space=GlobalSpace))\n'
               '- n1: Foo(A=t1.Translation, B=t1.Rotation) |\n')
    assert len(nodes_titled(b, 'Break Transform')) == 1
    assert has_link(b, 'Break Transform', 'Translation', 'Foo', 'A') and has_link(b, 'Break Transform', 'Rotation', 'Foo', 'B')

    # 4 struct with linked leaf is flattened into dotted pins
    b = _model('# RigGraph: T\n## A\n- n1: Aim(Primary=(Weight=1, Axis=Vec, Target=n2), Secondary=(Weight=0)) |\n- n2: Bar() |\n', {'Vec': ('vec', '')})
    aim = b.byid['n1']
    names = [p['n'] for p in aim['i']]
    assert 'Primary.Axis' in names and 'Secondary.Weight' in names, names
    assert has_link(b, 'Vec', 'Value', 'Aim', 'Primary.Axis')

    # 5 AnimGraph nested pose + settings + cached pose
    b = _model("# AnimGraph: AnimGraph\nOutput pose = Slot 'DefaultSlot'(Source=Layered blend(Base Pose=Use cached pose 'C'(), Alpha=bAim, Rotation=MakeRotator((P * -1.0), 0.0, 0.0)){Settings: A=1, B=Foo})\n"
               "## Cached poses\n- 'C' = StateMachine[Loco]\n", {'bAim': ('bool', ''), 'P': ('real', '')})
    assert has_link(b, 'Slot', 'Pose', 'Output Pose', 'Result')
    assert has_link(b, 'Layered blend', 'Pose', 'Slot', 'Source')
    lb = nodes_titled(b, 'Layered blend')[0]
    assert lb['st'] == ['A=1', 'B=Foo'], lb['st']
    assert any(l['d'] and b.byid[l['a']]['t'] == 'Save cached pose' for l in b.links), 'dashed cache link'
    assert has_link(b, 'State Machine', 'Pose', 'Save cached pose', 'Pose')
    assert nodes_titled(b, 'MakeRotator') and nodes_titled(b, '*'), 'pure nodes inside anim args'

    # 6 Blueprint statement: names with spaces, targets, comparison
    b = _model('# EventGraph: E\n- n1 Branch | Condition=(n2.AxisValue > 0.0) | then->n2\n'
               '- n2 Set Foo | Gravity Scale=0.0 Velocity=0, 0, 0 Start=Capsule Component.K2_GetComponentLocation() | then->n1\n',
               {'Capsule Component': ('obj', '')})
    n2 = b.byid['n2']
    assert [p['n'] for p in n2['i'] if p['t'] != 'exec'] == ['Gravity Scale', 'Velocity', 'Start'], [p['n'] for p in n2['i']]
    assert [p for p in n2['i'] if p['n'] == 'Velocity'][0]['v'] == '0, 0, 0'
    assert has_link(b, 'Capsule Component', 'Value', 'K2_GetComponentLocation', 'Target')
    assert has_link(b, 'Set Foo', 'then', 'Branch', 'Execute')
    assert has_link(b, 'Set Foo', 'AxisValue', '>', 'A')
    # 7 unparseable line becomes a raw node, no crash
    b = _model('# RigGraph: T\n- n1: Foo( | \n')
    assert b.byid['n1']['k'] in ('raw', 'exec', 'event') and len(b.nodes) >= 1
    print('selftest: all assertions passed')


def main(argv=None):
    ap = argparse.ArgumentParser(description='Markdown graph export -> self-contained HTML viewer')
    ap.add_argument('input', nargs='?')
    ap.add_argument('-o', '--output', help='output .html (file mode) or output directory (directory mode)')
    ap.add_argument('--title')
    ap.add_argument('--selftest', action='store_true')
    ap.add_argument('--quiet', action='store_true')
    args = ap.parse_args(argv)
    if args.selftest:
        selftest()
        return 0
    if not args.input:
        ap.error('input required')
    if os.path.isdir(args.input):
        outdir = args.output or os.path.join(args.input, '_graphview')
        rows = convert_dir(args.input, outdir)
        tn = tl = tr = 0
        for rel, out, st, ttl, err in rows:
            print('%-70s nodes=%-4d links=%-4d raw=%-3d%s' % (rel.replace('\\', '/'), st['nodes'], st['links'], st['raw'], ('  ERROR ' + err) if err else ''))
            tn += st['nodes']
            tl += st['links']
            tr += st['raw']
        print('files=%d nodes=%d links=%d raw=%d  -> %s' % (len(rows), tn, tl, tr, os.path.join(outdir, 'index.html')))
        return 1 if any(r[4] for r in rows) else 0
    out, st, model = convert_file(args.input, args.output, args.title)
    print('%s: nodes=%d links=%d raw=%d' % (out, st['nodes'], st['links'], st['raw']))
    if st['raw']:
        print('warning: %d line(s) could not be parsed (shown as raw nodes)' % st['raw'], file=sys.stderr)
    for p in model['problems']:
        print('lesson warning: ' + p, file=sys.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
