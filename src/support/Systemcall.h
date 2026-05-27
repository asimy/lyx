// -*- C++ -*-
/**
 * \file Systemcall.h
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Asger Alstrup
 *
 * Interface cleaned up by
 * \author Angus Leeming
 *
 * Full author contact details are available in file CREDITS.
 */

#ifndef SYSTEMCALL_H
#define SYSTEMCALL_H

#include <string>
#include <vector>

namespace lyx {
namespace support {

/**
 * An instance of Class Systemcall represents a single child process.
 *
 * Class Systemcall uses system() to launch the child process.
 * The user can choose to wait or not wait for the process to complete, but no
 * callback is invoked upon completion of the child.
 *
 * The child process is not killed when the Systemcall instance goes out of
 * scope.
 */
class Systemcall {
public:
	/// whether to wait for completion
	enum Starttype {
		Wait,     //< wait for completion before returning from startscript()
		WaitLoop, //< wait, but check occasionally for cancellation
		DontWait  //< don't wait for completion
	};

	// enum values chosen hopefully not to conflict with ordinary return values
	enum ReturnValue {
		OK = 0,
		NOSTART = 1001,
		ERROR = 2001,
		TIMEOUT = 4001,
		KILLED = 9001
	};


	// Kill the process which is running at time being
	static void killscript();

	/** Start child process.
	 *  The string "what" contains a commandline with arguments separated
	 *  by spaces and encoded in the filesystem encoding. "$$s" will be
	 *  replaced accordingly by commandPrep(). The string "path" contains
	 *  the path to be prepended to the TEXINPUTS environment variable
	 *  encoded in utf-8. Similarly for the string "lpath" that, if not
	 *  empty, specifies an additional directory to be added to TEXINPUTS
	 *  but after "path". Unset "process_events" in case UI should be
	 *  blocked while  processing the external command.
	 */
	int startscript(Starttype how, std::string const & what,
			std::string const & path = empty_string(),
			std::string const & lpath = empty_string(),
			bool process_events = false);

	/** Argv-form invocation: shell-free, parser-free.
	 *
	 *  Builds an argv vector from (program, args) and hands it directly
	 *  to QProcess::start(program, QStringList), which calls execvp()
	 *  on Unix and CreateProcess() on Windows. Each element of \p args
	 *  reaches the child as one argv slot, byte-for-byte.
	 *
	 *  Note: although string-form startscript() does not invoke a shell
	 *  it resplits into different argv, which is weak from the start.
	 *
	 *  Wait-only (no DontWait/WaitLoop equivalent), no path/lpath
	 *  TEXINPUTS prefix, no shell-style redirects. If a future caller
	 *  needs any of those, extend the API rather than reintroducing the
	 *  string round-trip.
	 *
	 *  \p stdout_capture  if non-null, child stdout is captured here.
	 */
	int startscriptArgv(std::string const & program,
			    std::vector<std::string> const & args,
			    std::string * stdout_capture = nullptr);
};


/// Split a shell-style command string into space-separated tokens, with
/// double-quoted tokens copied verbatim. Used to migrate string-form
/// invocations to the argv-form of Systemcall::startscriptArgv without
/// going through a shell.
///
/// Not a full shell parser. Space and tab separate, empty tokens are
/// dropped, and there is no handling of $VAR / $(), backslash escapes or
/// single quotes.
/// A double quote is only a delimiter at the start of a token: inside a
/// token it is copied as an ordinary character, unlike a shell, which would
/// remove it. An unterminated quote is not an error - it is dropped and
/// the remainder of the string becomes a single token.
///
/// Used to split only strings LyX produced itself (python) or that come from
/// user preferences. Document-supplied values must be appended as their own
/// argv elements, never parsed here.
std::vector<std::string> splitCommandTokens(std::string const & cmd);


} // namespace support
} // namespace lyx

#endif // SYSTEMCALL_H
