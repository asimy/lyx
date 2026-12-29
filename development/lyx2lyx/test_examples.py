#! /usr/bin/python3

# file test_examples.py
# This file is part of LyX, the document processor.
# Licence details can be found in the file COPYING.
#
# Full author contact details are available in file CREDITS

"""Test the conversions and reversions of lyx2lyx with minimal documents.

The directory examples has a directory for each LyX version, with small
documents that show one change of the file format each:

    NAME.old.lyx       the document before the change
    NAME.new.lyx       the same document after the change
    NAME.reverted.lyx  what remains when NAME.new.lyx is converted back

The old document must convert to the new one. The new document must revert to
the reverted one or, if that file does not exist, to the old one. Something
that is new in LyX has no old document. The formats are read from the files.

LyX itself wrote the first document of each example: the last LyX before the
change wrote the old one, or the LyX with the feature wrote the new one if
there is no old one. lyx2lyx writes the others.

The first document comes from the last stable version of LyX. It must stay the
same until the change of the format that it shows, except for new settings that
most documents get. If a second step changes it, there are two cases. The second
change needs the first, because the format of a feature changed again before the
release: say so in SEVERAL_STEPS. Or it does not, and the document shows two
features: make an example for each.

Without arguments the program runs the tests. To add an example, make its first
document and let the program write the others. With --lyx LyX reads and saves
the first document before that, so you can also write it by hand:

    test_examples.py --update 2.6/NAME --lyx BUILD25/bin/lyx2.5 --sysdir LYX25/lib

Check all the documents before you commit them. If you do this with an example
that exists, git shows what LyX or lyx2lyx now write in another way. To let LyX
read and save the new documents too, use compare_with_lyx.py.

The program can also list the functions that no example exercises:

    test_examples.py --missing 2.6
"""

import argparse
import contextlib
import glob
import io
import os
import shutil
import sys
import tempfile
import unittest
from collections import Counter

HERE = os.path.dirname(os.path.abspath(__file__))
LYX2LYX_DIR = os.path.join(HERE, "..", "..", "lib", "lyx2lyx")
EXAMPLES = os.path.join(HERE, "examples")

sys.path.insert(0, LYX2LYX_DIR)
import LyX
from compare_with_lyx import forget_origin, lyx_writes, make_userdir

# Examples that more than one step changes, with the functions that do it. The
# later function must need what the earlier one does: the test checks this.
SEVERAL_STEPS = {
    # LyX 2.3 first called the setting \math_number_before.
    "2.3/math-numbers-left": ["convert_mathnumberpos", "convert_mathnumberingname"],
    # The French quotes of LyX 2.2 are now the Swiss ones.
    "2.3/quotes-french": ["convert_quotestyle", "convert_frenchquotes"],
    # LyX first set the font, then also its semibold series.
    "2.4/fonts-ibm-plex-semibold": ["convert_latexFonts", "convert_Semibolds"],
    # A reference that refstyle does not support exists only after refstyle is set.
    "2.5/cross-reference-package": [
        "convert_crossref_package",
        "convert_refstyle_unsupported",
    ],
}


def find_examples(name="*"):
    "Return the examples, as VERSION/NAME, whose name matches a pattern."
    files = glob.glob(os.path.join(EXAMPLES, "*", "*.lyx"))
    names = {os.path.relpath(f, EXAMPLES).rsplit(".", 2)[0].replace(os.sep, "/") for f in files}
    if name != "*":
        names &= {name}
    return sorted(names)


def path(name, state):
    return os.path.join(EXAMPLES, *name.split("/")) + f".{state}.lyx"


def read(filename):
    "Return the lines of a document, without the first: it names the LyX version."
    with open(filename, encoding="utf8") as f:
        return f.read().splitlines()[1:]


def get_format(filename):
    for line in read(filename):
        if line.startswith(r"\lyxformat "):
            return int(line.split()[1])
    raise ValueError(f"{filename} has no format")


