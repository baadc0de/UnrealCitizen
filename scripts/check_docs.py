#!/usr/bin/env python3
"""Do the documents name files, folders and script switches that exist? (WP-D1)

    python scripts/check_docs.py        one line per reference that is not there; exit code 1 when there is one

Read are the documents in use: every tracked *.md except the records, which tell what was so when they were written
(docs/work-packages/, docs/pu/studies/, viewer/verification/). Checked are, in `code` and in code blocks:
- a path that begins with a folder of the repository's root: it is tracked (here or in vendor/StarBreaker) or ignored,
  so made by a build or a prep. A path with a placeholder or a wildcard is passed by.
- the switches after the name of a PowerShell script of the repository: its param() block has them.
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SUBMODULE = "vendor/StarBreaker"
RECORDS = ("docs/work-packages/", "docs/pu/studies/", "viewer/verification/", SUBMODULE + "/")


def git(*args, stdin=""):
    # Bytes, because Python would send Windows line ends, which git takes for a part of the name.
    run = subprocess.run(["git", "-C", str(ROOT), *args], input=stdin.encode(), capture_output=True)
    if run.returncode not in (0, 1) or run.stderr:  # 1: check-ignore found nothing
        sys.exit(f"git {' '.join(args[:3])}: {run.stderr.decode().strip()}")
    return run.stdout.decode().splitlines()


def code(text):
    """(line number, code) of every `code` and every line of a code block."""
    block = False
    for number, line in enumerate(text.splitlines(), 1):
        if line.lstrip().startswith("```"):
            block = not block
        elif block:
            yield number, line
        else:
            yield from ((number, c) for c in re.findall(r"`([^`]+)`", line))


def switches(script):
    """The parameter names of a PowerShell script, in lower case."""
    text = re.sub(r"#.*", "", (ROOT / script).read_text(encoding="utf-8-sig"))
    start = re.search(r"^param\s*\(", text, re.M | re.I)
    if not start:
        return set()
    depth, end = 1, start.end()
    while depth:
        depth += {"(": 1, ")": -1}.get(text[end], 0)
        end += 1
    return {n.lower() for n in re.findall(r"\$(\w+)", text[start.end():end])}


def main():
    files = set(git("ls-files")) | {f"{SUBMODULE}/{f}" for f in git("-C", SUBMODULE, "ls-files")}
    known = files | {f[:i] for f in files for i, c in enumerate(f) if c == "/"}
    top = {f.split("/")[0] for f in known if "/" in f}
    missing, wrong = {}, []
    for document in sorted(f for f in files if f.endswith(".md") and not f.startswith(RECORDS)):
        for number, text in code((ROOT / document).read_text(encoding="utf-8")):
            place, text = f"{document}:{number}", text.replace("\\", "/")
            for word in re.findall(r"(?<![\w./<>$%{}*:~-])\.?/?([\w.-]+/[\w./<>$%{}*-]+)", text):
                word = word.rstrip("./")
                if word.split("/")[0] in top and word not in known and not re.search(r"[<>$%{}*]|\.\.", word):
                    missing.setdefault(word, []).append(place)
            for script, rest in re.findall(r"([\w./-]+\.ps1)\b([^|;]*)", text):
                script = script.removeprefix("./")
                if script in files:
                    given = re.findall(r"(?<=\s)-([A-Za-z]\w*)", re.sub(r"'[^']*'|\"[^\"]*\"", "", rest))
                    wrong += [f"{place}: {script} has no -{s}" for s in given if s.lower() not in switches(script)]
    ignored = set(git("check-ignore", "--no-index", "--stdin", stdin="".join(f"{m}\n{m}/x\n" for m in missing)))
    wrong += [f"{p}: {m} is not there" for m, places in missing.items() if not {m, m + "/x"} & ignored for p in places]
    print("\n".join(wrong) or "every file, folder and switch that the documents name is there")
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
