import argparse
import pathlib
import shlex
import struct
import subprocess
import sys
import zlib

BACKENDS = ["gl", "vulkan", "d3d12"]
COMMON = ["../common/DxMath.cs", "../common/Dds.cs", "../common/SdkMesh.cs", "../common/Camera.cs", "../common/Controls.cs", "../common/SrgbTarget.cs", "../common/XnaCollision.cs", "../common/Jpeg.cs"]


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


CONSOLE = ["BasicCompute11", "ComputeShaderSort11"]
SIMULATIONS = ["NBodyGravityCS11", "FluidCS11"]
SCENES = {
    "CascadedShadowMaps11": "shadows",
    "VarianceShadows11": "shadows",
    "ContactHardeningShadows11": "shadows",
    "HDRToneMappingCS11": "hdr",
}


def read_floats(path):
    data = pathlib.Path(path).read_bytes()
    return struct.unpack("<%df" % (len(data) // 4), data)


def compare_floats(a, b):
    if len(a) != len(b):
        return None
    same = 0
    worst = 0.0
    for x, y in zip(a, b):
        if struct.pack("<f", x) == struct.pack("<f", y):
            same += 1
        else:
            worst = max(worst, abs(x - y))
    return same, len(a), worst


def run_script(args, here, lib, script, backend, extra):
    command = shlex.split(args.wrapper) + [args.host, "run", "--lib", str(lib)]
    for common in COMMON:
        command += ["--lib", str((here / "tools" / common).resolve())]
    command += [str(script), backend] + extra
    return subprocess.run(command, capture_output=True, text=True)


def pair_names(names):
    for i in range(len(names)):
        for j in range(i + 1, len(names)):
            yield names[i], names[j]


def main():
    parser = argparse.ArgumentParser(description="Runs the dx11 tutorials and compute samples on every backend and compares them.")
    parser.add_argument("--host", required=True, help="path of prisma_cs")
    parser.add_argument("--out", required=True, help="folder for the screenshots")
    parser.add_argument("--wrapper", default="", help="command put in front of the host, e.g. 'sh docs/notes/d3d12/run-d3d12.sh'")
    parser.add_argument("--time", default="1.0")
    parser.add_argument("--tutorials", default="1,2,3,4,5,6,7,8,9,10,11,12,13,14",
                        help="tutorial numbers and compute sample names (BasicCompute11, ComputeShaderSort11, NBodyGravityCS11, FluidCS11, CascadedShadowMaps11, VarianceShadows11, ContactHardeningShadows11, HDRToneMappingCS11)")
    parser.add_argument("--backends", default=",".join(BACKENDS))
    parser.add_argument("--sim-frames", default="100", help="steps of the NBodyGravityCS11 and FluidCS11 runs")
    parser.add_argument("--sim-time", default="0.005", help="time step of the FluidCS11 runs")
    parser.add_argument("--drift", default="", help="step counts, e.g. 1,2,3,5,10: compares the particle buffers of the simulations after each")
    parser.add_argument("--scene-args", default="", help="extra arguments of the shadow and HDR samples, e.g. 'visualize 1 pcf 3'")
    parser.add_argument("--sim-args", default="", help="extra arguments of the simulations, e.g. 'mode simple'")
    args = parser.parse_args()

    here = pathlib.Path(__file__).resolve().parent.parent
    lib = here.parent.parent / "bindings" / "zenc" / "ZPrisma.cs"
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    backends = args.backends.split(",")
    print("%-18s %-16s %9s %9s" % ("sample", "pair", "max delta", "pixels"))
    failed = False
    for number in args.tutorials.split(","):
        if number not in CONSOLE and number not in SIMULATIONS and number not in SCENES and not (number.isdigit() and 1 <= int(number) <= 14):
            print("unknown sample '%s': use 1-14, %s" % (number, ", ".join(CONSOLE + SIMULATIONS + list(SCENES))), file=sys.stderr)
            return 2
        if number in CONSOLE:
            name = number
            script = here / "compute" / name / (name + ".cs")
            for backend in backends:
                run = run_script(args, here, lib, script, backend, [])
                skipped = [line for line in run.stdout.splitlines() if line.startswith("SKIP:")]
                passed = [line for line in run.stdout.splitlines() if line.startswith("PASS:")]
                if run.returncode == 0 and passed:
                    print("%-18s %-16s %s" % (name, backend, passed[0]))
                elif run.returncode == 0 and skipped:
                    print("%-18s %-16s %s" % (name, backend, skipped[0]))
                else:
                    print("%-18s %-16s FAILED %s" % (name, backend, (run.stdout + run.stderr).strip()))
                    failed = True
            continue
        simulation = number in SIMULATIONS
        if simulation:
            name = number
            script = here / "compute" / name / (name + ".cs")
        elif number in SCENES:
            name = number
            script = here / SCENES[number] / name / (name + ".cs")
        else:
            name = "Tutorial%02d" % int(number)
            script = here / name / (name + ".cs")
        shots = {}
        dumps = {}
        for backend in backends:
            shot = out / ("%s_%s.png" % (name, backend))
            dump = out / ("%s_%s.bin" % (name, backend))
            shot.unlink(missing_ok=True)
            dump.unlink(missing_ok=True)
            if simulation:
                extra = ["frames", args.sim_frames, "time", args.sim_time, "dump", str(dump), "--shot", str(shot)] + shlex.split(args.sim_args)
            else:
                extra = ["frames", "1", "time", args.time, "--shot", str(shot)]
                if number in SCENES:
                    extra += shlex.split(args.scene_args)
            run = run_script(args, here, lib, script, backend, extra)
            skipped = [line for line in run.stdout.splitlines() if line.startswith("SKIP:")]
            if run.returncode == 0 and not shot.exists() and skipped:
                print("%-18s %-16s %s" % (name, backend, skipped[0]))
                continue
            if run.returncode != 0 or not shot.exists():
                print("%-18s %-16s FAILED %s" % (name, backend, (run.stdout + run.stderr).strip()))
                failed = True
                continue
            shots[backend] = read_png(shot)
            if simulation:
                if dump.exists():
                    dumps[backend] = read_floats(dump)
                else:
                    print("%-18s %-16s FAILED no dump file" % (name, backend))
                    failed = True
        for first, second in pair_names(list(shots)):
            result = compare(shots[first], shots[second])
            if result is None:
                print("%-18s %-16s different sizes" % (name, first + " / " + second))
                failed = True
            else:
                print("%-18s %-16s %9d %9d" % (name, first + " / " + second, result[0], result[1]))
        for first, second in pair_names(list(dumps)):
            result = compare_floats(dumps[first], dumps[second])
            if result is None:
                print("%-18s %-16s different buffer sizes" % (name, first + " / " + second))
                failed = True
            else:
                print("%-18s %-16s buffer: %d of %d floats bit-identical, max |delta| %.6g" % (name, first + " / " + second, result[0], result[1], result[2]))

    if args.drift:
        print()
        print("%-18s %6s %-16s %s" % ("sample", "steps", "pair", "particle buffer"))
        for name in SIMULATIONS:
            if name not in args.tutorials.split(","):
                continue
            script = here / "compute" / name / (name + ".cs")
            for steps in args.drift.split(","):
                dumps = {}
                for backend in backends:
                    dump = out / ("%s_%s_%s.bin" % (name, backend, steps))
                    dump.unlink(missing_ok=True)
                    extra = ["frames", steps, "time", args.sim_time, "dump", str(dump)] + shlex.split(args.sim_args)
                    run = run_script(args, here, lib, script, backend, extra)
                    if run.returncode != 0 or not dump.exists():
                        print("%-18s %6s %-16s FAILED %s" % (name, steps, backend, (run.stdout + run.stderr).strip()))
                        failed = True
                        continue
                    dumps[backend] = read_floats(dump)
                for first, second in pair_names(list(dumps)):
                    result = compare_floats(dumps[first], dumps[second])
                    if result is None:
                        print("%-18s %6s %-16s different buffer sizes" % (name, steps, first + " / " + second))
                        failed = True
                    else:
                        print("%-18s %6s %-16s %d of %d floats bit-identical, max |delta| %.6g" % (name, steps, first + " / " + second, result[0], result[1], result[2]))
    return 1 if failed else 0


sys.exit(main())
