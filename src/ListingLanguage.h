// -*- C++ -*-
/**
 * \file ListingLanguage.h
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Lars Gullik Bjønnes
 * \author Jean-Marc Lasgouttes
 * \author Dekel Tsur
 * \author Jürgen Vigna
 *
 * Full author contact details are available in file CREDITS.
 */

#ifndef LISTINGLANGUAGE_H
#define LISTINGLANGUAGE_H

#include "SpecialChar.h"

#include "support/docstring.h"

#include <map>
#include <vector>


namespace lyx {

namespace support {
class FileName;
class Lexer;
}

class BufferParams;
class Encoding;

///
class ListingLanguage {
public:
	///
	ListingLanguage() {}
	/// LyX language name
	std::string const lang() const { return lang_; }
	/// LyX language name
	std::string const mintedlang() const { return minted_lang_; }
	/// translatable GUI name
	std::string const display() const { return display_; }
	///
	bool isSupported(std::string const & package) const;
	///
	bool read(support::Lexer & lex, std::string const & lang);
	///
	bool readListingLanguage(support::Lexer & lex);
	///
	void readDialect(support::Lexer & lex);
	///
	typedef std::map<trivstring, trivdocstring> TranslationMap;
	// for the use in std::map
	friend bool operator<(ListingLanguage const & p, ListingLanguage const & q);
	/// One argument of this layout
	struct dialect {
		std::string guiname;
		std::string mintedname;
		bool listingsdefault = false;
		bool mintedonly = false;
	};
	///
	typedef std::map<std::string, dialect> DialectMap;
	///
	DialectMap getDialects() const { return dialects_; }
	///
	bool isDefaultDialect(std::string const & dia) const;
	///
	bool isMintedDialect(std::string const & dia) const;
	///
	std::string getMintedLang(std::string const & dia = std::string()) const;
private:
	///
	trivstring lang_;
	///
	trivstring display_;
	///
	trivstring minted_lang_;
	///
	std::vector<std::string> packages_;
	///
	DialectMap dialects_;
};


inline bool operator<(ListingLanguage const & p, ListingLanguage const & q)
{
	return q.lang() > p.lang();
}

struct CaseAwareCompare
{
	bool operator()(std::string const& lhsIn, std::string const& rhsIn) const
	{
		char const * lhs = lhsIn.c_str();
		char const * rhs = rhsIn.c_str();
		for (; *lhs != '\0' && *rhs != '\0'; ++lhs, ++rhs)
		{
			if (tolower(*lhs) != tolower(*rhs))
			{
				return (tolower(*lhs) < tolower(*rhs));
			}
			else if ( *lhs != *rhs)
			{
				if (*(lhs+1) == '\0' && *(rhs+1) == '\0')
				{
					return (*lhs < *rhs);
				}
			}
		}
		return (tolower(*lhs) < tolower(*rhs));
	}
};


class ListingLanguages
{
public:
	///
	typedef std::map<trivstring, ListingLanguage, CaseAwareCompare> ListingLanguageList;
	///
	typedef ListingLanguageList::const_iterator const_iterator;
	///
	typedef ListingLanguageList::size_type size_type;
	///
	void read(support::FileName const & filename);
	///
	ListingLanguage const * getListingLanguage(std::string const & language) const;
	///
	size_type size() const { return languagelist_.size(); }
	///
	const_iterator begin() const { return languagelist_.begin(); }
	///
	const_iterator end() const { return languagelist_.end(); }
	///
	std::string getAllowedLangValues(bool const minted = false) const;
	///
	std::pair<std::string, std::string> getMintedLangFromDialect(std::string const & dialect) const;
private:
	///
	ListingLanguageList languagelist_;
};

/// Global singleton instance.
extern ListingLanguages listinglanguages;


} // namespace lyx

#endif
