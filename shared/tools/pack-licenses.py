#!/usr/bin/env python3
# TuxBlox - Linux Compatibility Layer for the Roblox Engine
# Copyright (C) 2026 TuxBlox Developers
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

"""Packs the licence notices for embedding. A release is hashed, so two builds of one tree must give one archive."""

import argparse
import os
import gzip
import sys
import tarfile


def normalise(entry):
    entry.mtime = 0
    entry.uid = 0
    entry.gid = 0
    entry.uname = ""
    entry.gname = ""
    entry.mode = 0o755 if entry.isdir() else 0o644
    return entry


def paths(source):
    found = []
    for base, dirs, files in os.walk(source):
        dirs.sort()
        for name in sorted(files):
            full = os.path.join(base, name)
            found.append((os.path.relpath(full, source).replace(os.sep, "/"), full))
    found.sort()
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", required=True)
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    if not os.path.isdir(args.source):
        print("pack-licenses: no such directory: " + args.source, file=sys.stderr)
        return 1

    entries = paths(args.source)
    if not entries:
        print("pack-licenses: no notices under " + args.source, file=sys.stderr)
        return 1

    with open(args.output, "wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0, compresslevel=9) as stream:
            with tarfile.open(fileobj=stream, mode="w", format=tarfile.GNU_FORMAT) as tar:
                for name, full in entries:
                    tar.add(full, arcname=name, filter=normalise)
    return 0


if __name__ == "__main__":
    sys.exit(main())
