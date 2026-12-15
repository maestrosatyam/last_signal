#!/usr/bin/env python3
"""Build docs/codelab/index.html (a self-contained, step-by-step codelab page) from docs/codelab/codelab.md.

Build-time only: needs `markdown` and `pygments` (pip install markdown pygments). The output is
static HTML with inline CSS/JS, so GitHub Pages serves it without any build step.
Usage: python3 docs/codelab/build_site.py
"""
import html
import re
from pathlib import Path

import markdown
from pygments.formatters import HtmlFormatter

HERE = Path(__file__).resolve().parent
SRC = HERE / "codelab.md"
OUT = HERE / "index.html"
REPO = "https://github.com/maestrosatyam/last_signal"


def split_steps(text):
    lines = text.splitlines()
    title = lines[0].lstrip("# ").strip()
    body = "\n".join(lines[1:])
    parts = re.split(r"^## (.+)$", body, flags=re.M)
    preface, steps = parts[0], []
    for i in range(1, len(parts), 2):
        name, content = parts[i].strip(), parts[i + 1]
        m = re.match(r"\s*Duration:\s*(\d+):(\d+)\s*\n", content)
        mins = int(m.group(1)) if m else 0
        if m:
            content = content[m.end():]
        content = re.sub(r"\n---\s*$", "\n", content.rstrip()) + "\n"
        steps.append((name, mins, content))
    return title, preface, steps


def md(text):
    out = markdown.markdown(text, extensions=["fenced_code", "codehilite", "tables", "sane_lists", "attr_list"],
                            extension_configs={"codehilite": {"guess_lang": False, "css_class": "hl"}})
    # label real target output blocks
    out = re.sub(r"<p><strong>OBSERVED([^<]*)</strong>", r'<p class="obs-label"><span class="badge">OBSERVED</span>\1', out)
    return out


def preface_card(preface):
    q = [l[1:].strip() for l in preface.splitlines() if l.startswith(">")]
    text = " ".join(q)
    full = text.split("**Source file:**")[0].strip()
    return ('<ul class="vlist">'
            '<li>Run step by step on <strong>QNX 8.0 on QEMU x86_64</strong> (KVM), built with QNX SDP 8.0 <code>qcc</code> 12.2.0, 15 Dec 2026.</li>'
            '<li>Every <span class="badge">OBSERVED</span> block is real output from that run; raw transcripts are in the repository.</li>'
            '<li>Completed a second time, unaided, by another engineer. Not verified: <code>mkqnximage --run</code>, <code>--getip</code>, <code>--stop</code> and the Challenge.</li>'
            '</ul><details><summary>Full verification notes</summary>' + md(full) + '</details>')


def build():
    title, preface, steps = split_steps(SRC.read_text())
    total = sum(m for _, m, _ in steps)
    nav, sections = [], []
    for i, (name, mins, content) in enumerate(steps, 1):
        sid = f"step-{i}"
        nav.append(f'<li><a href="#{sid}" data-step="{i}"><span class="num">{i}</span>'
                    f'<span class="name">{html.escape(name)}</span><span class="mins">{mins} min</span></a></li>')
        extra = ""
        if i == 1:
            extra = (CHIPS + f'<div class="verified"><div class="vtitle">Verified on QNX 8.0</div>{preface_card(preface)}</div>')
            content = re.sub(r"```\n( wheel \(FIFO 55\).*?)```", lambda m: "\n" + DIAGRAM + "\n<details class=\"ascii\"><summary>Text version</summary>\n\n```\n" + m.group(1) + "```\n\n</details>\n", content, count=1, flags=re.S)
        prev_btn = f'<a class="btn ghost" href="#step-{i-1}">&larr; Back</a>' if i > 1 else "<span></span>"
        next_btn = (f'<a class="btn" href="#step-{i+1}">Next: {html.escape(steps[i][0])} &rarr;</a>'
                    if i < len(steps) else f'<a class="btn" href="{REPO}">Open the project repository &rarr;</a>')
        sections.append(f'<section class="step" id="{sid}"><div class="stephead"><span class="stepno">Step {i} of {len(steps)}</span>'
                        f'<span class="steptime">{mins} min</span></div><h2>{html.escape(name)}</h2>{extra}{md(content)}'
                        f'<div class="pager">{prev_btn}{next_btn}</div></section>')
    css_hl = HtmlFormatter(style="github-dark").get_style_defs(".hl")
    page = TEMPLATE.format(title=html.escape(title), total=total, nsteps=len(steps), nav="\n".join(nav),
                           sections="\n".join(sections), css_hl=css_hl, repo=REPO)
    OUT.write_text(page)
    print(f"wrote {OUT.relative_to(HERE.parent.parent)}: {len(steps)} steps, {total} min")


