#!/usr/bin/env python3
import argparse
import json
import os
import re
import subprocess
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LLVM = os.environ.get("LLVM", "23")
REPORTED = re.compile(r"^(include/yaclib|include/yaclib_ext|src)/(?!.*\bfault/).*\.(cpp|hpp)$")
IGNORED = r"(_deps|/test/|/fault/|yaclib_std/)"
EXCLUDED = "LCOV_EXCL_LINE"
HUNK = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")
SWITCH = re.compile(r"\s*switch\b")
CASE = re.compile(r"\s*(?:case\b|default\s*:)")
FOREVER = re.compile(r"\s*(?:\}\s*)?while\s*\(\s*true\s*\)")
DETAILS = 200


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True, check=True, cwd=ROOT).stdout


def tool(name):
    return f"{name}-{LLVM}"


def normalize(path):
    try:
        return str(Path(path).resolve().relative_to(ROOT))
    except ValueError:
        return path


_lines = {}


def source(path, no):
    if path not in _lines:
        try:
            _lines[path] = (ROOT / path).read_text(errors="replace").splitlines()
        except OSError:
            _lines[path] = []
    lines = _lines[path]
    return lines[no - 1] if 0 < no <= len(lines) else ""


def excluded(path, no):
    return EXCLUDED in source(path, no)


def export(fmt, profdata, objects):
    cmd = [tool("llvm-cov"), "export", f"-format={fmt}", f"-instr-profile={profdata}",
           f"-ignore-filename-regex={IGNORED}", objects[0]]
    for o in objects[1:]:
        cmd += ["-object", o]
    return run(*cmd)


def parse_lcov(text):
    files = {}
    current = None
    for line in text.splitlines():
        if line.startswith("SF:"):
            path = normalize(line[3:])
            current = files.setdefault(path, {"lines": {}, "branches": defaultdict(list),
                                              "names": {}, "counts": defaultdict(int)}) if REPORTED.match(path) else None
        elif current is None:
            continue
        elif line.startswith("DA:"):
            no, count = map(int, line[3:].split(",")[:2])
            current["lines"][no] = max(current["lines"].get(no, 0), count)
        elif line.startswith("BRDA:"):
            no, block, branch, taken = line[5:].split(",")
            current["branches"][(int(no), block, branch)].append(0 if taken == "-" else int(taken))
        elif line.startswith("FN:"):
            no, name = line[3:].split(",", 1)
            current["names"].setdefault(name, int(no))
        elif line.startswith("FNDA:"):
            count, name = line[5:].split(",", 1)
            current["counts"][name] = max(current["counts"][name], int(count))
        elif line == "end_of_record":
            current = None
    for path, data in files.items():
        functions = {}
        for name, no in data.pop("names").items():
            if not excluded(path, no):
                first, count = functions.get(no, (name, 0))
                functions[no] = (first, max(count, data["counts"][name]))
        del data["counts"]
        data["functions"] = functions
        data["lines"] = {no: c for no, c in data["lines"].items() if not excluded(path, no)}
        data["branches"] = {k: max(v) for k, v in data["branches"].items() if not excluded(path, k[0])}
    return files


def write_lcov(files, dest):
    out = []
    for path, data in sorted(files.items()):
        out.append(f"SF:{path}")
        for no, (name, count) in sorted(data["functions"].items()):
            out += [f"FN:{no},{name}", f"FNDA:{count},{name}"]
        out.append(f"FNF:{len(data['functions'])}")
        out.append(f"FNH:{sum(1 for _, c in data['functions'].values() if c)}")
        for (no, block, branch), taken in sorted(data["branches"].items(), key=lambda kv: (kv[0][0], int(kv[0][1]), int(kv[0][2]))):
            out.append(f"BRDA:{no},{block},{branch},{taken if taken else '-'}")
        out.append(f"BRF:{len(data['branches'])}")
        out.append(f"BRH:{sum(1 for t in data['branches'].values() if t)}")
        for no, count in sorted(data["lines"].items()):
            out.append(f"DA:{no},{count}")
        out.append(f"LF:{len(data['lines'])}")
        out.append(f"LH:{sum(1 for c in data['lines'].values() if c)}")
        out.append("end_of_record")
    dest.write_text("\n".join(out) + "\n")


def parse_mcdc(text):
    decisions = defaultdict(dict)
    for f in json.loads(text)["data"][0]["files"]:
        path = normalize(f["filename"])
        if not REPORTED.match(path):
            continue
        for record in f.get("mcdc_records", []):
            if excluded(path, record[0]):
                continue
            key = tuple(record[:4])
            executed = record[4] + record[5] > 0
            seen = decisions[path].get(key)
            if seen:
                seen["shown"] = [a or b for a, b in zip(seen["shown"], record[9])]
                seen["executed"] |= executed
            else:
                decisions[path][key] = {"shown": list(record[9]), "executed": executed}
    return decisions


