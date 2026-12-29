#! /usr/bin/python3

# file compare_lyx2lyx.py
# This file is part of LyX, the document processor.
# Licence details can be found in the file COPYING.
#
# Full author contact details are available in file CREDITS

"""Compare the lyx2lyx of two LyX source trees.

Convert sample documents to several file formats, and from the older ones
back to the newest, with the lyx2lyx of each tree. Report every conversion
whose exit status, messages or output differ. Use it to check that a cleanup
of lyx2lyx does not change its results.
"""

import argparse
import contextlib
import hashlib
import io
import multiprocessing
import os
import re
import sys
import tempfile

# The documents are converted to the last format of each of these versions,
# and from some of them back to the latest format.
VERSIONS = ("1.4", "1.5", "1.6", "2.0", "2.1", "2.2", "2.3", "2.4", "2.5")
RETURN_FROM = ("1.4", "2.0", "2.3")


def init_worker(tree):
    "Load the lyx2lyx of tree."
    global LyX, source
    source = os.path.abspath(tree)
    lyx2lyx_dir = os.path.join(source, "lib", "lyx2lyx")
    sys.path.insert(0, lyx2lyx_dir)
    # lyx2lyx looks for the file unicodesymbols relative to its own path
    sys.argv = [os.path.join(lyx2lyx_dir, "lyx2lyx")]
    import LyX


def run_lyx2lyx(infile, outfile, errfile, version):
    "Convert infile and return the exit status. All files are closed on return."
    try:
        doc = LyX.File(
            final_version=version,
            input=infile,
            output=outfile,
            error=errfile,
            try_hard=1,
            systemlyxdir=os.path.join(source, "lib"),
        )
        doc.convert()
        doc.write()
        doc.output.close()
        doc.err.close()
        return str(doc.status)
    except SystemExit as error:
        return f"exit {error.code}"
    except Exception as error:
        return repr(error)


def convert_file(infile, outfile, version=""):
    """Return exit status, messages, and digest of the converted file.

    Without a version, the file is converted to the latest format."""
    errfile = outfile + ".err"
    stderr = io.StringIO()
    with contextlib.redirect_stderr(stderr):
        status = run_lyx2lyx(infile, outfile, errfile, version)

    messages = stderr.getvalue()
    if os.path.exists(errfile):
        with open(errfile, errors="replace") as err:
            messages += err.read()
    # Ignore the location of the tree and the addresses of objects
    messages = re.sub(" at 0x[0-9a-f]+", "", messages.replace(source, ""))

    digest = None
    if os.path.exists(outfile):
        with open(outfile, "rb") as out:
            # The document header records the directory of the input file
            directory = os.path.dirname(infile).encode()
            digest = hashlib.sha256(out.read().replace(directory, b"")).hexdigest()
    return status, messages, digest


def convert_document(infile):
    "Return a dictionary with the results of all conversions of infile."
    results = {}
    with tempfile.TemporaryDirectory() as tmpdir:
        results["latest"] = convert_file(infile, os.path.join(tmpdir, "latest.lyx"))
        for version in VERSIONS:
            outfile = os.path.join(tmpdir, f"{version}.lyx")
            results[version] = convert_file(infile, outfile, version)
            if version in RETURN_FROM and os.path.exists(outfile):
                back = os.path.join(tmpdir, f"{version}-back.lyx")
                results[f"{version} -> latest"] = convert_file(outfile, back)
    # The name of the temporary directory differs from run to run
    return infile, {
        key: (status, messages.replace(tmpdir, ""), digest)
        for key, (status, messages, digest) in results.items()
    }


def convert_all(tree, infiles, jobs):
    # Use a new process for each document, as lyx2lyx converts one per run.
    with multiprocessing.Pool(
        jobs, initializer=init_worker, initargs=(tree,), maxtasksperchild=1
    ) as pool:
        return dict(pool.imap_unordered(convert_document, infiles, chunksize=1))


def find_documents(directory, max_size):
    "Return the LyX documents below directory that are not larger than max_size."
    documents = []
    for path, _, names in os.walk(directory):
        for name in names:
            filename = os.path.join(path, name)
            if name.endswith(".lyx") and os.path.getsize(filename) <= max_size:
                documents.append(os.path.abspath(filename))
    return sorted(documents)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("old", help="source tree to compare with")
    parser.add_argument("new", help="source tree to check")
    parser.add_argument(
        "documents", nargs="*", help="documents to convert (default: all below OLD)"
    )
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count())
    parser.add_argument(
        "--max-size",
        type=int,
        default=80000,
        metavar="BYTES",
        help="skip larger documents when searching OLD (default: %(default)s)",
    )
    options = parser.parse_args()

    # Make sure that both trees iterate over sets in the same order
    os.environ.setdefault("PYTHONHASHSEED", "0")

    documents = [os.path.abspath(name) for name in options.documents]
    if not documents:
        documents = find_documents(options.old, options.max_size)

    old = convert_all(options.old, documents, options.jobs)
    new = convert_all(options.new, documents, options.jobs)

    conversions = differences = 0
    for document in documents:
        keys = sorted(old[document].keys() | new[document].keys())
        for key in keys:
            conversions += 1
            before = old[document].get(key, (None, "", None))
            after = new[document].get(key, (None, "", None))
            if before == after:
                continue
            differences += 1
            changed = [
                name
                for name, a, b in zip(("status", "messages", "output"), before, after)
                if a != b
            ]
            print(f"{document}: {key}: {', '.join(changed)} changed")
    print(f"{len(documents)} documents, {conversions} conversions, {differences} differences")
    return 1 if differences else 0


if __name__ == "__main__":
    sys.exit(main())
