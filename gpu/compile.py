"""Compiles gpu/shaders/*.glsl into gpu/shaders.h: python gpu/compile.py [path of glslangValidator]"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

here = Path(__file__).parent
compiler = sys.argv[1] if len(sys.argv) > 1 else "glslangValidator"
# file, stage, macros ("" for a file with one shader)
FILES = [
    ("vertex", "vert", ["PASS", "SPRITE", "BENT_SPRITE", "LINE", "BENT_LINE", "GRID", "GLOW", "BACKDROP", "POINT"]),
    ("pixel", "frag", ["DARKEN", "COPY", "TINT", "TINT_SQUARED", "LINE", "LINE_FADING", "LINE_BRIGHT", "POINT", "GLOW",
                       "BACKDROP", "SHRINK", "BLUR_X", "BLUR_Y", "MIX_2", "MIX_5", "MIX_6"]),
    ("composite", "frag", [""]),
    ("resolve", "comp", [""]),
]
out = ["// Made by gpu/compile.py from gpu/shaders/. Do not edit.", "#pragma once", "#include <cstdint>", "",
       "namespace gw2::shaders {"]
with tempfile.TemporaryDirectory() as folder:
    for file, stage, macros in FILES:
        for macro in macros:
            name = file + "_" + macro.lower() if macro else file
            result = Path(folder) / "out.spv"
            command = [compiler, "-V", "--target-env", "vulkan1.2", "-g0", "-S", stage, "-o", str(result)]
            command += [f"-D{macro}"] if macro else []
            run = subprocess.run(command + [str(here / "shaders" / f"{file}.glsl")], capture_output=True, text=True)
            if run.returncode:
                sys.exit(f"{name}:\n{run.stdout}{run.stderr}")
            data = result.read_bytes()
            words = [f"0x{int.from_bytes(data[i:i + 4], 'little'):08x}" for i in range(0, len(data), 4)]
            out.append(f"inline constexpr uint32_t {name}[] = {{")
            out += ["    " + ", ".join(words[i:i + 10]) + "," for i in range(0, len(words), 10)]
            out.append("};")
out += ["}  // namespace gw2::shaders", ""]
(here / "shaders.h").write_text("\n".join(out), encoding="utf-8", newline="\n")
print("shaders.h:", sum(1 for l in out if l.startswith("inline")), "shaders")
