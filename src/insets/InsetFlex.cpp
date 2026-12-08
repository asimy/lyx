/**
 * \file InsetFlex.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Angus Leeming
 * \author Martin Vermeer
 * \author Jürgen Spitzmüller
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>

#include "InsetFlex.h"

#include "Buffer.h"
#include "BufferParams.h"
#include "Cursor.h"
#include "ErrorList.h"
#include "FuncRequest.h"
#include "FuncStatus.h"
#include "Language.h"
#include "ParIterator.h"
#include "TextClass.h"

#include "support/debug.h"
#include "support/gettext.h"
#include "support/lstrings.h"

#include <ostream>

using namespace std;

namespace lyx {

using support::bformat;

InsetFlex::InsetFlex(Buffer * buf, string const & layoutName)
	: InsetDynamicArgs(buf), name_(layoutName)
{}


InsetFlex::InsetFlex(InsetFlex const & in)
	: InsetDynamicArgs(in), name_(in.name_)
{}


// special code for InsetFlex when there is not the explicit Flex:: prefix
InsetLayout const & InsetFlex::getLayout() const
{
	if (!buffer_)
		return InsetLayout::undefined();

	DocumentClass const & dc = buffer().params().documentClass();
	docstring const dname = from_utf8(name_);
	if (dc.hasInsetLayout(dname))
		return dc.insetLayout(dname);
	return dc.insetLayout(from_utf8("Flex:" + name_));
}


InsetDecoration InsetFlex::decoration() const
{
	if (isButtonOnly())
		return InsetDecoration::DEFAULT;
	InsetDecoration const dec = getLayout().decoration();
	return dec == InsetDecoration::DEFAULT ? InsetDecoration::CONGLOMERATE : dec;
}


void InsetFlex::write(ostream & os) const
{
	os << "Flex ";
	string name;
	if (name_.empty())
		name = "undefined";
	else {
		InsetLayout const & il = getLayout();
		// use il.name(), since this resolves obsoleted InsetLayout names
		if (il.name() == "undefined")
			// This is the name of the plain_insetlayout_. We assume that the
			// name resolution has failed.
			name = name_;
		else {
			name = to_utf8(il.name());
			// Remove the "Flex:" prefix, if it is present
			if (support::prefixIs(name, "Flex:"))
				name = support::split(name, ':');
		}
	}
	os << name << "\n";
	InsetDynamicArgs::write(os);
}


bool InsetFlex::getStatus(Cursor & cur, FuncRequest const & cmd,
		FuncStatus & flag) const
{
	if (getLayout().latextype() == InsetLaTeXType::SIMPLE_COMMAND)
		return InsetDynamicArgs::getStatus(cur, cmd, flag);

	switch (cmd.action()) {
	case LFUN_INSET_SPLIT:
	case LFUN_INSET_DISSOLVE:
		if (!cmd.argument().empty()) {
			InsetLayout const & il = getLayout();
			InsetLyXType const type =
				translateLyXType(to_utf8(cmd.argument()));
			if (il.lyxtype() == type
			    || (il.name() == InsetLayout::undefined().name()
				    && type == InsetLyXType::CHARSTYLE)) {
				FuncRequest temp_cmd(cmd.action());
				return InsetDynamicArgs::getStatus(cur, temp_cmd, flag);
			} else
				return false;
		}
		// fall-through
	default:
		return InsetDynamicArgs::getStatus(cur, cmd, flag);
	}
}


void InsetFlex::doDispatch(Cursor & cur, FuncRequest & cmd)
{
	switch (cmd.action()) {
	case LFUN_INSET_SPLIT:
	case LFUN_INSET_DISSOLVE:
		if (!cmd.argument().empty()) {
			InsetLayout const & il = getLayout();
			InsetLyXType const type =
				translateLyXType(to_utf8(cmd.argument()));

			if (il.lyxtype() == type
			    || (il.name() == InsetLayout::undefined().name()
				    && type == InsetLyXType::CHARSTYLE)) {
				FuncRequest temp_cmd(cmd.action());
				InsetDynamicArgs::doDispatch(cur, temp_cmd);
			} else
				cur.undispatched();
			break;
		}
		// fall-through
	default:
		InsetDynamicArgs::doDispatch(cur, cmd);
		break;
	}
}


void InsetFlex::switchBetweenClasses(DocumentClassConstPtr const & oldone,
	DocumentClassConstPtr const & newone, ErrorList & errorlist)
{
	// FIXME: Should we verify all InsetCollapsible?
	docstring const lname = layoutName();
	docstring const & n = newone->insetLayout(lname).name();
	bool const is_undefined = n.empty() || n == InsetLayout::undefined().name();
	docstring const & oldn = oldone->insetLayout(lname).name();
	bool const was_undefined = oldn.empty() || oldn == InsetLayout::undefined().name();
	if (is_undefined && !was_undefined) {
		// The flex inset is undefined in newtc
		docstring const oldname = from_utf8(oldone->name());
		docstring const newname = from_utf8(newone->name());
		docstring s;
		if (oldname == newname)
			s = bformat(_("Flex inset %1$s is undefined after "
			              "reloading `%2$s' layout."), lname, oldname);
		else
			s = bformat(_("Flex inset %1$s is undefined because of "
			              "conversion from `%2$s' layout to `%3$s'."),
			            lname, oldname, newname);
		// To warn the user that something had to be done.
		// The position has been set by the caller.
		errorlist.emplace_back(_("Undefined flex inset"), s);
	}
	InsetText::switchBetweenClasses(oldone, newone, errorlist);
}


void InsetFlex::updateBuffer(ParIterator const & it, UpdateType utype, bool const deleted)
{
	BufferParams const & bp = buffer().masterBuffer()->params();
	InsetLayout const & il = getLayout();

	Counters & cnts = bp.documentClass().counters();
	string const lc = it.paragraph().getParLanguage(bp)->code();
	docstring custom_label =
		cnts.counterLabel(translateIfPossible(il.labelstring()), lc);
	docstring const & count = il.counter();
	bool const have_counter = cnts.hasCounter(count);
	if (have_counter) {
		// we assume the counter is local to this inset
		// if this turns out to be wrong in some case, we will
		// need a layout flag
		cnts.saveLastCounter();
	}

	if (have_counter) {
		docstring val = from_ascii("#");
		if (!deleted) {
			cnts.step(count, utype);
			if (il.stepParentCounter())
				cnts.stepParent(count, utype);
			val = cnts.theCounter(count, lc);
		}
		custom_label = support::subst(custom_label, from_ascii("##"), val);
	}
	setLabel(custom_label);

	InsetDynamicArgs::updateBuffer(it, utype, deleted);
	if (have_counter)
		cnts.restoreLastCounter();
}


} // namespace lyx