CHIPS = ('<div class="chips"><span>QNX 8.0</span><span>QEMU x86_64</span><span>About 90 minutes</span>'
         '<span>Resource managers</span><span>Timer pulses</span><span>Priority inheritance</span><span>secpol</span></div>')

DIAGRAM = """<figure class="arch"><svg viewBox="0 0 860 330" role="img" aria-label="Architecture: wheel pulses to /dev/odo; a 50 ms timer pulse drives the vital loop, which reads /dev/odo with devctl and publishes to a killable display; hog loads the CPU; rogue is blocked by secpol">
<defs><marker id="ar" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto"><path d="M0,0L10,5L0,10z" fill="#5b6778"/></marker></defs>
<style>.n rect{rx:12;stroke-width:2}.t{font:600 15px system-ui,sans-serif;fill:#1b2430}.s{font:12.5px system-ui,sans-serif;fill:#5b6778}.e{stroke:#5b6778;stroke-width:2;fill:none;marker-end:url(#ar)}.l{font:12.5px system-ui,sans-serif;fill:#3c4757}</style>
<g class="n"><rect x="20" y="22" width="190" height="62" fill="#f3f6fa" stroke="#b9c3d1"/><text class="t" x="40" y="49">wheel</text><text class="s" x="40" y="69">simulated sensor · FIFO 55</text></g>
<g class="n"><rect x="330" y="22" width="200" height="62" fill="#fff" stroke="#1f5fbf"/><text class="t" x="350" y="49">/dev/odo</text><text class="s" x="350" y="69">resource manager</text></g>
<g class="n"><rect x="20" y="134" width="190" height="62" fill="#f3f6fa" stroke="#b9c3d1"/><text class="t" x="40" y="161">timer</text><text class="s" x="40" y="181">pulse every 50 ms</text></g>
<g class="n"><rect x="330" y="134" width="200" height="62" fill="#fff4f4" stroke="#d8262d"/><text class="t" x="350" y="161">loop  · vital</text><text class="s" x="350" y="181">FIFO 50 · supervision cycle</text></g>
<g class="n"><rect x="650" y="134" width="190" height="62" fill="#f3f6fa" stroke="#b9c3d1" stroke-dasharray="6 4"/><text class="t" x="670" y="161">display</text><text class="s" x="670" y="181">RR 10 · non-vital, killable</text></g>
<g class="n"><rect x="20" y="246" width="190" height="62" fill="#f3f6fa" stroke="#b9c3d1"/><text class="t" x="40" y="273">hog</text><text class="s" x="40" y="293">CPU load · FIFO 40</text></g>
<g class="n"><rect x="650" y="22" width="190" height="62" fill="#fff" stroke="#d8262d" stroke-dasharray="6 4"/><text class="t" x="670" y="49">rogue</text><text class="s" x="670" y="69">untrusted · secpol type</text></g>
<path class="e" d="M210,53H322"/><text class="l" x="222" y="44">pulse · 2 ms</text>
<path class="e" d="M210,165H322"/><text class="l" x="232" y="156">timer pulse</text>
<path class="e" d="M430,134V92"/><text class="l" x="440" y="118">devctl() · priority inheritance</text>
<path class="e" d="M530,165H642"/><text class="l" x="540" y="156">shared memory</text>
<path d="M650,53H540" stroke="#d8262d" stroke-width="2" stroke-dasharray="5 4"/><path d="M582,44l14,18M596,44l-14,18" stroke="#d8262d" stroke-width="3"/><text class="l" x="590" y="36" text-anchor="middle" fill="#b3191f">denied by secpol</text>
<path d="M210,277H560" stroke="#b9c3d1" stroke-width="2" stroke-dasharray="3 5"/><text class="l" x="230" y="268">runs above the display, below the loop</text>
</svg><figcaption>What you will build. The vital loop never waits on the display; the untrusted process cannot reach <code>/dev/odo</code>.</figcaption></figure>"""


