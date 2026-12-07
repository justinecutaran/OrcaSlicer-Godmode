#!/usr/bin/env python3
"""
Generate docs/OrcaSlicer_Godmode_Features_Guide.pdf from docs/GODMODE_FEATURES_GUIDE.md
using standard-library Python + headless Microsoft Edge / Chromium.
"""

from __future__ import annotations

import glob
import html
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
MD_PATH = REPO_ROOT / "docs" / "GODMODE_FEATURES_GUIDE.md"
PDF_PATH = REPO_ROOT / "docs" / "OrcaSlicer_Godmode_Features_Guide.pdf"


def slugify(text: str) -> str:
    s = re.sub(r"`([^`]*)`", r"\1", text)
    s = re.sub(r"[^\w\s-]", "", s.lower()).strip()
    return re.sub(r"\s+", "-", s)


def render_inline(text: str) -> str:
    # Protect inline code first
    code_tokens: list[str] = []

    def _code_repl(m: re.Match[str]) -> str:
        code_tokens.append(f"<code>{html.escape(m.group(1))}</code>")
        return f"\x00CODE{len(code_tokens) - 1}\x00"

    text = re.sub(r"`([^`]+)`", _code_repl, text)
    text = html.escape(text)

    # Inline math \( ... \)
    text = re.sub(r"\\\((.+?)\\\)", r"<em>\1</em>", text)
    # Links [label](href)
    text = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r'<a href="\2">\1</a>', text)
    # Bold **...**
    text = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", text)
    # Italic *...*
    text = re.sub(r"(?<!\*)\*([^*]+)\*(?!\*)", r"<em>\1</em>", text)

    for idx, token in enumerate(code_tokens):
        text = text.replace(f"\x00CODE{idx}\x00", token)
    return text


def md_to_html(md_text: str) -> str:
    lines = md_text.splitlines()
    out: list[str] = []
    i = 0
    n = len(lines)

    while i < n:
        line = lines[i]
        stripped = line.strip()

        if not stripped:
            i += 1
            continue

        if re.fullmatch(r"-{3,}", stripped):
            out.append("<hr>")
            i += 1
            continue

        # Headings
        m_h = re.match(r"^(#{1,4})\s+(.*)$", line)
        if m_h:
            lvl = len(m_h.group(1))
            raw_title = m_h.group(2).strip()
            hid = slugify(raw_title)
            cls = ' class="part-heading"' if lvl == 2 and raw_title.startswith("Part ") else ""
            out.append(f'<h{lvl} id="{hid}"{cls}>{render_inline(raw_title)}</h{lvl}>')
            i += 1
            continue

        # Markdown pipe table
        if stripped.startswith("|") and i + 1 < n and re.match(r"^\|[\s:|-]+\|$", lines[i + 1].strip()):
            headers = [c.strip() for c in stripped.strip("|").split("|")]
            i += 2
            rows: list[list[str]] = []
            while i < n and lines[i].strip().startswith("|"):
                row = [c.strip() for c in lines[i].strip().strip("|").split("|")]
                rows.append(row)
                i += 1
            out.append("<table><thead><tr>" + "".join(f"<th>{render_inline(h)}</th>" for h in headers) + "</tr></thead><tbody>")
            for r in rows:
                out.append("<tr>" + "".join(f"<td>{render_inline(c)}</td>" for c in r) + "</tr>")
            out.append("</tbody></table>")
            continue

        # Bullet / numbered list (supports 1 nested level)
        if re.match(r"^\s*(?:[-*]|\d+\.)\s+", line):
            def parse_list(start_idx: int, base_indent: int) -> tuple[str, int]:
                first = lines[start_idx]
                ordered = bool(re.match(r"^\s*\d+\.\s+", first))
                tag = "ol" if ordered else "ul"
                items: list[str] = []
                idx = start_idx
                while idx < n:
                    cur = lines[idx]
                    if not cur.strip():
                        idx += 1
                        break
                    m_item = re.match(r"^(\s*)(?:[-*]|\d+\.)\s+(.*)$", cur)
                    if not m_item:
                        break
                    indent = len(m_item.group(1))
                    if indent < base_indent:
                        break
                    if indent > base_indent:
                        sub_html, idx = parse_list(idx, indent)
                        if items:
                            items[-1] = items[-1][:-5] + sub_html + "</li>"
                        continue
                    is_ord = bool(re.match(r"^\s*\d+\.\s+", cur))
                    if is_ord != ordered:
                        break
                    items.append(f"<li>{render_inline(m_item.group(2).strip())}</li>")
                    idx += 1
                return f"<{tag}>" + "".join(items) + f"</{tag}>", idx

            first_indent = len(line) - len(line.lstrip(" "))
            list_html, i = parse_list(i, first_indent)
            out.append(list_html)
            continue

        # Paragraph (group consecutive plain lines)
        para_lines: list[str] = []
        while i < n:
            cur = lines[i]
            s = cur.strip()
            if (
                not s
                or re.fullmatch(r"-{3,}", s)
                or re.match(r"^#{1,4}\s+", cur)
                or s.startswith("|")
                or re.match(r"^\s*(?:[-*]|\d+\.)\s+", cur)
            ):
                break
            para_lines.append(cur)
            i += 1
        joined = "<br>\n".join(render_inline(l.rstrip()) for l in para_lines)
        out.append(f"<p>{joined}</p>")

    return "\n".join(out)


