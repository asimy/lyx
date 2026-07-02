/**
 * \file src/TextMetrics.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Asger Alstrup
 * \author Lars Gullik Bjønnes
 * \author Jean-Marc Lasgouttes
 * \author John Levon
 * \author André Pönitz
 * \author Dekel Tsur
 * \author Jürgen Vigna
 * \author Abdelrazak Younes
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>

#include "TextMetrics.h"

#include "Buffer.h"
#include "BufferParams.h"
#include "BufferView.h"
#include "CoordCache.h"
#include "Cursor.h"
#include "CutAndPaste.h"
#include "Layout.h"
#include "LyXRC.h"
#include "MetricsInfo.h"
#include "ParagraphParameters.h"
#include "RowPainter.h"
#include "Session.h"
#include "Text.h"
#include "TextClass.h"
#include "VSpace.h"

#include "insets/InsetSeparator.h"
#include "insets/InsetText.h"

#include "mathed/MacroTable.h"

#include "frontends/FontMetrics.h"
#include "frontends/InputMethod.h"
#include "frontends/NullPainter.h"

#include "support/Changer.h"
#include "support/debug.h"
#include "support/lassert.h"

#include <stdlib.h>
#include <cmath>
#include <list>

using namespace std;


namespace lyx {

using frontend::FontMetrics;

namespace {


int numberOfLabelHfills(Paragraph const & par, Row const & row)
{
	pos_type last = row.endpos() - 1;
	pos_type first = row.pos();

	// hfill *DO* count at the beginning of paragraphs!
	if (first) {
		while (first < last && par.isHfill(first))
			++first;
	}

	last = min(last, par.beginOfBody());
	int n = 0;
	for (pos_type p = first; p < last; ++p) {
		if (par.isHfill(p))
			++n;
	}
	return n;
}

// FIXME: this needs to be rewritten, probably by merging it into some
// code that, besides counting, sets the active status of the space
// inset in the row element.
int numberOfHfills(Row const & row, ParagraphMetrics const & pm,
                   pos_type const body_pos)
{
	int n = 0;
	Row::const_iterator cit = row.begin();
	Row::const_iterator const end = row.end();
	for ( ; cit != end ; ++cit)
		if (cit->pos >= body_pos
		    && cit->inset && pm.hfillExpansion(row, cit->pos))
			++n;
	return n;
}


} // namespace

/////////////////////////////////////////////////////////////////////
//
// TextMetrics
//
/////////////////////////////////////////////////////////////////////


TextMetrics::TextMetrics(BufferView * bv, Text const * text)
    : bv_(bv), text_(text), im_(bv_->inputMethod()),
      dim_(bv_->workWidth(), 10, 10), max_width_(dim_.wid)
{}


bool TextMetrics::contains(pit_type pit) const
{
	return par_metrics_.find(pit) != par_metrics_.end();
}


void TextMetrics::forget(pit_type pit)
{
	par_metrics_.erase(pit);
}


pair<pit_type, ParagraphMetrics const *> TextMetrics::first() const
{
	ParMetricsCache::const_iterator it = par_metrics_.begin();
	return make_pair(it->first, &it->second);
}


pair<pit_type, ParagraphMetrics const *> TextMetrics::last() const
{
	LBUFERR(!par_metrics_.empty());
	ParMetricsCache::const_reverse_iterator it = par_metrics_.rbegin();
	return make_pair(it->first, &it->second);
}


bool TextMetrics::isLastRow(Row const & row) const
{
	ParagraphList const & pars = text_->paragraphs();
	return row.endpos() >= pars[row.pit()].size()
		&& row.pit() + 1 == pit_type(pars.size());
}


bool TextMetrics::isFirstRow(Row const & row) const
{
	return row.pos() == 0 && row.pit() == 0;
}


void TextMetrics::setRowChanged(pit_type pit, pos_type pos)
{
	for (auto & pm_pair : par_metrics_)
		if (pm_pair.first == pit)
			for (Row & row : pm_pair.second.rows())
				if (row.pos() == pos)
					row.changed(true);
}


Dimension const & TextMetrics::dim(pit_type pit) const
{
	auto pmc_it = par_metrics_.find(pit);
	if (pmc_it == par_metrics_.end()) {
		static Dimension empty_dim;
		return empty_dim;
	} else
		return pmc_it->second.dim();
}


ParagraphMetrics & TextMetrics::parMetrics(pit_type pit)
{
	auto pmc_it = par_metrics_.find(pit);
	if (pmc_it == par_metrics_.end()) {
		pmc_it = par_metrics_.insert(
			make_pair(pit, ParagraphMetrics(text_->getPar(pit)))).first;
	}
	if (pmc_it->second.rows().empty())
		redoParagraph(pit);
	return pmc_it->second;
}


ParagraphMetrics const & TextMetrics::parMetrics(pit_type pit) const
{
	return const_cast<TextMetrics *>(this)->parMetrics(pit);
}


ParagraphMetrics & TextMetrics::resetParMetrics(pit_type pit)
{
	auto & pm = par_metrics_[pit] = ParagraphMetrics(text_->getPar(pit));
	LATTEST(pm.rows().empty());
	return pm;
}


void TextMetrics::setPositionRecursive(ParagraphMetrics & pm, int position) const
{
	// FIXME: find a way to avoid direct invocation of PM::setPosition
	pm.setPosition(position);
	int y = position - (pm.rows().empty() ? 0 : pm.rows().front().ascent());
	for (auto const & row : pm.rows()) {
		y += row.ascent();
		for (auto const & e : row) {
			if (e.type == Row::INSETROW && e.irow->first()) {
				TextMetrics & instm = bv_->textMetrics(e.inset->getText(0));
				// remember the vertical position of the flowing paragraph.
				instm.setPositionRecursive(instm.parMetrics(0), y);
			}
		}
		y+= row.descent();
	}
}


namespace {

/// Set dimension of paragraph metrics and of contained flowing
/// paragraphs.
void setDimensionRecursive(BufferView * bv, ParagraphMetrics & pm)
{
	pm.setDimension();
	for (auto const & row : pm.rows())
		for (auto const & e : row)
			if (e.type == Row::INSETROW && e.irow->first()) {
				TextMetrics & instm = bv->textMetrics(e.inset->getText(0));
				// remember dimension of the flowing paragraph.
				setDimensionRecursive(bv, instm.parMetrics(0));
			}
}

}


void TextMetrics::newParMetricsDown()
{
	pair<pit_type, ParagraphMetrics> const & last = *par_metrics_.rbegin();
	pit_type const pit = last.first + 1;
	if (pit == int(text_->paragraphs().size()))
		return;

	// do it and update its position.
	redoParagraph(pit);
	setPositionRecursive(par_metrics_[pit], last.second.bottom() + par_metrics_[pit].ascent());
	updatePosCache(pit);
}


void TextMetrics::newParMetricsUp()
{
	pair<pit_type, ParagraphMetrics> const & first = *par_metrics_.begin();
	if (first.first == 0)
		return;

	pit_type const pit = first.first - 1;
	// do it and update its position.
	redoParagraph(pit);
	setPositionRecursive(par_metrics_[pit], first.second.top() - par_metrics_[pit].descent());
	updatePosCache(pit);
}


void TextMetrics::updateMetrics(pit_type const anchor_pit, int const anchor_ypos,
                                int const bv_height)
{
	LASSERT(text_->isMainText(), return);

	// Forget existing positions
	for (auto & pm_pair : par_metrics_)
		pm_pair.second.resetPosition();

	if (!contains(anchor_pit))
		// Rebreak anchor paragraph.
		redoParagraph(anchor_pit);
	ParagraphMetrics & anchor_pm = parMetrics(anchor_pit);
	setPositionRecursive(anchor_pm, anchor_ypos);

	// Redo paragraphs above anchor if necessary.
	int y1 = anchor_ypos - anchor_pm.ascent();
	// We are now just above the anchor paragraph.
	pit_type pit1 = anchor_pit - 1;
	for (; pit1 >= 0 && y1 > 0; --pit1) {
		if (!contains(pit1))
			redoParagraph(pit1);
		ParagraphMetrics & pm = parMetrics(pit1);
		y1 -= pm.descent();
		// Save the paragraph position in the cache.
		setPositionRecursive(pm, y1);
		y1 -= pm.ascent();
	}

	// Redo paragraphs below the anchor if necessary.
	int y2 = anchor_ypos + anchor_pm.descent();
	// We are now just below the anchor paragraph.
	pit_type pit2 = anchor_pit + 1;
	pit_type const npit = pit_type(text_->paragraphs().size());
	for (; pit2 < npit && y2 < bv_height; ++pit2) {
		if (!contains(pit2))
			redoParagraph(pit2);
		ParagraphMetrics & pm = parMetrics(pit2);
		y2 += pm.ascent();
		// Save the paragraph position in the cache.
		setPositionRecursive(pm, y2);
		y2 += pm.descent();
	}

	LYXERR(Debug::PAINTING, "TextMetrics::updateMetrics "
		<< " anchor pit = " << anchor_pit
		<< " anchor ypos = " << anchor_ypos
		<< " y1 = " << y1
		<< " y2 = " << y2
		<< " pit1 = " << pit1
		<< " pit2 = " << pit2);
}


bool TextMetrics::metrics(MetricsInfo const & mi, Dimension & dim, int min_width)
{
	LBUFERR(mi.base.textwidth > 0);
	// flowing insets have their metrics done as part of the owning text.
	LASSERT(!text_->inset().isFlowing(*bv_), return false);
	max_width_ = mi.base.textwidth;
	tight_ = mi.tight_insets;
	// backup old dimension.
	Dimension const old_dim = dim_;
	// reset dimension.
	dim_ = Dimension();
	dim_.wid = min_width;
	pit_type const npar = text_->paragraphs().size();
	if (npar > 1 && !tight_)
		// If there is more than one paragraph, expand the text to
		// the full allowable width.
		dim_.wid = max_width_;

	//lyxerr << "TextMetrics::metrics: width: " << mi.base.textwidth
	//	<< " maxWidth: " << max_width_ << "\nfont: " << mi.base.font << endl;

	bool changed = false;
	for (pit_type pit = 0; pit != npar; ++pit) {
		// create rows, but do not set alignment yet or collect rows yet
		Paragraph const & par = text_->getPar(pit);
		ParagraphMetrics & pm = par_metrics_[pit];
		pm.reset(par);

		// FIXME: contents should not be modified, move elsewhere.
		const_cast<Paragraph &>(par).setBeginOfBody();
		// Transform the paragraph into a single row containing all the elements.
		Row const bigrow = tokenizeParagraph(pit);
		// Split the row in several rows fitting in available width
		pm.rows() = breakParagraph(bigrow);
		pm.setDimension();
		// compute width of larger paragraph
		if (dim_.wid < pm.width())
			dim_.wid = pm.width();
	}

	// Now set alignment for all rows (the width might not have been known before).
	int h = 0;
	for (pit_type pit = 0; pit != npar; ++pit) {
		ParagraphMetrics & pm = par_metrics_[pit];

		// Set the horizontal metrics before collecting INSETROWs
		setHorizontalMetrics(pm);

		// Factor out the flowing insets if necessary
		collectInsetRows(pm.rows(), *bv_);

		// Add proper spacing and alignment to rows
		setVerticalMetrics(pm);

		// Tell the input method about pm
		im_->setParagraphMetrics(pm);
		int const old_height = pm.height();
		setDimensionRecursive(bv_, pm);
		h += pm.height();
		changed |= old_height != pm.height();
	}

	dim_.asc = par_metrics_[0].ascent();
	dim_.des = h - dim_.asc;
	//lyxerr << "dim_.wid " << dim_.wid << endl;
	//lyxerr << "dim_.asc " << dim_.asc << endl;
	//lyxerr << "dim_.des " << dim_.des << endl;

	changed |= dim_ != old_dim;
	dim = dim_;
	return changed;
}


void TextMetrics::updatePosCache(pit_type pit) const
{
	frontend::NullPainter np;
	PainterInfo pi(bv_, np);
	drawParagraph(pi, pit, origin_.x, par_metrics_[pit].position());
}


int TextMetrics::rightMargin(ParagraphMetrics const & pm) const
{
	return text_->isMainText() ? pm.rightMargin(*bv_) : 0;
}


int TextMetrics::rightMargin(pit_type const pit) const
{
	return text_->isMainText() ? par_metrics_[pit].rightMargin(*bv_) : 0;
}


void TextMetrics::applyOuterFont(Font & font) const
{
	FontInfo lf(font_.fontInfo());
	lf.reduce(bv_->buffer().params().getFont().fontInfo());
	font.fontInfo().realize(lf);
}


// This is an arbitrary magic value
static const pos_type force_label = -12345;

// if pos == force_label, this function will return the label font instead.
// This undocumented and only for use by labelDisplayFont()
Font TextMetrics::displayFont(pit_type pit, pos_type pos) const
{
	LASSERT(pos >= 0 || pos == force_label, { static Font f; return f; });

	ParagraphList const & pars = text_->paragraphs();
	Paragraph const & par = pars[pit];
	Layout const & layout = par.layout();
	Buffer const & buffer = bv_->buffer();
	// FIXME: broken?
	BufferParams const & bparams = buffer.params();
	bool const label = pos < par.beginOfBody() || pos == force_label;

	Font f = (pos == force_label) ? Font(inherit_font, bparams.language)
	                              : par.getFontSettings(bparams, pos);
	FontInfo const & lf = label ? layout.labelfont : layout.font;

	// We specialize the 95% common case:
	if (!par.getDepth()) {
		if (!text_->isMainText())
			applyOuterFont(f);

		FontInfo rlf = label ? layout.reslabelfont : layout.resfont;

		// In case the default family has been customized
		if (lf.family() == INHERIT_FAMILY)
			rlf.setFamily(bparams.getFont().fontInfo().family());
		f.fontInfo().realize(rlf);
		return f;
	}

	// The uncommon case need not be optimized as much.
	// FIXME : the two code paths seem different in function.
	f.fontInfo().realize(lf);

	if (!text_->isMainText())
		applyOuterFont(f);

	// Realize against environment font information
	// NOTE: the cast to pit_type should be removed when pit_type
	// changes to a unsigned integer.
	if (pit < pit_type(pars.size()))
		f.fontInfo().realize(text_->outerFont(pit).fontInfo());

	// Realize with the fonts of lesser depth.
	f.fontInfo().realize(bparams.getFont().fontInfo());

	return f;
}


Font TextMetrics::labelDisplayFont(pit_type pit) const
{
	return displayFont(pit, force_label);
}


bool TextMetrics::isRTL(CursorSlice const & sl, bool boundary) const
{
	if (!sl.text())
		return false;

	int correction = 0;
	if (boundary && sl.pos() > 0)
		correction = -1;

	pos_type const pos = sl.pos() + correction;
	Paragraph const & par = text_->getPar(sl.pit());
	return isVisibleRightToLeft(par, pos, displayFont(sl.pit(), pos));
}


bool TextMetrics::isRTLBoundary(pit_type pit, pos_type pos) const
{
	// no RTL boundary at paragraph start
	if (pos == 0)
		return false;

	Font const & left_font = displayFont(pit, pos - 1);

	return isRTLBoundary(pit, pos, left_font);
}


// isRTLBoundary returns false on a real end-of-line boundary,
// because otherwise the two boundary types get mixed up.
// This is the whole purpose of this being in TextMetrics.
bool TextMetrics::isRTLBoundary(pit_type pit, pos_type pos,
		Font const & font) const
{
	if (// no RTL boundary at paragraph start
	    pos == 0
	    // if the metrics have not been calculated, then we are not
	    // on screen and can safely ignore issues about boundaries.
	    || !contains(pit))
		return false;

	ParagraphMetrics const & pm = par_metrics_[pit];
	// no RTL boundary in empty paragraph
	if (pm.rows().empty())
		return false;

	pos_type const endpos = pm.getRow(pos - 1, false).endpos();
	pos_type const startpos = pm.getRow(pos, false).pos();
	// no RTL boundary at line start:
	// abc\n   -> toggle to RTL ->    abc\n     (and not:    abc\n|
	// |                              |                               )
	if (pos == startpos && pos == endpos) // start of cur row, end of prev row
		return false;

	Paragraph const & par = text_->getPar(pit);
	// no RTL boundary at line break:
	// abc|\n    -> move right ->   abc\n       (and not:    abc\n|
	// FED                          FED|                     FED     )
	if (startpos == pos && endpos == pos && endpos != par.size()
		&& (par.isNewline(pos - 1)
			|| par.isEnvSeparator(pos - 1)
			|| par.isLineSeparator(pos - 1)
			|| par.isSeparator(pos - 1)))
		return false;

	bool const left = isVisibleRightToLeft(par, pos - 1, font);
	bool right;
	if (pos == par.size())
		right = par.isRTL(bv_->buffer().params());
	else
		right = isVisibleRightToLeft(par, pos, displayFont(pit, pos));

	return left != right;
}


namespace {

// Initialize row margins and width (without alignement)
void setRowMargins(Row & row, TextMetrics const & tm, pos_type pos)
{
	row.left_margin = tm.leftMargin(row.pit(), pos);
	row.right_margin = tm.rightMargin(row.pit());
	if (row.isRTL())
		swap(row.left_margin, row.right_margin);
	// Remember that the row width takes into account the left_margin
	// but not the right_margin.
	row.dim().wid = row.left_margin;
	for (auto const & e : row)
		row.dim().wid += e.full_width();
}


Row newRow(TextMetrics const & tm, pit_type pit, pos_type pos, bool is_rtl,
           size_type shift = 0)
{
	Row nrow;
	nrow.pit(pit);
	nrow.pos(pos);
	nrow.setRTL(is_rtl);
	setRowMargins(nrow, tm, pos + shift);
	return nrow;
}


class CollectInfo {
public:
	//
	CollectInfo(Row::iterator const & it, BufferView & bv, bool rtl, int offset)
		: bv_(bv), inset_(const_cast<Inset *>(it->inset)), pos_(it->pos), rtl_(rtl),
		  itbeg_(next(it)), tm_(bv_.textMetrics(inset_->getText(0))),
		  pm_(tm_.resetParMetrics(0))
	{
		tm_.offset(offset);
	}
	//
	void itbeg(Row::iterator const & it) { itbeg_ = it; }
	//
	pos_type pos() const { return pos_; }
	//
	Row::iterator collectInsetRow(Row & row, Row::iterator const & itend)
	{
		pos_type const ipos = (itbeg_ != itend) ? itbeg_->pos : 0;
		// FIXME: what to do for PREEDIT?
		pm_.rows().push_back(newRow(tm_, 0, ipos, inset_->getText(0)->isRTL(0)/*, shift=0*/));
		Row & rb = pm_.rows().back();
		// move elements in the newly created row
		// FIXME: use std::make_move_iterator
		rb.insert(rb.end(), itbeg_, itend);
		// make sure that the RTL elements are in reverse ordering
		rb.reverseRTL();
		rb.endpos(rb.empty() ? rb.pos() : (rb.back().endpos + rb.back().trimmed));
		setRowMargins(rb, tm_, itbeg_->pos);
		// replace them with a single INSETROW element
		auto begidx = itbeg_ - row.begin();
		row.erase(itbeg_, itend);
		Row::Element irelt(Row::INSETROW, pos_, Font(), rtl_, Change());
		irelt.endpos = pos_;
		irelt.inset = inset_;
		irelt.row_flags = NoCursorBefore | NoCursorAfter;
		if (!row.empty()) {
			if ((irelt.row_flags & Display) == Display)
				irelt.row_flags |= row.front().row_flags & (Display | AlignLeft | AlignRight);
			irelt.row_flags |= row.front().row_flags & BeforeFlags;
			irelt.row_flags |= row.back().row_flags & AfterFlags;
		}

		irelt.irow = RowPtr(bv_, inset_, pm_.rows().size() - 1);
		irelt.dim = irelt.irow->dim();
		itbeg_ = row.insert(row.begin() + begidx, irelt);
		// Return updated iterator because elements have been deleted
		return next(itbeg_);

	}

	void setFirstLast() {
		if (!pm_.rows().empty()) {
			pm_.rows().front().first(true);
			pm_.rows().back().last(true);
		}
	}

