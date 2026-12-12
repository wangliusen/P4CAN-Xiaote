"""Embed the web panel in the Arduino example without a filesystem upload."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WEB = ROOT / "web"


def render():
    html = (WEB / "index.html").read_text(encoding="utf-8")
    for filename, tag, anchor in [
        ("panel.css", "style", '<link rel="stylesheet" href="panel.css">'),
        ("panel.js", "script", '<script src="panel.js"></script>'),
    ]:
        source = (WEB / filename).read_text(encoding="utf-8")
        if html.count(anchor) != 1 or f"</{tag}>" in source.lower():
            raise ValueError(f"Cannot inline {filename}")
        html = html.replace(anchor, f"<{tag}>\n{source}</{tag}>")
    if ')XIAOTE"' in html:
        raise ValueError("Page contains the C++ raw string delimiter")
    return html


if __name__ == "__main__":
    output = ROOT / "examples/DisplayBridge/Panel.generated.h"
    output.write_text('#pragma once\nstatic const char xiaotePage[] = R"XIAOTE(' +
                      render() + ')XIAOTE";\n', encoding="utf-8")
    print(f"Generated {output.name} ({output.stat().st_size} bytes)")
