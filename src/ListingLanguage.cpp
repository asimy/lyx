/**
 * \file ListingLanguage.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Jürgen Spitzmüller
 *
 * Full author contact details are available in file CREDITS.
 */

#include <config.h>

#include "ListingLanguage.h"

#include "BufferParams.h"
#include "Encoding.h"
#include "LaTeXFonts.h"
#include "LyXRC.h"

#include "support/debug.h"
#include "support/docstring.h"
#include "support/FileName.h"
#include "support/filetools.h"
#include "support/Lexer.h"
#include "support/lstrings.h"

#include <QLocale>
#include <QString>

using namespace std;
using namespace lyx::support;

namespace lyx {

ListingLanguages listinglanguages;


//
// ListingLanguage
//

bool ListingLanguage::readListingLanguage(Lexer & lex)
{
	enum ListingLanguageTags {
		LL_DIALECT,
		LL_END,
		LL_GUINAME,
		LL_MINTEDLANG,
		LL_PACKAGES
	};

	// Keep these sorted alphabetically!
	LexerKeyword listingLanguageTags[] = {
		{ "dialect",              LL_DIALECT },
		{ "end",                  LL_END },
		{ "guiname",              LL_GUINAME },
		{ "mintedlang",           LL_MINTEDLANG },
		{ "packages",             LL_PACKAGES },
	};

	bool error = false;
	bool finished = false;
	lex.pushTable(listingLanguageTags);
	// parse style section
	while (!finished && lex.isOK() && !error) {
		int le = lex.lex();
		// See comment in LyXRC.cpp.
		switch (le) {
		case Lexer::LEX_FEOF:
			continue;

		case Lexer::LEX_UNDEF: // parse error
			lex.printError("Unknown listinglanguage tag `$$Token'");
			error = true;
			continue;

		default:
			break;
		}
		switch (static_cast<ListingLanguageTags>(le)) {
		case LL_END: // end of structure
			finished = true;
			break;
		case LL_GUINAME:
			lex >> display_;
			break;
		case LL_DIALECT:
			readDialect(lex);
			break;
		case LL_MINTEDLANG:
			lex >> minted_lang_;
			break;
		case LL_PACKAGES:
			lex.eatLine();
			vector<string> const fe =
				getVectorFromString(lex.getString(true));
			packages_.insert(packages_.end(), fe.begin(), fe.end());
			break;
		}
	}
	lex.popTable();
	return finished && !error;
}


void ListingLanguage::readDialect(Lexer & lex)
{
	if (!lex.next()) {
		LYXERR0("Unable to read argument ID!");
		return;
	}
	string const name = lex.getString();

	DialectMap & dm = dialects_;
	dialect & d = dm[name];

	bool error = false;
	bool finished = false;
	while (!finished && lex.isOK() && !error) {
		lex.next();
		string const tok = ascii_lowercase(lex.getString());

		if (tok.empty()) {
			continue;
		} else if (tok == "enddialect") {
			finished = true;
		} else if (tok == "guiname") {
			lex.next();
			d.guiname = lex.getString();
		} else if (tok == "mintedlang") {
			lex.next();
			d.mintedname = lex.getString();
		} else if (tok == "listingsdefault") {
			lex.next();
			d.listingsdefault = lex.getBool();
		} else if (tok == "mintedonly") {
			lex.next();
			d.mintedonly = lex.getBool();
		} else {
			lex.printError("Unknown tag");
			error = true;
		}
	}
	if (d.guiname.empty()) {
		LYXERR0("Incomplete Dialect definition!");
		// remove invalid definition
		dm.erase(name);
	}
}


bool ListingLanguage::read(Lexer & lex, std::string const & lang)
{
	lang_ = lang;

	LYXERR(Debug::INFO, "Reading ListingLanguage " << lang_);
	if (!readListingLanguage(lex)) {
		LYXERR0("Error parsing language `" << lang_ << '\'');
		return false;
	}

	return true;
}


bool ListingLanguage::isSupported(string const & package) const
{
	return std::find(packages_.begin(), packages_.end(), package) != packages_.end();
}


bool ListingLanguage::isDefaultDialect(std::string const & dia) const
{
	for (auto const & d : dialects_) {
		if (d.first == dia && d.second.listingsdefault)
			return true;
	}
	return false;
}


bool ListingLanguage::isMintedDialect(std::string const & dia) const
{
	for (auto const & d : dialects_) {
		if (d.first == dia && !d.second.mintedname.empty()) {
			return true;
		}
	}
	return false;
}


string ListingLanguage::getMintedLang(string const & dia) const
{
	string const mlang = minted_lang_.empty() ? lang_ : minted_lang_;
	if (dia.empty())
		return mlang;

	for (auto const & d : dialects_) {
		if (d.first == dia && !d.second.mintedname.empty())
			return d.second.mintedname.empty() ? mlang : d.second.mintedname;
	}

	return mlang;
}


//
// ListingLanguages
//

void ListingLanguages::read(FileName const & filename)
{
	Lexer lex;
	lex.setFile(filename);
	lex.setContext("ListingLanguages::read");
	while (lex.isOK()) {
		int le = lex.lex();
		switch (le) {
		case Lexer::LEX_FEOF:
			continue;

		default:
			break;
		}
		string const token = lex.getString();
		bool only_global = false;
		if (token == "InputGlobal")
			only_global = true;
		else if (token != "ListingLanguage") {
			lex.printError("Unknown ListingLanguage tag `$$Token'");
			continue;
		}
		if (!lex.next()) {
			lex.printError("No name given for listing language: `$$Token'.");
			break;
		}
		string const lang = lex.getString();
		ListingLanguage l;
		if (only_global) {
			FileName tmp = libFileSearch(string(), "listinglanguages",
					    string(), must_exist, only_global);
			if (tmp.empty()) {
				lex.printError("Could not find input file `listinglanguages'");
				break;
			}
			read(tmp);
		}
		l.read(lex, lang);
		if (!lex)
			break;
		languagelist_[l.lang()] = l;
	}
}


ListingLanguage const * ListingLanguages::getListingLanguage(string const & language) const
{
	const_iterator it = languagelist_.find(language);
	return it == languagelist_.end() ? nullptr : &it->second;
}


string ListingLanguages::getAllowedLangValues(bool const minted) const
{
	vector<string> res;
	for (auto const & l : languagelist_) {
		if (!minted && l.second.isSupported("listings")) {
			res.push_back(l.first);
			for (auto const & d : l.second.getDialects()) {
				if (!d.second.mintedonly)
					res.push_back("[" + d.first + "]" + l.first);
			}
		} else if (minted && l.second.isSupported("minted")) {
			res.push_back(l.first);
			if (!l.second.mintedlang().empty())
				res.push_back(l.second.mintedlang());
			for (auto const & d : l.second.getDialects()) {
				if (!d.second.mintedname.empty()) {
					res.push_back(d.second.mintedname);
					res.push_back("[" + d.first + "]" + l.first);
				}
			}
		}
	}
	return getStringFromVector(res, "\n");
}


pair<string, string> ListingLanguages::getMintedLangFromDialect(std::string const & dialect) const
{
	for (auto const & l : languagelist_) {
		if (l.second.isSupported("minted")) {
			for (auto const & d : l.second.getDialects()) {
				if (d.second.mintedname == dialect)
					return make_pair(l.first, d.first);
			}
		}
	}
	return make_pair(string(), string());
}


} // namespace lyx
