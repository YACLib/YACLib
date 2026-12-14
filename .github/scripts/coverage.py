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
CONSTEXPR = re.compile(r"(?<!if )\bconstexpr\b")
UNREACHABLE = "YACLIB_PURE_VIRTUAL("
ASSERTIONS = re.compile(r"\bYACLIB_(?:ASSERT|DEBUG|WARN|PURE_VIRTUAL)\(")
DEFINE = re.compile(r"^\s*#\s*define\b")
HUNK = re.compile(r"^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@")
SWITCH = re.compile(r"\s*switch\b")
CASE = re.compile(r"\s*(?:case\b|default\s*:)")
FOREVER = re.compile(r"\s*(?:\}\s*)?while\s*\(\s*true\s*\)")
CODE = 0
DETAILS = 300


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


def declaration(path, no):
    text = [source(path, no)]
    for prev in range(no - 1, max(no - 4, 0), -1):
        line = source(path, prev).rstrip()
        if not line or line.endswith((";", "}", "{")):
            break
        text.insert(0, line)
    return " ".join(text)


def in_define(path, no):
    while True:
        if DEFINE.match(source(path, no)):
            return True
        if no <= 1 or not source(path, no - 1).rstrip().endswith("\\"):
            return False
        no -= 1


def not_logic(path, no):
    """Branches that are not program logic: assertion and logging checks, constexpr
    initializers the compiler evaluates, and macro bodies measured at their call sites."""
    text = source(path, no)
    return bool(ASSERTIONS.search(text) or CONSTEXPR.search(text) or in_define(path, no))


def export(fmt, profdata, objects):
    cmd = [tool("llvm-cov"), "export", f"-format={fmt}", f"-instr-profile={profdata}",
           f"-ignore-filename-regex={IGNORED}", objects[0]]
    for o in objects[1:]:
        cmd += ["-object", o]
    return run(*cmd)


def never_run(data):
    """Lines of functions that never run by design: constexpr functions only evaluated
    at compile time and YACLIB_PURE_VIRTUAL stubs that no caller reaches."""
    groups = {}
    for fn in data["functions"]:
        if not fn["regions"] or not fn["filenames"]:
            continue
        body = fn["regions"][0]
        key = (normalize(fn["filenames"][body[5]]), body[0], body[2])
        count, regions = groups.get(key, (0, None))
        groups[key] = (max(count, fn["count"]), regions or (fn["filenames"], fn["regions"]))
    lines = defaultdict(set)
    for (path, start, end), (count, (filenames, regions)) in groups.items():
        if count:
            continue
        stub = any(UNREACHABLE in source(path, no) for no in range(start, end + 1))
        if not stub and not CONSTEXPR.search(declaration(path, start)):
            continue
        for r in regions:
            if r[7] == CODE:
                lines[normalize(filenames[r[5]])].update(range(r[0], r[2] + 1))
    return lines


def parse_lcov(text, skipped):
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
        skip = skipped.get(path, set())
        functions = {}
        for name, no in data.pop("names").items():
            first, count = functions.get(no, (name, 0))
            functions[no] = (first, max(count, data["counts"][name]))
        del data["counts"]
        data["functions"] = {no: f for no, f in functions.items() if f[1] or no not in skip}
        data["lines"] = {no: c for no, c in data["lines"].items()
                         if c or (no not in skip and not in_define(path, no))}
        branches = {k: max(v) for k, v in data["branches"].items()}
        data["branches"] = {k: t for k, t in branches.items()
                            if (t or k[0] not in skip) and not not_logic(path, k[0])
                            and not branch_noise(path, k[0], k[2])}
    return files


def write_lcov(files, dest):
    out = []
    for path, data in sorted(files.items()):
        out.append(f"SF:{path}")
        for no, (name, count) in sorted(data["functions"].items()):
            out += [f"FN:{no},{name}", f"FNDA:{count},{name}"]
        out.append(f"FNF:{len(data['functions'])}")
        out.append(f"FNH:{sum(1 for _, c in data['functions'].values() if c)}")
        for (no, block, branch), taken in sorted(data["branches"].items(), key=branch_key):
            out.append(f"BRDA:{no},{block},{branch},{taken if taken else '-'}")
        out.append(f"BRF:{len(data['branches'])}")
        out.append(f"BRH:{sum(1 for t in data['branches'].values() if t)}")
        for no, count in sorted(data["lines"].items()):
            out.append(f"DA:{no},{count}")
        out.append(f"LF:{len(data['lines'])}")
        out.append(f"LH:{sum(1 for c in data['lines'].values() if c)}")
        out.append("end_of_record")
    dest.write_text("\n".join(out) + "\n")


