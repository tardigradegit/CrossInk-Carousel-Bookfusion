"""Rasterize the Plus UI at 150% without changing reader fonts or other boards."""
from pathlib import Path
import re
import subprocess
import sys


def generate(root, output):
    fonts = root / "lib/EpdFont/builtinFonts"
    converter = root / "lib/EpdFont/scripts/fontconvert.py"
    output.mkdir(parents=True, exist_ok=True)
    for slot, size in [(8, 12), (10, 15), (12, 18)]:
        for style in (["Regular"] if slot == 8 else ["Regular", "Bold"]):
            name = f"inter_{slot}_{style.lower()}"
            original = fonts / (name + ".h")
            dest = output / (name + ".h")
            sources = [fonts / "source" / family / f"{family}-{style}.ttf"
                       for family in ("Inter", "NotoSansHebrew", "NotoSansArabic", "ChareInk7")]
            if dest.exists() and all(p.stat().st_mtime < dest.stat().st_mtime
                                     for p in [original, converter, root / "scripts/metalio_fonts.py", *sources]):
                continue
            # Request the Unicode ranges of the matching UI slot.
            table = original.read_text(encoding="utf8").split("Intervals[] = {")[1].split("};")[0]
            ranges = re.findall(r"\{\s*(0x[0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+),", table)
            if not ranges:
                raise ValueError(f"No UI intervals for {name}")
            args = [sys.executable, str(converter), name, str(size), *map(str, sources), "--no-default-intervals"]
            for first, last in ranges:
                args.extend(["--additional-intervals", f"{first},{last}"])
            data = subprocess.check_output(args)
            if f"EpdFontData {name} =".encode() not in data:
                raise ValueError(f"Missing generated face {name}")
            dest.write_bytes(data)


try:
    Import("env")
except NameError:
    generate(Path(__file__).resolve().parents[1], Path(sys.argv[1]))
else:
    out = Path(env.subst("$BUILD_DIR")) / "metalio_ui"
    generate(Path(env.subst("$PROJECT_DIR")), out)
    env.Prepend(CPPPATH=[str(out)])