private:
	//
	BufferView & bv_;
	//
	Inset * inset_;
	// The position of the flowing inset in the host inset
	pos_type pos_;
	// The direction of the inset
	bool rtl_ = false;
	// The element in the row where the inset contents begins (after
	// INSETBEGIN or at start of row).
	Row::iterator itbeg_;
	//
	TextMetrics & tm_;
	//
	ParagraphMetrics & pm_;
};


typedef list<CollectInfo> CollectList;

}

void TextMetrics::collectInsetRows(Rows & rows, BufferView & bv) const
{
	CollectList lst;
	for (auto & row : rows) {
		// all the WIP insets start at the first element.
		for (CollectInfo & ci : lst)
			ci.itbeg(row.begin());
		// row.pos() may refer to a position in a flowing inline inset.
		// Fix it to the position of the INSETBEGIN of the outer such
		// inset.
		if (!lst.empty())
			row.pos(lst.back().pos());

		Row::iterator it = row.begin();
		int partial_width = row.left_margin;
		while (it != row.end()) {
			// Handle current element.
			switch(it->type) {
			case Row::INSETBEGIN: {
				// a new inset collect
				int const offset = partial_width + it->full_width() - leftMargin(row.pit());
				lst.emplace_front(it, bv, it->isRTL(), offset);
				break;
			}
			case Row::INSETEND: {
				LATTEST(!lst.empty());
				// Move the elements to the flowing inset's own
				// ParagraphMetrics and insert an INSETROW element
				// instead.
				it = lst.front().collectInsetRow(row, it);
				// it has been updated an still points to the right place
				LATTEST(it->type == Row::INSETEND);
				// this inset is done.
				lst.front().setFirstLast();
				lst.pop_front();
				break;
			}
			default:
				// nothing to do
				break;
			}
			partial_width += it->full_width();
			++it;
		}

		// Handle WIP insets
		for (auto & ci : lst) {
			// Move the elements to the flowing inset's own ParagraphMetrics
			// and insert an INSETROW element instead.
			ci.collectInsetRow(row, row.end());
		}

		// set the row end position from the last element (only inside flowing inset).
		if (!lst.empty())
			row.endpos(row.back().endpos);
	}
	// make sure that the RTL elements are in reverse ordering
	for (auto & row : rows)
		row.reverseRTL();

}