def parse_mcdc(data, skipped):
    decisions = defaultdict(dict)
    for f in data["files"]:
        path = normalize(f["filename"])
        if not REPORTED.match(path):
            continue
        for record in f.get("mcdc_records", []):
            if not_logic(path, record[0]):
                continue
            key = tuple(record[:4])
            executed = record[4] + record[5] > 0
            seen = decisions[path].get(key)
            if seen:
                seen["shown"] = [a or b for a, b in zip(seen["shown"], record[9])]
                seen["executed"] |= executed
            else:
                decisions[path][key] = {"shown": list(record[9]), "executed": executed}
    for path, records in decisions.items():
        skip = skipped.get(path, set())
        for key in [k for k, d in records.items() if not d["executed"] and k[0] in skip]:
            del records[key]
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


def branch_key(kv):
    (no, block, branch), _ = kv
    return no, int(block), int(branch)


def branch_noise(path, no, branch):
    text = source(path, no)
    return SWITCH.match(text) or (int(branch) % 2 and (CASE.match(text) or FOREVER.match(text)))


def summarize(files, decisions, changed):
    total = {"Lines": [0, 0], "Functions": [0, 0], "Branches": [0, 0], "MC/DC conditions": [0, 0]}
    change = {k: [0, 0] for k in total}
    missed, missed_change = [], []

    def count(kind, path, no, hit, detail):
        total[kind][1] += 1
        total[kind][0] += bool(hit)
        in_change = changed is not None and no in changed.get(path, ())
        if in_change:
            change[kind][1] += 1
            change[kind][0] += bool(hit)
        if not hit:
            missed.append((path, no, detail))
            if in_change:
                missed_change.append((path, no, detail))

    for path, data in sorted(files.items()):
        for no, c in sorted(data["lines"].items()):
            count("Lines", path, no, c, "line")
        for no, (_, c) in sorted(data["functions"].items()):
            count("Functions", path, no, c, "function")
        for (no, _, branch), taken in sorted(data["branches"].items(), key=branch_key):
            count("Branches", path, no, taken, "branch " + ("true" if int(branch) % 2 == 0 else "false"))
    for path, records in sorted(decisions.items()):
        for (no, col, _, _), d in sorted(records.items()):
            if not d["executed"]:
                continue
            for i, shown in enumerate(d["shown"]):
                count("MC/DC conditions", path, no, shown, f"condition {i + 1} of the decision at column {col}")
    return total, change, missed, missed_change


def percent(hit, all_):
    return f"{100 * hit / all_:.2f}%" if all_ else "-"


def listing(entries):
    out = [f"- {path}:{no}: {detail}: `{source(path, no).strip()[:160]}`" for path, no, detail in entries[:DETAILS]]
    if len(entries) > DETAILS:
        out.append(f"- ... and {len(entries) - DETAILS} more")
    return out


def annotate(entries):
    def escape(text, extra=""):
        text = text.replace("%", "%25").replace("\r", "%0D").replace("\n", "%0A")
        for ch in extra:
            text = text.replace(ch, f"%{ord(ch):02X}")
        return text

    for path, no, detail in entries:
        print(f"::warning file={escape(path, ':,')},line={no},title=Not covered::{escape(detail)}")


def report(total, change, missed, missed_change, changed):
    out = ["## Coverage", "", "| | Total | Changed lines |", "|---|---|---|"]
    for kind in total:
        t, c = total[kind], change[kind]
        cell = f"{c[0]}/{c[1]} ({percent(*c)})" if changed is not None else "-"
        out.append(f"| {kind} | {t[0]}/{t[1]} ({percent(*t)}) | {cell} |")
    if missed_change:
        out += ["", f"### Not covered in the change ({len(missed_change)})", ""] + listing(missed_change)
    if missed:
        out += ["", f"<details><summary>Not covered ({len(missed)})</summary>", ""] + listing(missed)
        out += ["", "</details>"]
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

    data = json.loads(export("text", profdata, objects))["data"][0]
    skipped = never_run(data)
    files = parse_lcov(export("lcov", profdata, objects), skipped)
    write_lcov(files, out / "coverage.lcov")
    decisions = parse_mcdc(data, skipped)
    changed = changed_lines(args.base) if args.base else None
    total, change, missed, missed_change = summarize(files, decisions, changed)
    text = report(total, change, missed, missed_change, changed)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a") as f:
            f.write(text)
        annotate(missed_change)
    else:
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
