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

"""These bytes are the notices users receive, and a release is hashed, so the archive must be complete and identical every build."""

import os
import subprocess
import sys
import tarfile
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "pack-licenses.py")


def tree(root):
    os.makedirs(os.path.join(root, "alpha"))
    os.makedirs(os.path.join(root, "beta", "nested"))
    with open(os.path.join(root, "alpha", "LICENSE"), "w", encoding="utf-8") as handle:
        handle.write("alpha terms\n")
    with open(os.path.join(root, "beta", "nested", "COPYING"), "w", encoding="utf-8") as handle:
        handle.write("beta terms\n")


def pack(source, output):
    return subprocess.run([sys.executable, SCRIPT, "--source", source, "--output", output],
                          capture_output=True, text=True)


class PackLicenses(unittest.TestCase):
    def test_every_notice_reaches_the_archive(self):
        with tempfile.TemporaryDirectory() as d:
            source = os.path.join(d, "licences")
            tree(source)
            out = os.path.join(d, "licences.tar.gz")
            done = pack(source, out)
            self.assertEqual(done.returncode, 0, done.stderr)
            names = self.names(out)
            self.assertIn("alpha/LICENSE", names)
            self.assertIn("beta/nested/COPYING", names)

    def test_the_bytes_are_the_same_every_run(self):
        with tempfile.TemporaryDirectory() as d:
            source = os.path.join(d, "licences")
            tree(source)
            first = os.path.join(d, "one.tar.gz")
            second = os.path.join(d, "two.tar.gz")
            self.assertEqual(pack(source, first).returncode, 0)
            os.utime(os.path.join(source, "alpha", "LICENSE"), (1, 1))
            self.assertEqual(pack(source, second).returncode, 0)
            with open(first, "rb") as a, open(second, "rb") as b:
                self.assertEqual(a.read(), b.read())

    def test_entries_carry_no_machine_detail(self):
        with tempfile.TemporaryDirectory() as d:
            source = os.path.join(d, "licences")
            tree(source)
            out = os.path.join(d, "licences.tar.gz")
            self.assertEqual(pack(source, out).returncode, 0)
            for entry in self.entries(out):
                self.assertEqual(entry.mtime, 0, entry.name)
                self.assertEqual(entry.uid, 0, entry.name)
                self.assertEqual(entry.gid, 0, entry.name)
                self.assertEqual(entry.uname, "", entry.name)
                self.assertEqual(entry.gname, "", entry.name)

    def test_a_missing_source_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            done = pack(os.path.join(d, "absent"), os.path.join(d, "out.tar.gz"))
            self.assertNotEqual(done.returncode, 0)

    def entries(self, archive):
        with tarfile.open(archive, "r:gz") as tar:
            return tar.getmembers()

    def names(self, archive):
        return [entry.name for entry in self.entries(archive)]


if __name__ == "__main__":
    unittest.main()
