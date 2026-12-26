"""Writes lib/cksearch_tables.h: what each character becomes when text is made ready for searching.

    python tools/cksearch_tables.py

Run it from C:\\CKit. The result depends on the Unicode version of the Python that runs it, which the file states.
"""
import sys
import unicodedata as u

# Letters that Unicode does not take apart, but that people type without their stroke.
SPECIAL = {"ø": "o", "đ": "d", "ł": "l", "ħ": "h", "ı": "i", "æ": "ae", "œ": "oe", "þ": "th", "ð": "d", "ŋ": "n", "ĸ": "k", "ſ": "s", "ƒ": "f"}


def strip(s):
    return "".join(c for c in u.normalize("NFKD", s) if not u.category(c).startswith("M"))


def fold(ch):
    s = strip(strip(ch).casefold())
    return "".join(SPECIAL.get(x, x) for x in s)


def main():
    gone, folds = [], []  # gone: (code, kind) with kind 0 a separator, 1 an accent that is dropped
    for c in range(0x80, 0x110000):
        if 0xAC00 <= c <= 0xD7A3 or 0xD800 <= c <= 0xDFFF:  # Korean syllables stay whole
            continue
        ch = chr(c)
        cat = u.category(ch)
        if cat in ("Cn", "Co"):
            continue
        if cat[0] == "M":
            gone.append((c, 1))
            continue
        f = fold(ch)
        if cat[0] in "PSZC" and cat != "No":
            # a sign that stands for letters or digits (a trademark sign, a circled letter) is searched as those
            if cat[0] == "S" and f != ch and f and all(x.isalnum() for x in f):
                folds.append((c, f))
            else:
                gone.append((c, 0))
            continue
        if f != ch and 0 < len(f) <= 4:
            keep = "".join(x for x in f if x.isalnum())
            if keep and keep != ch:
                folds.append((c, keep))
    ranges = []
    for c, kind in gone:
        if ranges and ranges[-1][1] == c - 1 and ranges[-1][2] == kind:
            ranges[-1][1] = c
        else:
            ranges.append([c, c, kind])
    pool, to = [], []
    for c, f in folds:
        if len(f) == 1:
            to.append(ord(f))
        else:
            to.append(0x80000000 | len(pool))
            pool.append(len(f))
            pool.extend(ord(x) for x in f)

    def rows(values, fmt, per):
        out = []
        for i in range(0, len(values), per):
            out.append("    " + ", ".join(fmt % v for v in values[i : i + per]) + ",")
        return "\n".join(out)

    with open("lib/cksearch_tables.h", "w", newline="\n", encoding="utf-8") as h:
        h.write("/* cksearch_tables.h - Unicode %s tables for cksearch.c: which characters separate words, which are accents, and\n" % u.unidata_version)
        h.write("   what the others become without accent and in small letters. Made by tools/cksearch_tables.py. Do not edit. */\n\n")
        h.write("/* first, last, kind: 0 separates words, 1 is an accent and is dropped */\n")
        h.write("static const uint32_t gone_ranges[%d][3] = {\n" % len(ranges))
        h.write("\n".join("    " + ", ".join("{0x%X, 0x%X, %d}" % tuple(r) for r in ranges[i : i + 6]) + "," for i in range(0, len(ranges), 6)))
        h.write("\n};\n\n/* a character, in rising order ... */\n")
        h.write("static const uint32_t fold_from[%d] = {\n%s\n};\n\n" % (len(folds), rows([c for c, _ in folds], "0x%X", 12)))
        h.write("/* ... and what it becomes: one character, or with the top bit set the place in fold_pool of a count and that many */\n")
        h.write("static const uint32_t fold_to[%d] = {\n%s\n};\n\n" % (len(folds), rows(to, "0x%X", 10)))
        h.write("static const uint32_t fold_pool[%d] = {\n%s\n};\n" % (len(pool), rows(pool, "0x%X", 14)))
    print("%d ranges, %d folds, %d in the pool" % (len(ranges), len(folds), len(pool)))


if __name__ == "__main__":
    sys.exit(main())