def changed_lines(base):
    lines = defaultdict(set)
    try:
        base = run("git", "rev-parse", "--verify", "--end-of-options", f"{base}^{{commit}}").strip()
        merge_base = run("git", "merge-base", base, "HEAD").strip()
        diff = run("git", "diff", "-U0", "--no-renames", "--diff-filter=AM", merge_base, "HEAD")
    except subprocess.CalledProcessError:
        return None
    current = None
    for line in diff.splitlines():
        if line.startswith("+++ "):
            path = line[6:] if line.startswith("+++ b/") else None
            current = path if path and REPORTED.match(path) else None
        elif current and (m := HUNK.match(line)):
            start, count = int(m.group(1)), int(m.group(2) or 1)
            lines[current].update(range(start, start + count))
    return lines


def branch_noise(path, no, branch):
    text = source(path, no)
    return SWITCH.match(text) or (int(branch) % 2 and (CASE.match(text) or FOREVER.match(text)))


def summarize(files, decisions, changed):
    total = {"Lines": [0, 0], "Functions": [0, 0], "Branches": [0, 0], "MC/DC conditions": [0, 0]}
    change = {k: [0, 0] for k in total}
    details = []

    def count(kind, path, no, hit, detail):
        total[kind][1] += 1
        total[kind][0] += bool(hit)
        if changed is not None and no in changed.get(path, ()):
            change[kind][1] += 1
            change[kind][0] += bool(hit)
            if not hit:
                details.append(f"{path}:{no}: {detail}: `{source(path, no).strip()[:160]}`")

    for path, data in sorted(files.items()):
        for no, c in sorted(data["lines"].items()):
            count("Lines", path, no, c, "line")
        for no, (_, c) in sorted(data["functions"].items()):
            count("Functions", path, no, c, "function")
        for (no, _, branch), taken in sorted(data["branches"].items(), key=lambda kv: (kv[0][0], int(kv[0][1]), int(kv[0][2]))):
            if not branch_noise(path, no, branch):
                count("Branches", path, no, taken, "branch " + ("true" if int(branch) % 2 == 0 else "false"))
    for path, records in sorted(decisions.items()):
        for (no, col, _, _), d in sorted(records.items()):
            if not d["executed"]:
                continue
            for i, shown in enumerate(d["shown"]):
                count("MC/DC conditions", path, no, shown, f"condition {i + 1} of the decision at column {col}")
    return total, change, details


def percent(hit, all_):
    return f"{100 * hit / all_:.2f}%" if all_ else "-"


def report(total, change, details, changed):
    out = ["## Coverage", "", "| | Total | Changed lines |", "|---|---|---|"]
    for kind in total:
        t, c = total[kind], change[kind]
        cell = f"{c[0]}/{c[1]} ({percent(*c)})" if changed is not None else "-"
        out.append(f"| {kind} | {t[0]}/{t[1]} ({percent(*t)}) | {cell} |")
    if details:
        out += ["", f"### Not covered in the change ({len(details)})", ""]
        out += [f"- {d}" for d in details[:DETAILS]]
        if len(details) > DETAILS:
            out.append(f"- ... and {len(details) - DETAILS} more")
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description="Source-based coverage report with MC/DC")
    ap.add_argument("--profiles", nargs="+", required=True, help=".profraw or .profdata files to merge")
    ap.add_argument("--objects", nargs="+", required=True, help="instrumented binaries")
    ap.add_argument("--base", help="commit the change is compared against")
    ap.add_argument("--html", action="store_true")
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    profdata = out / "merged.profdata"
    run(tool("llvm-profdata"), "merge", "-sparse", "-o", str(profdata), *args.profiles)
    objects = [str(Path(o).resolve()) for o in args.objects]

    files = parse_lcov(export("lcov", profdata, objects))
    write_lcov(files, out / "coverage.lcov")
    decisions = parse_mcdc(export("text", profdata, objects))
    changed = changed_lines(args.base) if args.base else None
    total, change, details = summarize(files, decisions, changed)
    text = report(total, change, details, changed)
    (out / "summary.md").write_text(text)
    print(text)
    if args.html:
        cmd = [tool("llvm-cov"), "show", "-format=html", f"-output-dir={out / 'html'}", "-show-mcdc",
               "-show-branches=count", f"-instr-profile={profdata}", f"-ignore-filename-regex={IGNORED}",
               objects[0]]
        for o in objects[1:]:
            cmd += ["-object", o]
        run(*cmd)


if __name__ == "__main__":
    main()