bool TextMetrics::redoParagraph(pit_type const pit)
{
	// flowing insets have their metrics done as part of the owning text.
	LASSERT(!text_->inset().isFlowing(*bv_), return false);
	Paragraph const & par = text_->getPar(pit);
	// This gets the dimension if it exists and an empty one otherwise.
	Dimension old_dim = dim(pit);
	ParagraphMetrics & pm = par_metrics_[pit];
	pm.reset(par);

	// FIXME: contents should not be modified, move elsewhere.
	const_cast<Paragraph &>(par).setBeginOfBody();
	// Transform the paragraph into a single row containing all the elements.
	Row const bigrow = tokenizeParagraph(pit);
	// Split the row in several rows fitting in available width
	pm.rows() = breakParagraph(bigrow);
	pm.setDimension();

	// Set the horizontal metrics before collecting INSETROWs
	setHorizontalMetrics(pm);

	// Factor out the flowing insets if necessary
	collectInsetRows(pm.rows(), *bv_);

	// Add proper vertical spacing to rows
	setVerticalMetrics(pm);

	setDimensionRecursive(bv_, pm);

	// Tell the input method about pm
	// Note that initial value of im_ is a nullptr, since TextMetrics is
	// constructed in the initialization of BufferView before GuiInputMethod
	// is constructed. Don't call this function too early.
	LBUFERR(im_ != nullptr);
	im_->setParagraphMetrics(pm);

	return old_dim.height() != pm.dim().height();
}


LyXAlignment TextMetrics::getAlign(Paragraph const & par, Row const & row) const
{
	LyXAlignment align = par.getAlign(bv_->buffer().params());

	// handle alignment inside tabular cells
	Inset const & owner = text_->inset();
	bool forced_block = false;
	switch (owner.contentAlignment()) {
	case LYX_ALIGN_BLOCK:
		// In general block align is the default state, but here it is
		// an explicit choice. Therefore it should not be overridden
		// later.
		forced_block = true;
		// fall through
	case LYX_ALIGN_CENTER:
	case LYX_ALIGN_LEFT:
	case LYX_ALIGN_RIGHT:
		if (align == LYX_ALIGN_NONE || align == LYX_ALIGN_BLOCK)
			align = owner.contentAlignment();
		break;
	default:
		// unchanged (use align)
		break;
	}

	// Handle display-style insets
	if (!row.empty() && (row.front().row_flags & Display) == Display) {
		if (row.front().row_flags & AlignLeft)
			align = LYX_ALIGN_LEFT;
		else if (row.front().row_flags & AlignRight)
			align = LYX_ALIGN_RIGHT;
		else
			align = LYX_ALIGN_CENTER;
	}

	if (align == LYX_ALIGN_BLOCK) {
		// If this row has been broken abruptly by a display inset, or
		// it is the end of the paragraph, or the user requested we
		// not justify stuff, then don't stretch.
		// A forced block alignment can only be overridden the 'no
		// justification on screen' setting.
		if ((row.flushed() && !forced_block)
		    || !bv_->buffer().params().workareaJustified())
			align = row.isRTL() ? LYX_ALIGN_RIGHT : LYX_ALIGN_LEFT;
	}

	return align;
}


int TextMetrics::labelFill(Row const & row) const
{
	Paragraph const & par = text_->getPar(row.pit());
	LBUFERR(par.beginOfBody() > 0 || par.isEnvSeparator(0) || par.isNewline(0));

	int w = 0;
	// iterate over elements before main body (except the last one,
	// which is extra space).
	for (Row::Element const & e : row) {
		if (e.endpos >= par.beginOfBody())
			break;
		w += e.dim.wid;
	}

	docstring const & label = par.params().labelWidthString();
	if (label.empty())
		return 0;

	FontMetrics const & fm
		= theFontMetrics(text_->labelFont(par));

	return max(0, fm.width(label) - w);
}


void TextMetrics::setRowAlignment(Row & row, int width) const
{
	row.label_hfill = 0;
	row.separator = 0;

	Paragraph const & par = text_->getPar(row.pit());

	int const w = width - row.right_margin - row.width();
	// FIXME: put back this assertion when the crash on new doc is solved.
	//LASSERT(w >= 0, /**/);

	// is there a manual margin with a manual label
	Layout const & layout = par.layout();

	int nlh = 0;
	if (layout.margintype == MARGIN_MANUAL
	    && layout.labeltype == LABEL_MANUAL) {
		/// We might have real hfills in the label part
		nlh = numberOfLabelHfills(par, row);

		// A manual label par (e.g. List) has an auto-hfill
		// between the label text and the body of the
		// paragraph too.
		// But we don't want to do this auto hfill if the par
		// is empty.
		if (!par.empty())
			++nlh;

		if (nlh && !par.getLabelWidthString().empty())
			row.label_hfill = labelFill(row) / double(nlh);
	}

	// are there any hfills in the row?
	ParagraphMetrics const & pm = par_metrics_[row.pit()];
	int nh = numberOfHfills(row, pm, par.beginOfBody());
	int hfill = 0;
	int hfill_rem = 0;

	// We don't have to look at the alignment if the row is already
	// larger then the permitted width as then we force the
	// LEFT_ALIGN'edness!
	if (row.width() >= max_width_)
		return;

	if (nh == 0) {
		// Common case : there is no hfill, and the alignment will be
		// meaningful
		switch (getAlign(par, row)) {
		case LYX_ALIGN_BLOCK:
			// Expand expanding characters by a total of w
			if (!row.setExtraWidth(w) && row.isRTL()) {
				// Justification failed and the text is RTL: align to the right
				row.left_margin += w;
				row.dim().wid += w;
			}
			break;
		case LYX_ALIGN_LEFT:
			// a displayed inset that is flushed
			if (Inset const * inset = par.getInset(row.pos())) {
				row.left_margin += inset->indent(*bv_);
				row.dim().wid += inset->indent(*bv_);
			}
			break;
		case LYX_ALIGN_RIGHT:
			if (Inset const * inset = par.getInset(row.pos())) {
				int const new_w = max(w - inset->indent(*bv_), 0);
				row.left_margin += new_w;
				row.dim().wid += new_w;
			} else {
				row.left_margin += w;
				row.dim().wid += w;
			}
			break;
		case LYX_ALIGN_CENTER:
			row.dim().wid += w / 2;
			row.left_margin += w / 2;
			break;
		case LYX_ALIGN_NONE:
		case LYX_ALIGN_LAYOUT:
		case LYX_ALIGN_SPECIAL:
		case LYX_ALIGN_DECIMAL:
			break;
		}
		return;
	}

	// Case nh > 0. There are hfill separators.
	hfill = w / nh;
	hfill_rem = w % nh;
	row.dim().wid += w;
	// Set size of hfill insets
	pos_type const endpos = row.endpos();
	pos_type body_pos = par.beginOfBody();
	if (body_pos > 0
	    && (body_pos > endpos || !par.isLineSeparator(body_pos - 1)))
		body_pos = 0;

	CoordCache::Insets & insetCache = bv_->coordCache().insets();
	for (Row::Element & e : row) {
		if (row.label_hfill && e.endpos == body_pos
		    && e.type == Row::SPACE)
			e.dim.wid -= int(row.label_hfill * (nlh - 1));
		if (e.inset && pm.hfillExpansion(row, e.pos)) {
			if (e.pos >= body_pos) {
				e.dim.wid += hfill;
				--nh;
				if (nh == 0)
					e.dim.wid += hfill_rem;
			} else
				e.dim.wid += int(row.label_hfill);
			// Cache the inset dimension.
			insetCache.add(e.inset, e.dim);
		}
	}
}


namespace {

// Give to each contained INSETROW the ascent and descent of the rows.
// Act recursively. This ensures correct vertical placement of caret.
void propagateVerticalMetrics(Row & row)
{
	for (auto & e : row)
		if (e.type == Row::INSETROW) {
			e.irow->dim().asc = row.ascent();
			e.irow->dim().des = row.descent();
			propagateVerticalMetrics(*e.irow.get());
		}
}

}


