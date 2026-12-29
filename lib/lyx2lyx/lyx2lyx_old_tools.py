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

Do not use them in newer converters. add_to_preamble behaves differently
from the function with the same name in lyx2lyx_tools, and get_layout reads
the format of LyX 1.3 and older.
"""

import re

from parser_tools import find_beginning_of, find_token


def add_to_preamble(document, text):
    """Add text to the preamble if it is not already there.
    Only the first line is checked!"""

    if find_token(document.preamble, text[0], 0) != -1:
        return

    document.preamble.extend(text)


def find_beginning_of_inset(lines, i):
    "Find beginning of inset, where lines[i] is included."
    return find_beginning_of(lines, i, "\\begin_inset", "\\end_inset")


def get_layout(line, default_layout):
    "Get layout, if empty return the default layout."
    tokens = line.split()
    if len(tokens) > 1:
        return tokens[1]
    return default_layout


def len2value(slen):
    "Return the value of the length slen, without its unit, as a number."
    result = re.search("([+-]?[0-9.]+)", slen)
    if result:
        return float(result.group(1))
    # No number means 1.0
    return 1.0
