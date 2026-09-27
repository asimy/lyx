/**
 * \file TocBuilder.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Guillaume Munch
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>

#include "TocBuilder.h"

#include "DocIterator.h"
#include "TocBackend.h"

#include "support/convert.h"
#include "support/lassert.h"
#include "support/lstrings.h"

using namespace std;


namespace lyx {



TocBuilder::TocBuilder(shared_ptr<Toc> const & toc)
	: toc_(toc ? toc : make_shared<Toc>()),
	  stack_()
{
	LATTEST(toc);
}

void TocBuilder::pushItem(DocIterator const & dit, docstring const & s,
                          bool output_active, bool is_captioned, int row)
{
	TocItem item(dit, stack_.size(), s, output_active);
	if (row != -1) {
		docstring parID = item.parIDs();
		if (!stack_.empty())
			parID = (*toc_)[stack_.top().pos].dit().paragraphGotoArgument(true);
		item.setParIDs(convert<docstring>(row) + ',' + parID);
	}
	toc_->push_back(item);
	frame f = {
		toc_->size() - 1, //pos
		is_captioned, //is_captioned
	};
	stack_.push(f);
}

void TocBuilder::captionItem(DocIterator const & dit, docstring const & s,
                             bool output_active)
{
	// first show the float before moving to the caption
	docstring parids = dit.paragraphGotoArgument(true);
	docstring arg = "paragraph-goto " + dit.paragraphGotoArgument();
	if (!stack_.empty()) {
		arg = "paragraph-goto " +
			(*toc_)[stack_.top().pos].dit().paragraphGotoArgument() + ";" + arg;
		parids = (*toc_)[stack_.top().pos].dit().paragraphGotoArgument(true) + "," + parids;
	}
	FuncRequest func(LFUN_COMMAND_SEQUENCE, arg);

	if (!stack_.empty() && !stack_.top().is_captioned) {
		// The float we entered has not yet been assigned a caption.
		// Assign the caption string to it.
		TocItem & captionable = (*toc_)[stack_.top().pos];
		captionable.str(s);
		captionable.setAction(func);
		captionable.setParIDs(parids);
		stack_.top().is_captioned = true;
	} else {
		// This is a new entry.
		// the dit is at the float's level, e.g. for the contextual menu of
		// outliner entries
		DocIterator captionable_dit = dit;
		captionable_dit.pop_back();
		pushItem(captionable_dit, s, output_active, true);
		(*toc_)[stack_.top().pos].setAction(func);
		pop();
	}
}

void TocBuilder::argumentItem(docstring const & arg_str)
{
	if (stack_.empty() || arg_str.empty())
		return;
	TocItem & item = (*toc_)[stack_.top().pos];
	docstring const & str = item.str();
	string const & delim =
		(str.empty() || !stack_.top().is_captioned) ? "" :  ", ";
	item.str(str + from_ascii(delim) + arg_str);
	stack_.top().is_captioned = true;
}

void TocBuilder::mathMultilineItem(docstring const & arg_str, Toc::size_type row)
{
	if (stack_.empty() || arg_str.empty())
		return;
	TocItem & item = (*toc_)[stack_.top().pos];
	docstring const & str = item.str();
	string const & delim =
		(str.empty() || !stack_.top().is_captioned) ? "" :  ", ";
	item.str(str + from_ascii(delim) + arg_str);
	docstring parID = item.parIDs();
	docstring pos;
	if (!stack_.empty()) {
		vector<docstring> const pidPos =
			support::getVectorFromString((*toc_)[stack_.top().pos].dit().paragraphGotoArgument(),
						     from_ascii(" "));
		parID = pidPos.front();
		pos = pidPos.back();
	}
	// LFUN_REFERENCE_TO_PARAGRAPH needs row,pos,parID in order to
	// find the correct place for the label
	item.setParIDs(convert<docstring>(row)+ ',' + pos + ',' + parID);
	stack_.top().is_captioned = true;
}

void TocBuilder::pop()
{
	if (!stack_.empty())
		stack_.pop();
}


} // namespace lyx
