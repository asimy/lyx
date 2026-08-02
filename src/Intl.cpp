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

#include <config.h>

#include "Intl.h"
#include "LyXRC.h"

#include "support/debug.h"

namespace lyx {


Intl::Intl()
	: use_kbmap_(lyxrc.use_kbmap),
	  default_lang_(lyxrc.default_kbmap),
	  follow_language_(lyxrc.keymap_follow_language),
	  lang_keymaps_(lyxrc.keymap_by_language)
{
}


bool Intl::selectMap(std::string const & name)
{
	if (name.empty()) {
		deselectMap();
		return true;
	}

	if (trans.setActive(name) != 0)
		return false;

	active_map_ = name;
	return true;
}


void Intl::deselectMap()
{
	trans.disableKeymap();
	active_map_.erase();
}


std::string Intl::mapForLanguage(std::string const & langcode) const
{
	std::map<std::string, std::string>::const_iterator it =
		lang_keymaps_.find(langcode);
	return it == lang_keymaps_.end() ? default_lang_ : it->second;
}


void Intl::syncActiveMap(std::string const & langcode)
{
	if (!use_kbmap_) {
		deselectMap();
		last_synced_.erase();
		last_langcode_.erase();
		return;
	}

	// a language changemust focre a resync even if it resolves to the
	// same map name as before (e.g. two languages sharing the default)
	bool const lang_changed = follow_language_ && langcode != last_langcode_;
	last_langcode_ = langcode;

	std::string const wanted =
		follow_language_ ? mapForLanguage(langcode) : default_lang_;
	if (!lang_changed && wanted == last_synced_)
		return;

	last_synced_ = wanted;
	if (wanted.empty())
		deselectMap();
	else
		selectMap(wanted);
}


void Intl::selectDefault(std::string const & langcode)
{
	if (!use_kbmap_) {
		deselectMap();
		last_synced_.erase();
		last_langcode_.erase();
		return;
	}

	std::string const wanted =
		follow_language_ ? mapForLanguage(langcode) : default_lang_;
	last_synced_ = wanted;
	last_langcode_ = langcode;
	if (wanted.empty())
		deselectMap();
	else
		selectMap(wanted);
}


void Intl::initKeyMapper(bool on)
{
	LYXERR(Debug::INIT, "Initializing key mappings...");

	if (!on || default_lang_.empty() || !selectMap(default_lang_))
		deselectMap();
	last_synced_ = active_map_;
	last_langcode_.erase();
}


} // namespace lyx