def convert(filename, end_format, output=None):
    """Convert a document to end_format and return its lines and the messages."""
    # lyx2lyx looks for the file unicodesymbols relative to its own path
    argv, sys.argv = sys.argv, [os.path.join(LYX2LYX_DIR, "lyx2lyx")]
    messages = io.StringIO()
    with tempfile.TemporaryDirectory() as tmpdir, contextlib.redirect_stderr(messages):
        output = output or os.path.join(tmpdir, "output.lyx")
        try:
            document = LyX.File(
                end_format=str(end_format),
                input=filename,
                output=output,
                systemlyxdir=os.path.join(LYX2LYX_DIR, ".."),
            )
            document.convert()
            document.write()
            document.input.close()
            document.output.close()
        finally:
            sys.argv = argv
        return read(output), messages.getvalue()


class TestExamples(unittest.TestCase):
    maxDiff = None

    def check(self, source, expected):
        lines, messages = convert(source, get_format(expected))
        self.assertEqual(read(expected), lines)
        self.assertNotIn("Malformed", messages)

    def test_convert(self):
        for name in find_examples():
            if os.path.exists(path(name, "old")):
                with self.subTest(name):
                    self.check(path(name, "old"), path(name, "new"))

    def test_revert(self):
        for name in find_examples():
            with self.subTest(name):
                state = "reverted" if os.path.exists(path(name, "reverted")) else "old"
                self.check(path(name, "new"), path(name, state))

    def test_one_step(self):
        "An old document stays the same until the change of the format that it shows."
        for version in sorted({name.split("/")[0] for name in find_examples()}):
            for name, changed in changes_of_version(version).items():
                functions = [function for _, function in changed]
                with self.subTest(name):
                    if name not in SEVERAL_STEPS:
                        steps = {step for step, _ in changed}
                        self.assertLessEqual(len(steps), 1, f"{functions} change it")
                        continue
                    self.assertEqual(functions, SEVERAL_STEPS[name])
                    for i, key in enumerate(changed):
                        if i > 0:
                            alone = changes(name, skip=functions[:i])
                            self.assertNotEqual(
                                alone.get(key),
                                changed[key],
                                f"{key[1]} does not need {functions[:i]}: "
                                "make an example for each",
                            )

    def test_update_to_latest(self):
        "Every document can be converted to the latest format."
        for name in find_examples():
            for state in ("old", "new", "reverted"):
                if os.path.exists(path(name, state)):
                    with self.subTest(name, state=state):
                        _, messages = convert(path(name, state), LyX.get_end_format())
                        self.assertNotIn("Malformed", messages)


def let_lyx_save(name, lyx, sysdir):
    "Let LyX read and save the first document of an example."
    old, new = path(name, "old"), path(name, "new")
    first = old if os.path.exists(old) else new
    with tempfile.TemporaryDirectory() as tmpdir:
        document, saved = (
            os.path.join(tmpdir, "document.lyx"),
            os.path.join(tmpdir, "saved.lyx"),
        )
        shutil.copy(first, document)
        forget_origin(document)
        userdir = os.path.join(tmpdir, "userdir")
        make_userdir(sysdir, userdir)
        status, output = lyx_writes(lyx, sysdir, userdir, document, saved, timeout=120)
        if status != 0:
            sys.exit(f"LyX cannot save {first}:\n{output}")
        if get_format(saved) != get_format(first):
            sys.exit(f"{first} does not have the format of this LyX")
        forget_origin(saved)
        shutil.copy(saved, first)


def last_formats(version):
    "Return the last format of the previous version and of this version."
    formats = [rel[1][-1] for rel in LyX.format_relation]
    i = next(i for i, rel in enumerate(LyX.format_relation) if version == rel[2][0])
    return formats[i - 1], formats[i]