TEMPLATE = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title} · QNX 8.0 codelab</title>
<meta name="description" content="A hands-on QNX 8.0 codelab: resource managers, timer pulses, priority inheritance and secpol on QEMU.">
<style>
:root{{--bg:#f6f8fb;--panel:#fff;--ink:#1b2430;--muted:#5b6778;--line:#e2e7ef;--accent:#d8262d;--accent2:#1f5fbf;--code:#0d1117;--side:300px}}
*{{box-sizing:border-box}}html{{scroll-behavior:smooth}}
body{{margin:0;font:16px/1.65 system-ui,-apple-system,"Segoe UI",Roboto,Ubuntu,sans-serif;color:var(--ink);background:var(--bg)}}
header{{position:sticky;top:0;z-index:10;display:flex;align-items:center;gap:14px;height:60px;padding:0 20px;background:#0b111b;color:#eef3f8;box-shadow:0 1px 0 #000}}
header .mark{{width:14px;height:26px;border:2px solid #eef3f8;border-radius:8px;position:relative;flex:none}}
header .mark:after{{content:"";position:absolute;left:2px;top:3px;width:6px;height:6px;border-radius:50%;background:#ff3a30}}
header .t{{font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}}
header .meta{{margin-left:auto;font-size:13px;color:#a9b6c6;white-space:nowrap}}
header a{{color:#9cc3ff;text-decoration:none;margin-left:16px}}
#menu{{display:none;background:none;border:0;color:#eef3f8;font-size:22px;cursor:pointer}}
.progress{{position:sticky;top:60px;z-index:9;height:3px;background:var(--line)}}.progress i{{display:block;height:100%;width:0;background:var(--accent);transition:width .25s}}
.wrap{{display:flex;max-width:1280px;margin:0 auto}}
nav{{position:sticky;top:63px;align-self:flex-start;width:var(--side);height:calc(100vh - 63px);overflow:auto;padding:18px 10px 24px 16px;border-right:1px solid var(--line);background:var(--panel)}}
nav .total{{font-size:13px;color:var(--muted);padding:0 8px 10px}}
nav ol{{list-style:none;margin:0;padding:0}}
nav a{{display:grid;grid-template-columns:28px 1fr auto;align-items:start;gap:8px;padding:9px 8px;border-radius:8px;color:var(--ink);text-decoration:none;font-size:14.5px;line-height:1.35}}
nav a:hover{{background:#f0f3f8}}
nav .num{{display:inline-flex;align-items:center;justify-content:center;width:24px;height:24px;border-radius:50%;border:1.5px solid #b9c3d1;font-size:12px;color:var(--muted)}}
nav .mins{{font-size:12px;color:var(--muted);padding-top:3px}}
nav a.done .num{{background:#e9eef6;border-color:#e9eef6}}
nav a.active{{background:#fdecec}}nav a.active .num{{background:var(--accent);border-color:var(--accent);color:#fff}}nav a.active .name{{font-weight:600}}
main{{flex:1;min-width:0;padding:28px 40px 80px}}
.step{{display:none;max-width:860px;margin:0 auto;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:30px 38px 26px;box-shadow:0 1px 2px rgba(16,24,40,.04)}}
.step.on{{display:block}}.step{{scroll-margin-top:90px}}
.chips{{display:flex;flex-wrap:wrap;gap:8px;margin:-6px 0 18px}}.chips span{{font-size:12.5px;padding:3px 10px;border-radius:999px;background:#eef2f7;color:#3c4757}}
.vlist{{margin:.3em 0 .4em;padding-left:1.1em}}.vlist li{{margin:.25em 0}}details{{margin:10px 0}}details summary{{cursor:pointer;color:var(--accent2);font-size:14px}}.verified details{{font-size:13.5px}}
figure.arch{{margin:18px 0 22px;padding:16px;border:1px solid var(--line);border-radius:12px;background:#fbfcfe}}figure.arch{{overflow-x:auto}}figure.arch svg{{width:100%;min-width:640px;height:auto;display:block}}figcaption{{font-size:13.5px;color:var(--muted);margin-top:8px}}
.hl pre,main pre{{padding-top:40px}}
nav h4{{margin:0 8px 6px;font-size:12px;letter-spacing:.08em;text-transform:uppercase;color:var(--muted)}}nav .foot{{margin:16px 8px 0;padding-top:12px;border-top:1px solid var(--line);font-size:13px}}nav .foot a{{display:inline;padding:0;color:var(--accent2)}}
p code,li code,td code{{white-space:nowrap}}.obs-label + .hl,.obs-label + pre{{box-shadow:inset 4px 0 0 #2ea36b}}
@media print{{header,nav,.progress,.pager,.copy{{display:none!important}}.step{{display:block!important;border:0;box-shadow:none;page-break-after:always}}main{{padding:0}}}}
.stephead{{display:flex;justify-content:space-between;font-size:13px;color:var(--muted);text-transform:uppercase;letter-spacing:.06em}}
h2{{font-size:30px;line-height:1.2;margin:6px 0 18px}}h3{{font-size:20px;margin:28px 0 8px}}
a{{color:var(--accent2)}}code{{font-family:ui-monospace,SFMono-Regular,"DejaVu Sans Mono",Menlo,monospace;font-size:.9em;background:#eef2f7;padding:1px 5px;border-radius:5px}}
.hl,pre{{position:relative;margin:14px 0 18px;border-radius:10px;background:var(--code)!important;overflow:auto}}
.hl pre,pre{{margin:0;padding:16px 18px;color:#e6edf3;font-size:13.5px;line-height:1.55}}.hl pre code,pre code{{background:none;padding:0;color:inherit}}
.copy{{position:absolute;top:8px;right:8px;font:12px system-ui;color:#c9d4e1;background:#1f2937;border:1px solid #334155;border-radius:6px;padding:3px 9px;cursor:pointer;opacity:.85}}.copy:hover{{opacity:1}}
blockquote{{margin:16px 0;padding:12px 16px;border-left:4px solid var(--accent2);background:#f1f6ff;border-radius:0 8px 8px 0;color:#24324a}}blockquote p{{margin:.3em 0}}
.obs-label{{margin:18px 0 -6px;font-size:14px;color:var(--muted)}}.badge{{display:inline-block;margin-right:8px;padding:1px 8px;border-radius:999px;background:#e7f7ee;color:#137a3c;font-size:11.5px;font-weight:700;letter-spacing:.05em}}
.verified{{margin:4px 0 22px;padding:14px 18px;border:1px solid #cfe9d9;background:#f3fbf6;border-radius:12px;font-size:14.5px;color:#26443a}}.verified .vtitle{{font-weight:700;color:#137a3c;margin-bottom:4px}}.verified p{{margin:.35em 0}}
table{{border-collapse:collapse;width:100%;margin:14px 0;font-size:14.5px}}th,td{{border:1px solid var(--line);padding:7px 10px;text-align:left;vertical-align:top}}th{{background:#f3f6fa}}
hr{{border:0;border-top:1px solid var(--line);margin:26px 0}}
.pager{{display:flex;justify-content:space-between;gap:12px;margin-top:34px;padding-top:18px;border-top:1px solid var(--line)}}
.btn{{display:inline-block;padding:10px 16px;border-radius:9px;background:var(--accent);color:#fff;text-decoration:none;font-weight:600;font-size:14.5px}}.btn.ghost{{background:none;color:var(--ink);border:1px solid var(--line)}}
@media (max-width:900px){{#menu{{display:block}}header .meta{{display:none}}nav{{position:fixed;left:0;top:63px;z-index:20;transform:translateX(-100%);transition:transform .2s;box-shadow:4px 0 18px rgba(0,0,0,.12)}}nav.open{{transform:none}}main{{padding:16px 10px 60px}}.step{{padding:20px 18px}}h2{{font-size:24px}}}}
{css_hl}
</style></head><body>
<header><button id="menu" aria-label="Steps">&#9776;</button><span class="mark" aria-hidden="true"></span><span class="t">{title}</span>
<span class="meta">QNX 8.0 · QEMU x86_64 · {nsteps} steps · about {total} min<a href="{repo}">Repository</a></span></header>
<div class="progress"><i id="bar"></i></div>
<div class="wrap"><nav id="nav"><h4>Contents</h4><div class="total">{nsteps} steps · about {total} min</div><ol>
{nav}
</ol><div class="foot"><a href="{repo}">Source on GitHub</a></div></nav><main id="main">
{sections}
</main></div>
<script>
(function(){{
var steps=[].slice.call(document.querySelectorAll('.step')),links=[].slice.call(document.querySelectorAll('nav a')),bar=document.getElementById('bar'),nav=document.getElementById('nav');
function show(){{var id=(location.hash||'#step-1').slice(1),i=steps.findIndex(function(s){{return s.id===id}});if(i<0)i=0;
steps.forEach(function(s,k){{s.classList.toggle('on',k===i)}});links.forEach(function(a,k){{a.classList.toggle('active',k===i);a.classList.toggle('done',k<i)}});
bar.style.width=((i+1)/steps.length*100)+'%';nav.classList.remove('open');requestAnimationFrame(function(){{window.scrollTo(0,0)}});setTimeout(function(){{window.scrollTo(0,0)}},30);document.title=steps[i].querySelector('h2').textContent+' · {title}';}}
window.addEventListener('hashchange',show);show();
document.addEventListener('keydown',function(e){{if(e.target.closest('input,textarea'))return;var id=(location.hash||'#step-1').slice(1),i=steps.findIndex(function(s){{return s.id===id}});
if(e.key==='ArrowRight'&&i<steps.length-1)location.hash=steps[i+1].id;if(e.key==='ArrowLeft'&&i>0)location.hash=steps[i-1].id;}});
document.getElementById('menu').onclick=function(){{nav.classList.toggle('open')}};
document.querySelectorAll('.hl, main pre').forEach(function(b){{if(b.tagName==='PRE'&&b.parentElement.classList.contains('hl'))return;var btn=document.createElement('button');btn.className='copy';btn.textContent='Copy';
btn.onclick=function(){{navigator.clipboard.writeText(b.querySelector('pre')?b.querySelector('pre').innerText:b.innerText).then(function(){{btn.textContent='Copied';setTimeout(function(){{btn.textContent='Copy'}},1200)}})}};b.appendChild(btn);}});
}})();
</script></body></html>
"""

if __name__ == "__main__":
    build()
