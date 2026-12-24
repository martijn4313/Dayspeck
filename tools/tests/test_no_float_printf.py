"""The firmware is linked without float printf and scanf (tools/pio_no_float_io.py): %f would print nothing."""
import re
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[2] / "firmware"
FLOAT_FORMAT = re.compile(r"%[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?l?[aefgAEFG]")
FLOAT_PARSE = re.compile(r"\b(?:strtod|strtof|atof|sscanf)\s*\(|\.toFloat\(|\.toDouble\(")


def test_no_float_formats_or_parsing():
    found = []
    for path in sorted(FIRMWARE.rglob("*")):
        if path.suffix not in (".cpp", ".h"):
            continue
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            code = line.split("//")[0]
            strings = " ".join(re.findall(r'"((?:[^"\\]|\\.)*)"', code))
            if FLOAT_FORMAT.search(strings) or FLOAT_PARSE.search(code):
                found.append(f"{path.relative_to(FIRMWARE)}:{number}: {line.strip()}")
    assert not found, "\n".join(found)
