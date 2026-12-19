import argparse
import pathlib
import shlex
import struct
import subprocess
import sys
import zlib

BACKENDS = ["gl", "vulkan", "d3d12"]
COMMON = ["../common/DxMath.cs", "../common/Dds.cs", "../common/SdkMesh.cs", "../common/Camera.cs", "../common/Controls.cs", "../common/SrgbTarget.cs"]


def read_png(path):
    data = pathlib.Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit("compare: %s is not a PNG" % path)
    at = 8
    idat = b""
    width = height = channels = 0
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + size]
        if kind == b"IHDR":
            width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or interlace != 0 or colour not in (2, 6):
                sys.exit("compare: %s is not 8-bit RGB or RGBA without interlacing" % path)
            channels = 3 if colour == 2 else 4
        elif kind == b"IDAT":
            idat += body
        at += 12 + size
    raw = zlib.decompress(idat)
    stride = width * channels
    rows = []
    previous = bytearray(stride)
    at = 0
    for _ in range(height):
        filter_type = raw[at]
        line = bytearray(raw[at + 1:at + 1 + stride])
        at += 1 + stride
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            upper_left = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + left) & 255
            elif filter_type == 2:
                line[i] = (line[i] + up) & 255
            elif filter_type == 3:
                line[i] = (line[i] + ((left + up) >> 1)) & 255
            elif filter_type == 4:
                p = left + up - upper_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - upper_left)
                predictor = left if pa <= pb and pa <= pc else (up if pb <= pc else upper_left)
                line[i] = (line[i] + predictor) & 255
        rows.append(line)
        previous = line
    return width, height, channels, rows


def compare(a, b):
    wa, ha, ca, rows_a = a
    wb, hb, cb, rows_b = b
    if (wa, ha) != (wb, hb):
        return None
    worst = 0
    different = 0
    for ra, rb in zip(rows_a, rows_b):
        for x in range(wa):
            pa = ra[x * ca:x * ca + 3]
            pb = rb[x * cb:x * cb + 3]
            delta = max(abs(pa[0] - pb[0]), abs(pa[1] - pb[1]), abs(pa[2] - pb[2]))
            if delta:
                different += 1
                worst = max(worst, delta)
    return worst, different


def main():
    parser = argparse.ArgumentParser(description="Runs the dx11 tutorials on every backend and compares the screenshots.")
    parser.add_argument("--host", required=True, help="path of prisma_cs")
    parser.add_argument("--out", required=True, help="folder for the screenshots")
    parser.add_argument("--wrapper", default="", help="command put in front of the host, e.g. 'sh docs/notes/d3d12/run-d3d12.sh'")
    parser.add_argument("--time", default="1.0")
    parser.add_argument("--tutorials", default="1,2,3,4,5,6,7,8,9,10,11,12,13,14")
    parser.add_argument("--backends", default=",".join(BACKENDS))
    args = parser.parse_args()

    here = pathlib.Path(__file__).resolve().parent.parent
    lib = here.parent.parent / "bindings" / "zenc" / "ZPrisma.cs"
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    backends = args.backends.split(",")
    print("%-10s %-16s %9s %9s" % ("tutorial", "pair", "max delta", "pixels"))
    failed = False
    for number in args.tutorials.split(","):
        name = "Tutorial%02d" % int(number)
        script = here / name / (name + ".cs")
        shots = {}
        for backend in backends:
            shot = out / ("%s_%s.png" % (name, backend))
            shot.unlink(missing_ok=True)
            command = shlex.split(args.wrapper) + [args.host, "run", "--lib", str(lib)]
            for common in COMMON:
                command += ["--lib", str((here / "tools" / common).resolve())]
            command += [str(script), backend, "frames", "1", "time", args.time, "--shot", str(shot)]
            run = subprocess.run(command, capture_output=True, text=True)
            skipped = [line for line in run.stdout.splitlines() if line.startswith("SKIP:")]
            if run.returncode == 0 and not shot.exists() and skipped:
                print("%-10s %-16s %s" % (name, backend, skipped[0]))
                continue
            if run.returncode != 0 or not shot.exists():
                print("%-10s %-16s FAILED %s" % (name, backend, (run.stdout + run.stderr).strip()))
                failed = True
                continue
            shots[backend] = read_png(shot)
        names = list(shots)
        for i in range(len(names)):
            for j in range(i + 1, len(names)):
                result = compare(shots[names[i]], shots[names[j]])
                if result is None:
                    print("%-10s %-16s different sizes" % (name, names[i] + " / " + names[j]))
                    failed = True
                else:
                    print("%-10s %-16s %9d %9d" % (name, names[i] + " / " + names[j], result[0], result[1]))
    return 1 if failed else 0


sys.exit(main())
