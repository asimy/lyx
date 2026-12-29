/**
 * \file GuiInputMethod.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Koji Yokota
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>
#include <algorithm>
#include <array>

#include "GuiInputMethod.h"

#include "ColorCache.h"
#include "GuiApplication.h"
#include "GuiCompleter.h"
#include "GuiFontLoader.h"
#include "GuiWorkArea.h"

#include "Buffer.h"
#include "BufferView.h"
#include "CaretGeometry.h"
#include "Cursor.h"
#include "CutAndPaste.h"
#include "KeyMap.h"
#include "Language.h"
#include "LyX.h"
#include "LyXRC.h"
#include "Row.h"
#include "Text.h"
#include "TextMetrics.h"

#include "support/debug.h"
#include "support/lassert.h"
#include "support/qstring_helpers.h"

using namespace std;

namespace lyx {

namespace frontend {

struct GuiInputMethod::Private
{
	BufferView * buffer_view_;
	GuiWorkArea * work_area_;
	/// the current preedit text of the input method
	docstring preedit_str_ = from_utf8("");
	/// the non-virtual cursor the position of which is the starting point of
	/// the preedits
	Cursor * cur_;
	/// if undergoing preedit input is overriding a selection
	bool has_selection_ = false;

	QInputMethod * sys_im_ = guiApp->inputMethod();
	QLocale locale_;
	/// if language should not use preedit in the math mode
	bool im_off_in_math_ = false;

	ColorCache & color_cache_ = guiApp->colorCache();
	QColor font_color_;
	QBrush font_brush_;

	ParagraphMetrics * pm_ptr_ = nullptr;

	PreeditStyle style_;
	std::vector<PreeditSegment> seg_turnout_;

	InputMethodState im_state_;

	Rows::iterator rows_;
	size_type rows_size_;

	/// position of the cursor
	pos_type cur_pos_ = 0;
	/// the index of the cursor row
	pos_type cur_row_idx_;
	/// the row index of the end of preedit
	pos_type preedit_end_row_idx_;
	/// position of the caret within the paragraph
	pos_type caret_pos_;
	/// position of the caret within the preedit string
	pos_type caret_rel_pos_;
	/// the row index and pos of the caret
	PreeditElement caret_row_;
	/// caret index and pos in preedit elements
	PreeditElement caret_elem_;

	pos_type anchor_pos_ = 0;
	pos_type abs_pos_;

	std::vector<Point> elems_coords_;

	bool real_boundary_    = false;
	bool virtual_boundary_ = false;
	bool initial_tf_entry_ = false;

	Point init_point_;
	Dimension cur_dim_;
};


GuiInputMethod::GuiInputMethod(GuiWorkArea *parent)
	: QObject(parent), d(new Private)
{
	d->work_area_ = parent;
	d->buffer_view_ = &d->work_area_->bufferView();
	d->cur_ = &d->buffer_view_->cursor();

	LYXERR(Debug::KEY, "GuiInputMethod: Address of parent: " << parent);
	LYXERR(Debug::KEY, "GuiInputMethod: Address of buffer_view_: " <<
	       &d->work_area_->bufferView());

	connect(this, &GuiInputMethod::inputMethodStateChanged,
	        d->sys_im_, &QInputMethod::update);
	connect(d->sys_im_, &QInputMethod::localeChanged,
	        this, &GuiInputMethod::onLocaleChanged);
	connect(parent, &GuiWorkArea::bufferViewChanged,
	        this, &GuiInputMethod::onBufferViewChanged);

	// initialize locale status
	onLocaleChanged();
}

GuiInputMethod::~GuiInputMethod()
{
	delete d;
}


void GuiInputMethod::toggleInputMethodAcceptance()
{
	// note that d->cur_->inset() is a cache so it lags from actual key moves
	bool enabled = !((d->im_off_in_math_
			  && d->cur_->inset().currentMode() == Inset::MATH_MODE)
			 || guiApp->isInCommandMode());
	if (enabled != d->im_state_.enabled_) {
		d->im_state_.enabled_= enabled;
		Q_EMIT inputMethodStateChanged(Qt::ImEnabled);
	}
}


void GuiInputMethod::enableInputMethod()
{
	d->im_state_.enabled_= false;
	Q_EMIT inputMethodStateChanged(Qt::ImEnabled);
}


void GuiInputMethod::disableInputMethod()
{
	d->im_state_.enabled_= false;
	Q_EMIT inputMethodStateChanged(Qt::ImEnabled);
}


void GuiInputMethod::onLocaleChanged()
{
	const std::string im_locale_code = fromqstr(d->sys_im_->locale().name());
	const Language * lang = languages.getFromCode(im_locale_code);

	d->im_off_in_math_ = lang != nullptr ? lang->inputMethodOffInMath() : true;
}


#ifdef Q_DEBUG
// this is experimental (2024/10/28)
// don't input methods implement ImHints except for Qt::ImhDigitsOnly yet?
void GuiInputMethod::setHint(Hint hint)
{
	d->work_area_->setInputMethodHints(
	            d->work_area_->inputMethodHints() | (Qt::InputMethodHints)hint);
	Q_EMIT inputMethodStateChanged(Qt::ImHints);
}
#endif // Q_DEBUG

/* *
 * *        Preedit
 * */

void GuiInputMethod::inputMethodEvent(QInputMethodEvent* ev)
{
	// Linux can call this function even when IM is not used
	if (ev->preeditString().isEmpty() && ev->commitString().isEmpty()
	    && !d->has_selection_ && d->im_state_.preediting_ == false)
		return;

	if (!d->buffer_view_->inlineCompletion().empty())
		d->work_area_->completer().hideInline();

	// prepare for dark mode
	Color fg(Color_foreground);
	d->font_color_ = d->color_cache_.get(fg);
	d->font_brush_.setColor(d->font_color_);
	LYXERR(Debug::KEY,
	       "Preedit font color is set to " << d->font_color_.name(QColor::HexArgb));

	d->locale_ = d->sys_im_->locale();
	d->style_.lang_ = d->locale_;

	LYXERR(Debug::KEY,
	       "IM locale: " << d->locale_.bcp47Name() <<
	       " preeditString: " << ev->preeditString() <<
	       " commitString: " << ev->commitString());

	// output the commit string to the text
	if (!ev->commitString().isEmpty()) {
		// take care of commit string assigned to a shortcut
		// e.g. quotation mark on international keyboard
		KeySequence keyseq;
		for (QChar const & ch : ev->commitString()) {
			KeySymbol keysym;
			keysym.init(ch.unicode());
			keyseq.addkey(keysym, NoModifier);
		}
		FuncRequest cmd = theTopLevelKeymap().getBinding(keyseq);

		if (cmd == FuncRequest::noaction || cmd == FuncRequest::unknown
		        || cmd.action() == LFUN_SELF_INSERT)
			// insert the processed text in the document (handles undo)
			cmd = FuncRequest(LFUN_SELF_INSERT,
			                  qstring_to_ucs4(ev->commitString()));

		cmd.setOrigin(FuncRequest::KEYBOARD);
		lyx::dispatch(cmd);
	}

	// if selected
	if (d->cur_->selection() && !ev->preeditString().isEmpty()) {
		d->has_selection_ = true;
		d->cur_->beginUndoGroup();
		d->cur_->recordUndoSelection();
		cap::cutSelection(*d->cur_, false);
		d->cur_->endUndoGroup();
	}

	// if preedit is cancelled
	if (ev->preeditString().isEmpty() && ev->commitString().isEmpty() &&
	        d->has_selection_ && d->im_state_.preediting_ == true) {
		d->cur_->beginUndoGroup();
		d->cur_->undoAction();
		d->cur_->endUndoGroup();
		d->has_selection_ = false;
	}

	d->preedit_str_ = qstring_to_ucs4(ev->preeditString());

	// parse the input method event attributes
	setPreeditStyle(ev->attributes());

	// initialize related position, par, rows and boundaries
	d->cur_row_idx_ = initializePositions(d->cur_);
	// initialize virtual caret to the anchor (real cursor) position
	d->init_point_ =
		initializeCaretCoords(d->cur_row_idx_ + d->real_boundary_,
				      d->real_boundary_ && !d->im_state_.composing_mode_);
	setElemsCoordinates(d->init_point_.x, d->init_point_.y);

	// Push preedit texts into row elements, which can shift the anchor
	// point of the preedit texts in a centered or right-flushed row.
	// Check such a shift immediately below.
	updateMetrics(d->cur_);

	// The preedit string can wrap into rows outside the work area
	scrollToPreedit();

	// if preedit string is not empty, we are still working on it
	d->im_state_.preediting_ = d->preedit_str_.empty() ? false : true;

	if (!d->im_state_.preediting_) {
		d->im_state_.anchor_rect_ = QRectF();
		d->im_state_.cursor_rect_ = QRectF();
	}

	// notify the completion to both im and app itself
	Q_EMIT inputMethodStateChanged(Qt::ImQueryInput);
	Q_EMIT preeditProcessed(ev);
}