def find_browser() -> str:
    candidates: list[str] = []
    # Prefer newest EdgeCore / Edge / Chrome
    candidates.extend(sorted(glob.glob(r"C:\Program Files (x86)\Microsoft\EdgeCore\*\msedge.exe"), reverse=True))
    candidates.extend(sorted(glob.glob(r"C:\Program Files\Microsoft\EdgeCore\*\msedge.exe"), reverse=True))
    candidates.extend([
        r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
        r"C:\Program Files\Google\Chrome\Application\chrome.exe",
        r"C:\Program Files (x86)\Google\Chrome\Application\chrome.exe",
    ])
    for path in candidates:
        if os.path.isfile(path):
            return path
    raise FileNotFoundError("Could not locate msedge.exe or chrome.exe for headless PDF rendering.")


HTML_TEMPLATE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>OrcaSlicer Godmode — Complete Custom Features Guide</title>
<style>
  @page {
    size: A4;
    margin: 16mm 15mm 18mm 15mm;
  }
  * { box-sizing: border-box; }
  body {
    font-family: "Segoe UI", -apple-system, BlinkMacSystemFont, Roboto, Helvetica, Arial, sans-serif;
    font-size: 10pt;
    line-height: 1.5;
    color: #1e293b;
    margin: 0;
    padding: 0;
  }
  h1 {
    font-size: 21pt;
    color: #0f172a;
    margin: 0 0 8px 0;
    padding-bottom: 8px;
    border-bottom: 3px solid #009688;
  }
  h2 {
    font-size: 14pt;
    color: #0f766e;
    margin: 22px 0 8px 0;
    padding-bottom: 4px;
    border-bottom: 1.5px solid #cbd5e1;
    page-break-after: avoid;
  }
  h2.part-heading {
    background: #f0fdfa;
    border-left: 4px solid #009688;
    border-bottom: none;
    padding: 6px 10px;
    border-radius: 3px;
    margin-top: 24px;
  }
  h3 {
    font-size: 11.5pt;
    color: #0f172a;
    margin: 16px 0 6px 0;
    page-break-after: avoid;
  }
  h4 {
    font-size: 10pt;
    color: #334155;
    margin: 10px 0 4px 0;
    page-break-after: avoid;
  }
  p { margin: 6px 0 8px 0; }
  ul, ol { margin: 4px 0 10px 0; padding-left: 20px; }
  li { margin: 2px 0; }
  hr {
    border: none;
    border-top: 1px solid #e2e8f0;
    margin: 14px 0;
  }
  code {
    font-family: "Cascadia Code", Consolas, "Courier New", monospace;
    font-size: 8.6pt;
    background: #f1f5f9;
    color: #0f172a;
    padding: 1px 4px;
    border-radius: 3px;
  }
  a {
    color: #0f766e;
    text-decoration: none;
  }
  table {
    width: 100%;
    border-collapse: collapse;
    margin: 8px 0 12px 0;
    font-size: 8.8pt;
    page-break-inside: auto;
  }
  thead { display: table-header-group; }
  tr { page-break-inside: avoid; }
  th {
    background: #0f172a;
    color: #f8fafc;
    text-align: left;
    padding: 5px 7px;
    font-weight: 600;
    border: 1px solid #0f172a;
  }
  td {
    padding: 5px 7px;
    border: 1px solid #cbd5e1;
    vertical-align: top;
  }
  tbody tr:nth-child(even) td {
    background: #f8fafc;
  }
</style>
</head>
<body>
__BODY__
</body>
</html>
"""


def main() -> int:
    md_text = MD_PATH.read_text(encoding="utf-8")
    body_html = md_to_html(md_text)
    full_html = HTML_TEMPLATE.replace("__BODY__", body_html)
    browser = find_browser()

    with tempfile.TemporaryDirectory() as tmpdir:
        html_file = Path(tmpdir) / "guide.html"
        html_file.write_text(full_html, encoding="utf-8")
        cmd = [
            browser,
            "--headless",
            "--disable-gpu",
            "--no-sandbox",
            f"--print-to-pdf={PDF_PATH}",
            "--print-to-pdf-no-header",
            html_file.as_uri(),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True, check=False)
        if res.returncode != 0 or not PDF_PATH.exists():
            print(res.stdout, res.stderr, file=sys.stderr)
            return res.returncode or 1

    size_kb = PDF_PATH.stat().st_size / 1024.0
    print(f"Generated {PDF_PATH} ({size_kb:.1f} KiB) using {browser}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
