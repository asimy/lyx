/**
 * \file Paragraph.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Asger Alstrup
 * \author Lars Gullik Bjønnes
 * \author Jean-Marc Lasgouttes
 * \author Angus Leeming
 * \author John Levon
 * \author André Pönitz
 * \author Dekel Tsur
 * \author Jürgen Vigna
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>

#include "ParagraphMetrics.h"

#include "Buffer.h"
#include "BufferParams.h"
#include "BufferView.h"
#include "Font.h"
#include "Layout.h"
#include "LayoutEnums.h"
#include "Paragraph.h"
#include "TextClass.h"

#include "frontends/FontMetrics.h"

#include "support/lassert.h"
#include "support/debug.h"

#include <sstream>

using namespace std;
using namespace lyx::support;

namespace lyx {

const int pm_npos = 0xdeadbeef;

ParagraphMetrics::ParagraphMetrics(Paragraph const & par) :
	position_(pm_npos), id_(par.id()), par_(&par)
{}


void ParagraphMetrics::reset(Paragraph const & par)
{
	par_ = &par;
	id_ = par.id();
	dim_ = Dimension();
	//position_ = pm_npos;
}


int ParagraphMetrics::position() const
{
	if (!hasPosition()) {
		if (rows_.empty())
			LYXERR0("NO POSITION -- NO ROWS");
		else
			LYXERR0("NO POSITION" << _v_(rows_.front()));
	}

	LASSERT(hasPosition(), return pm_npos);
	return position_;
}


void ParagraphMetrics::setPosition(int position)
{
	position_ = position;
}


void ParagraphMetrics::resetPosition()
{
	position_ = pm_npos;
}


bool ParagraphMetrics::hasPosition() const
{
	return position_ != pm_npos;
}


void ParagraphMetrics::setDimension()
{
	dim_.clear();
	for (Row const & row : rows_) {
		dim_.wid = max(dim_.wid, row.width() + row.right_margin);
		dim_.des += row.height();
	}

	// Move the pm ascent to be the same as the first row ascent
	dim_.asc  = rows_.front().ascent();
	dim_.des -= rows_.front().ascent();
}


pair<size_t, Point>
ParagraphMetrics::getRowIndexAndPoint(pos_type pos, bool boundary) const
{
	LBUFERR(!rows().empty());
	Point p;

	// This makes a difference when the first row is empty (e.g. before display math)
	if (pos == 0 && boundary) {
		Row const & front = rows_.front();
		p = { front.left_x(), front.ascent() };
		return { 0, p };
	}

	for (auto rit = rows_.begin(); rit != rows_.end() ; ++rit) {
		p.y += rit->ascent();
		/* skip this row in these two cases
		 * 1/ the row does not cover this position
		 * 2/ this is an empty row not at end of paragraph and
		 *    `boundary' is false.
		 */
		if (rit->endpos() < pos
		     || (rit->endpos() == pos && rit->empty() && !rit->last() && !boundary)) {
			p.y += rit->descent();
			continue;
		}

		auto const & [cit, x] = rit->findElementHelper(pos, boundary);
		if (rit->empty() || cit != rit->end()) {
			p.x = static_cast<int>(x);
			return { rit - rows_.begin(), p };
		}

		p.y += rit->descent();
	}
	// Something is wrong
	LYXERR0(__func__ << " Nothing found !" << _v_(pos) << _v_(boundary));
	for (auto const & row : rows_)
		LYXERR0(_v_(row));
	return { 0, {-1, -1} };
}


size_t ParagraphMetrics::getRowIndex(pos_type pos, bool boundary) const
{
	return getRowIndexAndPoint(pos, boundary).first;
}


Row const & ParagraphMetrics::getRow(pos_type pos, bool boundary) const
{
	return *(rows_.begin() + getRowIndex(pos, boundary));
}


void ParagraphMetrics::dump() const
{
	lyxerr << "Paragraph::dump: rows.size(): " << rows_.size() << endl;
	for (size_t i = 0; i != rows_.size(); ++i) {
		lyxerr << "  row " << i << ":   " << rows_[i];
	}
}

int ParagraphMetrics::rightMargin(BufferView const & bv) const
{
	BufferParams const & params = bv.buffer().params();
	DocumentClass const & tclass = params.documentClass();
	frontend::FontMetrics const & fm = theFontMetrics(params.getFont());
	int const r_margin =
		bv.rightMargin()
		+ fm.signedWidth(tclass.rightmargin())
		+ fm.signedWidth(par_->layout().rightmargin)
		* 4 / (par_->getDepth() + 4);

	return r_margin;
}


// FIXME: this code seems bogus. Audit and rewrite (see bug #9860).
bool ParagraphMetrics::hfillExpansion(Row const & row, pos_type pos) const
{
	if (!par_->isHfill(pos))
		return false;

	LASSERT(pos >= row.pos() && pos < row.endpos(), return false);

	// expand at the end of a row only if there is another hfill on the same row
	if (pos == row.endpos() - 1) {
		for (pos_type i = row.pos(); i < pos; i++) {
			if (par_->isHfill(i))
				return true;
		}
		return false;
	}

	// expand at the beginning of a row only if it is the first row of a paragraph
	if (pos == row.pos())
		return pos == 0;

	// do not expand in some labels
	if (par_->layout().margintype != MARGIN_MANUAL && pos < par_->beginOfBody())
		return false;

	// if there is anything between the first char of the row and
	// the specified position that is neither a newline nor an hfill,
	// the hfill will be expanded, otherwise it won't
	for (pos_type i = row.pos(); i < pos; i++) {
		if (!par_->isNewline(i) && !par_->isEnvSeparator(i) && !par_->isHfill(i))
			return true;
	}
	return false;
}

} // namespace lyx