void GuiInputMethod::updatePosAndSurroundingText()
{
	if (d->cur_->atEnd()) {
		// Slices are empty:
		// Reset pos caches and quit.
		d->cur_pos_ = 0;
		d->anchor_pos_ = 0;
		return;
	}

	if (d->cur_pos_ == d->cur_->top().pos())
		return;
	else
		d->cur_pos_ = d->cur_->top().pos();

	// We are only interested in the current paragraph
	// (where cur_pos_ is) with the anchor_pos_.
	// Hence:
	// 1.) If they are at document end, the realAnchor()
	// slices are empty, so top() [= back()] would assert.
	// We use the paragraph's last pos.
	if (d->cur_->realAnchor().atEnd())
		d->anchor_pos_ = d->cur_->top().lastpos();
	// 2.) multipar-selection with anchor in later paragraph:
	// Again, we use the current paragraph's last pos.
	else if (d->cur_->top().pit() < d->cur_->realAnchor().pit())
		d->anchor_pos_ = d->cur_->top().lastpos();
	// 3.) multipar-selection with anchor in previous paragraph
	// We use pos 0.
	else if (d->cur_->top().pit() > d->cur_->realAnchor().pit())
		d->anchor_pos_ = 0;
	// 4.) singlepar-selection with anchor in same paragraph
	// Here, finally, we can use the realAnchor().pos()
	else
		d->anchor_pos_ = d->cur_->realAnchor().pos();

	setSurroundingText(*d->cur_);
}

void GuiInputMethod::onBufferViewChanged()
{
	d->buffer_view_ = &d->work_area_->bufferView();
	d->cur_ = &d->buffer_view_->cursor();
}


void GuiInputMethod::setPreeditStyle(
		const QList<QInputMethodEvent::Attribute> & attr)
{
	d->style_.segments_.clear();

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	d->initial_tf_entry_ = true;
#endif

	// brushes to draw each segment
	QBrush brush[4];
	// foreground of focused segment
	brush[0].setColor(guiApp->colorCache().get(Color_preeditfocustext));
	// background of focused segment
	brush[1].setColor(guiApp->colorCache().get(Color_preeditfocus));
	// foreground of other segments
	brush[2].setColor(guiApp->colorCache().get(Color_preedittext));
	// background of other segments
	brush[3].setColor(guiApp->colorCache().get(Color_preeditbg));
	// make pattern solid
	brush[0].setStyle(Qt::SolidPattern);
	brush[1].setStyle(Qt::SolidPattern);
	brush[2].setStyle(Qt::SolidPattern);
	brush[3].setStyle(Qt::SolidPattern);

	// next char position to be set up the preedit style
	pos_type next_seg_pos = 0;
	//
	d->seg_turnout_.clear();

	LYXERR(Debug::KEY, "Start parsing attributes of the preedit");

	// obtain attributes of input method
	for (const QInputMethodEvent::Attribute & it : attr) {
		switch (it.type) {
		case QInputMethodEvent::TextFormat:
			// Explanation on attributes of QInputMethodEvent:
			//     https://doc.qt.io/archives/qt-5.15/qinputmethodevent.html
			//
			// CJK and European languages that use deadkeys use preedit strings.
			// Japanese language tends to use longer preedit strings so that
			// sorting of their text format attributes is generally required.
			// Even though the above documentation does not exclude random
			// arrival of any number of sections in the communication with the
			// input method, there is observed regularity in its arrival and the
			// number of sections used is at most three.
			//
			// Moreover, MacOS has a peculiarity that the text format attribute
			// for the focused section arrives twice, whose behavior is
			// undefined in the above documentation.
			//
			// Typical observed pattern on the completing stage is as follows.
			// Assuming that the second section is a focused one, the order of
			// the attributes is:
			//
			//     Linux       : 2 1   3
			//     MacOS (Qt6) : 2 1 2 3 (the first '2' conveys color info)
			//     MacOS (Qt5) :   1 2 3
			//     Windows     :   1 2 3
			//
			// (The number shows the order of sections.)
			//
			// That is, the first attribute is the focused section and other
			// sections follow in order.
			//
			// Preedit strings on the composing stage consists of only one
			// section on Qt5. However, MacOS on Qt6 appends a void section
			// with length zero whose position is at the end of the string
			// containing information of the same color as the focused section.
			// We will not use this information but need to prepare for this
			// pattern of information arrival.
			//
			// Whereas observed protocol shows a fixed pattern which we are
			// going to utilize, we need prepare for *any* type of information
			// arrival that satisfies the documented protocol.
			next_seg_pos = setTextFormat(it, next_seg_pos, brush);
			break;

		case QInputMethodEvent::Cursor:
			d->caret_rel_pos_ = it.start;
			d->caret_pos_ = getCaretPos(it.start);
			d->style_.caret_visible_ = it.length != 0;

			// colorization of caret is not implemented yet:
			// it will require modification of GuiWorkArea::Private::drawCaret
			// however we haven't encountered use cases in QInputMethodEvent
			d->style_.caret_color_ = it.value.value<QColor>();

			// we only prepare for finding such incoming event
			LYXERR(Debug::KEY,
			       "QInputMethodEvent: virtual cursor position: " <<
			       std::dec << d->caret_pos_ << " caret color: " <<
			       d->style_.caret_color_.name(QColor::HexRgb));
			break;

		// again not implemented yet?
		case QInputMethodEvent::Language:
			d->style_.lang_ = it.value.value<QLocale>();
			LYXERR(Debug::KEY,
			       "QInputMethodEvent::Language: " <<
			       d->style_.lang_.bcp47Name());
			break;

		// this also seems not implemented by any input methods
		case QInputMethodEvent::Ruby:
			d->style_.ruby_ = it.value.value<QString>();
			LYXERR(Debug::KEY,
			       "QInputMethodEvent::Ruby: " << d->style_.ruby_);
			break;

		case QInputMethodEvent::Selection:
			d->anchor_pos_ = it.start;
			d->caret_pos_ = it.start + it.length;
			d->cur_->setSelection(d->cur_->realAnchor(), it.length);
			LYXERR(Debug::KEY,
			       "QInputMethodEvent::Selection start: " << it.start <<
			       " length: " << it.length);
			break;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
		case QInputMethodEvent::MimeData:
			// FIXME this is new in Qt 6.10. Something to implement?
			break;
#endif
		} // end switch
	} // end for

	// Finalize TextFormat: sweep all remaining turnouts
	for (size_type i=0; i< d->seg_turnout_.size(); ++i) {
		d->style_.segments_.push_back(d->seg_turnout_.back());
		d->seg_turnout_.pop_back();
	}
	LASSERT(d->seg_turnout_.empty(), d->seg_turnout_.clear());

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	// set background color for a focused segment
	if (!d->style_.segments_.empty()) {
		QTextCharFormat & focus_char_format =
		        d->style_.segments_[focusedSegmentIndex()].char_format_;
		if (d->style_.segments_.size() > 1) {
			QBrush fgbrush(guiApp->colorCache().get(Color_preeditfocustext));
			QBrush bgbrush(guiApp->colorCache().get(Color_preeditfocus));
			focus_char_format.setForeground(fgbrush);
			focus_char_format.setBackground(bgbrush);
		}
	}
#endif // QT_VERSION < QT_VERSION_CHECK(6, 0, 0)

	d->im_state_.composing_mode_ = d->style_.segments_.size() == 1;

	if (d->im_state_.composing_mode_) {
		if (d->im_off_in_math_ ||
		        d->preedit_str_.empty() || !d->style_.segments_.empty())
			return;
		LYXERR(Debug::KEY, "preedit is in the composing mode");
		QTextCharFormat char_format;
		conformToSurroundingFont(char_format);
		PreeditSegment seg = {0, d->preedit_str_.length(), char_format};
		d->style_.segments_.push_back(seg);
	} else {
		LYXERR(Debug::KEY, "preedit is in the completing mode");
		d->style_.caret_visible_ = false;
	}
}

