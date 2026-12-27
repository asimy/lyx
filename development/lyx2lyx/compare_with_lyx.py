#! /usr/bin/python3

# file compare_with_lyx.py
# This file is part of LyX, the document processor.
# Licence details can be found in the file COPYING.

# Full author contact details are available in file CREDITS

"""Compare the files that lyx2lyx writes with the files that LyX writes.

Each document is converted with lyx2lyx, LyX reads the result and writes it
again, and the two files are compared. Where they differ, either lyx2lyx left
something for LyX to repair or complete, or LyX did not understand what
lyx2lyx wrote.

LyX runs without a graphical interface and needs neither a display nor LaTeX:

    compare_with_lyx.py --lyx BUILD/bin/lyx2.6 lib/doc lib/examples

A document whose layout file (document class) LyX does not have is not compared:
LyX would replace the class with an empty one, and everything that follows would
be about that. It is listed under LAYOUT NOT AVAILABLE instead.

The documents are copied before they are used. Each argument that is a
directory is copied as a whole, so that included files and local layouts are
found.

Most documents were last written by several versions of LyX, and some by none,
so part of the differences is older than the conversion. With --before the LyX
of the previous version writes each document once before the conversion, and
only what the conversion causes remains:

    compare_with_lyx.py --lyx BUILD/bin/lyx2.6 \\
        --before BUILD25/bin/lyx2.5 --before-sysdir LYX25/lib lib/doc

To test the way back, use the LyX and the lib directory of the older version,
and the lyx2lyx of the newer one:

    compare_with_lyx.py --lyx BUILD25/bin/lyx2.5 --sysdir LYX25/lib --to 2.5 lib/doc
"""

import argparse
import collections
import concurrent.futures
import difflib
import os
import re
import shutil
import subprocess
import sys
import tempfile

TOP = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

# An export format whose file is a copy of what LyX writes when it saves.
PREFERENCES = """Format %s

\\format lyxcopy copy.lyx "LyX (copy)" "" "" "" "document" "" ""
\\converter lyx lyxcopy "cp $$i $$o" ""
"""

# These lines depend on the program and on the place, not on the document.
VOLATILE = re.compile(r"#LyX .* created this file|\\origin ")

# What LyX says when it reads something that it does not know.
COMPLAINT = re.compile(
    r"not found|unknown|unexpected|missing \\|error|lost|assert|malformed", re.IGNORECASE
)
# These messages are about the installation, not about the document.
HARMLESS = re.compile(
    r"Document class not found|Module not available|is not a recognised index processor|installation"
)

# How LyX says that it does not have a layout file or a module.
NO_CLASS = re.compile(r"The layout file:\n(.+)\ncould not be found")
NO_MODULE = re.compile(r"The module (.+) has been requested by\n.*has not been found")
NO_LAYOUT = re.compile(r"Layout `(.+)' was not found")


def make_userdir(sysdir, userdir):
    "Create a LyX user directory that does not depend on the installed LaTeX."
    # LyX fails when two processes create the missing cache directory at the same time
    os.makedirs(os.path.join(userdir, "cache"))
    subprocess.run(
        [sys.executable, os.path.join(sysdir, "configure.py"), "--without-latex-config"],
        cwd=userdir,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        check=True,
    )
    with open(os.path.join(userdir, "lyxrc.defaults"), encoding="utf-8") as defaults:
        version = re.search(r"^Format (\d+)", defaults.read(), re.MULTILINE).group(1)
    with open(os.path.join(userdir, "preferences"), "w", encoding="utf-8") as preferences:
        preferences.write(PREFERENCES % version)


def run(command, timeout):
    "Run a command and return its exit status and its messages."
    try:
        done = subprocess.run(
            command,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            timeout=timeout,
            check=False,
            # The messages are searched, so they must not be translated.
            env=dict(os.environ, LC_ALL="C.UTF-8", LANGUAGE="en"),
        )
    except subprocess.TimeoutExpired:
        return "timeout", ""
    return done.returncode, done.stdout.decode("utf-8", "replace")


