#!/usr/bin/env python3
"""Compiles the shaders of FSR 3.1 into the headers that AMD's source needs (*_permutations.h).

AMD has a tool for it that is not part of the SDK. The numbers of the bindings are those of AMD's own libraries.

    shaders.py DXC FIDELITYFX_FOLDER OUTPUT_FOLDER [upscaler] [framegeneration]
"""

import concurrent.futures
import hashlib
import itertools
import os
import re
import struct
import subprocess
import sys

EFFECTS = {
    "upscaler": ("upscalers/fsr3", ["fsr3upscaler"]),
    "framegeneration": ("framegeneration/fsr3", ["frameinterpolation", "opticalflow"]),
}
KINDS = ["constantBuffer", "srvTexture", "uavTexture", "srvBuffer", "uavBuffer", "sampler", "rtAccelerationStructure"]
COUNTS = ["numConstantBuffers", "numSRVTextures", "numUAVTextures", "numSRVBuffers", "numUAVBuffers", "numSamplers"]
COUNTS += ["numRTAccelerationStructures"]


def reflect(code):
    """Returns the entry point and everything the shader binds: kind, name, binding, count, set."""
    words = struct.unpack(f"<{len(code) // 4}I", code)
    names, decorations, types, constants, variables = {}, {}, {}, {}, []
    read_only = set()
    entry = ""

    def text(part):
        return struct.pack(f"<{len(part)}I", *part).split(b"\0")[0].decode()

    i = 5
    while i < len(words):
        op, length = words[i] & 0xFFFF, words[i] >> 16
        a = words[i + 1 : i + length]
        if op == 5:  # OpName
            names[a[0]] = text(a[1:])
        elif op == 15:  # OpEntryPoint
            entry = text(a[2:])
        elif op == 71:  # OpDecorate
            decorations.setdefault(a[0], {})[a[1]] = a[2] if len(a) > 2 else True
        elif op == 72 and a[2] == 24:  # OpMemberDecorate NonWritable
            read_only.add(a[0])
        elif 19 <= op <= 39:  # OpType...
            types[a[0]] = (op, a[1:])
        elif op == 43:  # OpConstant
            constants[a[1]] = a[2]
        elif op == 59:  # OpVariable
            variables.append((a[1], a[0]))
        elif op == 54:  # OpFunction
            break
        i += length

    found = []
    for variable, pointer in variables:
        decoration = decorations.get(variable, {})
        if 33 not in decoration:  # Binding
            continue
        storage, kind_id = types[pointer][1]
        count = 1
        if types[kind_id][0] == 28:  # OpTypeArray
            kind_id, size = types[kind_id][1]
            count = constants[size]
        op, values = types[kind_id]
        if op == 25:  # OpTypeImage
            kind = "srvTexture" if values[5] == 1 else "uavTexture"
        elif op == 26:  # OpTypeSampler
            kind = "sampler"
        elif storage == 2 and 3 not in decorations.get(kind_id, {}):  # Uniform, not BufferBlock
            kind = "constantBuffer"
        else:
            kind = "srvBuffer" if kind_id in read_only else "uavBuffer"
        found.append((kind, names[variable], decoration[33], count, decoration.get(34, 0)))
    return entry, sorted(found, key=lambda resource: resource[2])


def compile_shader(dxc, source, include, options, half):
    arguments = [dxc, "-nologo", "-spirv", "-T", "cs_6_2", "-E", "CS", "-O3", "-fspv-target-env=vulkan1.1"]
    for register, shift in (("t", 0), ("u", 128), ("b", 256), ("s", 320)):
        arguments += [f"-fvk-{register}-shift", str(shift), "all"]
    arguments += ["-I", include, "-DFFX_GPU=1", "-DFFX_HLSL=1", "-DFFX_HLSL_SM=62", f"-DFFX_HALF={int(half)}"]
    arguments += ["-Wno-ignored-attributes"] + (["-enable-16bit-types"] if half else [])
    arguments += [f"-D{name}={value}" for name, value in options]
    output = os.path.join(OUTPUT, "temp", hashlib.md5(repr((source, options, half)).encode()).hexdigest() + ".spv")
    result = subprocess.run(arguments + ["-Fo", output, source], capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"{os.path.basename(source)} {options} half={half}\n{result.stderr[:3000]}")
    with open(output, "rb") as file:
        code = file.read()
    os.remove(output)
    return code