def update(name):
    "Write the documents of an example that lyx2lyx can create."
    old, new, reverted = (path(name, state) for state in ("old", "new", "reverted"))
    old_format, new_format = last_formats(name.split("/")[0])
    if os.path.exists(old):
        convert(old, new_format, new)
    lines, _ = convert(new, old_format, reverted)
    if os.path.exists(old) and lines == read(old):
        os.remove(reverted)


def content(document):
    "Return a copy of the parts of a document that a conversion can change."
    return [
        [document.textclass],
        list(document.header),
        list(document.preamble),
        list(document.body),
    ]


@contextlib.contextmanager
def watch(tables, changed, skip=()):
    """Call changed(step, function, before, after) for each function that
    changes a document, while tables, such as lyx_2_6.convert, are in use.
    The functions whose name is in skip are not called."""

    def watched(step, function):
        def call(document):
            before = content(document)
            function(document)
            after = content(document)
            if before != after:
                changed(step, function, before, after)

        return call

    saved = [(functions, functions[:]) for table in tables for _, functions in table]
    for table in tables:
        for step, functions in table:
            functions[:] = [watched(step, f) for f in functions if f.__name__ not in skip]
    try:
        yield
    finally:
        for functions, originals in saved:
            functions[:] = originals


def converter(version):
    "Return the module of lyx2lyx for a version, such as lyx_2_6."
    return __import__("lyx_" + version.replace(".", "_"))


def missing(version):
    "Return the functions of a version that change no example."
    module = converter(version)
    tables = (module.convert, module.revert)
    unused = {f.__name__: None for table in tables for _, functions in table for f in functions}
    with watch(tables, lambda step, function, *_: unused.pop(function.__name__, None)):
        for name in find_examples():
            if name.startswith(version + "/"):
                if os.path.exists(path(name, "old")):
                    convert(path(name, "old"), get_format(path(name, "new")))
                state = "reverted" if os.path.exists(path(name, "reverted")) else "old"
                convert(path(name, "new"), get_format(path(name, state)))
    return list(unused)


def changes(name, skip=()):
    """Return what each function changes in the old document of an example.

    The keys are the step and the name of the function. The functions in skip
    are not used.
    """
    found = {}

    def changed(step, function, before, after):
        lines = [(Counter(b), Counter(a)) for b, a in zip(before, after)]
        found[step, function.__name__] = repr(
            [(sorted(b - a), sorted(a - b)) for b, a in lines]
        )

    table = converter(name.split("/")[0]).convert
    with watch([table], changed, skip):
        convert(path(name, "old"), get_format(path(name, "new")))
    return found


def changes_of_version(version):
    """Return the changes in each old document of a version.

    A step that adds a new setting to the header does this in every document,
    so a change that most of the documents have in common does not count.
    """
    found = {
        name: changes(name)
        for name in find_examples()
        if name.startswith(version + "/") and os.path.exists(path(name, "old"))
    }
    count = Counter(change for changed in found.values() for change in changed.items())
    return {
        name: {key: c for key, c in changed.items() if count[key, c] <= len(found) / 2}
        for name, changed in found.items()
    }


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--update", metavar="VERSION/NAME", nargs="+", help="write the results")
    group.add_argument("--missing", metavar="VERSION", help="list functions without example")
    parser.add_argument("--lyx", help="the LyX that saves the first document, with --update")
    parser.add_argument("--sysdir", help="the lib directory of this LyX")
    args = parser.parse_args()
    if bool(args.lyx) != bool(args.sysdir) or args.lyx and not args.update:
        parser.error("--lyx and --sysdir need each other and --update")
    if args.update:
        for name in args.update:
            if not find_examples(name):
                parser.error(f"there is no example {name}")
            if args.lyx:
                let_lyx_save(name, os.path.abspath(args.lyx), os.path.abspath(args.sysdir))
            update(name)
    elif args.missing:
        print("\n".join(missing(args.missing)))
    else:
        unittest.main(argv=sys.argv[:1])


if __name__ == "__main__":
    main()
