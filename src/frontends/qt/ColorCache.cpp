/**
 * \file ColorCache.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author John Levon
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>

#include "ColorCache.h"

#include "LyXRC.h"
#include "qt_helpers.h"

#include "Color.h"

#include <cmath>
#include <QPainter>

namespace lyx {

namespace{

QPalette::ColorRole role(ColorCode col)
{
	switch (col) {
	case Color_background:
	case Color_commentbg:
	case Color_greyedoutbg:
	case Color_mathbg:
	case Color_graphicsbg:
	case Color_mathmacrobg:
	case Color_mathcorners:
	case Color_preeditbg:
	case Color_preeditfocus:
		return QPalette::Base;
		break;

	case Color_foreground:
	case Color_cursor:
	case Color_preview:
	case Color_tabularline:
	case Color_previewframe:
	case Color_preedittext:
	case lyx::Color_preeditfocustext:
		return QPalette::Text;
		break;

	case Color_selection:
		return QPalette::Highlight;
		break;
	case Color_selectionmath:
	case Color_selectiontext:
		return QPalette::HighlightedText;
		break;
	case Color_urllabel:
	case Color_urltext:
		return QPalette::Link;
	default:
		return QPalette::NoRole;
	}
}

} // namespace


void ColorCache::init()
{
	for (int col = 0; col <= Color_ignore; ++col) {
		// light-mode color
		lcolors_[col].first =
		    QColor(lcolor.get32bitHexName(ColorCode(col), false).c_str());
		// dark-mode color
		lcolors_[col].second =
		     QColor(lcolor.get32bitHexName(ColorCode(col), true).c_str());
	}

	initialized_ = true;
}


/// get the given color
QColor ColorCache::get(Color const & color) const
{
	return get(color, lyxrc.use_system_colors);
}


/// get the given color
QColor ColorCache::get(Color const & color, bool syscolors) const
{
	bool const dark_mode = isDarkMode();

	if (dark_mode)
		return getAll(color, syscolors).second;
	else
		return getAll(color, syscolors).first;
}


/// get the given color
ColorPair ColorCache::getAll(Color const & color, bool syscolors) const
{
	if (!initialized_)
		const_cast<ColorCache *>(this)->init();
	if (color <= Color_ignore && color.mergeColor == Color_ignore) {
		QPalette::ColorRole const cr = role(color.baseColor);
		if (syscolors && cr != QPalette::NoRole) {
			static QColor const white = Qt::white;
			QColor c = pal_.brush(QPalette::Active, cr).color();
			// Change to fully opaque color
			c.setAlpha(255);
			if (cr == QPalette::Base && c == white)
				return lcolors_[color.baseColor];
			else
				return {c, c};
		} else
			return lcolors_[color.baseColor];
	}
	if (color.mergeColor != Color_ignore) {
		// FIXME: This would ideally be done in the Color class, but
		// that means that we'd have to use the Qt code in the core.
		ColorPair base_colors = getAll(color.baseColor, syscolors);
		ColorPair merge_colors = getAll(color.mergeColor, syscolors);
		return {
			QColor((base_colors.first.toRgb().red() +
			        merge_colors.first.toRgb().red()) / 2,
			       (base_colors.first.toRgb().green() +
			        merge_colors.first.toRgb().green()) / 2,
			       (base_colors.first.toRgb().blue() +
			        merge_colors.first.toRgb().blue()) / 2,
			       std::round(
			           (1 - (1 - base_colors.first.toRgb().alphaF()) *
			                (1 - merge_colors.first.toRgb().alphaF())) * 255)),
			QColor((base_colors.second.toRgb().red() +
			        merge_colors.second.toRgb().red()) / 2,
			       (base_colors.second.toRgb().green() +
			        merge_colors.second.toRgb().green()) / 2,
			       (base_colors.second.toRgb().blue() +
			        merge_colors.second.toRgb().blue()) / 2,
			        std::round(
			           (1 - (1 - base_colors.second.toRgb().alphaF()) *
			                (1 - merge_colors.second.toRgb().alphaF())) * 255)),
		};
	}
	// used by branches
	return {QColor(lcolor.get32bitHexName(color.baseColor, false).c_str()),
		QColor(lcolor.get32bitHexName(color.baseColor, true).c_str())};
}


bool ColorCache::isSystem(ColorCode const color) const
{
	QPalette::ColorRole const cr = role(color);
	if (cr == QPalette::Base) {
		static QColor const white = Qt::white;
		return pal_.brush(QPalette::Active, cr).color() != white;
	} else
		return cr != QPalette::NoRole;
}


bool ColorCache::isDarkMode() const
{
	return frontend::isPaletteDark(pal_);
}


bool ColorCache::isLightColor(ARGBColor const & fg, ARGBColor const & bg)
{
	// Overlay on background (necessary with transparency)
	ARGBColor const & argb = colorOverlay(fg, bg);

	// RGB to sRGB
	double r = argb.r / 255.0;
	if (r <= 0.04045)
		r = r / 12.92;
	else
		r = pow((r + 0.055) / 1.055, 2.4);
	double g = argb.g / 255.0;
	if (g <= 0.04045)
		g = g / 12.92;
	else
		g = pow((g + 0.055) / 1.055, 2.4);
	double b = argb.b / 255.0;
	if (b <= 0.04045)
		b = b / 12.92;
	else
		b = pow((b + 0.055) / 1.055, 2.4);
	// Calculate luminance
	double L = 0.2126 * r + 0.7152 * g + 0.0722 * b;

	return (L + 0.05) / (0.0 + 0.05) > (1.0 + 0.05) / (L + 0.05);
}

QPixmap ColorCache::getTransparencySymbol(int width, int height)
{
	QPixmap background(width, height);
	background.fill(Qt::lightGray);

	QPainter painter(&background);
	int squareSize = width / 8;

	for (int i = 0; i < 8; ++i) {
		for (int j = 0; j < 8; ++j) {
			// Paint a chessboard-like structure
			if ((i + j) % 2 == 1)
				painter.fillRect(j * squareSize, i * squareSize, squareSize,
				                 squareSize, Qt::darkGray);
		}
	}
	painter.end();
	return background;
}

QPixmap ColorCache::mergePixmaps(QPixmap const *fg, QPixmap const *bg)
{
	// make a copy to leave bg untouched
	QPixmap merged(*bg);
	QPainter painter(&merged);
	painter.drawPixmap(0, 0, *bg);
	painter.drawPixmap(0, 0, *fg);
	return merged;
}


ARGBColor ColorCache::colorOverlay(ARGBColor const & fg, ARGBColor const & bg)
{
	int red, green, blue, alpha;

	float const fg_weight = fg.a/255.0;
	float const bg_weight = 1 - fg.a/255.0;

	red   = std::round(fg_weight * fg.r + bg_weight * bg.r);
	green = std::round(fg_weight * fg.g + bg_weight * bg.g);
	blue  = std::round(fg_weight*fg.b  + bg_weight * bg.b);
	alpha = std::round(1 - (1 - fg.a) * (1 - bg.a));

	return ARGBColor(red, green, blue, alpha);
}


QColor const rgb2qcolor(RGBColor const & rgb)
{
	return QColor(rgb.r, rgb.g, rgb.b);
}


QColor const argb2qcolor(ARGBColor const & argb)
{
	return QColor(argb.r, argb.g, argb.b, argb.a);
}

const QColor qcolorOverlay(const QColor &fg, const QColor &bg)
{
	int red, green, blue, alpha;

	float const fg_weight = fg.alphaF();
	float const bg_weight = 1 - fg.alphaF();

	red   = std::round((fg_weight*fg.redF()   + bg_weight*bg.redF()  ) * 255);
	green = std::round((fg_weight*fg.greenF() + bg_weight*bg.greenF()) * 255);
	blue  = std::round((fg_weight*fg.blueF()  + bg_weight*bg.blueF() ) * 255);
	alpha = std::round((1 - (1 - fg.alphaF()) * (1 - bg.alphaF())) * 255);

	return QColor(red, green, blue, alpha);
}


} // namespace lyx
