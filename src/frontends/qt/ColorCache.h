// -*- C++ -*-
/**
 * \file ColorCache.h
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author John Levon
 *
 * Full author contact details are available in file CREDITS.
 */

#ifndef COLORCACHE_H
#define COLORCACHE_H

#include "ColorCode.h"

#include <QColor>
#include <QPalette>

namespace lyx {

class Color;
typedef std::pair<QColor, QColor> ColorPair;


/**
 * Cache from Color to QColor.
 */
class ColorCache
{
public:
	///
	ColorCache() : initialized_(false) {}

	/// get the given color (depends on LyXRC::use_system_color)
	QColor get(Color const & color) const;

	/// get the given color
	QColor get(Color const & color, bool use_system_colors) const;

	/// get the given color
	ColorPair getAll(Color const & color, bool use_system_colors) const;

	/// is this color replaced when LyXRC::use_system_color is true?
	bool isSystem(ColorCode color) const;

	/// guess whether we are in dark mode
	bool isDarkMode() const;

	/**
	 * check whether a color is relatively light (i.e., needs
	 * a dark one as contrast) depending on relative luminance
	 * (cf. https://www.w3.org/TR/WCAG20/#relativeluminancedef)
	*/
	bool isLightColor(ARGBColor const & fg, ARGBColor const & bg);

	/// change the undelying palette
	void setPalette(QPalette const pal) { pal_ = pal; clear(); }

	/// clear all colors
	void clear() { initialized_ = false; }

	static QPixmap getTransparencySymbol(int width, int height);
	static QPixmap mergePixmaps(QPixmap const *fg, QPixmap const *bg);

private:
	///
	void init();
	///
	ColorPair lcolors_[Color_ignore + 1];
	///
	bool initialized_;
	///
	QPalette pal_;
	/// Overlay fg color on bg color
	/// This is necessary with transparency in fg color
	ARGBColor colorOverlay(ARGBColor const & fg, ARGBColor const & bg);
};

///
QColor const rgb2qcolor(RGBColor const &);
///
QColor const argb2qcolor(ARGBColor const &);
///
QColor const qcolorOverlay(QColor const & fg, QColor const & bg);

} // namespace lyx

#endif // COLORCACHE_H
