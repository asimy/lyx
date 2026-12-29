# This file is part of lyx2lyx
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
# Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

"""
Functions shared by the converters of LyX 1.6 and older.

Do not use them in newer converters.

Each function says for which versions of the LyX format it works, and which
converters use it: "LyX 1.4" stands for lyx_1_4.py.
"""

import re

from parser_tools import find_beginning_of


def find_beginning_of_inset(lines, i):
    r"""Find beginning of inset, where lines[i] is included.

    Works for: all versions with \begin_inset and \end_inset.
    Used by: LyX 1.2 and 1.4."""
    return find_beginning_of(lines, i, "\\begin_inset", "\\end_inset")


def get_layout(line, default_layout):
    r"""Get layout, if empty return the default layout.

    Only the first word is returned: "Right" for "\begin_layout Right Address".

    Works for: all versions, with \layout (up to LyX 1.3) and \begin_layout (since
    LyX 1.4), if the name of the layout has no spaces.
    Used by: LyX 1.1.5, 1.2 and 1.4."""
    tokens = line.split()
    if len(tokens) > 1:
        return tokens[1]
    return default_layout


def len2value(slen):
    """Return the value of the length slen, without its unit, as a number.

    Works for: all versions, it does not depend on the format.
    Used by: LyX 1.4 and 1.6."""
    result = re.search("([+-]?[0-9.]+)", slen)
    if result:
        return float(result.group(1))
    # No number means 1.0
    return 1.0
