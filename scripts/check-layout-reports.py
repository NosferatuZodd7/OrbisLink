#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fails on any layout fault in the reports written beside the captures.

    check-layout-reports.py <folder> --size 1280x800[@1.5] [--only NAME ...]

scripts/screenshots.sh with ORBISLINK_SHOTS_LAYOUT=1 writes NAME.layout.txt
beside each NAME.png (src/orbislink/qt/layout_report.h): "clean", or one
fault per line. Every capture must have its report, and every report must be
clean. Exit 1 on anything else.
--size: the window the captures were taken in, with its scale when it is not
1 (as layout_report.cpp writes it), printed with each fault.
--only: just these captures (the ones a run took), not the whole folder.
"""
import argparse
import pathlib
import sys


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder")
    parser.add_argument("--size", required=True)
    parser.add_argument("--only", nargs="*", metavar="NAME")
    arguments = parser.parse_args()
    folder = pathlib.Path(arguments.folder)
    pictures = sorted(folder.glob("*.png"))
    reports = sorted(folder.glob("*.layout.txt"))
    if arguments.only is not None:
        pictures = [folder / f"{name}.png" for name in arguments.only]
        reports = [folder / f"{name}.layout.txt" for name in arguments.only]
        reports = [report for report in reports if report.exists()]
    problems = 0
    if not reports:
        print(f"{folder}: no layout reports (ORBISLINK_SHOTS_LAYOUT=1 writes them)")
        return 1
    for picture in pictures:
        if not (folder / (picture.stem + ".layout.txt")).exists():
            print(f"shot {picture.stem} {arguments.size}: no layout report")
            problems += 1
    for report in reports:
        name = report.name[:-len(".layout.txt")]
        lines = [line for line in report.read_text(encoding="utf-8").splitlines() if line.strip()]
        if lines == ["clean"]:
            continue
        if not lines:
            print(f"shot {name} {arguments.size}: empty layout report")
            problems += 1
        for line in lines:
            print(f"shot {name} {arguments.size}: {line}")
            problems += 1
    print(f"Layout reports: {len(reports)} read, {problems} fault(s)" if problems
          else f"Layout reports: {len(reports)} read, clean")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
