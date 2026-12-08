// -*- C++ -*-
/**
 * \file ErrorList.h
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Alfredo Braunstein
 *
 * Full author contact details are available in file CREDITS.
 */

#ifndef ERRORLIST_H
#define ERRORLIST_H

#include "TexRow.h"

#include "support/docstring.h"

#include <set>
#include <vector>


namespace lyx {

class Buffer;

/// A class to hold an error item
class ErrorItem {
public:
	typedef TexRow::TextEntry TextEntry;
	docstring error;
	docstring description;
	// To generalise into RowEntries
	TextEntry start;
	TextEntry end;
	Buffer const * buffer;
	// With a start position and an end position
	ErrorItem(docstring const & error, docstring const & description,
	          TextEntry start, TextEntry end, Buffer const * buf = 0);
	// Error outside the document body
	ErrorItem(docstring const & error, docstring const & description,
	          Buffer const * buf = 0);
	ErrorItem();
};


class ErrorList : private std::vector<ErrorItem>
{
public:
	ErrorList() : std::vector<ErrorItem> () {}

	typedef std::vector<ErrorItem> base_type;
	using base_type::push_back;
	using base_type::end;
	using base_type::begin;
	using base_type::operator[];
	using base_type::size;
	using base_type::clear;
	using base_type::empty;
	using base_type::const_iterator;

	// Used in switchBetweenClass
	std::set<docstring> newlayouts;
	//
	int parid = 0;
	//
	int parpos = 0;
	//
	void emplace_back(docstring const & error, docstring const & description,
	                  TexRow::TextEntry start, TexRow::TextEntry end,
	                  Buffer const * buf = 0) {
		base_type::emplace_back(error, description, start, end, buf);
	}
	//
	void emplace_back(docstring const & error, docstring const & description,
					  Buffer const * buf = 0) {
		base_type::emplace_back(error, description, buf);
		back().start = {parid, parpos};
		back().end = {parid, parpos + 1};
	}
};


} // namespace lyx

#endif
