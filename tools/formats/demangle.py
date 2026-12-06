"""Demangler for the old CodeWarrior / GCC 2 C++ name mangling used in SLUS_205.78.

    tick__14ClDecalManagerFi                 -> ClDecalManager::tick(int)
    SetMatrix__10CEngineObjFRC8ClMatrix       -> CEngineObj::SetMatrix(const ClMatrix &)
    isVisible__9ClFrustumCFRC8ClVectorRi      -> ClFrustum::isVisible(const ClVector &, int &) const
    __ct__14ClShadowVolumeFP9CModelBin        -> ClShadowVolume::ClShadowVolume(CModelBin *)

Use as a module (demangle(name) -> dict or None) or:
    python -I tools/formats/demangle.py <name> ...
"""
import sys

BUILTIN = {"v": "void", "c": "char", "s": "short", "i": "int", "l": "long", "x": "long long",
           "f": "float", "d": "double", "r": "long double", "b": "bool", "w": "wchar_t",
           "e": "...", "q": "__int128"}

OPERATORS = {"nw": "new", "dl": "delete", "vn": "new[]", "vd": "delete[]", "as": "=",
             "eq": "==", "ne": "!=", "lt": "<", "gt": ">", "le": "<=", "ge": ">=",
             "pl": "+", "mi": "-", "ml": "*", "dv": "/", "md": "%", "apl": "+=", "ami": "-=",
             "amu": "*=", "adv": "/=", "amd": "%=", "aor": "|=", "aad": "&=", "aer": "^=",
             "als": "<<=", "ars": ">>=", "ls": "<<", "rs": ">>", "nt": "!", "co": "~",
             "ad": "&", "or": "|", "er": "^", "aa": "&&", "oo": "||", "pp": "++", "mm": "--",
             "vc": "[]", "cl": "()", "rf": "->", "rm": "->*", "cm": ","}


class Fail(Exception):
    pass


class P:
    def __init__(self, s):
        self.s, self.i, self.args = s, 0, []

    def peek(self):
        return self.s[self.i] if self.i < len(self.s) else ""

    def take(self):
        if self.i >= len(self.s):
            raise Fail()
        c = self.s[self.i]
        self.i += 1
        return c

    def number(self):
        j = self.i
        while self.i < len(self.s) and self.s[self.i].isdigit():
            self.i += 1
        if j == self.i:
            raise Fail()
        return int(self.s[j:self.i])

    def name(self):
        n = self.number()
        if self.i + n > len(self.s):
            raise Fail()
        v = self.s[self.i:self.i + n]
        self.i += n
        return v

    def qualified(self):
        """Q<n><names> or Q_<n>_<names> or a single length-prefixed name -> list of parts."""
        if self.peek() == "Q":
            self.take()
            if self.peek() == "_":
                self.take()
                n = self.number()
                if self.take() != "_":
                    raise Fail()
            else:
                n = int(self.take())
            return [self.name() for _ in range(n)]
        return [self.name()]

    def type(self):
        quals = []
        while self.peek() in ("C", "V", "U", "S"):
            c = self.take()
            quals.append({"C": "const", "V": "volatile", "U": "unsigned", "S": "signed"}[c])
        c = self.peek()
        if c == "P":
            self.take()
            t = self.type()
            if "(*)" not in t:  # a function type already reads as a pointer
                t += " *"
        elif c == "R":
            self.take()
            t = self.type() + " &"
        elif c == "A":
            self.take()
            n = self.number()
            if self.take() != "_":
                raise Fail()
            t = "%s[%d]" % (self.type(), n)
        elif c == "F":
            self.take()
            ps = self.params(stop="_")
            self.take()
            ret = self.type()
            t = "%s (*)(%s)" % (ret, ", ".join(ps))
        elif c == "M":
            self.take()
            cls = "::".join(self.qualified())
            inner = self.type()
            t = "%s %s::*" % (inner, cls)
        elif c.isdigit() or c == "Q":
            t = "::".join(self.qualified())
        elif c in BUILTIN:
            self.take()
            t = BUILTIN[c]
        else:
            raise Fail()
        if quals:
            if t.endswith("*") or t.endswith("&"):
                # const applies to the pointee in this scheme: CP = pointer to const? no -
                # GCC2 puts qualifiers before the pointee type, e.g. PCc = const char *.
                pass
            t = " ".join(quals) + " " + t
        return t

    def params(self, stop=None):
        out = []
        while self.i < len(self.s) and self.peek() != stop:
            c = self.peek()
            if c == "T":  # repeat earlier parameter
                self.take()
                k = int(self.take())
                if k - 1 >= len(out):
                    raise Fail()
                out.append(out[k - 1])
            elif c == "N":  # N<count><index>
                self.take()
                cnt = int(self.take())
                k = int(self.take())
                if k - 1 >= len(out):
                    raise Fail()
                out.extend([out[k - 1]] * cnt)
            else:
                out.append(self.type())
        return out


def _try(func, rest):
    """rest = what follows 'func__'. Returns dict or raises Fail."""
    p = P(rest)
    cls = []
    const = False
    if p.peek() and p.peek() != "F":
        cls = p.qualified()
    if p.peek() == "C":
        p.take()
        const = True
    params = None
    if p.peek() == "F":
        p.take()
        params = p.params()
        if params == ["void"]:
            params = []
    if p.i != len(rest):
        raise Fail()
    if not cls and params is None:
        raise Fail()
    return {"class": "::".join(cls), "func": func, "params": params, "const": const}


def demangle(sym):
    if "__" not in sym[1:] and not sym.startswith("__"):
        return None
    starts = [i for i in range(len(sym) - 1) if sym[i:i + 2] == "__"]
    for i in starts:
        func = sym[:i]
        rest = sym[i + 2:]
        if not func:
            # special names: __ct__, __dt__, __op__, __vt__ handled below
            continue
        try:
            r = _try(func, rest)
        except (Fail, ValueError, IndexError):
            continue
        last = r["class"].split("::")[-1] if r["class"] else ""
        if func == "__ct":
            r["func"] = last
        elif func == "__dt":
            r["func"] = "~" + last
        elif func.startswith("__op"):
            r["func"] = "operator " + func[4:]
        elif func.startswith("__") and func[2:] in OPERATORS:
            r["func"] = "operator" + OPERATORS[func[2:]]
        return r
    return None


def pretty(sym):
    r = demangle(sym)
    if not r:
        return sym
    s = (r["class"] + "::" if r["class"] else "") + r["func"]
    if r["params"] is not None:
        s += "(" + ", ".join(r["params"]) + ")"
    if r["const"]:
        s += " const"
    return s


if __name__ == "__main__":
    for a in sys.argv[1:]:
        print(pretty(a))