pos_type GuiInputMethod::setTextFormat(const QInputMethodEvent::Attribute & it,
				       pos_type next_seg_pos, const QBrush brush[])
{
	// get LyX's color setting
	QTextCharFormat char_format = it.value.value<QTextCharFormat>();

	LYXERR(Debug::KEY,
	       "QInputMethodEvent::TextFormat start: " << it.start <<
	       " length: " << it.length <<
	       " underline? " << char_format.font().underline() <<
	       " UnderlineStyle: " << char_format.underlineStyle() <<
	       " fg: " << char_format.foreground().color().name(QColor::HexArgb) <<
	       " bg: " << char_format.background().color().name(QColor::HexArgb));

	//
	// Fit and adjust arrived text formats
	//
	conformToSurroundingFont(char_format);
	// QLocale is used for wrapping words
	char_format.setProperty(QMetaType::QLocale, d->style_.lang_);
#if (! defined(Q_OS_MACOS)) || QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	char_format.setFontUnderline(true);
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	QColor fg, bg;
	QColor im_fg = char_format.foreground().color();
	QColor im_bg = char_format.background().color();
	// if incoming char_format doesn't specify the color (#000000)
	// use transparent white as a base color which is neutral to overlaid color
	if (im_bg == QColorConstants::Black)
		im_bg = QColor(255,255,255,0);

	// overlay theme's color on char_format's base color
	// theme's color is the system color if "Use system colors" is checked
	//
	// NOTE: brush size is assumed to be four
	//       if it is to be changed, change the declaration of array in
	//       setPreeditStyle()
	//       Also, the "if" commented out below doesn't work since
	//       QInputMethodEvent::Cursor doesn't arrive on time on Linux so
	//       d->caret_rel_pos_ can contain old information.
	//
	// if (it.start == d->caret_rel_pos_) {
	//
	if (char_format.background().color() != QColorConstants::Black) {
		fg = qcolorOverlay(brush[0].color(), im_fg);
		bg = qcolorOverlay(brush[1].color(), im_bg);
	} else {
		fg = qcolorOverlay(brush[2].color(), im_fg);
		bg = qcolorOverlay(brush[3].color(), im_bg);
	}
	char_format.setForeground(fg);
	char_format.setBackground(bg);
#else
	// avoid unused-parameter warning.
	(void) brush;
#endif // QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

	// The void "cursor segment" in the composing mode comes with it.start > 0 and
	// it.length == 0, whose info we don't use, so it does not go in if's below
	if (it.start == next_seg_pos && !d->initial_tf_entry_) {
		if (!d->seg_turnout_.empty()) {
			// Merge attributes held in d->seg_turnout_
			pos_type updated_pos =
			        pickNextSegFromTurnout(it.start, it.length, &char_format);
			if (updated_pos == next_seg_pos) {
				// no matching segment in the turnout
				LYXERR(Debug::KEY, "Mixed with turnout and registered: ["
				       << it.start << ", " << it.start + it.length
				       << ") underline? " << char_format.fontUnderline()
				       << " UnderlineStyle: " << char_format.underlineStyle()
				       << " fg: "
				       << char_format.foreground().color().name(QColor::HexArgb)
				       << ") bg color: "
				       << char_format.background().color().name(QColor::HexArgb));
				next_seg_pos = registerSegment(it.start, (size_type)it.length,
				                               char_format);
			} else
				next_seg_pos = updated_pos;
		} else {
			// push the constructed char format together with start and length
			// to the list
			LYXERR(Debug::KEY, "Registered: [" << it.start << ", "
			       << it.start + it.length << ") underline? "
			       << char_format.fontUnderline() << " UnderlineStyle: "
			       << char_format.underlineStyle() << " fg: "
			       << char_format.foreground().color().name(QColor::HexArgb)
			       << " bg: "
			       << char_format.background().color().name(QColor::HexArgb));
			next_seg_pos =
			        registerSegment(it.start, (size_type)it.length, char_format);
		}
	} else if ((it.start > next_seg_pos || d->initial_tf_entry_) && it.length > 0) {
		LYXERR(Debug::KEY, "Pushing to preedit turnout: [" << it.start <<
		       ", " << it.start + it.length << ") underline? "
		       << char_format.fontUnderline() << " UnderlineStyle: "
		       << char_format.underlineStyle() << " fg: "
		       << char_format.foreground().color().name(QColor::HexArgb)
		       << " bg: "
		       << char_format.background().color().name(QColor::HexArgb));
		PreeditSegment turnout = {it.start, (size_type)it.length, char_format};
		d->seg_turnout_.push_back(turnout);
		d->initial_tf_entry_ = false;
	} else // it.length == 0 or it.start < next_seg_pos
		LYXERR(Debug::KEY, "Ignored: [" << it.start <<
		       ", " << it.start + it.length << ") underline? "
		       << char_format.fontUnderline() << " UnderlineStyle: "
		       << char_format.underlineStyle() << " fg: "
		       << char_format.foreground().color().name(QColor::HexArgb)
		       << " bg: "
		       << char_format.background().color().name(QColor::HexArgb));
	return next_seg_pos;
}


