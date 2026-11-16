#!/usr/bin/env python3
"""Checks the BDD specification in spec/features.

1. Traceability: every Java test (a method annotated @Test, @ParameterizedTest or @RepeatedTest
   under src/test/java) is named by at least one scenario tag `@java:<Class>.<method>`, and every
   such tag names an existing test.
2. Structure (the Gherkin subset the features use): every scenario has steps and a milestone tag
   (`@M<n>`, on the scenario or its feature), outlines have Examples, no steps follow an
   Examples table, table rows have the header's number of cells.

Prints a summary; exits 1 on any problem. No dependencies beyond the standard library.
"""
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FEATURES = ROOT / "spec" / "features"
JAVA_TESTS = ROOT / "src" / "test" / "java"

TEST_ANNOTATION = re.compile(r"@(Test|ParameterizedTest|RepeatedTest)\b")
METHOD = re.compile(r"^\s*(?:public\s+|protected\s+|private\s+)?(?:static\s+)?void\s+(\w+)\s*\(")
STEP = re.compile(r"^(Given|When|Then|And|But|\*)\s")
TAG_LINE = re.compile(r"^@")


def java_tests():
    tests = set()
    for path in JAVA_TESTS.rglob("*.java"):
        pending = False
        for line in path.read_text(encoding="utf-8").splitlines():
            if TEST_ANNOTATION.search(line):
                pending = True
                continue
            if pending:
                m = METHOD.match(line)
                if m:
                    tests.add(f"{path.stem}.{m.group(1)}")
                    pending = False
    return tests


def cells(line):
    # split a table row on unescaped pipes
    parts = re.split(r"(?<!\\)\|", line.strip())
    return parts[1:-1]


def check_feature(path, problems):
    """Returns a list of (scenario name, tags) and appends structural problems."""
    scenarios = []
    feature_tags = []
    pending_tags = []
    current = None  # dict(name, tags, steps, outline, examples, after_examples, line)
    table_width = None
    in_doc = False

    def close(sc):
        if sc is None:
            return
        where = f"{path.relative_to(ROOT)}:{sc['line']}"
        if sc["steps"] == 0:
            problems.append(f"{where}: scenario '{sc['name']}' has no steps")
        if sc["outline"] and not sc["examples"]:
            problems.append(f"{where}: outline '{sc['name']}' has no Examples")
        if not sc["background"] and not any(t.startswith("@M") for t in sc["tags"] + feature_tags):
            problems.append(f"{where}: scenario '{sc['name']}' has no @M<n> milestone tag")
        if not sc["background"]:
            scenarios.append((sc["name"], sc["tags"] + feature_tags, where))

    for no, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if line.startswith('"""'):
            in_doc = not in_doc
            continue
        if in_doc or not line or line.startswith("#"):
            continue
        if TAG_LINE.match(line):
            pending_tags += line.split()
            table_width = None
            continue
        if line.startswith("Feature:"):
            feature_tags = pending_tags
            pending_tags = []
            continue
        head = line.split(":", 1)[0]
        if head in ("Scenario", "Scenario Outline", "Scenario Template", "Background", "Example"):
            close(current)
            current = dict(name=line.split(":", 1)[1].strip(), tags=pending_tags, steps=0,
                           outline=head != "Scenario" and head not in ("Background", "Example"),
                           background=head == "Background", examples=False,
                           after_examples=False, line=no)
            pending_tags = []
            table_width = None
            continue
        if head in ("Examples", "Scenarios"):
            if current is None:
                problems.append(f"{path.relative_to(ROOT)}:{no}: Examples outside a scenario")
            else:
                current["examples"] = True
                current["after_examples"] = True
            table_width = None
            continue
        if STEP.match(line):
            if current is None:
                problems.append(f"{path.relative_to(ROOT)}:{no}: step outside a scenario")
                continue
            if current["after_examples"]:
                problems.append(f"{path.relative_to(ROOT)}:{no}: step after an Examples table")
            current["steps"] += 1
            table_width = None
            continue
        if line.startswith("|"):
            width = len(cells(line))
            if table_width is None:
                table_width = width
            elif width != table_width:
                problems.append(f"{path.relative_to(ROOT)}:{no}: table row has {width} cells, header {table_width}")
            continue
        if current is None:
            continue  # the feature's description
        problems.append(f"{path.relative_to(ROOT)}:{no}: unexpected line: {line[:60]}")
    close(current)
    return scenarios


def main():
    problems = []
    tests = java_tests()
    traced = defaultdict(list)
    counts = defaultdict(int)
    total = 0
    for path in sorted(FEATURES.rglob("*.feature")):
        for name, tags, where in check_feature(path, problems):
            total += 1
            for tag in tags:
                if tag.startswith("@java:"):
                    traced[tag[len("@java:"):]].append(where)
                elif tag in ("@new", "@manual", "@linux", "@windows", "@ui"):
                    counts[tag] += 1
                elif tag.startswith("@M"):
                    pass
            milestones = sorted({t for t in tags if re.fullmatch(r"@M\d+", t)}, key=lambda t: int(t[2:]))
            counts["milestone " + milestones[-1]] += 1 if milestones else 0

    missing = sorted(tests - traced.keys())
    stale = sorted(traced.keys() - tests)
    for t in missing:
        problems.append(f"Java test not traced by any scenario: {t}")
    for t in stale:
        problems.append(f"@java:{t} names no Java test ({traced[t][0]})")

    print(f"{total} scenarios; {len(tests)} Java tests, {len(tests) - len(missing)} traced")
    print("  " + ", ".join(f"{k}: {v}" for k, v in sorted(counts.items()) if not k.startswith("milestone")))
    print("  by milestone (highest tag): " + ", ".join(
        f"{k.split()[1]}: {v}" for k, v in sorted(
            ((k, v) for k, v in counts.items() if k.startswith("milestone")),
            key=lambda kv: int(kv[0].split("@M")[1]))))
    if problems:
        print(f"\n{len(problems)} problem(s):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
