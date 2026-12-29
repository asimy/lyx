#!/usr/bin/python3

import shutil
from subprocess import PIPE, Popen
from sys import argv, exit, stderr

if len(argv) != 3:
    stderr.write("Usage: %s <src_file> <dst_file>\n" % argv[0])
    exit(1)

with open(argv[1], "rb") as fsrc:
    subproc = Popen("gnuplot", shell=True, stdin=PIPE)
    subproc.stdin.write(b"set terminal pdf\nset output '%s'\n" % argv[2].encode())
    shutil.copyfileobj(fsrc, subproc.stdin)
    subproc.stdin.write(b"exit\n")
    subproc.communicate()