void TextMetrics::setRowHeight(Row & row) const
{
	Paragraph const & par = text_->getPar(row.pit());
	Layout const & layout = par.layout();
	// leading space (line spacing) factor based on current paragraph
	double spacing_val = layout.spacing.getValue() * text_->spacing(par);

	// if this is the first row but not the first paragraph, take into
	// account the spacing of the previous paragraph.
	if (row.pos() == 0 && row.pit() > 0) {
		// for the first row in the paragraph,
		// use previous paragraphs line spacing if it is larger
		Paragraph const & previousPar = text_->getPar(row.pit() - 1);
		Layout const & previousLayout = previousPar.layout();
		// leading space factor based on previous paragraph
		double const previous_spacing_val
			= previousLayout.spacing.getValue() * text_->spacing(previousPar);
		if (previous_spacing_val > spacing_val)
			spacing_val = previous_spacing_val;
	}

	// Initial value for ascent (useful if row is empty).
	Font const font = displayFont(row.pit(), row.pos());
	FontMetrics const & fm = theFontMetrics(font);
	int maxasc = int(fm.maxAscent()
		// add leading space
		+ fm.maxHeight() * (spacing_val - 1));
	int maxdes = int(fm.maxDescent());

	// Take label string into account (useful if labelfont is large)
	if (row.pos() == 0 && layout.labelIsInline()) {
		FontInfo const labelfont = text_->labelFont(par);
		FontMetrics const & lfm = theFontMetrics(labelfont);
		Dimension const ldim = lfm.dimension(par.labelString());
		maxasc = max(maxasc, int(ldim.ascent()
			// add leading space
			+ lfm.maxHeight() * (spacing_val - 1)));
		maxdes = max(maxdes, int(ldim.descent()));
	}

	// Equalize ascent and descent of flowing insets elements if any
	map<Inset const *, Dimension> insetdim;
	// collect max ascent/descent by inset
	for (auto & e : row) {
		switch(e.type) {
		case Row::INSETBEGIN:
		case Row::INSETEND: {
			FontMetrics const & ifm = theFontMetrics(e.font);
			e.dim.asc = ifm.maxAscent() + e.inset->topOffset(bv_);
			e.dim.des = ifm.maxDescent() + e.inset->bottomOffset(bv_);
			insetdim[e.inset] += e.dim;
			break;
		}
		case Row::INSETROW: {
			TextMetrics & itm = bv_->textMetrics(e.inset->getText(0));
			ParagraphMetrics & ipm = itm.parMetrics(0);
			if (e.irow->first()) {
				itm.setVerticalMetrics(ipm);
				bv_->coordCache().insets().add(e.inset, ipm.dim());
			}
			e.dim = e.irow->dim();
			e.dim.asc += e.inset->topOffset(bv_);
			e.dim.des += e.inset->bottomOffset(bv_);
			insetdim[e.inset] += e.dim;
			break;
		}
		default:
			break;
		}
	}

	// give the same ascent/descent to all inset elements
	for (auto & e : row) {
		if (e.type == Row::INSETBEGIN || e.type == Row::INSETEND || e.type == Row::INSETROW) {
			e.dim.asc = insetdim[e.inset].asc;
			e.dim.des = insetdim[e.inset].des;
		}
	}

	// Find the ascent/descent of the row contents
	for (Row::Element const & e : row) {
		if (e.inset) {
			maxasc = max(maxasc, e.dim.ascent());
			maxdes = max(maxdes, e.dim.descent());
		} else {
			FontMetrics const & fm2 = theFontMetrics(e.font);
			maxasc = max(maxasc, e.dim.ascent()
				// FIXME: is this right (or shall we use a real height) ??
				// add leading space
				+ int(fm2.maxHeight() * (spacing_val - 1)));
			maxdes = max(maxdes, e.dim.descent());
		}
	}

	// This is nicer with box insets
	++maxasc;
	++maxdes;

	row.dim().asc = maxasc;
	row.dim().des = maxdes;

	// Propagate full height of the main row to the contained flowing
	// insets.
	propagateVerticalMetrics(row);

	// This is useful for selections
	row.contents_dim() = row.dim();
}


void TextMetrics::setHorizontalMetrics(ParagraphMetrics & pm)
{
	Buffer const & buffer = pm.par().inInset().buffer();

	/* If there is more than one row, expand the text to the full
	 * allowable width. This setting here is needed for the
	 * setRowAlignment() below. We do nothing when tight insets are
	 * requested or when the first row of two is empty due to
	 * AlwaysBreakBefore flag. This is skipped for flowing insets.
	 */
	if (!tight_ && dim_.wid < max_width_
	     && (pm.rows().size() > 2
	         || (pm.rows().size() == 2 && !pm.rows().front().empty()))
		&& !text_->inset().isFlowing(*bv_))
		dim_.wid = max_width_;
	else {
		// Set row width taking into account alignment. Remember that
		// the row width takes into account the left_margin but not
		// the right_margin.
		for (Row & row : pm.rows()) {
			row.dim().wid = row.left_margin;
			for (auto const & e : row)
				row.dim().wid += e.full_width();
		}
	}

	// This type of margin can only be handled at the global paragraph level
	if (pm.par().layout().margintype == MARGIN_RIGHT_ADDRESS_BOX) {
		int const right_margin = rightMargin(pm);
		int offset = 0;
		if (pm.par().isRTL(buffer.params())) {
			// globally align the paragraph to the left.
			int minleft = max_width_;
			for (Row const & row : pm.rows())
				minleft = min(minleft, row.left_margin);
			offset = right_margin - minleft;
		} else {
			// globally align the paragraph to the right.
			int maxwid = 0;
			for (Row const & row : pm.rows())
				maxwid = max(maxwid, row.width());
			offset = max_width_ - right_margin - maxwid;
		}

		for (Row & row : pm.rows()) {
			row.left_margin += offset;
			row.dim().wid += offset;
		}
	}

	// Finally, set rows allignment
	for (Row & row : pm.rows())
		setRowAlignment(row, dim_.wid);
}


void TextMetrics::setVerticalMetrics(ParagraphMetrics & pm)
{
	if (pm.rows().empty())
		return;

	pit_type const pit = pm.rows().front().pit();

	// Compute height and alignment of the rows.
	for (Row & row : pm.rows())
		setRowHeight(row);

	// The space above and below the paragraph.
	int top = parTopSpacing(pit);
	int bottom = parBottomSpacing(pit);

	// Top and bottom margin of the document (only at top-level)
	// FIXME: It might be better to move this in another method
	// specially tailored for the main text.
	if (text_->isMainText()) {
		if (pit == 0)
			top += bv_->topMargin();
		if (pit + 1 == pit_type(text_->paragraphs().size())) {
			bottom += bv_->bottomMargin();
		}
	}

	// Add the top/bottom space to rows metrics
	pm.rows().front().dim().asc += top;
	pm.rows().back().dim().des += bottom;
}


namespace {

/**
 * Calling Text::getFont is slow. While rebreaking we scan a
 * paragraph from left to right calling getFont for every char.  This
 * simple class address this problem by hidding an optimization trick
 * (not mine btw -AB): the font is reused in the whole font span.  The
 * class handles transparently the "hidden" (not part of the fontlist)
 * label font (as getFont does).
 **/
class FontIterator
{
public:
	///
	FontIterator(TextMetrics const & tm,
		Paragraph const & par, pit_type pit, pos_type pos)
		: tm_(tm), par_(par), pit_(pit), pos_(pos),
		font_(tm.displayFont(pit, pos)),
		endspan_(par.fontSpan(pos).last),
		bodypos_(par.beginOfBody())
	{}

	///
	Font const & operator*() const { return font_; }

	///
	FontIterator & operator++()
	{
		++pos_;
		if (pos_ < par_.size() && (pos_ > endspan_ || pos_ == bodypos_)) {
			font_ = tm_.displayFont(pit_, pos_);
			endspan_ = par_.fontSpan(pos_).last;
		}
		return *this;
	}

	///
	Font * operator->() { return &font_; }

private:
	///
	TextMetrics const & tm_;
	///
	Paragraph const & par_;
	///
	pit_type pit_;
	///
	pos_type pos_;
	///
	Font font_;
	///
	pos_type endspan_;
	///
	pos_type bodypos_;
};

} // namespace


Row TextMetrics::tokenizeParagraph(pit_type const pit) const
{
	Row row;
	row.pit(pit);
	Paragraph const & par = text_->getPar(pit);
	Buffer const & buf = text_->inset().buffer();
	Cursor & cur = bv_->cursor();
	BookmarksSection::BookmarkPosList bpl =
		theSession().bookmarks().bookmarksInPar(buf.fileName(), par.id());

	pos_type const end = par.size();
	pos_type const body_pos = par.beginOfBody();

	// check for possible inline completion
	DocIterator const & ic_it = bv_->inlineCompletionPos();
	pos_type ic_pos = -1;
	if (ic_it.inTexted() && ic_it.text() == text_ && ic_it.pit() == pit)
		ic_pos = ic_it.pos();

	// Note that initial value of im_ is a nullptr, since TextMetrics is
	// constructed in the initialization of BufferView before GuiInputMethod
	// is constructed. Don't call this function too early.
	LBUFERR(im_ != nullptr);
	docstring & preedit = im_->preeditString();

	// Now we iterate through until we reach the right margin
	// or the end of the par, then build a representation of the row.
	pos_type i = 0;
	FontIterator fi = FontIterator(*this, par, pit, 0);
	// The real stopping condition is a few lines below.
	while (true) {
		// Firstly, check whether there is a bookmark here.
		if (lyxrc.bookmarks_visibility == LyXRC::BMK_INLINE)
			for (auto const & bp_p : bpl)
				if (bp_p.second == i) {
					Font f = *fi;
					f.fontInfo().setColor(Color_bookmark);
					// ❶ U+2776 DINGBAT NEGATIVE CIRCLED DIGIT ONE
					char_type const ch = 0x2775 + bp_p.first;
					row.addVirtual(i, docstring(1, ch), f,
					               isVisibleRightToLeft(par, i, f), Change());
				}

		// the target is on the cursor and there are preedits to fill in
		if (!preedit.empty() && i == cur.pos() && pit == cur.pit()) {

			// the inset has a paragraph and the location matches
			if (cur.inTexted() && &par.inInset() == &cur.paragraph().inInset()) {

				// loop for differently presented segments of preedit string
				// note that a sequence of preedit segments should have the
				// same position since they have zero length
				for (size_type j=0; j < im_->segmentsSize(); j++) {
					row.addPreedit(
					    i, preedit.substr(im_->segmentStart(j), im_->segmentLength(j)),
					    *fi, isVisibleRightToLeft(par, i, *fi),
					    im_, (pos_type)j, Change());
				}
			}
		}

		// The stopping condition is here so that the display of a
		// bookmark or virtual preedits can take place at paragraph start too.
		if (i >= end)
			break;

		char_type c = par.getChar(i);
		// The most special cases are handled first.
		if (par.isInset(i)) {
			Inset const * ins = par.getInset(i);
			ins->addToRow(row, *bv_, i, *fi, isVisibleRightToLeft(par, i, *fi), par.lookupChange(i));
		} else if (c == ' ' && i + 1 == body_pos) {
			// This space is an \item separator. Represent it with a
			// special space element, which dimension will be computed
			// in breakRow.
			FontMetrics const & fm = theFontMetrics(text_->labelFont(par));
			int const wid = fm.width(par.layout().labelsep);
			row.addMarginSpace(i, wid, *fi, isVisibleRightToLeft(par, i, *fi), par.lookupChange(i));
		} else if (c == '\t')
			row.addSpace(i, theFontMetrics(*fi).width(from_ascii("    ")),
			             *fi, isVisibleRightToLeft(par, i, *fi), par.lookupChange(i));
		else if (c == 0x2028 || c == 0x2029) {
			/**
			 * U+2028 LINE SEPARATOR
			 * U+2029 PARAGRAPH SEPARATOR

			 * These are special unicode characters that break
			 * lines/pragraphs. Not handling them leads to trouble wrt
			 * Qt QTextLayout formatting. We add a visible character
			 * on screen so that the user can see that something is
			 * happening.
			*/
			row.finalizeLast();
			// ⤶ U+2936 ARROW POINTING DOWNWARDS THEN CURVING LEFTWARDS
			// ¶ U+00B6 PILCROW SIGN
			char_type const screen_char = (c == 0x2028) ? 0x2936 : 0x00B6;
			row.addChar(i, screen_char, *fi, isVisibleRightToLeft(par, i, *fi), par.lookupChange(i));
		} else
			// row elements before body are unbreakable
			row.addChar(i, c, *fi, isVisibleRightToLeft(par, i, *fi), par.lookupChange(i));

		// add inline completion width
		// draw logically behind the previous character
		if (ic_pos == i + 1 && !bv_->inlineCompletion().empty()) {
			docstring const comp = bv_->inlineCompletion();
			size_t const uniqueTo =bv_->inlineCompletionUniqueChars();
			Font f = *fi;

			bool const rtl = isVisibleRightToLeft(par, i + 1, f);
			if (uniqueTo > 0) {
				f.fontInfo().setColor(Color_inlinecompletion);
				row.addVirtual(i + 1, comp.substr(0, uniqueTo), f, rtl, Change());
			}
			f.fontInfo().setColor(Color_nonunique_inlinecompletion);
			row.addVirtual(i + 1, comp.substr(uniqueTo), f, rtl, Change());
		}

		++i;
		++fi;
	}
	row.finalizeLast();
	row.endpos(end);

	// End of paragraph marker, either if LyXRc requires it, or there
	// is an end of paragraph change.
	ParagraphList const & pars = text_->paragraphs();
	Change const & endchange = par.lookupChange(end);
	if ((lyxrc.paragraph_markers || endchange.changed())
	    && size_type(pit + 1) < pars.size()) {
		// add a virtual element for the end-of-paragraph
		// marker; it is shown on screen, but does not exist
		// in the paragraph.
		Font f(text_->layoutFont(pit));
		f.fontInfo().setColor(Color_paragraphmarker);
		f.setLanguage(par.getParLanguage(buf.params()));
		// ¶ U+00B6 PILCROW SIGN
		row.addVirtual(end, docstring(1, char_type(0x00B6)), f,
		               isVisibleRightToLeft(par, end, f), endchange);
	}

	return row;
}


