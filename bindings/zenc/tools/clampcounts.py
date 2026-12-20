import re
import sys

path = sys.argv[1]
text = open(path).read()

pair = re.compile(r"n::arr<([A-Za-z0-9_ ]+)>\(a\[(\d+)\]\),(\s*)zc::cnum\(a\[(\d+)\]\.i32\)")
function = re.compile(r"^ *void t_zp_\w+\(Slot ?\*a?\)[^\n]*(?:\n(?!\n).*)*", re.M)


def rewrite(match):
    block = match.group(0)
    found = []

    def swap(m):
        found.append((m.group(1), int(m.group(2)), int(m.group(4))))
        return "n::arr<%s>(a[%s]),%sc%s" % (m.group(1), m.group(2), m.group(3), m.group(4))

    block = pair.sub(swap, block)
    if not found:
        return block
    brace = block.index("{")
    lines = ""
    for element, array, count in found:
        lines += " const int32_t c%d = clampCount(a[%d].i32, n::arrLen<%s>(a[%d]));" % (count, count, element, array)
    return block[: brace + 1] + lines + block[brace + 1 :]


text = function.sub(rewrite, text)
helper = "namespace\n{\ninline int32_t clampCount(int32_t count, int32_t length)\n{\n    return count < length ? count : length;\n}\n\n"
text = text.replace("namespace\n{\n", helper, 1)
open(path, "w").write(text)