def read_document(name):
    "Return the header and the body of a document as lists of lines."
    with open(name, encoding="utf-8", errors="surrogateescape") as document:
        lines = [line for line in document.read().split("\n") if not VOLATILE.match(line)]
    end = lines.index("\\end_header")
    return lines[:end], lines[end + 1 :]


def split_header(lines):
    """Return a list of (parameter, value).

    A block such as \\begin_preamble ... \\end_preamble is one parameter."""
    parameters = []
    i = 0
    while i < len(lines):
        name, _, value = lines[i].partition(" ")
        block = re.match(r"\\begin_(?!document|header)(\w+)", name)
        end = {"\\branch": "\\end_branch", "\\index": "\\end_index"}.get(name)
        if block:
            end = "\\end_" + block.group(1)
        if end and end in lines[i:]:
            j = lines.index(end, i)
            value = "\n".join([value] + lines[i + 1 : j])
            i = j
        if name == "\\use_package":
            package, _, value = value.partition(" ")
            name += " " + package
        parameters.append((name, value))
        i += 1
    return parameters


def compare_headers(old, new):
    "Yield (kind, details) for each parameter that differs. The order is a kind of its own."
    old, new = split_header(old), split_header(new)
    old_values, new_values = collections.defaultdict(list), collections.defaultdict(list)
    for name, value in old:
        old_values[name].append(value)
    for name, value in new:
        new_values[name].append(value)
    for name in dict(old + new):
        before, after = old_values[name], new_values[name]
        if before == after:
            continue
        kind = "changed" if before and after else "added" if after else "removed"
        before = [line for v in before for line in f"{name} {v}".split("\n")]
        after = [line for v in after for line in f"{name} {v}".split("\n")]
        details = [line for line in difflib.ndiff(before, after) if line[0] in "+-"]
        yield f"header: {name} {kind} by LyX", "\n".join(details)
    common_old = [name for name, _ in old if new_values[name]]
    common_new = [name for name, _ in new if old_values[name]]
    if common_old != common_new and sorted(common_old) == sorted(common_new):
        moved = [a for a, b in zip(common_old, common_new) if a != b]
        yield "header: order of the parameters", " ".join(moved[:5])


def token(line):
    "What a line of the body is about, without its details."
    if line.startswith(("\\begin_inset", "\\begin_layout")):
        return " ".join(line.split()[:3])
    if line.startswith("\\"):
        return line.split()[0]
    if line.startswith("<"):
        return line.split()[0].rstrip(">") + ">"
    return "text" if line else "empty line"


def compare_bodies(old, new):
    "Yield (kind, details) for each group of lines that differs."
    matcher = difflib.SequenceMatcher(None, old, new)
    for tag, i1, i2, j1, j2 in matcher.get_opcodes():
        if tag == "equal":
            continue
        before, after = old[i1:i2], new[j1:j2]
        if "".join(before) == "".join(after):
            kind = "line breaks only"
        else:
            kind = " ".join(
                sign + " ".join(dict.fromkeys(token(line) for line in lines if line))
                for sign, lines in (("-", before), ("+", after))
                if any(lines)
            )
        details = ["-" + line for line in before] + ["+" + line for line in after]
        context = [" " + line for line in old[max(0, i1 - 2) : i1]]
        yield f"body: {kind}", "\n".join(context + details)


def lyx_writes(lyx, sysdir, userdir, source, target, timeout):
    "Let LyX read a document and write it to another file."
    status, output = run(
        [lyx, "-sysdir", sysdir, "-userdir", userdir, "-E", "lyxcopy", target, source], timeout
    )
    return (status if os.path.exists(target) else status or "no file"), output