namespace {

/** Helper template flexible_const_iterator<T>
 * A way to iterate over a const container, but insert fake elements in it.
 * In the case of a row, we will have to break some elements, which
 * create new ones. This class allows to abstract this.
 * Only the required parts are implemented for now.
 */
template<class T>
class flexible_const_iterator {
	typedef typename T::value_type value_type;
public:
	//
	flexible_const_iterator(typename T::const_iterator cit) :
		cit_(cit), cit_peek_(cit), xtra_(), xit_(xtra_.begin()) {}
	/** In peek mode, the iterator advances without removing any extra
	 * element. This means that it is not possible to add new ones
	 * with put(). When peek_mode is finished, the iterator resume to
	 * where is was.
	 */
	void peek_mode(bool peek) {
		LBUFERR(peek != peek_mode_);
		cit_peek_ = cit_;
		xit_ = xtra_.begin();
		peek_mode_ = peek;
	}
	//
	flexible_const_iterator & operator++() {
		if (peek_mode_) {
			if (xit_ == xtra_.end())
				++cit_peek_;
			else
				++xit_;
		} else {
			if (xtra_.empty())
				++cit_;
			else
				xtra_.pop_front();
			cit_peek_ = cit_;
			xit_ = xtra_.begin();
		}
		return *this;
	}
	//
	value_type const & operator*() const { return xit_ == xtra_.end() ? *cit_peek_ : *xit_; }
	//
	value_type const * operator->() const { return xit_ == xtra_.end() ? &*cit_peek_ : &*xit_; }

	// Equality is only possible if iterator is after the end of extra elements
	bool operator==(flexible_const_iterator<T> const & fci) const {
		return cit_peek_ == fci.cit_peek_ && xit_ == xtra_.end() && fci.xit_ == fci.xtra_.end();
	}

	void put(value_type const & e) {
		LBUFERR(!peek_mode_);
		xtra_.push_front(e);
		xit_ = xtra_.begin();
	}

	// Put a sequence of elements on the list
	void put(vector<value_type> const & elts) {
		LBUFERR(!peek_mode_);
		xtra_.insert(xtra_.begin(), elts.begin(), elts.end());
		xit_ = xtra_.begin();
	}

private:
	// Iterator to the main object
	typename T::const_iterator cit_;
	// Iterator in peek mode
	typename T::const_iterator cit_peek_;
	// A list of elements to consider before incrementing the underlying iterator.
	list<value_type> xtra_;
	// In peek mode, iterate over xtra_ without removing its elements
	bool peek_mode_ = false;
	// Iterator to the current extra element
	typename list<value_type>::const_iterator xit_;
};


void cleanupRow(Row & row, bool at_end)
{
	if (row.empty()) {
		row.endpos(row.pos());
		return;
	}

	row.endpos(row.back().endpos);
	// remove trailing spaces on row break
	if (!at_end && !row.flushed())
		row.back().rtrim();
	// boundary exists when there was no space at the end of row
	row.end_boundary(!at_end
	                 && row.back().endpos == row.endpos()
	                 && !(row.back().row_flags & NoEndBoundary));
}


// Implement the priorities described in RowFlags.h.
bool needsRowBreak(int f1, int f2)
{
	if (f1 & AlwaysBreakAfter || f2 & AlwaysBreakBefore)
		return true;
	if (f1 & NoBreakAfter || f2 & NoBreakBefore)
		return false;
	if (f1 & BreakAfter || f2 & BreakBefore)
		return true;
	return false;
}

// Compute metrics of inset element
// Returns the extra width that can be necessary for things like InsetMathHull
// \param w: available line width (for insets that want to grow)
int redoInset(Row::Element & elt, BufferView * bv, DocIterator & parPos, int w)
{
	Buffer const & buffer = bv->buffer();
	Font const bufferfont = buffer.params().getFont();
	TextMetrics const & tm = bv->textMetrics(parPos.text());
	// A macro template would normally not be visible by itself.
	// But the tex macro semantics allow recursion, so we
	// artifically take the context after the macro template to
	// simulate this.
	if (elt.inset->lyxCode() == MATH_MACROTEMPLATE_CODE)
		parPos.pos()++;

	// do the metric calculation
	Font const & font = elt.inset->inheritFont() ?
	                    tm.displayFont(parPos.pit(), elt.pos) : bufferfont;
	MacroContext const mc(&buffer, parPos);
	MetricsInfo mi(bv, font.fontInfo(), w, mc, elt.pos == 0, tm.tight());
	mi.base.outer_font = tm.displayFont(parPos.pit(), elt.pos).fontInfo();
	elt.inset->metrics(mi, elt.dim);
	bv->coordCache().insets().add(elt.inset, elt.dim);
	/* FIXME: This is a hack. This allows InsetMathHull to state that
	 * it needs some elbow room beyond its width, in order to fit the
	 * numbering and/or the left margin (with left alignment), which
	 * are outside of the inset itself.
	 *
	 * To this end, InsetMathHull::metrics() sets a value in
	 * MetricsInfo::extrawidth and this value is added later to the
	 * width of the row that contains the inset (when this row is
	 * tight or shorter than the max allowed width).
	 *
	 * See ticket #12320 for details.
	 */
	return mi.extrawidth;
}


}


Rows TextMetrics::breakParagraph(Row const & bigrow) const
{
	Rows rows;
	pit_type const pit = bigrow.pit();
	bool const is_rtl = text_->isRTL(pit);
	bool const end_label = text_->getEndLabel(pit) != END_LABEL_NO_LABEL;
	pos_type const bigrow_endpos =
	        !bigrow.empty() && bigrow.back().type == Row::PREEDIT ?
	            bigrow.endpos() + im_->preeditString().length() :
	            bigrow.endpos();
	int const next_width = max_width_ - leftMargin(pit, bigrow_endpos)
		- rightMargin(pit);

	// iterator pointing to paragraph to resolve macros
	DocIterator parPos = text_->macrocontextPosition();
	if (parPos.empty()) {
		LYXERR0("MacroContext not initialised!"
			<< " Going through the buffer again and hope"
			<< " the context is better then. Please report");
		LASSERT(false, /**/ );
		// FIXME audit updateBuffer calls
		// This should not be here, but it is not clear yet where else it
		// should be.
		bv_->buffer().updateBuffer();
		parPos = text_->macrocontextPosition();
		LBUFERR(!parPos.empty());
	}
	parPos.pit() = pit;

	int width = 0;
	auto fcit = flexible_const_iterator<Row>(bigrow.begin());
	auto const end = flexible_const_iterator<Row>(bigrow.end());
	while (true) {
		bool const row_empty = rows.empty() || rows.back().empty();
		// The row flags of previous element, if there is one.
		// Otherwise we use NoBreakAfter to avoid an empty row before
		// e.g. a displayed inset.
		int const f1 = row_empty ? NoBreakAfter : rows.back().back().row_flags;
		// The row flags of next element, if there is one.
		// Otherwise we use NoBreakBefore (see above), unless the
		// paragraph has an end label (for which an empty row is OK).
		int const f2 = (fcit == end) ? (end_label ? Inline : NoBreakBefore)
		                             : fcit->row_flags;
		if (rows.empty() && needsRowBreak(f1, f2)) {
			// Create an empty row before element
			rows.push_back(newRow(*this, pit, 0, is_rtl));
			Row & newrow = rows.back();
			cleanupRow(newrow, false);
			newrow.end_boundary(true);
			newrow.left_margin = leftMargin(newrow.pit(), 0, true);
		}
		if (rows.empty() || needsRowBreak(f1, f2)) {
			if (!rows.empty()) {
				// Flush row as requested by row flags
				rows.back().flushed((f1 & Flush) || (f2 & FlushBefore));
				cleanupRow(rows.back(), false);
			}
			pos_type pos = rows.empty() ? 0 : rows.back().endpos();
			if (!rows.empty() && !rows.back().empty()
			      && rows.back().back().type == Row::PREEDIT) {
				size_type const shift = rows.back().back().str.length();
				rows.push_back(newRow(*this, pit, pos, is_rtl, shift));
			} else
				rows.push_back(newRow(*this, pit, pos, is_rtl));

			// the width available for the row.
			width = max_width_ - rows.back().right_margin;
		}

		// The stopping condition is here because we may need a new
		// empty row at the end.
		if (fcit == end)
			break;

		// Next element to consider is either the top of the temporary
		// pile, or the place when we were in main row
		Row::Element elt = *fcit;
		Row::Elements tail;
		Row & rb = rows.back();

		parPos.pos() = elt.pos;
		switch(elt.type) {
		case Row::INSETBEGIN:
			LATTEST(parPos.paragraph().getInset(elt.pos) == elt.inset);
			LATTEST(elt.inset != nullptr);
			parPos.push_back(CursorSlice(*const_cast<Inset *>(elt.inset)));
			break;
		case Row::INSETEND:
			LATTEST(parPos.depth() > 1);
			LATTEST(&parPos.inset() == elt.inset);
			parPos.pop_back();
			break;
		case Row::INSETROW:
			// should never happen
			LATTEST(false);
			break;
		case Row::INSET: {
			// Enter peek mode: go forward without changing the data
			fcit.peek_mode(true);
			int xtra = 0;
			while (!(fcit == end)) {
				bool nobreak = fcit->row_flags & NoBreakAfter;
				++fcit;
				if (fcit == end)
					break;
				nobreak |= fcit->row_flags & NoBreakBefore;
				if (!nobreak)
					break;
				xtra += fcit->dim.wid;
			}
			// Leave peek mode and restor iterator to where it was
			fcit.peek_mode(false);
			int const w = max_width_ - leftMargin(pit, elt.pos)
				- rightMargin(pit) - xtra;
			int const extrawidth = redoInset(elt, bv_, parPos, w);
			// For now only hull inset sets this, and it is alone on its row
			if (elt.dim.wid < max_width_ || tight_)
				rb.dim().wid += extrawidth;
			break;
		}
		case Row::MARGINSPACE:
			elt.dim.wid = max(elt.dim.wid, leftMargin(pit) - rb.width());
			break;
		case Row::STRING:
		case Row::VIRTUAL:
		case Row::PREEDIT:
		case Row::SPACE:
			elt.splitAt(width - rows.back().width(), next_width, Row::FIT, tail);
		}

		rb.push_back(elt);
		rb.finalizeLast();
		if (rb.width() > width) {
			// Keep the tail for later; this ought to be rare, but play safe.
			if (!tail.empty())
				fcit.put(tail);
			// if the row is too large, try to cut at last separator.
			tail = rb.shortenIfNeeded(width, next_width);
		}

		// Go to next element
		++fcit;

		// update parPos to cancel effet of INSETBEGIN/END
		for (auto rit = tail.rbegin() ; rit != tail.rend() ; ++rit) {
			if (rit->type == Row::INSETEND) {
				LATTEST(rit->inset != nullptr);
				parPos.push_back(CursorSlice(*const_cast<Inset *>(rit->inset)));
			} if (rit->type == Row::INSETBEGIN) {
				LATTEST(parPos.depth() > 1);
				LATTEST(rit->inset == &parPos.top().inset());
				parPos.pop_back();
			}
		}
		// Handle later the elements returned by splitAt or shortenIfNeeded.
		fcit.put(tail);
	}

	if (!rows.empty()) {
		// Last row in paragraph is flushed
		rows.back().flushed(true);
		cleanupRow(rows.back(), true);
		// Set first and last row
		rows.front().first(true);
		rows.back().last(true);
	}

	// Set start_boundary to be equal to the previous row's end boundary
	// Set change bar on rows that need it
	bool sb = false;
	for (auto & row : rows) {
		row.start_boundary(sb);
		sb = row.end_boundary();
		row.checkChangeBar();
	}

	return rows;
}


