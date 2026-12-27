#!/usr/bin/env python3
"""Compare golden execution times (expected/times.json) against a git ref.

Usage:
  tools/diff_expected_times.py [--base REF] [--markdown] [--all]

Compares every tests/data/**/expected/times.json in the working tree against
the version at REF (default: HEAD), reporting per-file execution time changes
so PR reviews can immediately see if milling or drilling got faster or slower.
"""

import argparse
import glob
import json
import os
import signal
import subprocess
import sys

if hasattr(signal, "SIGPIPE"):
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)


def _repo_root():
    return subprocess.check_output(
        ["git", "rev-parse", "--show-toplevel"], text=True
    ).strip()


def _list_ref_times_files(repo_root, ref):
    out = subprocess.check_output(
        ["git", "ls-tree", "-r", "--name-only", ref, "--", "tests/data"],
        cwd=repo_root,
        text=True,
    )
    return {
        line.strip()
        for line in out.splitlines()
        if line.strip().endswith("/expected/times.json")
    }


def _read_ref_json(repo_root, ref, rel_path):
    try:
        raw = subprocess.check_output(
            ["git", "show", f"{ref}:{rel_path}"],
            cwd=repo_root,
            stderr=subprocess.DEVNULL,
            text=True,
        )
        return json.loads(raw)
    except (subprocess.CalledProcessError, ValueError):
        return None


def _list_worktree_times_files(repo_root):
    pattern = os.path.join(repo_root, "tests", "data", "**", "expected", "times.json")
    return {
        os.path.relpath(p, repo_root).replace(os.sep, "/")
        for p in glob.glob(pattern, recursive=True)
    }


def _read_worktree_json(repo_root, rel_path):
    full = os.path.join(repo_root, rel_path)
    if not os.path.isfile(full):
        return None
    with open(full, "r", encoding="utf-8") as f:
        return json.load(f)


def _case_label(rel_path):
    prefix = "tests/data/"
    suffix = "/expected/times.json"
    label = rel_path
    if label.startswith(prefix):
        label = label[len(prefix):]
    if label.endswith(suffix):
        label = label[:-len(suffix)]
    if label.startswith("gerbv_example/"):
        label = label[len("gerbv_example/"):]
    return label


def main():
    parser = argparse.ArgumentParser(
        description="Summarize golden G-code execution time changes across expected/times.json."
    )
    parser.add_argument(
        "--base",
        default="HEAD",
        help="Git ref to compare against (default: HEAD).",
    )
    parser.add_argument(
        "--markdown",
        action="store_true",
        help="Format output as a Markdown table (suitable for PR comments / step summaries).",
    )
    parser.add_argument(
        "--all",
        action="store_true",
        help="Include unchanged files in the output.",
    )
    args = parser.parse_args()

    repo_root = _repo_root()
    ref_paths = _list_ref_times_files(repo_root, args.base)
    wt_paths = _list_worktree_times_files(repo_root)
    all_paths = sorted(ref_paths | wt_paths)

    rows = []
    old_suite_total = 0.0
    new_suite_total = 0.0
    faster = 0
    slower = 0
    unchanged = 0
    added = 0
    removed = 0

    for rel_path in all_paths:
        case = _case_label(rel_path)
        old_doc = _read_ref_json(repo_root, args.base, rel_path) if rel_path in ref_paths else None
        new_doc = _read_worktree_json(repo_root, rel_path) if rel_path in wt_paths else None

        old_files = (old_doc or {}).get("files", {})
        new_files = (new_doc or {}).get("files", {})

        for fname in sorted(set(old_files.keys()) | set(new_files.keys())):
            old_st = old_files.get(fname)
            new_st = new_files.get(fname)
            old_t = old_st.get("total_s") if old_st else None
            new_t = new_st.get("total_s") if new_st else None

            if old_t is not None:
                old_suite_total += old_t
            if new_t is not None:
                new_suite_total += new_t

            if old_t is None and new_t is not None:
                added += 1
                rows.append((case, fname, None, new_t, new_t, None))
            elif new_t is None and old_t is not None:
                removed += 1
                rows.append((case, fname, old_t, None, -old_t, None))
            else:
                delta = new_t - old_t
                if abs(delta) < 0.005:
                    unchanged += 1
                    if args.all:
                        rows.append((case, fname, old_t, new_t, 0.0, 0.0))
                else:
                    if delta < 0:
                        faster += 1
                    else:
                        slower += 1
                    pct = (100.0 * delta / old_t) if old_t > 0 else None
                    rows.append((case, fname, old_t, new_t, delta, pct))

    rows.sort(key=lambda r: (-abs(r[4]), r[0], r[1]))

    if not rows:
        print(f"No golden execution time changes vs {args.base} ({unchanged} files unchanged).")
        return 0

    if args.markdown:
        print("| Case | File | Before (s) | After (s) | Delta (s) | Delta (%) |")
        print("|---|---|---:|---:|---:|---:|")
        for case, fname, old_t, new_t, delta, pct in rows:
            old_s = f"{old_t:.2f}" if old_t is not None else "—"
            new_s = f"{new_t:.2f}" if new_t is not None else "—"
            delta_s = f"{delta:+.2f}" if (old_t is not None and new_t is not None) else "—"
            pct_s = f"{pct:+.1f}%" if pct is not None else "—"
            print(f"| `{case}` | `{fname}` | {old_s} | {new_s} | {delta_s} | {pct_s} |")
        suite_delta = new_suite_total - old_suite_total
        suite_pct = (
            f"{100.0 * suite_delta / old_suite_total:+.2f}%"
            if old_suite_total > 0
            else "—"
        )
        print(
            f"\n**Summary vs `{args.base}`:** "
            f"{faster} faster, {slower} slower, {unchanged} unchanged, "
            f"{added} added, {removed} removed; "
            f"total {old_suite_total:.2f}s -> {new_suite_total:.2f}s ({suite_delta:+.2f}s, {suite_pct})."
        )
    else:
        print(f"Golden execution time diff vs {args.base}:")
        for case, fname, old_t, new_t, delta, pct in rows:
            label = f"{case}/{fname}"
            if old_t is None:
                print(f"  + {label}: {new_t:.2f}s (new)")
            elif new_t is None:
                print(f"  - {label}: {old_t:.2f}s (removed)")
            else:
                pct_s = f" ({pct:+.1f}%)" if pct is not None else ""
                print(f"  ~ {label}: {old_t:.2f}s -> {new_t:.2f}s ({delta:+.2f}s{pct_s})")
        suite_delta = new_suite_total - old_suite_total
        suite_pct = (
            f", {100.0 * suite_delta / old_suite_total:+.2f}%"
            if old_suite_total > 0
            else ""
        )
        print(
            f"Summary: {faster} faster, {slower} slower, {unchanged} unchanged, "
            f"{added} added, {removed} removed | "
            f"total {old_suite_total:.2f}s -> {new_suite_total:.2f}s ({suite_delta:+.2f}s{suite_pct})"
        )

    return 0


if __name__ == "__main__":
    sys.exit(main())