pos_type GuiInputMethod::pickNextSegFromTurnout(pos_type next_seg_pos, size_type length,
                                                QTextCharFormat * cf)
{
	auto to_erase = d->seg_turnout_.end();
	std::vector<PreeditSegment> carryover;
	bool is_matched = false;

	LYXERR(Debug::KEY, "Pick from turnout: turn_out size = " <<
	       d->seg_turnout_.size());

	// we prepare "multiple tracks" in d->seg_turnout_,
	// but typically only one is used
	for (auto past_attr = d->seg_turnout_.begin();
	     past_attr != d->seg_turnout_.end(); past_attr++) {

		// UNDOCUMENTED: a segment should not have multiple specifications
		//               according to the QInputMethodEvent documentation (Qt6),
		//               but it's commonly observed and seems a defacto standard
		//
		// * we refrain from calling a sort function since original segments
		//   arrive mostly in order
		//
		// we take into account two patterns of relative segment positions
		// between new incoming [A, B] and already arrived [C, D] (though the
		// latter may not be necessary):
		//
		//     A [---------------------) B       new incoming segment
		//             C [------) D              segment in turnout
		//
		// or
		//
		//     A [--------------) B              new incoming segment
		//       ^     C [----------------) D    segment in turnout
		//       |              |         |
		//       |              [---------)
		//  next_seg_pos             |-> carried over for next incoming segment
		//
		// next_seg_pos steps up to the next segment position (in order) once
		// the corresponding segment arrives.
		// Note that in most of the cases [C, D) indicates a focused segment,
		// which arrives first. The arrival order after that is not guaranteed.
		// Segments that arrive after next_seg_pos has swept that interval will
		// be simply ignored (this pattern is not observed).
		//
		pos_type & A = next_seg_pos;
		pos_type   B = next_seg_pos + length;
		pos_type & C = past_attr->start_;
		pos_type   D = past_attr->start_ + past_attr->length_;
		//
		// note: always A <= C < B if overwraps

		QTextCharFormat & past_cf = past_attr->char_format_;

		// case: segment given in args and past_attr have common elements
		if (A <= C && C < B) {
			PreeditSegment seg;

			// 1. leading unshared elements if exist ( [A, C) )
			if (A < C) {
				seg = {A, (size_type)(C - A), *cf};
				LYXERR(Debug::KEY,
				       "Registered: [" << A << ", " << C << ") underline? "
				       << cf->fontUnderline() << " UnderlineStyle: "
				       << cf->underlineStyle() << " fg: "
				       << cf->foreground().color().name(QColor::HexArgb)
				       << " bg: "
				       << cf->background().color().name(QColor::HexArgb));
				d->style_.segments_.push_back(seg);
			}

			// 2. shared elements ( [C, min(B, D)) )
			size_type seg_len = min(D - C, B - C);
			// note: *cf has changed here
			cf->merge(past_cf);
			seg = {C, seg_len, *cf};
			LYXERR(Debug::KEY,
			       "Merged and registered: [" << C << ", " << C + seg_len
			       << ") underline? " << cf->fontUnderline()
			       << " UnderlineStyle: " << cf->underlineStyle() << " fg: "
			       << cf->foreground().color().name(QColor::HexArgb)
			       << " bg: "
			       << cf->background().color().name(QColor::HexArgb));
			d->style_.segments_.push_back(seg);

			// 3. trailing unshared elements if exist ( [D, B) if D < B )
			if (past_attr->start_ + past_attr->length_ <
			        next_seg_pos + length) {
				seg = {D, (size_type)(B - D), *cf};
				LYXERR(Debug::KEY,
				       "Registered: [" << D << ", " << B << ") underline? "
				       << cf->fontUnderline() << " UnderlineStyle: "
				       << cf->underlineStyle() << ") fg: "
				       << past_cf.foreground().color().name(QColor::HexArgb)
				       << " bg: "
				       << past_cf.background().color().name(QColor::HexArgb));
				d->style_.segments_.push_back(seg);
			}

			// 4. remainder ( [B, D) if D > B )
			// There's no observed case for this yet (2026/6/13)
			if (D > B) {
				carryover.push_back({B, (size_type)(D - B), past_cf});
				LYXERR(Debug::KEY,
				       "Pushing back to turnout: [" << B << ", " << D
				       << ") underline? " << cf->fontUnderline()
				       << " UnderlineStyle: " << cf->underlineStyle() << ") fg: "
				       << past_cf.foreground().color().name(QColor::HexArgb)
				       << " bg: "
				       << past_cf.background().color().name(QColor::HexArgb));
			}

			next_seg_pos += length;
			if (d->seg_turnout_.size() > 1)
				to_erase = past_attr;
			is_matched = true;
			break; // assuming no duplicates in seg_turnout_
		}
	}

	// Clear d->seg_turnout_
	if (is_matched) {
		if (d->seg_turnout_.size() == 1) {
			LYXERR(Debug::KEY, "Removing from preedit turnout: ["
			        << d->seg_turnout_.back().start_ << ", "
			        << d->seg_turnout_.back().start_
			               + d->seg_turnout_.back().length_ << ")");
			d->seg_turnout_.pop_back();
		} else if (to_erase != d->seg_turnout_.end()) {
			LYXERR(Debug::KEY, "Removing from preedit turnout: [" <<
				   to_erase->start_ << ", " << to_erase->start_ + to_erase->length_ << ")");
			d->seg_turnout_.erase(to_erase);
		}
	}
	// Append the remainder to d->seg_turnout_
	d->seg_turnout_.insert(d->seg_turnout_.end(),
	                       carryover.begin(), carryover.end());

	return next_seg_pos;
}


pos_type GuiInputMethod::registerSegment(pos_type start, size_type length,
					 QTextCharFormat char_format)
{
	PreeditSegment seg = {start, length, char_format};
	d->style_.segments_.push_back(seg);
	return start + length;
}


void GuiInputMethod::conformToSurroundingFont(QTextCharFormat & char_format)
{
	// Surrounding font at the cursor position
	d->cur_->setCurrentFont();
	const QFont & surrounding_font =
	        getFont(d->cur_->real_current_font.fontInfo());

	// set font families
#if QT_VERSION >= QT_VERSION_CHECK(5, 13, 0)
	if (char_format.fontFamilies().isNull()) {
#else
	if (char_format.fontFamily().isNull()) {
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6, 1, 0)
		char_format.setFontFamilies(surrounding_font.families());
#else
		// setFontFamily and fontFamily() are deprecated at Qt-6.1 or later
		// they are introduced at Qt 5.13 (and)
		char_format.setFontFamily(surrounding_font.family());
#endif
	}
	// set font size
	if (char_format.fontPointSize() == 0)
		char_format.setFontPointSize(surrounding_font.pointSizeF());

	// set font weight to fit surrounding text
	char_format.setFontWeight(surrounding_font.weight());

	// set font italic to fit surrounding text
	if (!char_format.fontItalic())
		char_format.setFontItalic(surrounding_font.italic());
	else
		char_format.setFontItalic(!surrounding_font.italic());

	// set font color
	if (!lyxrc.use_system_colors &&
	        char_format.foreground().style() == Qt::NoBrush) {
		ColorCache cc;
		char_format.setForeground(
		    cc.get(d->cur_->real_current_font.fontInfo().realColor(), false));
	}
}


/* *
 * *         Drawing
 * */
void GuiInputMethod::setParagraphMetrics(ParagraphMetrics & pm)
{
	d->pm_ptr_ = &pm;
}

bool GuiInputMethod::setCaretRectangle()
{
	d->caret_elem_ = setCaretPreeditElement();
	int x,y;
	if (d->caret_elem_.index < 0 ||
	        d->caret_elem_.index >= (pos_type)d->elems_coords_.size()) {
		// The preedit element where the caret resides has not been painted.
		// This happens when the preedit string wraps into a row below the
		// work area before the view is scrolled. Put the cursor rectangle on
		// the last painted element so that the candidate window stays near.
		LYXERR(Debug::KEY, "Preedit caret element " << d->caret_elem_.index
		       << " is not painted (" << d->elems_coords_.size()
		       << " elements painted)");
		if (d->elems_coords_.empty())
			return false;
		Point const & last = d->elems_coords_.back();
		d->im_state_.anchor_rect_.setRect(d->elems_coords_[0].x,
		                                  d->elems_coords_[0].y,
		                                  d->cur_dim_.width(),
		                                  d->cur_dim_.height());
		d->im_state_.cursor_rect_.setRect(last.x, last.y,
		                                  d->cur_dim_.width(),
		                                  d->cur_dim_.height());
		QGuiApplication::inputMethod()->update(Qt::ImQueryInput);
		return false;
	}

	if (d->im_state_.composing_mode_) {
		x = d->elems_coords_[d->caret_elem_.index].x + preeditCaretOffset();
		y = d->elems_coords_[d->caret_elem_.index].y;
	} else {
		x = d->elems_coords_[d->caret_elem_.index].x;
		y = d->elems_coords_[d->caret_elem_.index].y;
	}
	d->im_state_.anchor_rect_.setRect(d->elems_coords_[0].x,
	                                  d->elems_coords_[0].y,
	                                  d->cur_dim_.width(),
	                                  d->cur_dim_.height());
	d->im_state_.cursor_rect_.setRect(x, y, d->cur_dim_.width(),
	                                  d->cur_dim_.height());
	QGuiApplication::inputMethod()->update(Qt::ImQueryInput);
	return true;
}