int TextMetrics::parTopSpacing(pit_type const pit) const
{
	Paragraph const & par = text_->getPar(pit);
	Layout const & layout = par.layout();

	int asc = 0;
	ParagraphList const & pars = text_->paragraphs();
	double const dh = defaultRowHeight();

	BufferParams const & bparams = bv_->buffer().params();
	Inset const & inset = text_->inset();
	// some parskips VERY EASY IMPLEMENTATION
	if (bparams.paragraph_separation == BufferParams::ParagraphSkipSeparation
		&& !inset.getLayout().parbreakIsNewline()
		&& !par.layout().parbreak_is_newline
		&& pit > 0
		&& ((layout.isParagraph() && par.getDepth() == 0)
		    || (pars[pit - 1].layout().isParagraph()
		        && pars[pit - 1].getDepth() == 0))) {
		asc += bparams.getDefSkip().inPixels(*bv_);
	}
	// extra row height for start of appendix and matters
	if (par.params().startOfAppendix() || !par.params().startOfMatter().empty())
		asc += int(3 * dh);

	// special code for the top label
	if (layout.labelIsAbove()
	    && (!layout.isParagraphGroup() || text_->isFirstInSequence(pit))
	    && !par.labelString().empty()
		&& (layout.toclevel != 0 || par.params().mainMatter())) {
		FontInfo labelfont = text_->labelFont(par);
		FontMetrics const & lfm = theFontMetrics(labelfont);
		asc += int(lfm.maxHeight() * layout.spacing.getValue()
		                           * text_->spacing(par)
		           + (layout.topsep + layout.labelbottomsep) * dh);
	}

	// Add the layout spaces, for example before and after
	// a section, or between the items of a itemize or enumerate
	// environment.

	pit_type prev = text_->depthHook(pit, par.getDepth());
	Paragraph const & prevpar = pars[prev];
	double layoutasc = 0;
	if (prev != pit
	    && prevpar.layout() == layout
	    && prevpar.getDepth() == par.getDepth()
	    && prevpar.getLabelWidthString() == par.getLabelWidthString()) {
		layoutasc = layout.itemsep * dh;
	} else if (pit != 0 && layout.topsep > 0)
		// combine the separation between different layouts (with same depth)
		layoutasc = max(0.0,
			prevpar.getDepth() != par.getDepth() ? layout.topsep
			: layout.topsep - prevpar.layout().bottomsep) * dh;

	asc += int(layoutasc * 2 / (2 + pars[pit].getDepth()));

	prev = text_->outerHook(pit);
	if (prev != pit_type(pars.size())) {
		asc += int(pars[prev].layout().parsep * dh);
	} else if (pit != 0) {
		Paragraph const & prevpar2 = pars[pit - 1];
		if (prevpar2.getDepth() != 0 || prevpar2.layout() == layout)
			asc += int(layout.parsep * dh);
	}

	return asc;
}


int TextMetrics::parBottomSpacing(pit_type const pit) const
{
	double layoutdesc = 0;
	ParagraphList const & pars = text_->paragraphs();
	double const dh = defaultRowHeight();

	// add the layout spaces, for example before and after
	// a section, or between the items of a itemize or enumerate
	// environment
	pit_type nextpit = pit + 1;
	if (nextpit != pit_type(pars.size())) {
		pit_type cpit = pit;

		if (pars[cpit].getDepth() > pars[nextpit].getDepth()) {
			double usual = pars[cpit].layout().bottomsep * dh;
			double unusual = 0;
			cpit = text_->depthHook(cpit, pars[nextpit].getDepth());
			if (pars[cpit].layout() != pars[nextpit].layout()
				|| pars[nextpit].getLabelWidthString() != pars[cpit].getLabelWidthString())
				unusual = pars[cpit].layout().bottomsep * dh;
			layoutdesc = max(unusual, usual);
		} else if (pars[cpit].getDepth() == pars[nextpit].getDepth()) {
			if (pars[cpit].layout() != pars[nextpit].layout()
				|| pars[nextpit].getLabelWidthString() != pars[cpit].getLabelWidthString())
				layoutdesc = int(pars[cpit].layout().bottomsep * dh);
		}
	}

	return int(layoutdesc * 2 / (2 + pars[pit].getDepth()));
}


// x is an absolute screen coord
// returns the column near the specified x-coordinate of the row
// x is set to the real beginning of this column
pair<pos_type, bool> TextMetrics::getPosNearX(Row const & row, int & x) const
{
	//LYXERR0("getPosNearX(" << x << ") row=" << row);
	/// For the main Text, it is possible that this pit is not
	/// yet in the CoordCache when moving cursor up.
	/// x Paragraph coordinate is always 0 for main text anyway.

	// Adapt to cursor row scroll offset if applicable.
	int const offset = bv_->horizScrollOffset(text_, row.pit(), row.pos())
		+ (row.pos() > 0 ? offset_ : 0);

	x += offset - origin_.x;
	auto [pos, boundary] = row.x2pos(x);
	x -= offset - origin_.x;

	//LYXERR0("getPosNearX ==> pos=" << pos << ", boundary=" << boundary);
	return make_pair(pos, boundary);
}


// y is screen coordinate
pit_type TextMetrics::getPitNearY(int y, bool strict)
{
	LASSERT(!text_->paragraphs().empty(), return -1);
	LASSERT(!par_metrics_.empty(), return -1);

	// look for highest numbered paragraph with y coordinate less than given y
	pit_type pit = -1;
	ParMetricsCache::const_iterator it = par_metrics_.begin();
	ParMetricsCache::const_iterator et = par_metrics_.end();
	ParMetricsCache::const_iterator last = et;
	--last;

	if (y < it->second.top()) {
		// We are looking for a position that is before the first paragraph in
		// the cache (which is in principle off-screen, that is before the
		// visible part).
		if (it->first == 0)
			// We are already at the first paragraph in the inset.
			return strict ? -1 : 0;
		// OK, this is the paragraph we are looking for.
		pit = it->first - 1;
		newParMetricsUp();
		return pit;
	}

	if (y >= par_metrics_[last->first].bottom()) {
		// We are looking for a position that is after the last paragraph in
		// the cache (which is in principle off-screen, that is after the
		// visible part).
		pit = last->first + 1;
		if (pit == int(text_->paragraphs().size()))
			//  We are already at the last paragraph in the inset.
			return strict ? -1 : last->first;
		// OK, this is the paragraph we are looking for.
		newParMetricsDown();
		return pit;
	}

	for (; it != et; ++it) {
		if (it->first >= pit && it->second.top() <= y)
			pit = it->first;
	}

	return pit;
}


Row const * TextMetrics::getRowNearY(int y, bool strict)
{
	pit_type const pit = getPitNearY(y, strict);
	if (pit == -1)
		return nullptr;
	ParagraphMetrics const & pm = par_metrics_[pit];

	int yy = pm.top();
	LBUFERR(!pm.rows().empty());
	Rows::const_iterator rit = pm.rows().begin();
	Rows::const_iterator rlast = pm.rows().end();
	--rlast;
	for (; rit != rlast; yy += rit->height(), ++rit)
		if (yy + rit->height() > y)
			break;

	return &(*rit);
}


// x,y are absolute screen coordinates
// sets cursor recursively descending into nested editable insets
Inset * TextMetrics::editXY(Cursor & cur, int x, int y)
{
	Row const * row = getRowNearY(y);
	LASSERT(row != nullptr, return nullptr);
	cur.pit() = row->pit();

	// Do we cover an inset?
	Row::Element const * e = checkInsetHit(*row, x);

	if (!e) {
		// No inset, set position in the text
		auto [pos, bound] = getPosNearX(*row, x);
		cur.pos() = pos;
		cur.boundary(bound);
		cur.setCurrentFont();
		cur.setTargetX(x);
		return 0;
	}

	Inset * inset = const_cast<Inset *>(e->inset);
	//lyxerr << "inset " << inset << " hit at x: " << x << " y: " << y << endl;

	// Set position in front of inset
	cur.pos() = e->pos;
	cur.boundary(false);
	cur.setTargetX(x);

	// Try to descend recursively inside the inset.
	Inset * edited = inset->editXY(cur, x, y);
	// FIXME: it is not clear that the test on position is needed
	// Remove it if/when semantics of editXY is clarified
	if (cur.text() == text_ && cur.pos() == e->pos) {
		// non-editable inset, set cursor after the inset if x is
		// nearer to that position (bug 9628)
		// No inset, set position in the text
		auto [pos, bound] = getPosNearX(*row, x);
		cur.pos() = pos;
		cur.boundary(bound);
		cur.setCurrentFont();
		cur.setTargetX(x);
	}

	if (cur.top().text() == text_)
		cur.setCurrentFont();
	return edited;
}


