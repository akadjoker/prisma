import argparse
import json
import pathlib
import re
import struct
import subprocess
import sys
import tempfile

STAGES = {"vert": 0, "frag": 1, "comp": 2, "geom": 3, "tesc": 4, "tese": 5, "task": 6, "mesh": 7}
UNIFORM_BLOCK, TEXTURE, STORAGE_BUFFER, STORAGE_TEXTURE = 0, 1, 2, 3
PUSH_FLOAT, PUSH_INT, PUSH_UINT = 4, 5, 6
SPEC_FLOAT, SPEC_INT, SPEC_UINT, SPEC_BOOL = 7, 8, 9, 10
BINDLESS, ACCELERATION_STRUCTURE = 11, 12
GROUPS = [("ubos", UNIFORM_BLOCK), ("textures", TEXTURE), ("ssbos", STORAGE_BUFFER), ("images", STORAGE_TEXTURE),
          ("separate_images", None), ("separate_samplers", None)]
EMIT_FIXUP = "{ gl_Position.z = 2.0 * gl_Position.z - gl_Position.w; EmitVertex(); }"


def run(cmd, what):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("shaderpack: %s failed\n%s%s" % (what, r.stdout, r.stderr))
    return r.stdout


def try_run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def push_bindings(reflection, glsl, vulkan_only, source):
    pushes = reflection.get("push_constants", [])
    if not pushes:
        return []
    block_type = pushes[0]["type"]
    block = reflection["types"][block_type]
    members = block["members"]
    if vulkan_only:
        instance = pushes[0]["name"]
        names = [m["name"] for m in members]
    else:
        body = re.search(r"\nstruct %s\n\{\n([^}]*)\};\n" % re.escape(block["name"]), glsl)
        inst = re.search(r"\nuniform %s ([A-Za-z_0-9]+);" % re.escape(block["name"]), glsl)
        if not body or not inst:
            sys.exit("shaderpack: %s: push constant block %s not found in the GLSL" % (source, block["name"]))
        instance = inst.group(1)
        names = re.findall(r"([A-Za-z_0-9]+);", body.group(1))
    if len(names) != len(members):
        sys.exit("shaderpack: %s: push constant block %s not found in the GLSL" % (source, block["name"]))
    out = []
    for name, member in zip(names, members):
        kinds = {"float": PUSH_FLOAT, "int": PUSH_INT, "uint": PUSH_UINT, "bool": PUSH_UINT}
        if member["type"] not in kinds or "array" in member:
            sys.exit("shaderpack: %s: push constant '%s' must be a float, int, uint or bool scalar" % (source, name))
        out.append((kinds[member["type"]], member["offset"] // 4, 0, "%s.%s" % (instance, name)))
    return out


# As drop_unused_samplers in cmake/ShaderHeader.cmake.
def drop_unused_samplers(text):
    declaration = r"(?:layout\([^)\n]*\) )?uniform (?:[a-z]+p )?[iu]?sampler[A-Za-z0-9]+ (\w+)[^;\n]*;\n"

    def keep(match):
        return match.group(0) if re.search(r"\b%s\b" % match.group(1), text[match.end():]) else ""

    return re.sub(declaration, keep, text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--glslang", required=True)
    ap.add_argument("--spirv-cross", dest="cross", required=True)
    ap.add_argument("source")
    ap.add_argument("output")
    a = ap.parse_args()

    with tempfile.TemporaryDirectory() as work:
        spv = str(pathlib.Path(work) / "shader.spv")
        code = pathlib.Path(a.source).read_text()
        env = ["--target-env", "spirv1.4"] if ("GL_EXT_mesh_shader" in code or "GL_EXT_ray_query" in code) else []
        run([a.glslang, "-V", "--quiet"] + env + ["-o", spv, a.source], a.source)
        reflection = json.loads(run([a.cross, spv, "--reflect"], a.source + ": reflection"))
        mode = reflection["entryPoints"][0]["mode"]
        if mode not in STAGES:
            sys.exit("shaderpack: %s: unsupported shader stage '%s'" % (a.source, mode))
        stage = STAGES[mode]

        min_es = 300
        if mode == "comp":
            min_es = 310
        elif mode in ("geom", "tesc", "tese"):
            min_es = 320
        vulkan_only = "GL_EXT_buffer_reference" in code or mode in ("task", "mesh")

        bindings = []
        structures = reflection.get("acceleration_structures", [])
        if structures:
            vulkan_only = True
        for b in structures:
            if b["set"] != 5:
                sys.exit("shaderpack: %s: acceleration structure '%s' outside set 5" % (a.source, b["name"]))
            bindings.append((ACCELERATION_STRUCTURE, b["binding"], 0, b["name"]))
        bindless = False
        for group, kind in GROUPS:
            for b in reflection.get(group, []):
                if group in ("ssbos", "images"):
                    min_es = max(min_es, 310)
                if b.get("set", 0) == 4:
                    vulkan_only = True
                    if not bindless:
                        bindless = True
                        bindings.append((BINDLESS, 0, 0, ""))
                    continue
                if kind is None:
                    sys.exit("shaderpack: %s: separate image or sampler '%s' outside the bindless set 4" % (a.source, b["name"]))
                if "CubeArray" in b.get("type", ""):
                    min_es = 320
                bindings.append((kind, b["binding"], 1 if group == "ssbos" and b.get("readonly") else 0, b["name"]))

        fixup = ["--fixup-clipspace"] if mode in ("vert", "tese") else []
        glsl = None
        essl = {}
        inner = None
        if not vulkan_only:
            glsl = run([a.cross, spv, "--no-es", "--version", "460"], a.source + ": GLSL 460")
            glsl = drop_unused_samplers(glsl)
        bindings += push_bindings(reflection, glsl, vulkan_only, a.source)
        spec_kinds = {"float": SPEC_FLOAT, "int": SPEC_INT, "uint": SPEC_UINT, "bool": SPEC_BOOL}
        for c in reflection.get("specialization_constants", []):
            if c["type"] not in spec_kinds:
                sys.exit("shaderpack: %s: specialization constant '%s' must be a float, int, uint or bool" % (a.source, c["name"]))
            bindings.append((spec_kinds[c["type"]], c["id"], 0, c["name"]))
        if not vulkan_only:
            for version in (300, 310, 320):
                if version < min_es:
                    continue
                text = try_run([a.cross, spv, "--es", "--version", str(version)] + fixup)
                if text is None:
                    continue
                text = drop_unused_samplers(text)
                if mode == "geom":
                    text = text.replace("EmitVertex();", EMIT_FIXUP)
                if mode == "frag" and re.search(r"index = 1\)", text):
                    text = re.sub(r"^(#version [^\n]*\n)", "\\1#extension GL_EXT_blend_func_extended : require\n", text, count=1)
                essl[version] = text
            if mode in ("vert", "tese"):
                inner = try_run([a.cross, spv, "--es", "--version", "320"])
                if inner is not None:
                    inner = drop_unused_samplers(inner)
        spirv = pathlib.Path(spv).read_bytes()

    out = bytearray(b"ZPS2")
    out += struct.pack("<II", stage, len(bindings))
    for kind, slot, flags, name in bindings:
        raw = name.encode()
        out += struct.pack("<IIII", kind, slot, flags, len(raw)) + raw
    for section in (spirv, glsl, essl.get(300), essl.get(310), essl.get(320), inner):
        raw = b"" if section is None else (section if isinstance(section, bytes) else section.encode())
        out += struct.pack("<I", len(raw)) + raw
    pathlib.Path(a.output).parent.mkdir(parents=True, exist_ok=True)
    pathlib.Path(a.output).write_bytes(bytes(out))


if __name__ == "__main__":
    main()