QRectF GuiInputMethod::caretRectangle()
{
	if (d->im_state_.composing_mode_)
		return d->im_state_.cursor_rect_;
	else
		return d->im_state_.anchor_rect_;
}

GuiInputMethod::PreeditElement GuiInputMethod::setCaretPreeditElement()
{
	int caret_elem_idx = 0;
	int elem_pos = -1;
	docstring elem_str;

	if (d->cur_->inMathed()) {
		// in mathed, each char ocuppies an element
		elem_pos = d->caret_pos_;
		if (d->im_state_.composing_mode_)
			caret_elem_idx = d->caret_pos_ - d->cur_pos_ - 1;
		else
			caret_elem_idx = d->caret_pos_ - d->cur_pos_;
	} else {
		TextMetrics & tm = d->cur_->bv().textMetrics(d->cur_->innerText());
		ParagraphMetrics & pm = tm.parMetrics(d->cur_->top().pit());

		Rows & cur_rows = pm.rows();
		bool break_all = false;
		for (auto&& row : cur_rows) {
			for (auto&& elem : row) {
				if (elem.type != Row::Type::PREEDIT)
					continue;
				// element type is preedit
				if (elem_pos == -1)
					elem_pos = elem.pos;
				// note that caret is at the end of the element in the composing
				// mode whereas it is at the start in the completing mode
				if ((d->im_state_.composing_mode_ &&
				     elem_pos + (int)elem.str.length() >= d->caret_pos_) ||
				    (!d->im_state_.composing_mode_ && elem_pos >= d->caret_pos_))
				{
					elem_str = elem.str;
					break_all = true;
					break;
				}
				elem_pos += elem.str.length();
				++caret_elem_idx;
			}
			if (break_all)
				break;
		}
	}
	return {caret_elem_idx, elem_pos, elem_str};
}


void GuiInputMethod::setElemsCoordinates(int x, int y)
{
	d->elems_coords_.push_back({x,y});
}

std::vector<Point> GuiInputMethod::elemsCoordinates() const
{
	return d->elems_coords_;
}


void GuiInputMethod::clearElemsCoordinates()
{
	d->elems_coords_.clear();
}


int GuiInputMethod::preeditCaretOffset()
{
	if (d->preedit_str_.empty() || d->cur_->reverseDirectionNeeded())
		return 0;

	// when preedit cursor is available, string fonts are all common
	// so pick up the last one
	QTextCharFormat qtcf;
	if (!d->style_.segments_.empty())
		qtcf = d->style_.segments_.back().char_format_;
	else
		conformToSurroundingFont(qtcf);
	QFontMetrics qfm(qtcf.font());

	docstring line;
	if (d->cur_->inMathed())
		// texts in math text mode cannot be accessed via preedit elements,
		// so that d->caret_elem_ becomes empty.
		// accessing it via d->preedit_str_
		line = d->preedit_str_.substr(d->preedit_str_.length()-1, 1);
	else
		line = d->caret_elem_.str.substr(0, d->caret_pos_ - d->caret_elem_.pos);

#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
	return qfm.horizontalAdvance(toqstr(line));
#else
	return qfm.width(toqstr(line));
#endif
}


// returns whether the caret is visible
bool GuiInputMethod::isCaretVisible() const
{
	return d->style_.caret_visible_;
}


#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
// Returns index of the focused segment (just in front of the virtual caret)
pos_type GuiInputMethod::focusedSegmentIndex()
{
	pos_type idx = 0;
	// position within the preedit string
	pos_type pos = d->caret_pos_ - d->cur_->pos();

#ifdef Q_OS_MACOS
	// on MacOS, cursor position is the end of the preedit segment
	bool entry_found = false;
	if (!d->style_.segments_.empty() &&
	        d->style_.segments_[0].start_ != pos) {
		for (size_type i = 1; i < d->style_.segments_.size(); i++) {
			if (d->style_.segments_[i].start_ == pos) {
				entry_found = true;
				idx = --i;
				break;
			}
		}
		if (!entry_found) idx = d->style_.segments_.size() - 1;
	}
#else // Q_OS_MACOS
	// on other systems(?), cursor pos is the beginning of the preedit segment
	if (!d->style_.segments_.empty()) {
		for (size_type i = 0; i < d->style_.segments_.size(); i++) {
			if (d->style_.segments_[i].start_ == pos) {
				idx = i;
				break;
			}
		}
	}
#endif // Q_OS_MACOS

	return idx;
}


// pos shift factor from the caret to the selection segment's head
int GuiInputMethod::shiftFromCaretToSegmentHead()
{
	if (d->style_.segments_.empty()) {
		return 0;
	} else {
		pos_type focused_segment_idx = focusedSegmentIndex();
		QString segment_string =
		        toqstr(d->preedit_str_.substr(
		                   d->style_.segments_[focused_segment_idx].start_,
		                   d->style_.segments_[focused_segment_idx].length_));
		return segment_string.length();
	}
}
#endif // QT_VERSION < QT_VERSION_CHECK(6, 0, 0)


/* *
 * *        Input Method Query
 * */
