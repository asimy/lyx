// -*- C++ -*-
/**
 * \file Intl.h
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author unknown
 * \author Lars Gullik Bjønnes
 * \author Angus Leeming
 * \author John Levon
 *
 * Full author contact details are available in file CREDITS.
 */

#ifndef INTL_H
#define INTL_H

#include "Trans.h"

#include <map>
#include <string>


namespace lyx {

/**
 * This class is used for managing keymaps
 * for composing characters in LyX.
 */
class Intl {
public:
	Intl();

	/// select a keymap by name (base name of a .kmap file); false if not found
	bool selectMap(std::string const & name);

	/// Turn off key mapping.
	void deselectMap();

	/// force-apply like syncActiveMap(); used by keymap-select with no argument
	void selectDefault(std::string const & langcode);

	/// initialize key mapper
	void initKeyMapper(bool on);

	/// is keyboard mapping enabled at all (the "Use keyboard map" preference)?
	bool enabled() const { return use_kbmap_; }

	/// choose the active map automatically from the language at the cursor?
	bool followLanguage() const { return use_kbmap_ && follow_language_; }

	/// configured keymap for the language, or the default; empty if neither is set
	std::string mapForLanguage(std::string const & langcode) const;

	/// reapply the target map only if it changed, so manual overrides stick
	void syncActiveMap(std::string const & langcode);

	/// name of the currently selected map, empty if none
	std::string const & activeMap() const { return active_map_; }

	// Get the Translation Manager
	inline TransManager & getTransManager() { return trans; }

private:
	/// currently selected map, empty if none
	std::string active_map_;
	/// last synced (map, langcode); catches real changes even if the map repeats
	std::string last_synced_;
	std::string last_langcode_;
	/// the "Use keyboard map" preference: master on/off switch
	bool & use_kbmap_;
	/// the default keymap, loaded at start-up if enabled
	std::string & default_lang_;
	/// select the active map automatically from the language at the cursor?
	bool & follow_language_;
	/// per-language map assignments, used when follow_language_ is set
	std::map<std::string, std::string> & lang_keymaps_;
	/// the translation manager
	TransManager trans;
};

} // namespace lyx

#endif /* INTL_H */