void TextMetrics::setCursorFromCoordinates(Cursor & cur, int x, int y)
{
	LASSERT(text_ == cur.text(), return);

	Row const * row = getRowNearY(y);
	LASSERT(row != nullptr, return);
	auto [pos, bound] = getPosNearX(*row, x);
	cur.text()->setCursor(cur, row->pit(), pos, true, bound);
	// remember new position.
	cur.setTargetX();
}


// takes a row and x screen coordinate
Row::Element const * TextMetrics::checkInsetHit(Row const & row, int x) const
{
	// Adapt to cursor row scroll offset if applicable.
	int const scrolloffset = bv_->horizScrollOffset(text_, row.pit(), row.pos());
	x += scrolloffset - origin_.x;
	if (row.pos() > 0)
		x += offset_;

	int xx = row.left_margin;
	for (auto const & e : row) {
		if (xx > x)
			break;
		if (xx + e.full_width() > x)
			return (e.inset != nullptr) ? &e : nullptr;
		xx += static_cast<int>(e.full_width());
	}

	return nullptr;
}


//takes screen x,y coordinates
Inset * TextMetrics::checkInsetHit(int x, int y)
{
	Row const * row = getRowNearY(y, true);
	if (row == nullptr)
		return nullptr;
	Row::Element const * e = checkInsetHit(*row, x);

	return e ? const_cast<Inset *>(e->inset) : nullptr;
}


int TextMetrics::cursorX(CursorSlice const & sl, bool boundary) const
{
	LASSERT(sl.text() == text_, return 0);

	ParagraphMetrics const & pm = par_metrics_[sl.pit()];
	auto [index, p] = pm.getRowIndexAndPoint(sl.pos(), boundary);
	if (text_->inset().isFlowing(*bv_) && index > 0)
			p.x -= offset_;
	return p.x;
}


int TextMetrics::cursorY(CursorSlice const & sl, bool boundary) const
{
	LASSERT(sl.text() == text_, return 0);

	ParagraphMetrics const & pm = par_metrics_[sl.pit()];
	int y = pm.getRowIndexAndPoint(sl.pos(), boundary).second.y;

	y -= parMetrics(0).ascent();

	for (pit_type pit = 0; pit < sl.pit(); ++pit)
		y += parMetrics(pit).height();

	return y;
}


// the cursor set functions have a special mechanism. When they
// realize you left an empty paragraph, they will delete it.

bool TextMetrics::cursorHome(Cursor & cur)
{
	LASSERT(text_ == cur.text(), return false);
	ParagraphMetrics const & pm = par_metrics_[cur.pit()];
	Row const & row = pm.getRow(cur.pos(),cur.boundary());
	return cur.text()->setCursor(cur, cur.pit(), row.pos());
}


bool TextMetrics::cursorEnd(Cursor & cur)
{
	LASSERT(text_ == cur.text(), return false);
	// if not on the last row of the par, put the cursor before
	// the final space exept if I have a spanning inset or one string
	// is so long that we force a break.
	pos_type end = cur.textRow().endpos();
	if (end == 0)
		// empty text, end-1 is no valid position
		return false;
	bool boundary = false;
	if (end != cur.lastpos()) {
		if (!cur.paragraph().isLineSeparator(end-1)
		    && !cur.paragraph().isNewline(end-1)
		    && !cur.paragraph().isEnvSeparator(end-1))
			boundary = true;
		else
			--end;
	} else if (cur.paragraph().isEnvSeparator(end-1))
		--end;
	return cur.text()->setCursor(cur, cur.pit(), end, true, boundary);
}


void TextMetrics::deleteLineForward(Cursor & cur)
{
	LASSERT(text_ == cur.text(), return);
	if (cur.lastpos() == 0) {
		// Paragraph is empty, so we just go forward
		cur.text()->cursorForward(cur);
	} else {
		cur.resetAnchor();
		cur.selection(true); // to avoid deletion
		cursorEnd(cur);
		cur.setSelection();
		// What is this test for ??? (JMarc)
		if (!cur.selection())
			cur.text()->deleteWordForward(cur);
		else
			cap::cutSelection(cur, false);
		cur.checkBufferStructure();
	}
}


int TextMetrics::leftMargin(pit_type pit) const
{
	// FIXME: what is the semantics? It depends on whether the
	// paragraph is empty!
	return leftMargin(pit, text_->paragraphs()[pit].size());
}


int TextMetrics::leftMargin(pit_type const pit, pos_type const pos, bool ignore_contents) const
{
	ParagraphList const & pars = text_->paragraphs();

	LASSERT(pit >= 0, return 0);
	LASSERT(pit < int(pars.size()), return 0);
	Paragraph const & par = pars[pit];
	LASSERT(pos >= 0, return 0);
	// We do not really care whether pos > par.size(), since we do not
	// access the data. It can be actually useful, when querying the
	// margin without indentation (see leftMargin(pit_type).

	Buffer const & buffer = bv_->buffer();
	//lyxerr << "TextMetrics::leftMargin: pit: " << pit << " pos: " << pos << endl;
	DocumentClass const & tclass = buffer.params().documentClass();
	Layout const & layout = par.layout();
	FontMetrics const & bfm = theFontMetrics(buffer.params().getFont());

	docstring parindent = layout.parindent;

	int l_margin = 0;

	if (text_->isMainText()) {
		l_margin += bv_->leftMargin();
		l_margin += bfm.signedWidth(tclass.leftmargin());
	}

	int depth = par.getDepth();
	if (depth != 0) {
		// find the next level paragraph
		pit_type newpar = text_->outerHook(pit);
		if (newpar != pit_type(pars.size())) {
			if (pars[newpar].layout().isEnvironment()) {
				int nestmargin = depth * nestMargin();
				if (text_->isMainText())
					nestmargin += changebarMargin();
				l_margin = max(leftMargin(newpar), nestmargin);
				// Remove the parindent that has been added
				// if the paragraph was empty.
				if (pars[newpar].empty() &&
				    buffer.params().paragraph_separation ==
				    BufferParams::ParagraphIndentSeparation) {
					docstring pi = pars[newpar].layout().parindent;
					l_margin -= bfm.signedWidth(pi);
				}
			}
			if (tclass.isDefaultLayout(par.layout())
			    || tclass.isPlainLayout(par.layout())) {
				if (pars[newpar].params().noindent())
					parindent.erase();
				else
					parindent = pars[newpar].layout().parindent;
			}
		}
	}

	// Check for reasons to remove indentation.
	// First, at document level.
	if (buffer.params().paragraph_separation ==
			BufferParams::ParagraphSkipSeparation)
		parindent.erase();
	// This happens after sections or environments in standard classes.
	// We have to check the previous layout at same depth.
	else if (pit > 0 && pars[pit - 1].getDepth() >= par.getDepth()) {
		pit_type prev = text_->depthHook(pit, par.getDepth());
		if (par.layout() == pars[prev].layout()) {
			if (prev != pit - 1
			    && pars[pit - 1].layout().nextnoindent)
				parindent.erase();
		} else if (pars[prev].layout().nextnoindent)
			parindent.erase();
	}
	// The previous paragraph may have ended with a separator inset.
	if (pit > 0) {
		Paragraph const & ppar = pars[pit - 1];
		if (ppar.size() > 0) {
			auto * in = dynamic_cast<InsetSeparator const *>(ppar.getInset(ppar.size() - 1));
			if (in != nullptr && in->nextnoindent())
				parindent.erase();
		}
	}

	FontInfo const labelfont = text_->labelFont(par);
	FontMetrics const & lfm = theFontMetrics(labelfont);

	switch (layout.margintype) {
	case MARGIN_DYNAMIC:
		if (!layout.leftmargin.empty()) {
			l_margin += bfm.signedWidth(layout.leftmargin);
		}
		if (!par.labelString().empty()) {
			l_margin += lfm.signedWidth(layout.labelindent);
			l_margin += lfm.width(par.labelString());
			l_margin += lfm.width(layout.labelsep);
		}
		break;

	case MARGIN_MANUAL: {
		l_margin += lfm.signedWidth(layout.labelindent);
		// The width of an empty par, even with manual label, should be 0
		if (!par.empty() && pos >= par.beginOfBody()) {
			if (!par.getLabelWidthString().empty()) {
				docstring labstr = par.getLabelWidthString();
				l_margin += lfm.width(labstr);
				l_margin += lfm.width(layout.labelsep);
			}
		}
		break;
	}

	case MARGIN_STATIC: {
		l_margin += bfm.signedWidth(layout.leftmargin) * 4
		             / (par.getDepth() + 4);
		break;
	}

	case MARGIN_FIRST_DYNAMIC:
		if (layout.labeltype == LABEL_MANUAL) {
			// if we are at position 0, we are never in the body
			if (pos > 0 && pos >= par.beginOfBody())
				l_margin += lfm.signedWidth(layout.leftmargin);
			else
				l_margin += lfm.signedWidth(layout.labelindent);
		} else if (pos != 0
			   // Special case to fix problems with
			   // theorems (JMarc)
			   || (layout.labeltype == LABEL_STATIC
			       && layout.latextype == LATEX_ENVIRONMENT
			       && !text_->isFirstInSequence(pit))) {
			l_margin += lfm.signedWidth(layout.leftmargin);
		} else if (!layout.labelIsAbove()) {
			l_margin += lfm.signedWidth(layout.labelindent);
			l_margin += lfm.width(layout.labelsep);
			l_margin += lfm.width(par.labelString());
		}
		break;

	case MARGIN_RIGHT_ADDRESS_BOX:
		// This is handled globally in redoParagraph().
		break;
	}

	if (!par.params().leftIndent().zero())
		l_margin += par.params().leftIndent().inPixels(max_width_, lfm.em());

	LyXAlignment align = par.getAlign(bv_->buffer().params());

	// set the correct parindent
	if (pos == 0
	    && (layout.labeltype == LABEL_NO_LABEL
	        || layout.labeltype == LABEL_ABOVE
	        || layout.labeltype == LABEL_CENTERED
	        || (layout.labeltype == LABEL_STATIC
	            && layout.latextype == LATEX_ENVIRONMENT
	            && !text_->isFirstInSequence(pit)))
	    && (align == LYX_ALIGN_BLOCK || align == LYX_ALIGN_LEFT)
	    && !par.params().noindent()
	    // in some insets, paragraphs are never indented
	    && !text_->inset().neverIndent()
	    // display style insets do not need indentation
	    && !(!ignore_contents
	         && !par.empty()
	         && par.isInset(0)
	         && (par.getInset(0)->rowFlags() & Display) == Display)
	    && (!(tclass.isDefaultLayout(par.layout())
	        || tclass.isPlainLayout(par.layout()))
	        || buffer.params().paragraph_separation
				== BufferParams::ParagraphIndentSeparation)) {
		/* use the parindent of the layout when the default
		 * indentation is used otherwise use the indentation set in
		 * the document settings
		 */
		if (buffer.params().getParIndent().empty())
			l_margin += bfm.signedWidth(parindent);
		else
			l_margin += buffer.params().getParIndent().inPixels(max_width_, bfm.em());
	}

	return l_margin;
}