QVariant GuiInputMethod::inputMethodQuery(Qt::InputMethodQuery query)
{
	// input method is not ready yet
	if (d->buffer_view_->inputMethod() == nullptr) {
		QVariant null_answer;
		return null_answer;
	}

	docstring msg = "Responded to query " +
		inputMethodQueryFlagsAsString(query) + " = ";
	switch (query) {
	// The widget accepts input method input
	case Qt::ImEnabled: {
		toggleInputMethodAcceptance();
		if (d->im_state_.enabled_)
			LYXERR(Debug::KEY, msg << "\"true\"");
		else
			LYXERR(Debug::KEY, msg << "\"false\"");
		return d->im_state_.enabled_;
		break;
	}
	// this is the CJK-specific composition window position and
	// the context menu position when the menu key is pressed.
	case Qt::ImCursorRectangle: {
		if (d->im_state_.anchor_rect_.isNull()) {
			// This is the case when the query came in before we have any
			// preedit strings
			QRectF rect;
			CaretGeometry const & cg = d->buffer_view_->caretGeometry();
			rect.setRect(cg.left, cg.top, cg.width(), cg.height());

			LYXERR(Debug::KEY, msg << " x:" << rect.x() << " y:" << rect.y()
				   << " w:" << rect.width() << " h:" << rect.height());

			return rect;
		} else {
			QRectF * rect_ptr;
			if (d->im_state_.composing_mode_) {
				// in the composing mode, cursor_rect_ follows the position of
				// the virtual caret, but the drop down of predicted candidates
				// wants the starting point of the preedit, so respond with
				// anchor_rect_ that points the starting point during the
				// composing mode
				rect_ptr = &d->im_state_.anchor_rect_;
			} else {
				rect_ptr = &d->im_state_.cursor_rect_;
			}

			LYXERR(Debug::KEY, msg << " x:" << rect_ptr->x() <<
			       " y:" << rect_ptr->y() <<
			       " w:" << rect_ptr->width() <<
			       " h:" << rect_ptr->height());
			if (d->im_state_.composing_mode_)
				LYXERR(Debug::KEY, "     (Composing mode: use anchor_rect_"
				       " for ImCursorRectangle)");

			return *rect_ptr;
		}
		break;
	}
	case Qt::ImCurrentSelection: {
		LYXERR(Debug::KEY, msg << d->cur_->selectionAsString(false));
		return toqstr(d->cur_->selectionAsString(false));
		break;
	}
	// plain text around the input area, for example the current paragraph
	case Qt::ImSurroundingText: {
		if (d->im_state_.surrounding_text_.empty())
			LYXERR(Debug::KEY, msg << "\"\"");
		else if (d->im_state_.surrounding_text_.length() <= 20)
			LYXERR(Debug::KEY, msg << "\"" <<
			       d->im_state_.surrounding_text_ << "\"");
		else
			LYXERR(Debug::KEY, msg << "\"" <<
			       d->im_state_.surrounding_text_.substr(0, 20) << "...\"");
		return toqstr(d->im_state_.surrounding_text_);
		break;
	}
	// logical position of the cursor within the entire document
	case Qt::ImAbsolutePosition: {
		// FIXME: position should be set only when there was a non-virtual
		// change in the document
		setAbsolutePosition(*d->cur_);
		LYXERR(Debug::KEY, msg << std::dec << d->abs_pos_);
		return (qlonglong)d->abs_pos_;
		break;
	}
	// plain text before the cursor
	case Qt::ImTextBeforeCursor: {
		updatePosAndSurroundingText();
		if (d->im_state_.text_before_.empty())
			LYXERR(Debug::KEY, msg << "\"\"");
		else if (d->im_state_.text_before_. length() <= 20)
			LYXERR(Debug::KEY, msg << "\"" << d->im_state_.text_before_ << "\"");
		else
			LYXERR(Debug::KEY, msg << "\"..." <<
			       d->im_state_.text_before_.substr(
			           d->im_state_.text_before_.length()-20) <<
			       "\"");
		QVariant str(toqstr(d->im_state_.text_before_));
		return str;
		break;
	}
	// plain text after the cursor
	case Qt::ImTextAfterCursor: {
		updatePosAndSurroundingText();
		if (d->im_state_.text_after_.empty())
			LYXERR(Debug::KEY, msg << "\"\"");
		else if (d->im_state_.text_after_.length() <= 20)
			LYXERR(Debug::KEY, msg << "\"" << d->im_state_.text_after_ << "\"");
		else
			LYXERR(Debug::KEY, msg << "\"" <<
			       d->im_state_.text_after_.substr(0, 20) << "\"...");
		QVariant str(toqstr(d->im_state_.text_after_));
		return str;
		break;
	}
	// logical position of the cursor within the text surrounding the input area
	case Qt::ImCursorPosition: {
		updatePosAndSurroundingText();
		LYXERR(Debug::KEY, msg << std::dec << d->cur_->pos());
		return (qlonglong)d->cur_->pos();
		break;
	}
	// position of the selection anchor
	case Qt::ImAnchorPosition: {
		updatePosAndSurroundingText();
		LYXERR(Debug::KEY, msg << std::dec << (unsigned int)d->anchor_pos_);
		return QVariant((unsigned int)d->anchor_pos_);
		break;
	}
	case Qt::ImInputItemClipRectangle: {
		QRectF viewport(d->work_area_->viewport()->x(),
		                d->work_area_->viewport()->y(),
		                d->work_area_->viewport()->width(),
		                d->work_area_->viewport()->height());
		LYXERR(Debug::KEY, msg << "(x,y,w,h) = (" <<
		       viewport.x() << ", " << viewport.y() << ", " <<
		       viewport.width() << ", " << viewport.height() << ")");
		return viewport;
		break;
	}
	// hints for input method on expected input
	case Qt::ImHints: {
		LYXERR(Debug::KEY, msg << "0x" << std::hex
		                         << d->work_area_->inputMethodHints()
		                         << std::dec);
		return (qlonglong)d->work_area_->inputMethodHints();
		break;
	}
	//
	case Qt::ImPreferredLanguage: {
		QLocale locale(toqstr(d->cur_->getFont().language()->code()));
		QString lang = locale.languageToString(locale.language());
		LYXERR(Debug::KEY, msg << lang);
		return lang;
		break;
	}
	// Qt::ImAnchorRectangle holds the selection rectangle in preedit.
	// it seems this property is not yet used by most of input methods
	// as of August 2024.
	case Qt::ImAnchorRectangle: {
		LYXERR(Debug::KEY, msg << " x:" << d->im_state_.anchor_rect_.x()
		       << " y:" << d->im_state_.anchor_rect_.y()
		       << " w:" << d->im_state_.anchor_rect_.width()
		       << " h:" << d->im_state_.anchor_rect_.height());
		return d->im_state_.anchor_rect_;
		break;
	}
	default: {
		QVariant null;
		LYXERR(Debug::KEY, "Unsupported query by LyX came in: " <<
		       inputMethodQueryFlagsAsString(query));
		return null;
	}
	}
}

// Returns enum Qt::InputMethodQuery constant from its value.
// This is for debugging purpose only.
docstring GuiInputMethod::inputMethodQueryFlagsAsString(unsigned long int query) const
{
	docstring str;
	switch (query) {
	case 0x1:       str += "Qt::ImEnabled";                 break;
	case 0x2:       str += "Qt::ImCursorRectangle";         break;
	case 0x4:       str += "Qt::ImFont";                    break;
	case 0x8:       str += "Qt::ImCursorPosition";          break;
	case 0x10:      str += "Qt::ImSurroundingText";         break;
	case 0x20:      str += "Qt::ImCurrentSelection";        break;
	case 0x40:      str += "Qt::ImMaximumTextLength";       break;
	case 0x80:      str += "Qt::ImAnchorPosition";          break;
	case 0x100:     str += "Qt::ImHints";                   break;
	case 0x200:     str += "Qt::ImPreferredLanguage";       break;
	case 0x80000000:str += "Qt::ImPlatformData";            break;
	case 0x400:     str += "Qt::ImAbsolutePosition";        break;
	case 0x800:     str += "Qt::ImTextBeforeCursor";        break;
	case 0x1000:    str += "Qt::ImTextAfterCursor";         break;
	case 0x2000:    str += "Qt::ImEnterKeyType";            break;
	case 0x4000:    str += "Qt::ImAnchorRectangle";         break;
	case 0x8000:    str += "Qt::ImInputItemClipRectangle";  break;
	case 0x10000:   str += "Qt::ImReadOnly";                break;
	default:        str += from_ascii(std::to_string(query));
	}
	return str;
}

//
//     helper functions
//

