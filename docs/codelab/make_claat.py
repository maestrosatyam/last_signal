#!/usr/bin/env python3
"""Generate the claat (qnx.github.io/codelabs) variant from codelab.md.

codelab.md is the single source. This adds the metadata block the QNX codelabs repo
requires (see its markdown/markdown-template.md) and moves the verification note into an
"aside positive" box inside the first step, because claat ignores text before the
first "## " step. Usage: python3 docs/codelab/make_claat.py
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
CODELAB_ID = "keep-qnx-safety-loop-on-time"
META = f"""id: {CODELAB_ID}
title: Keep a QNX safety loop on time when everything else fails
summary: Build a pulse-counting resource manager and a 50 ms timer-pulse supervision loop, break everything around it, compare with a sequential loop, and confine an untrusted process with secpol.
categories: Real-Time & Safety, Security
tags: intermediate
platforms: QEMU
published: 2026-12-15
featured: false
status: draft
authors: LAST SIGNAL team
feedback_link: https://github.com/qnx/codelabs/issues
"""
BANNER = """> aside positive
>
> Verified on QNX 8.0 on QEMU x86_64 (KVM, user-mode networking) on 2026-12-15: every
> OBSERVED block is real output from that run. A second, unaided walkthrough re-ran the timing
> steps on the `--secpol=open` image with the same conclusions and verified the host-side Reset
> `--build`/`--wipe`. Not verified: `mkqnximage --run`, `--getip` and `--stop`, and the
> Challenge.
"""


def main() -> None:
    lines = (HERE / "codelab.md").read_text(encoding="utf-8").splitlines()
    title = lines[0]
    first_step = next(i for i, l in enumerate(lines) if l.startswith("## "))
    body = lines[first_step:]
    # put the banner right after the first step's "Duration:" line
    dur = next(i for i, l in enumerate(body) if l.startswith("Duration:"))
    body = body[: dur + 1] + [""] + BANNER.splitlines() + body[dur + 1 :]
    out = META + "\n" + title + "\n\n" + "\n".join(body) + "\n"
    target = HERE / f"{CODELAB_ID}.md"
    target.write_text(out, encoding="utf-8")
    print(f"wrote {target}")


if __name__ == "__main__":
    main()