void TextMetrics::draw(PainterInfo & pi, int x, int y) const
{
	if (par_metrics_.empty())
		return;

	origin_.x = x;
	origin_.y = y;

	y -= par_metrics_.begin()->second.ascent();
	for (auto & pm_pair : par_metrics_) {
		pit_type const pit = pm_pair.first;
		ParagraphMetrics & pm = pm_pair.second;
		y += pm.ascent();
		// Save the paragraph position in the cache.
		setPositionRecursive(pm, y);
		drawParagraph(pi, pit, x, y);
		y += pm.descent();
	}
}


void TextMetrics::setSelectionAndMargins(pit_type const pit) const
{
	ParagraphMetrics const & pm = par_metrics_[pit];
	if (pm.rows().empty())
		return;
	Cursor const & cur = bv_->cursor();
	DocIterator sel_beg = cur.selectionBegin();
	DocIterator sel_end = cur.selectionEnd();
	bool selection = cur.selection()
		// This is our text.
		&& cur.text() == text_
		// if the anchor is outside, this is not our selection
		&& cur.normalAnchor().text() == text_
		&& pit >= sel_beg.pit() && pit <= sel_end.pit();

	// We store the begin and end pos of the selection relative to this par
	DocIterator sel_beg_par = cur.selectionBegin();
	DocIterator sel_end_par = cur.selectionEnd();

	// We care only about visible selection.
	if (selection) {
		if (pit != sel_beg.pit()) {
			sel_beg_par.pit() = pit;
			sel_beg_par.pos() = 0;
		}
		if (pit != sel_end.pit()) {
			sel_end_par.pit() = pit;
			sel_end_par.pos() = sel_end_par.lastpos();
		}
	}

	for (Row const & row : pm.rows()) {
		if (selection)
			row.setSelectionAndMargins(sel_beg_par, sel_end_par);
		else
			row.clearSelectionAndMargins();

		// The row knows nothing about the paragraph, so we have to check
		// whether this row is the first or last and update the margins.
		if (row.selection()) {
			if (row.sel_beg == 0)
				row.change(row.begin_margin_sel, sel_beg.pit() < pit);
			if (row.sel_end == sel_end_par.lastpos())
				row.change(row.end_margin_sel, sel_end.pit() > pit);
		}
	}
}


void TextMetrics::spellCheckRows(PainterInfo & pi, pit_type const pit) const
{
	// FIXME: it is absurd to call spellCheck so many times
	// (fortunately there is a protection agains multiple consecutive
	// checks).
	ParagraphMetrics const & pm = par_metrics_[pit];
	for (Row const & row : pm.rows())
		if (row.changed() && pi.do_spellcheck && lyxrc.spellcheck_continuously)
			text_->getPar(pit).spellCheck();
}


void TextMetrics::drawParagraph(PainterInfo & pi, pit_type const pit, int const x, int y) const
{
	ParagraphMetrics const & pm = par_metrics_[pit];
	size_t const nrows = pm.rows().size();
	if (pm.rows().empty())
		return;
	int const wh = bv_->workHeight();
	// Remember left and right margin for drawing math numbers
	Changer changeleft, changeright;
	if (text_->isRTL(pit)) {
		changeleft = changeVar(pi.leftx, x + rightMargin(pit));
		changeright = changeVar(pi.rightx, x + width() - leftMargin(pit));
	} else {
		changeleft = changeVar(pi.leftx, x + leftMargin(pit));
		changeright = changeVar(pi.rightx, x + width() - rightMargin(pit));
	}

	// Use fast lane in nodraw stage.
	if (pi.pain.isNull()) {
		for (size_t i = 0; i != nrows; ++i) {

			Row const & row = pm.rows()[i];
			// Adapt to cursor row scroll offset if applicable.
			int row_x = x - bv_->horizScrollOffset(text_, pit, row.pos());
			// Adapt to flowing inset first row offset if relevant
			if (i > 0)
				row_x -= offset_;
			else
				y += row.ascent();

			// It is not needed to draw on screen if we are not inside
			bool const inside = (y + row.descent() >= 0 && y - row.ascent() < wh);
			if (inside) {
				RowPainter rp(pi, *text_, row, row_x, y);
				rp.paintOnlyInsets();
			}
			y += row.descent();
		}
		return;
	}

	// flowing insets are drawn as part of the owning text.
	LASSERT(!text_->inset().isFlowing(*bv_), return);

	setSelectionAndMargins(pit);
	// Take this opportunity to spellcheck the row contents.
	spellCheckRows(pi, pit);

	BookmarksSection::BookmarkPosList bpl =
		theSession().bookmarks().bookmarksInPar(bv_->buffer().fileName(), pm.id());

	for (Row const & row : pm.rows()) {
		// Adapt to cursor row scroll offset if applicable.
		int row_x = x - bv_->horizScrollOffset(text_, pit, row.pos());
		if (!row.first())
			y += row.ascent();

		// It is not needed to draw on screen if we are not inside.
		bool const inside = (y + row.descent() >= 0
			&& y - row.ascent() < wh);
		if (!inside) {
			// Inset positions have already been set in nodraw stage.
			y += row.descent();
			continue;
		}

		RowPainter rp(pi, *text_, row, row_x, y);

		// Don't paint the row if a full repaint has not been requested
		// and if it has not changed.
		if (!pi.full_repaint && !row.changed()) {
			// Paint only the insets if the text itself is
			// unchanged.
			rp.paintOnlyInsets();
			rp.paintTooLargeMarks(
				row_x + row.left_x() < bv_->leftMargin(),
				row_x + row.right_x() > bv_->workWidth() - bv_->rightMargin());
			row.changed(false);
			y += row.descent();
			continue;
		}

		// Clear background of this row if paragraph background was not
		// already cleared because of a full repaint.
		if (!pi.full_repaint && row.changed()) {
			LYXERR(Debug::PAINTING, "Clear rect@("
			       << x << ", " << y - row.ascent() << ")="
			       << width() << " x " << row.height());
			pi.pain.fillRectangle(x, y - row.ascent(),
			                      width(), row.height(), pi.background_color);
		}

		// Instrumentation for testing row cache (see also 12 lines lower):
		if (lyxerr.debugging(Debug::PAINTING)
		    && (row.selection() || pi.full_repaint || row.changed())) {
			string const foreword = text_->isMainText() ? "main  text redraw "
				: "inset text redraw ";
			LYXERR0(foreword << "@(" << row_x << "," << y << ") " << "pit=" << pit
					<< " row=" << &row - &pm.rows().front()
			        << (row.selection() ? " row_selection": "")
			        << (pi.full_repaint ? " full_repaint" : "")
			        << (row.changed() ? " row.changed" : ""));
		}

		// Backup full_repaint status and force full repaint
		// for inner insets as the Row has been cleared out.
		bool tmp = pi.full_repaint;
		pi.full_repaint = true;

		rp.paintSelection();
		rp.paintAppendix();
		rp.paintDepthBar();
		if (row.needsChangeBar())
			rp.paintChangeBar();
		if (row.first())
			rp.paintFirst();
		if (row.last())
			rp.paintLast();
		rp.paintAllElements();
		rp.paintTooLargeMarks(
			row_x + row.left_x() < bv_->leftMargin(),
			row_x + row.right_x() > bv_->workWidth() - bv_->rightMargin());
		// indicate bookmarks presence in margin
		if (lyxrc.bookmarks_visibility == LyXRC::BMK_MARGIN)
			for (auto const & bp_p : bpl)
				if (bp_p.second >= row.pos() && bp_p.second < row.endpos())
					rp.paintBookmark(bp_p.first);

		//pi.pain.line(bv_->workWidth() - bv_->rightMargin(), y - row.ascent(), bv_->workWidth() - bv_->rightMargin(), y + row.descent(), Color_red);
		//pi.pain.line(row.left_margin, y - row.ascent(), row.left_margin, y + row.descent(), Color_red);
		y += row.descent();

#if 0
		// This debug code shows on screen which rows are repainted.
		// FIXME: since the updates related to caret blinking restrict
		// the painter to a small rectangle, the numbers are not
		// updated when this happens. Change the code in
		// GuiWorkArea::Private::show/hideCaret if this is important.
		static int count = 0;
		++count;
		FontInfo fi(sane_font);
		fi.setSize(TINY_SIZE);
		fi.setColor(Color_red);
		pi.pain.text(row_x, y, convert<docstring>(count), fi);
#endif

		// Restore full_repaint status.
		pi.full_repaint = tmp;

		row.changed(false);
	}
	//LYXERR(Debug::PAINTING, ".");
}


void TextMetrics::completionPosAndDim(Cursor const & cur, int & x, int & y,
	Dimension & dim) const
{
	DocIterator from = cur.bv().cursor();
	DocIterator to = from;
	text_->getWord(from.top(), to.top(), PREVIOUS_WORD);

	// The vertical dimension of the word
	Font const font = displayFont(cur.pit(), from.pos());
	FontMetrics const & fm = theFontMetrics(font);
	// the +1's below are related to the extra pixels added in setRowHeight
	dim.asc = fm.maxAscent() + 1;
	dim.des = fm.maxDescent() + 1;

	// get position on screen of the word start and end
	//FIXME: Is it necessary to explicitly set this to false?
	from.boundary(false);
	Point lxy = cur.bv().getPos(from);
	Point rxy = cur.bv().getPos(to);
	dim.wid = abs(rxy.x - lxy.x);

	// calculate position of word
	y = lxy.y;
	x = min(rxy.x, lxy.x);

	//lyxerr << "wid=" << dim.width() << " x=" << x << " y=" << y << " lxy.x=" << lxy.x << " rxy.x=" << rxy.x << " word=" << word << std::endl;
	//lyxerr << " wordstart=" << wordStart << " bvcur=" << bvcur << " cur=" << cur << std::endl;
}

} // namespace lyx