pos_type GuiInputMethod::initializePositions(Cursor * cur)
{
	// the function sets the following variables:
	//     d->cur_pos_ = the starting pos of preedits
	//     d->real_boundary_ = if the starting point is boundary
	//     d->virtual_boundary_ = if the preedits hit the boundary
	// and returns the row index of the starting point of preedits

	d->pm_ptr_ = resetParagraphMetrics(cur);
	if (d->rows_size_ == 0 || d->rows_->empty())
		return 0;

	// position of the real cursor (also the start of the preedit)
	updatePosAndSurroundingText();

	d->preedit_end_row_idx_ = d->pm_ptr_->getRowIndex(d->cur_pos_, false);

	// Note that getRowIndex(., false) gives the row index *after* preedit
	// strings since they are virtual, so it increases as preedit strings go
	// over multiple rows. To fix it at the starting point, getRowIndex(., true)
	// is used here. As a result, cur_row_idx points the row before the boundary
	// in the case it is true.
	pos_type cur_row_idx = d->pm_ptr_->getRowIndex(d->cur_pos_, true);

	//
	// boundary check
	//
	// the real cursor is on boundary
	bool & real_boundary    = d->real_boundary_;
	// the real cursor is followed by virtual chars on boundary
	bool & virtual_boundary = d->virtual_boundary_;
	// cursor is after real boundary
	bool post_real_boundary = false;

	// NOTE:
	// preedits added on boundary goes to the beginning of the next line
	//         -> real_boundary = true   virtual_boundary = false
	// preedits added on boundary is appended to the same line
	//         -> real_boundary = false  virtual_boundary = true

	// width of first-row preedit string in the case of virtual boundary
	int orphan_width = 0;
	if (!d->rows_[cur_row_idx].empty() &&
	        d->rows_[cur_row_idx].back().isPreedit())
		orphan_width =
		        horizontalAdvance(d->rows_[cur_row_idx].back().str);

	int const max_width =
	        d->buffer_view_->textMetrics(cur->innerText()).maxWidth()
	        - d->rows_[cur_row_idx].right_margin;

	bool const has_room_to_insert = d->preedit_str_.empty() ?
	            // if preedit is empty, examine the room with a typical letter
	            max_width - d->rows_[cur_row_idx].width()
	            + orphan_width > horizontalAdvance(from_utf8("あ")) :
	            max_width - d->rows_[cur_row_idx].width() + orphan_width
	            > horizontalAdvance(d->preedit_str_.substr(0,1));

	if (!d->cur_->reverseDirectionNeeded()) {
		if (cur_row_idx > 0) {
			// the second conditions below are to guarantee they are not the
			// continued lines of the virtual_boundary case
			real_boundary = d->buffer_view_->cursor().boundary()
					&& (d->rows_[cur_row_idx - 1].empty()
					    || !d->rows_[cur_row_idx - 1].back().isPreedit())
					&& !has_room_to_insert;
			virtual_boundary = d->buffer_view_->cursor().boundary()
					&& (d->rows_[cur_row_idx - 1].empty()
					    || !d->rows_[cur_row_idx - 1].back().isPreedit())
					&& has_room_to_insert;
		} else {
			real_boundary = d->buffer_view_->cursor().boundary()
					&& !has_room_to_insert;
			virtual_boundary = d->buffer_view_->cursor().boundary()
					&& has_room_to_insert;
		}
	}
	// cursor is at the head of the next row after boundary
	post_real_boundary =
	        cur_row_idx + 1 < (pos_type)d->rows_size_ ?
	            d->cur_pos_ == d->rows_[cur_row_idx+1].pos() &&
	            !has_room_to_insert : false;

	// Preedit string and the caret starts from the new line when either
	// real_boundary or post_real_boundary is true, so set the cursor row there.
	// As far as caret position is concerned, real_boundary and
	// post_real_boundary can be treated interchangeably, so merge them into
	// real_boundary, i.e. d->real_boundary_.
	real_boundary |= post_real_boundary;

	LYXERR(Debug::KEY, "========== BEGIN: initializePositions ==========");
	LYXERR(Debug::KEY, "cur_row_idx   = " << cur_row_idx <<
	        "\treal_boundary    = " << real_boundary);
	LYXERR(Debug::KEY, "                " <<
	        "\tvirtual_boundary = " << virtual_boundary);
	LYXERR(Debug::KEY, "preedit_end_row_idx_ = " << d->preedit_end_row_idx_);
	LYXERR(Debug::KEY, "max width     = " <<
	       d->buffer_view_->textMetrics(cur->innerText()).maxWidth()
	       - d->rows_[cur_row_idx].right_margin);
	LYXERR(Debug::KEY, "row width     = " << d->rows_[cur_row_idx].width());
	if (d->preedit_str_.empty())
		LYXERR(Debug::KEY, "wchar width   = " <<
		       horizontalAdvance(from_utf8("あ")));
	else
		LYXERR(Debug::KEY, "wchar width = " <<
		        horizontalAdvance(d->preedit_str_.substr(0,1)));
	LYXERR(Debug::KEY, "========== END:   initializePositions ==========");

	return cur_row_idx;
}


Point GuiInputMethod::initializeCaretCoords(pos_type const cur_row_idx,
					    bool const boundary)
{
	// returns the real caret position adjusting boundary case
	// so that it points to the head of the next row

	// reset item transformation since it gets wrong after the item get
	// lost and regain focus.
	if (!d->preedit_str_.empty())
		d->work_area_->resetInputItemGeometry();

	Point point;
	// get dimension of the non-virtual caret
	d->buffer_view_->caretPosAndDim(point, d->cur_dim_);

	// the position of the completion candidate window for the first selected
	// segment seems to be determined by the position of cursor_rect *before*
	// it pops up
	// so the virtual caret must be reported as of the start of the next row
	// if it is on the boundary of a row
	// it only relates to the completion mode
	if (boundary) {
		Row & cur_row = d->rows_[cur_row_idx];
		// the initial position of the preedit is on boundary
		point = {cur_row.left_margin,
		         point.y + cur_row.contents_dim().height()};
	}
	return point;
}


void GuiInputMethod::updateMetrics(Cursor * cur)
{
	d->buffer_view_->updateMetrics();
	resetParagraphMetrics(cur);
}


void GuiInputMethod::scrollToPreedit()
{
	// math text doesn't break
	if (d->preedit_str_.empty() || d->cur_->inMathed())
		return;

	ParagraphMetrics const & pm = d->cur_->bv().textMetrics(
	            d->cur_->innerText()).parMetrics(d->cur_->top().pit());
	if (!pm.hasPosition())
		return;

	// vertical range of the rows containing preedit elements
	int preedit_top = 0;
	int preedit_bottom = 0;
	bool found = false;
	int y = pm.top();
	for (Row const & row : pm.rows()) {
		bool const has_preedit =
		    std::any_of(row.begin(), row.end(), [](Row::Element const & e) {
		        return e.isPreedit(); });
		if (has_preedit) {
			if (!found)
				preedit_top = y;
			preedit_bottom = y + row.height();
			found = true;
		}
		y += row.height();
	}
	if (!found)
		return;

	int const work_height = d->cur_->bv().workHeight();
	int pixels = 0;
	if (preedit_bottom > work_height)
		// scroll down, but keep the head of the preedit string visible
		pixels = std::min(preedit_bottom - work_height,
		                  std::max(preedit_top, 0));
	else if (preedit_top < 0)
		pixels = preedit_top;
	if (pixels == 0)
		return;

	LYXERR(Debug::KEY, "Scroll by " << pixels << " pixels to show preedit");
	d->buffer_view_->scroll(pixels);
	// recompute the metrics at the new scroll position
	updateMetrics(d->cur_);
}


ParagraphMetrics * GuiInputMethod::resetParagraphMetrics(Cursor * cur)
{
	d->buffer_view_->updateMetrics();

	// paragraph metrics of the par we are in
	ParagraphMetrics * pm_ptr =
	    &cur->bv().textMetrics(cur->innerText()).parMetrics(cur->top().pit());

	d->rows_ = pm_ptr->rows().begin();
	d->rows_size_ = pm_ptr->rows().size();
	// ID of the row in which the current real cursor resides
	return pm_ptr;
}


pos_type GuiInputMethod::getCaretPos(size_type preedit_length)
{
	if (d->cur_->atEnd())
		// Slices are empty
		return 0;

	return d->cur_->top().pos() + preedit_length;
}