def lacks_class(name, output):
    "Return the class of a document if LyX said that it does not have it."
    with open(name, encoding="utf-8", errors="surrogateescape") as document:
        textclass = re.search(r"^\\textclass (.+)$", document.read(), re.MULTILINE)
    if textclass and textclass.group(1).strip('"') in NO_CLASS.findall(output):
        return textclass.group(1).strip('"')
    return None


def forget_origin(name):
    """Remove the place where a document comes from.

    LyX changes the relative file names in a document that has been moved."""
    with open(name, "rb") as document:
        content = document.read()
    with open(name, "wb") as document:
        document.write(
            re.sub(rb"(?m)^\\origin .*$", b"\\\\origin unavailable", content, count=1)
        )


def convert(source, target, args):
    "Convert one document with lyx2lyx."
    command = [sys.executable, args.lyx2lyx, "-s", args.sysdir, "-o", target]
    if args.to:
        command += ["-V", args.to]
    return run(command + [source], args.timeout)


def check(name, args, userdir):
    "Let LyX write one converted document again and compare the two files."
    status, output = lyx_writes(
        args.lyx, args.sysdir, userdir, name, name + ".from-lyx", args.timeout
    )
    if status != 0:
        return f"LyX failed ({status})", [], []
    missing = lacks_class(name, output)
    if missing:
        return "no layout", [], [missing]
    complaints = [
        re.sub(r" \[around line .*", "", line)
        for line in output.splitlines()
        if COMPLAINT.search(line) and not HARMLESS.search(line) and not NO_LAYOUT.search(line)
    ]
    modules = sorted(set(NO_MODULE.findall(output)))
    complaints += [f"The module {module} is not available" for module in modules]
    styles = sorted(set(NO_LAYOUT.findall(output)))
    if styles:
        reason = "probably from the missing modules" if modules else "though the class is there"
        complaints.append(f"Unknown paragraph styles, {reason}: {', '.join(styles)}")
    old_header, old_body = read_document(name)
    new_header, new_body = read_document(name + ".from-lyx")
    differences = list(compare_headers(old_header, new_header))
    differences += compare_bodies(old_body, new_body)
    return "different" if differences else "same", differences, complaints


