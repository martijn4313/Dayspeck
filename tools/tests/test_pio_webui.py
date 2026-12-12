"""Exercise the PlatformIO pre-script that embeds the page in firmware."""

import gzip
from pathlib import Path
import re
import runpy


SCRIPT = Path(__file__).resolve().parents[1] / "pio_webui.py"


class FakeEnv:
    def __init__(self, project, build):
        self.paths = {"$PROJECT_DIR": str(project), "$BUILD_DIR": str(build)}
        self.includes = []

    def subst(self, value):
        return self.paths[value]

    def Append(self, **kwargs):
        self.includes.extend(kwargs["CPPPATH"])


def run_script(env):
    runpy.run_path(str(SCRIPT), init_globals={"env": env, "Import": lambda name: None})


def embedded_page(header):
    text = header.read_text(encoding="utf-8")
    match = re.search(r"index_html_gz\[(\d+)\] PROGMEM = \{(.*?)\};", text, re.S)
    assert match
    payload = bytes(int(n) for n in re.findall(r"\d+", match.group(2)))
    assert len(payload) == int(match.group(1))
    return gzip.decompress(payload)


def test_generated_header_matches_source_and_changes_only_when_needed(tmp_path):
    page = tmp_path / "firmware" / "web" / "index.html"
    page.parent.mkdir(parents=True)
    page.write_bytes(b"<html>first</html>\n")
    build = tmp_path / "build"
    env = FakeEnv(tmp_path, build)
    run_script(env)
    header = build / "generated" / "index_html_gz.h"
    assert embedded_page(header) == page.read_bytes()
    assert env.includes == [str(header.parent)]
    before = header.stat().st_mtime_ns
    run_script(env)
    assert header.stat().st_mtime_ns == before
    page.write_bytes(b"<html>second</html>\n")
    run_script(env)
    assert embedded_page(header) == page.read_bytes()
