#! /usr/bin/python3

from __future__ import print_function

import sys
from getopt import getopt

usage = """
python cat.py -o OUTFILE FILE1 FILE2 .... FILEn

Replacement for:
	cat FILE1 FILE2 ... .FILEn > OUTFILE
If the -o argument is not given, writes to stdout.
"""

outfile = ""

(options, args) = getopt(sys.argv[1:], "ho:")
for opt, param in options:
    if opt == "-o":
        outfile = param
    elif opt == "-h":
        print(usage)
        sys.exit(0)

if outfile:
    # Always write unix line endings, even on windows. This is needed since
    # both gettext and our .pot file manipulation scripts assume them.
    out = open(outfile, "w", encoding="utf-8", newline="\n")
else:
    out = sys.stdout
    out.reconfigure(encoding="utf-8")

for f in args:
    # This accepts both windows and unix line endings
    fil = open(f, encoding="utf-8")
    for l in fil:
        out.write(l)
    fil.close()

if outfile:
    out.close()
