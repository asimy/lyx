# This file is part of lyx2lyx
# Copyright (C) 2026 The LyX team
#
# This program is free software; you can redistribute it and/or
# modify it under the terms of the GNU General Public License
# as published by the Free Software Foundation; either version 2
# of the License, or (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA

"""This module tests that whole documents can be converted.

The documents are converted to older formats and back. The results must be
readable, but they need not be identical to the original.
"""

import glob
import os
import sys
import tempfile
import unittest

sys.path.insert(
    0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../lib/lyx2lyx")
)
import LyX

LYX2LYX_DIR = os.path.dirname(os.path.abspath(LyX.__file__))
SAMPLES = sorted(glob.glob(os.path.join(LYX2LYX_DIR, "../../autotests/export/lyx2lyx/*.lyx")))

# All versions but the last, which is in development
STABLE_VERSIONS = [versions[0] for _, _, versions, _ in LyX.format_relation[:-1]]
TESTED_VERSIONS = STABLE_VERSIONS[STABLE_VERSIONS.index("1.4") :]


@unittest.skipUnless(SAMPLES, "the sample documents are not available")
class TestConversions(unittest.TestCase):
    def setUp(self):
        # lyx2lyx looks for the file unicodesymbols relative to its own path
        argv = sys.argv
        sys.argv = [os.path.join(LYX2LYX_DIR, "lyx2lyx")]
        self.addCleanup(setattr, sys, "argv", argv)

        tmpdir = tempfile.TemporaryDirectory()
        self.addCleanup(tmpdir.cleanup)
        self.tmpdir = tmpdir.name

    def convert(self, infile, name, version=""):
        """Convert infile to the file name, check it and return its full name.

        The file has the last format of version, or the latest format."""
        outfile = os.path.join(self.tmpdir, name)
        errfile = outfile + ".err"
        document = LyX.File(
            final_version=version,
            input=infile,
            output=outfile,
            error=errfile,
            systemlyxdir=os.path.join(LYX2LYX_DIR, ".."),
        )
        document.convert()
        document.write()
        document.output.close()
        document.err.close()
        self.assertEqual(document.status, 0)

        # Reading the file again checks that header and body are intact
        result = LyX.File(input=outfile, error=errfile)
        result.input.close()
        result.err.close()
        self.assertEqual(result.format, document.end_format)
        self.assertTrue(result.body)
        return outfile

    def test_older_formats_and_back(self):
        for sample in SAMPLES:
            name = os.path.basename(sample)
            latest = self.convert(sample, "latest.lyx")
            for version in TESTED_VERSIONS:
                with self.subTest(sample=name, version=version):
                    older = self.convert(latest, "older.lyx", version)
                    back = self.convert(older, "back.lyx")
                    self.convert(back, "again.lyx", version)


if __name__ == "__main__":
    unittest.main()