def write_header(path, name, key_options, codes):
    unique = list(dict.fromkeys(codes))
    lines = ["#pragma once", "#include <stdint.h>", ""]
    infos = []
    for index, code in enumerate(unique):
        entry, resources = reflect(code)
        prefix = f"g_{name}_{index}"
        words = struct.unpack(f"<{len(code) // 4}I", code)
        # Words, because shader modules have to be aligned.
        lines.append(f"static const uint32_t {prefix}_data[] = {{")
        lines += [",".join(f"{word}u" for word in words[i : i + 24]) + "," for i in range(0, len(words), 24)]
        lines.append("};")
        counts, pointers = [], []
        for kind in KINDS:
            part = [resource for resource in resources if resource[0] == kind]
            counts.append(f"{len(part)}u")
            if not part:
                pointers.append("nullptr, nullptr, nullptr, nullptr")
                continue
            columns = [
                ("Names", "const char*", ", ".join(f'"{resource[1]}"' for resource in part)),
                ("Bindings", "const uint32_t", ", ".join(str(resource[2]) for resource in part)),
                ("Counts", "const uint32_t", ", ".join(str(resource[3]) for resource in part)),
                ("Spaces", "const uint32_t", ", ".join(str(resource[4]) for resource in part)),
            ]
            for column, kind_of, values in columns:
                lines.append(f"static {kind_of} {prefix}_{kind}{column}[] = {{ {values} }};")
            pointers.append(", ".join(f"{prefix}_{kind}{column}" for column, _, _ in columns))
        infos.append(
            f'{{ (const uint8_t*){prefix}_data, {len(code)}u, "{entry}", {", ".join(counts)}, {", ".join(pointers)} }},'
        )

    lines += ["", f"typedef union {name}_PermutationKey {{", "    struct {"]
    lines += [f"        uint32_t {option} : 1;" for option in key_options]
    lines += ["    };", "    uint32_t index;", f"}} {name}_PermutationKey;", ""]
    lines += [f"typedef struct {name}_PermutationInfo {{", "    const uint8_t* blobData;", "    uint32_t blobSize;"]
    lines += ["    const char* entryName;"] + [f"    uint32_t {count};" for count in COUNTS]
    for kind in KINDS:
        lines.append(f"    const char** {kind}Names;")
        lines += [f"    const uint32_t* {kind}{column};" for column in ("Bindings", "Counts", "Spaces")]
    lines += [f"}} {name}_PermutationInfo;", ""]
    table = ", ".join(str(unique.index(code)) for code in codes)
    lines += [f"static const uint32_t g_{name}_IndirectionTable[] = {{ {table} }};", ""]
    lines += [f"static const {name}_PermutationInfo g_{name}_PermutationInfo[] = {{"] + infos + ["};", ""]
    with open(path, "w", newline="\n") as file:
        file.write("\n".join(lines))
    return len(unique)


def build(dxc, sdk, effect, pool):
    folder, parts = EFFECTS[effect]
    include = os.path.join(sdk, folder, "include", "gpu")
    jobs = []
    for part in parts:
        with open(os.path.join(sdk, folder, "internal", f"ffx_{part}_shaderblobs.cpp")) as file:
            source = file.read()
        macro = re.search(
            r"#define POPULATE_PERMUTATION_KEY.*?\n\n|#define POPULATE_PERMUTATION_KEY.*?;\s*\n(?!key)", source, re.S
        )
        options = list(dict.fromkeys(re.findall(r"key\.(FFX_\w+)", macro.group(0) if macro else "")))
        for name in dict.fromkeys(re.findall(r"#include <(ffx_\w+?)_permutations\.h>", source)):
            base = re.sub(r"(_wave64)?(_16bit)?$", "", name)
            jobs.append((name, base, options, os.path.join(sdk, folder, "internal", "shaders", base + ".hlsl")))

    # Vulkan has no shader model, so AMD's code never asks for the wave64 versions. They are the normal ones here.
    results = {}
    for name, base, options, source in jobs:
        half = name.endswith("_16bit")
        for values in itertools.product((0, 1), repeat=len(options)):
            pairs = tuple(zip(options, values[::-1]))  # The first option is the lowest bit.
            key = (source, pairs, half)
            if key not in results:
                results[key] = pool.submit(compile_shader, dxc, source, include, pairs, half)
    for name, base, options, source in jobs:
        half = name.endswith("_16bit")
        codes = []
        for values in itertools.product((0, 1), repeat=len(options)):
            codes.append(results[(source, tuple(zip(options, values[::-1])), half)].result())
        count = write_header(os.path.join(OUTPUT, name + "_permutations.h"), name, options or ["unused"], codes)
        if "wave64" not in name:
            print(f"{name}: {len(codes)} combinations, {count} different shaders", flush=True)


if __name__ == "__main__":
    DXC, SDK, OUTPUT = sys.argv[1:4]
    os.makedirs(os.path.join(OUTPUT, "temp"), exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 4) - 2)) as threads:
        for wanted in sys.argv[4:] or EFFECTS:
            build(DXC, SDK, wanted, threads)
    os.rmdir(os.path.join(OUTPUT, "temp"))