GuiInputMethod::PreeditElement GuiInputMethod::getCaretInfo()
{
	PreeditElement caret_row{};

	// math text doesn't break
	if (d->cur_->inMathed()) {

		caret_row.index = d->cur_row_idx_;
		caret_row.pos = d->cur_pos_;

		return caret_row;
	}

	// row index of the preedit's second row in a paragraph (rows)
	const pos_type second_row_idx =
	        d->cur_row_idx_ + 1 + d->real_boundary_ - d->virtual_boundary_;
	LASSERT(d->cur_row_idx_ < (pos_type)d->rows_size_ &&
	        d->cur_row_idx_ >= 0, return {});

	// accumulate the length of preedit elements within d->rows_[d->cur_row_idx_]
	// the length of str is used since preedits has zero widths (pos == endpos)
	// second_row_pos is only useful when preedit string goes over two rows

	// character position of the start of the second row
	pos_type second_row_pos;
	// row index as is visual on screen (+1 to d->cur_row_idx_ on boundary)
	pos_type const & visual_row_idx_ = d->cur_row_idx_ + d->real_boundary_;
	// first row as is visual on screen
	Row & first_row = d->rows_[visual_row_idx_];
	Row::const_iterator begin =
	        first_row.findElement(d->cur_pos_, false);
	second_row_pos = d->cur_pos_;
	for (Row::const_iterator eit = begin;
	     eit < d->rows_[visual_row_idx_].end(); ++eit)
		second_row_pos += eit->str.length();

	// when d->real_boundary_ is true, cursor position is at the beginning of the
	// new line, while the caret on screen stays at the end of one line above
	// below is the starting point to calculate caret_row.pos
	caret_row.pos = (d->real_boundary_ && !d->im_state_.composing_mode_) ?
	            d->cur_pos_ : second_row_pos;
	LASSERT(caret_row.pos >= 0, return {});

	// if the preedit caret is on the second row or later, count the second row
	caret_row.index = (d->caret_pos_ >= second_row_pos ?
	            second_row_idx + d->virtual_boundary_ :
	                       d->cur_row_idx_ + d->real_boundary_);

	// the second row exists and begins with the preedit
	if (d->cur_row_idx_ + 1 < (pos_type)d->rows_size_ &&
	        !d->rows_[d->cur_row_idx_ + 1].empty() &&
	        d->rows_[d->cur_row_idx_ + 1].begin()->isPreedit()) {

		for (pos_type i = d->cur_row_idx_+1; i < (pos_type)d->rows_size_; i++) {
			if (!d->rows_[i].empty() && d->rows_[i].front().isPreedit()) {
				// accumulate element lengths to get the row length except for
				// the last row; used to judge break time
				int row_length = 0;
				for (const Row::Element & elm : d->rows_[i])
					row_length += elm.str.length();
				if (d->caret_pos_ <= caret_row.pos + row_length)
					break;
				caret_row.pos += row_length;
				++caret_row.index;
			}
		}
	} else
		caret_row.pos = d->cur_pos_;

	LYXERR(Debug::KEY, "============= BEGIN: getCaretInfo ===============");
	LYXERR(Debug::KEY, "*d->cur_pos_ptr   = " << d->cur_pos_);
	LYXERR(Debug::KEY, "second_row_pos    = " << second_row_pos);
	LYXERR(Debug::KEY, "d->caret_pos_     = " << std::dec << d->caret_pos_ <<
	        "\tcaret_row.index   = " << std::dec << caret_row.index);
	LYXERR(Debug::KEY, "caret_row.pos_    = " << std::dec << caret_row.pos <<
	        "\td->cur_row_idx_   = " << std::dec << d->cur_row_idx_);
	LYXERR(Debug::KEY, "d->real_boundary_     = " << d->real_boundary_ <<
	        "\td->virtual_boundary_  = " << d->virtual_boundary_);
	LYXERR(Debug::KEY, "=============== END: getCaretInfo ===============");

	return caret_row;
}

// Get the text before and after the cursor, only those representable as
// a string, which is used to report back to the input method
void GuiInputMethod::setSurroundingText(const Cursor & cur)
{
	if (cur.top().inset().asInsetText() == nullptr)
		return;

	Paragraph par = cur.top().paragraph();

	pos_type const pos = min(max(d->cur_pos_, pos_type(0)), par.size());

	d->im_state_.text_before_ = par.asString(0, pos);
	d->im_state_.text_after_  = par.asString(pos, par.size());
	d->im_state_.surrounding_text_ =
			d->im_state_.text_before_ + d->im_state_.text_after_;

	LYXERR(Debug::KEY, "surrounding text before cursor = \"" <<
	       d->im_state_.text_before_ << "\"");
	LYXERR(Debug::KEY, "surrounding text after  cursor = \"" <<
	       d->im_state_.text_after_ << "\"");

	// notify the input method about the update
#if QT_VERSION < QT_VERSION_CHECK(5, 12, 0)
	// work around Qt bug
	// see: https://code.qt.io/cgit/qt/qtbase.git/commit/?id=e759d38d
	using ::operator|;
#endif
	Q_EMIT inputMethodStateChanged(Qt::ImSurroundingText |
	                               Qt::ImTextBeforeCursor |
	                               Qt::ImTextAfterCursor);
	return;
}

docstring & GuiInputMethod::preeditString() const
{
	return d->preedit_str_;
}


pos_type & GuiInputMethod::segmentStart(size_type seg_id) const
{
	return d->style_.segments_[seg_id].start_;
}


size_type & GuiInputMethod::segmentLength(size_type seg_id) const
{
	return d->style_.segments_[seg_id].length_;
}


size_type GuiInputMethod::segmentsSize() const
{
	return d->style_.segments_.size();
}


QTextCharFormat & GuiInputMethod::charFormat(pos_type index) const
{
	return d->style_.segments_[index].char_format_;
}


pos_type GuiInputMethod::charFormatIndex(pos_type pos) const
{
	// find out format index at preedit_pos
	// note that vector preeditStarts may not be sorted
	size_t fmt_index;
	std::vector<pair<size_type, size_type>> fmt_candidates;
	for (size_t j = 0 ; j < d->style_.segments_.size() ; ++j)
		if ((pos_type)d->style_.segments_[j].start_ <= pos)
			fmt_candidates.push_back(make_pair(d->style_.segments_[j].start_,j));
	if (fmt_candidates.size() > 0) {
		fmt_index = (*max_element(std::begin(fmt_candidates),
		                          std::end(fmt_candidates))).second;
	} else
		fmt_index = 0;

	return fmt_index;
}


QLocale & GuiInputMethod::locale() const
{
	return d->locale_;
}


// set absolute position of the cursor in the entire document
void GuiInputMethod::setAbsolutePosition(Cursor & cur) const
{
	d->abs_pos_ = 0;

	for (auto const & p : cur.buffer()->paragraphs()) {
		if (p.id() == cur.innerParagraph().id())
			break;
		d->abs_pos_ += p.size();
	}
	d->abs_pos_ += cur.pos();
}

int GuiInputMethod::horizontalAdvance(docstring const & s,
				      pos_type const char_format_index)
{
	QFontMetrics qfm(charFormat(char_format_index).font());
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
	return qfm.horizontalAdvance(toqstr(s));
#else
	return qfm.width(toqstr(s));
#endif
}


int GuiInputMethod::horizontalAdvance(docstring const & s)
{
	QTextCharFormat qtcf;
	conformToSurroundingFont(qtcf);
	QFontMetrics qfm(qtcf.font());
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
	return qfm.horizontalAdvance(toqstr(s));
#else
	return qfm.width(toqstr(s));
#endif
}


bool GuiInputMethod::canWrapAnywhere(pos_type const char_format_index)
{
	QLocale locale =
		charFormat(char_format_index).property(QMetaType::QLocale).toLocale();
	// Languages wrappable at any place that use the input method
	// CJK is listed here but anything else?
	if (locale == QLocale::Japanese || locale == QLocale::Chinese ||
		locale == QLocale::Korean || locale == QLocale::LiteraryChinese)
		return true;
	else
		return false;
}

} // namespace frontend
} // namespace lyx

#include "moc_GuiInputMethod.cpp"