def collect(paths, workdir):
    "Copy the documents to workdir and return the names of the copies."
    names = []
    for number, path in enumerate(paths):
        target = os.path.join(workdir, str(number), os.path.basename(os.path.abspath(path)))
        if os.path.isdir(path):
            shutil.copytree(path, target)
            for folder, _, files in os.walk(target):
                names += [os.path.join(folder, f) for f in files if f.endswith(".lyx")]
        else:
            os.makedirs(os.path.dirname(target))
            shutil.copy(path, target)
            names.append(target)
    return sorted(names)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("--lyx", required=True, help="the LyX program")
    parser.add_argument("--sysdir", default=os.path.join(TOP, "lib"), help="its lib directory")
    parser.add_argument(
        "--lyx2lyx", default=os.path.join(TOP, "lib", "lyx2lyx", "lyx2lyx"), help="the script"
    )
    parser.add_argument("--before", metavar="LYX", help="a LyX that writes the documents first")
    parser.add_argument("--before-sysdir", metavar="DIR", help="its lib directory")
    parser.add_argument("--to", help="the LyX version to convert to (default: the latest)")
    parser.add_argument(
        "--ignore",
        action="append",
        default=[],
        metavar="REGEXP",
        help="do not report the kinds of difference that match",
    )
    parser.add_argument("--jobs", type=int, default=os.cpu_count())
    parser.add_argument("--timeout", type=int, default=120, help="seconds for each program")
    parser.add_argument("--examples", type=int, default=1, help="examples for each kind")
    parser.add_argument("--workdir", help="keep the files in this new directory")
    parser.add_argument("paths", nargs="+", help="documents or directories")
    args = parser.parse_args()
    if bool(args.before) != bool(args.before_sysdir):
        parser.error("--before and --before-sysdir need each other")
    args.lyx, args.sysdir = os.path.abspath(args.lyx), os.path.abspath(args.sysdir)

    workdir = args.workdir or tempfile.mkdtemp(prefix="compare_with_lyx-")
    os.makedirs(workdir, exist_ok=True)
    userdir = os.path.join(workdir, "userdir")
    make_userdir(args.sysdir, userdir)
    names = collect(args.paths, workdir)
    short = {name: os.path.relpath(name, workdir).split(os.sep, 1)[1] for name in names}

    # Convert everything before LyX starts: a document can include others.
    failures = {}
    had_class = set()  # the documents whose class the LyX before has
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for name in names:
            forget_origin(name)
        if args.before:
            before_sysdir = os.path.abspath(args.before_sysdir)
            before_userdir = os.path.join(workdir, "userdir-before")
            make_userdir(before_sysdir, before_userdir)
            before = [os.path.abspath(args.before), before_sysdir, before_userdir]
            jobs = pool.map(
                lambda name: lyx_writes(*before, name, name + ".before", args.timeout), names
            )
            for name, (status, output) in zip(names, list(jobs)):
                if status != 0:
                    failures[name] = f"the LyX before failed ({status})"
                elif not lacks_class(name, output):
                    os.replace(name + ".before", name)
                    had_class.add(name)
            names = [name for name in names if name not in failures]
        for name in names:
            forget_origin(name)
            os.rename(name, name + ".original")
        jobs = pool.map(lambda name: convert(name + ".original", name, args), names)
        for name, (status, output) in zip(names, jobs):
            if status != 0:
                last = output.strip().splitlines()[-1:] or [""]
                failures[name] = f"lyx2lyx failed ({status}): {last[0]}"
        good = [name for name in names if name not in failures]
        results = list(pool.map(lambda name: check(name, args, userdir), good))

    unavailable = collections.defaultdict(list)
    kinds, complaints = collections.defaultdict(list), collections.defaultdict(list)
    count = collections.Counter()
    for name, (status, differences, messages) in zip(good, results):
        reported = [d for d in differences if not any(re.search(r, d[0]) for r in args.ignore)]
        if status == "different" and not reported:
            status = "same"
        if status.startswith("LyX failed"):
            failures[name] = status
        elif status == "no layout":
            count[status] += 1
            unavailable[messages[0], name in had_class].append(short[name])
            continue
        else:
            count[status] += 1
        for kind, details in reported:
            kinds[kind].append((short[name], details))
        for message in messages:
            complaints[message].append(short[name])

    print(
        f"{len(short)} documents: {count['same']} the same, {count['different']} different, "
        f"{count['no layout']} without their layout, {len(failures)} failed"
    )
    for (textclass, before), where in sorted(unavailable.items()):
        print(f"\nLAYOUT NOT AVAILABLE: {textclass} ({len(where)} documents, not compared)")
        if before:
            print("    The LyX before has it: should lyx2lyx convert it?")
        print("\n".join("    " + name for name in where))
    for name, failure in failures.items():
        print(f"\nFAILED {short[name]}\n    {failure}")
    for message, where in sorted(complaints.items(), key=lambda item: -len(item[1])):
        print(f"\nLyX SAID in {len(set(where))} documents, e.g. {where[0]}\n    {message}")
    for kind, found in sorted(kinds.items(), key=lambda item: -len({n for n, _ in item[1]})):
        print(f"\n{kind}: {len({n for n, _ in found})} documents, {len(found)} times")
        for name, details in found[: args.examples]:
            lines = details.split("\n")
            print(f"  {name}")
            print("\n".join("    " + line[:160] for line in lines[:12]))
            if len(lines) > 12:
                print(f"    ... {len(lines) - 12} more lines")

    if not args.workdir:
        shutil.rmtree(workdir)
    return 1 if failures or unavailable or complaints or kinds else 0


if __name__ == "__main__":
    sys.exit(main())
