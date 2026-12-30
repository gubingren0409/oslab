#!/usr/bin/env python3
"""Rebuild the archived VF2 binaries from their actual Git revisions. No board access."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess as sp
import tempfile
import zlib


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--out", type=Path, required=True, help="new JSON output file")
    args = parser.parse_args()
    if not __debug__ or args.out.exists():
        parser.error("use a new file and Python without -O")
    refs = ["refs/heads/lab-6", "refs/remotes/origin/lab-6"]
    for ref in refs:
        if not sp.run(["git", "show-ref", "--verify", "--quiet", ref], cwd=args.repo).returncode:
            break
    else:
        parser.error("use a complete Git clone including lab-5 and lab-6")
    meta = json.loads(sp.check_output(["git", "show", ref + ":docs/validation/vf2-results.json"], cwd=args.repo))
    rows = []
    with tempfile.TemporaryDirectory(dir=args.out.resolve().parent) as tmp:
        for name, commit in meta["kernel_source_commits"].items():
            root = Path(tmp) / name
            root.mkdir()
            if sp.run(["git", "cat-file", "-e", commit + "^{commit}"], cwd=args.repo).returncode:
                parser.error(f"missing {name} revision {commit}. Use a full clone including both branches.")
            data = sp.check_output(["git", "archive", commit], cwd=args.repo)
            sp.run(["tar", "xf", "-"], input=data, check=True, cwd=root)
            cases = sorted(set(row["test"] for row in meta["board_runs"] if row["test"].startswith(name)))
            for test in cases:
                sp.run(["make", "-s", "-j4", "build", "PLATFORM=vf2", f"TEST={test}", "SELFTEST=1"],
                       cwd=root, check=True)
                image = (root / "target/vf2" / test / "selftest/kernel/kernel-vf2.bin").read_bytes()
                sha, crc = hashlib.sha256(image).hexdigest(), f"{zlib.crc32(image):08x}"
                old = [row for row in meta["board_runs"] if row["test"] == test]
                assert all((row["image_sha256"], row["image_crc32"]) == (sha, crc) for row in old), test
                rows.append(dict(test=test, commit=commit, sha256=sha, crc32=crc, serial_runs=len(old)))
                print(f"Rebuilt {test} {commit[:10]} crc32={crc} ({len(old)} historical runs)")
    assert len(rows) == 6 and sum(r["serial_runs"] for r in rows) == 13
    args.out.write_text(json.dumps(rows, indent=2) + "\n")


if __name__ == "__main__":
    main()
