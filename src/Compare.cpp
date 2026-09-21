/**
 * \file Compare.cpp
 * This file is part of LyX, the document processor.
 * Licence details can be found in the file COPYING.
 *
 * \author Vincent van Ravesteijn
 *
 * Full author contact details are available in file CREDITS.
 */

/**
 * The current architecture of Comparison algorithm:
 * 
 * We use variant of Myers algorithm. It gets more complicated because insets can
 * be recursive - each level of recursion needs to be flattened and run as single
 * instance of Myers. 
 *
 * To keep running on single level we must introduce shallow match - the algorithm
 * is happy to match overall structure of text and insets but does not look inside
 * the insets - that's left for separate recursive run.
 * 
 *
 * Currently three levels of processing:
 *
 * I. Initial diff() kick-off
 *   - finds initial forward snake and processSnake (III)
 *   - diff_i of the remaining
 * 
 * II. Myers recursive core diff_i()
 *   1. Finds bidirectionally middle snake from ends to the middle of the given range
 *         -> L_ses - length of the shortest edit script
 *   2.
 *     a) all equal (shallow match, L_ses == 0, default for empty snake) -> inset recursion & copy back
 *     b) all different (middle_snake.o.empty) -> give back old as deleted, new as inserted
 *     c) proper snake ->  Divide and conquer:
 *      diff_i(before snake)
 *      processSnake(snake)
 *      diff_i(after snake)
 * 
 * III. Process shallow-matched content (processSnake)
 *    - copy all paragraphs
 *    - for each editable inset in the copy -> diff_i (via diffInset + some iterators magic)
 *    - copy -> destination buffer
 * 
 *
 * TODO:  AFAICS from Myers point of view II. & III. should be enough and it's not clear
 *        from comments or commits why bother with I. 
 *        Attempt to mind-read Vincent: If there is shallow-match right on the top level
 *        diff_i did *not* recurse into insets and would miss changes. This was fixed by
 *        processSnake in I. -- which was just band-aid and exploded in more nested
 *        diffInset case ("very rare case" mentioned in diff_i), tracked as #9395.
 *        This is now fixed by processSnake recursion on L_ses == 0 and closes both
 *        problems above. I. should be now redundant and ripe for the waste bin.
 * 
 * IV. Myers postprocessing refining the diff on non-CJK languages
 *    Problem:
 *        The previous steps create mathematically minimal but frequently unreadable diff - 
 *        it scatters tiny CT fragments across words and sentences. Example from bug #6889:
 *        instead of {unique}[single] the results looks like {u}[si]n{iqu}[gl]e.
 *    Approach: 
 *       First refine for single chars and later we switch to words (for performance reasons)
 *       while leaving the char-level diffs functional so small char-level typos are easily seen.
 * 
 *    Prior art:
 *       - LibreOffice takes the opposite route - by default diffs whole words (so no word-level
 *           scatter), but has a ByChar mode as well.
 *           cf. its CommonSubseq::IgnoreIsolatedPieces, which drops isolated common runs
 *           <= nIgnoreLen (2 in char mode, 3 in word mode) and exempts the common prefix/suffix -
 *           the same small 2-3 char line and boundary exemption as our crumb in IVa. Unlike us it
 *           does no intra-word refinement, so a one-letter typo marks the whole word; lyx keeps
 *           it precise.
 *       - MS Word gives choice between char vs word level.
 *       - Google diff-match-patch keeps a char diff and post-processes it, like us.
 * 
 *   IVa. Detector for "this word's character diff is the scattered-noise"
 * 
 *     * First some terminology:
 *        "Single continuous run" - at most one deleted block, then at most one inserted block, in that order
 *             - {...} - pure deletion
 *             - [...] - pure insertion
 *             - {...}[...] - deletion immediately followed by insertion (a substitution)
 * 
 *          - []{} does not occur (compare always emits delete first)
 *          - mixtures {}[]{}[] do not occur (compare always builds whole subrange as deleted/inserted -
 *                 mixture always occurs with snake inside (>=1 unchanged character) eg {}[]s{}[], but
 *                 then it's no more continuous run.
 * 
 *        "Unchanged interior" - a run of unchanged characters (="survivor") that touches neither end
 *                               of the word - i.e. it has changed text on both sides.
 *
 *                             Note: our matcher is font- and language-aware so every survivor is, by 
 *                                   construction, font- and language-identical between old and new.
 *                                   We deliberately do not use case of differently formatted survivor 
 *                                   as a signal for "keep"; it's rare and complicates code.
 * 
 *        "Crumb" - an interior unchanged piece of 1-2 characters (this 3 chars threshold is the only knob
 *                  in our collapse detector).
 * 
 *     * Now the heuristics:
 *        Keep char-diff for: edits are single continuous run (one consecutive {del}[ins] run)  OR
 *                            "real shared text, not coincidence" - edits are separated by substantial
 * 		                                           (>= 3 char) unchanged stretches.
 *        Otherwise reject diff, collapse as whole word diff {old}[new].
 * 
 *     * Consequences (Lx stands for x-row of the examples table)
 *        1. A single contiguous edit has only boundary (prefix/suffix) survivors, so it is always kept ->
 *           typo fixes stay character-precise: (L1) correct[i]on.
 *        2. A substantial unchanged interior is kept: (L2) {d}[m]isprove{n}[d] keeps the real shared stem
 *           isprove even though both ends changed.
 *        3. A crumb triggers a whole-word collapse: (L3) {beating}[boaring].
 *        4. The decision is per-word all-or-nothing: one interior crumb collapses the entire word, 
 *           because a half-cleaned word still reads as fragments.
 *        5. The trigger is the size of the interior unchanged survivor, not the amount of change - so a
 *           small change with a solid survivor is kept (L2), while a small change straddling a crumb is collapsed (L3).
 * 
 *     * Examples:
 *        ------------------------------------------------------------------------------------------------------ 
 *       |       old -> new        | raw character diff  | unchanged interior  | verdict  |       result        |
 *        ------------------------------------------------------------------------------------------------------
 *       | correcton -> correction | correct[i]on        | none (all boundary) | keep     | correct[i]on        |
 *        ------------------------------------------------------------------------------------------------------
 *       | disproven -> misproved  | {d}[m]isprove{n}[d] | isprove (7)         | keep     | {d}[m]isprove{n}[d] |
 *        ------------------------------------------------------------------------------------------------------
 *       | beating -> boaring      | b{e}[o]a{t}[r]ing   | a (1)               | collapse | {beating}[boaring]  |
 *        ------------------------------------------------------------------------------------------------------
 *
 *     * Possible further work:
 *         The collapse decision looks only at the interior crumb, never at how long the boundary survivors
 *         are. So clear case pre{heat}[boil] stays, but also less clear case a{lpha}[ztec] stays, when "a"
 *         is likely just chance. We keep it now, as our main problem really isn't detection of real edits,
 *         but rather fragmentation -- and unreadability, which follows. a{lpha}[ztec] reads fine.
 *
 *         If we implement check for this, we a) need new threshold to tune b) valuable typo edits 
 *         can be lost when mistuned. At the end we really need more experience with this.
 *         ATM we try to win the case with easy case with strong signal (crumb inside/collapsing typo)
 *         and leave the hard/more ambigous case left because the win is small ("still reads fine").
 *
 *         Libreoffice situation: collapse to a whole-word replacement when the two words are
 *         too dissimilar - "< X% similar -> replace the word"). Make sense, but single typos
 *         in words are missed and replaced by whole word CT in default case, BUT: 
 *         Food for thought: when LO docs share the ancestry, their "Revision Save ID" tags which
 *         are recorded per edit session can actually track "real" edits and this whole game is suddenly
 *         solvable without guessing.
 *  
 *
 *    * IVa postprocessing: Trimming the collapsed run
 *
 *       Example of previous stage:  trans{p}[f]or{t}[m] -> {transport}[transform].
 *       The detector above does not use boundary survivors - the evidence of scatter is
 *       survivor inside. Once collapse happens those shared boundary survivors ("trans") 
 *       multiply, which is desired for short ones ("e" in {unique}[single]), but not nice
 *       for long ones (say >= 3 chars). So in this step we peel off the long common pre/suffix:
 *       {transport}[transform] -> trans{port}[form].
 *
 *       So we will use one threshold, for both operations:
 *          interior survivor  <  3  -> noise  -> collapse through it
 *          boundary survivor  >= 3  -> signal -> keep it, never duplicate it
 *
 *       (The affixes must match in font as well, so a re-formatted stretch is never silently
 *       shown as unchanged.)
 *
 *       Examples after trimming:
 *       --------------------------------------------------------------------------------------------------------------
 *      | old -> new                    | collapsed run                 | shared affix       | after trimming         |
 *       --------------------------------------------------------------------------------------------------------------
 *      | Some new footnote -> Footnote | {Some new footnote}[Footnote] | ootnote (7)        | {Some new f}[F]ootnote |
 *       --------------------------------------------------------------------------------------------------------------
 *      | transport -> transform        | {transport}[transform]        | trans (5)          | trans{port}[form]      |
 *       --------------------------------------------------------------------------------------------------------------
 *      | transporting -> transforming  | {transporting}[transforming]  | trans (5), ing (3) | trans{port}[form]ing   |
 *       --------------------------------------------------------------------------------------------------------------
 *      | beating -> boaring            | {beating}[boaring]            | b (1), ing (3)     | {beat}[boar]ing        |
 *       --------------------------------------------------------------------------------------------------------------
 *      | unique -> single              | {unique}[single]              | e (1)              | {unique}[single]       |
 *       --------------------------------------------------------------------------------------------------------------
 *       Affixes shorter than 3 are left alone - hence "b" and "e" above survive.
 *
 *
 *    * All IVa stages illustrated (transport -> transform):
 *
 *       1) Raw Myers:   trans{p}[f]or{t}[m]
 *          Minimal, correct & unreadable.
 *
 *       2) The cluster = trans{p}[f]or{t}[m]
 *          Survivors: "trans" (5) touches the cluster start -> boundary survivor -> ignore
 *                     "or"    (2) has change on both sides  -> interior survivor
 *
 *       3) Has interior crumb: "or" is interior and length 2 < 3  -> crumb -> collapse.
 *          The verdict is per cluster, all or nothing: {transport}[transform]
 *
 *       4) Trimming common affixes:
 *             common prefix "trans" (5 >= 3)  -> kept unchanged
 *             rest "port" vs "form"           -> no common suffix ("t" vs "m")
 *          giving                                trans{port}[form]
 *          The crumb "or" stays inside {port}[form]: trimming does not undo the collapse,
 *          it just doesn't duplicate what decision 2 already ignored.
 *
 **/
 
#include <config.h>

#include "Compare.h"

#include "Author.h"
#include "Buffer.h"
#include "BufferParams.h"
#include "Changes.h"
#include "CutAndPaste.h"
#include "Font.h"
#include "Language.h"

#include "insets/InsetText.h"

#include "support/docstream.h"
#include "support/lassert.h"
#include "support/qstring_helpers.h"

using namespace std;
using namespace lyx::support;


namespace lyx {


enum Direction {
	Forward = 0,
	Backward
};


static void step(DocIterator & dit, Direction direction)
{
	if (direction == Forward)
		dit.top().forwardPos();
	else
		dit.top().backwardPos();
}


static void step(DocIterator & dit, DocIterator const & end, Direction direction)
{
	if (dit != end)
		step(dit, direction);
}


/**
 * A pair of two DocIterators that form a range.
 */
class DocRange {
public:
	DocRange(DocIterator const & from_, DocIterator const & to_)
		: from(from_), to(to_)
	{}

	explicit DocRange(Buffer const * buf) :
		from(doc_iterator_begin(buf)),
		to(doc_iterator_end(buf))
	{
		to.backwardPos();
	}

	///
	Text * text() const { return from.text(); }
	///
	bool empty() const { return to <= from;	}
	///
	size_t length() const;

	/// The begin of the range
	DocIterator from;
	/// The end of the range
	DocIterator to;
};


size_t DocRange::length() const
{
	ParagraphList const & ps = from.text()->paragraphs();
	size_t length = 0;
	pit_type pit = from.pit();
	pit_type const endpit = to.pit();
	for (; pit < endpit; ++pit)
		length += ps[pit].size() + 1;
	length += to.pos() - from.pos();
	return length;
}


class DocPair {
public:
	DocPair()
	{}

	DocPair(DocIterator const & o_, DocIterator const & n_)
		: o(o_), n(n_)
	{}

	bool operator!=(DocPair const & rhs) const
	{
		// this might not be intuitive but correct for our purpose
		return o != rhs.o && n != rhs.n;
	}


	DocPair & operator++()
	{
		step(o, Forward);
		step(n, Forward);
		return *this;
	}

	DocPair & operator--()
	{
		step(o, Backward);
		step(n, Backward);
		return *this;
	}
	///
	DocIterator o;
	///
	DocIterator n;
};

/**
 * A pair of two DocRanges.
 */
class DocRangePair {
public:
	DocRangePair(DocRange const & o_, DocRange const & n_)
		: o(o_), n(n_)
	{}

	DocRangePair(DocPair const & from, DocPair const & to)
		: o(from.o, to.o), n(from.n, to.n)
	{}

	DocRangePair(Buffer const * o_buf, Buffer const * n_buf)
		: o(o_buf), n(n_buf)
	{}

	/// Returns the from pair
	DocPair from() const
	{
		return DocPair(o.from, n.from);
	}

	/// Returns the to pair
	DocPair to() const
	{
		return DocPair(o.to, n.to);
	}

	DocRange o;
	DocRange n;
};


static DocRangePair stepIntoInset(DocPair const & inset_location)
{
	DocRangePair rp(inset_location, inset_location);
	rp.o.from.forwardPos();
	rp.n.from.forwardPos();
	step(rp.o.to, Forward);
	step(rp.n.to, Forward);
	rp.o.to.backwardPos();
	rp.n.to.backwardPos();
	return rp;
}


/**
 *  This class is designed to hold a vector that has both positive as
 *  negative indices. It is internally represented as two vectors, one
 *  for non-zero indices and one for negative indices. In this way, the
 *  vector can grow in both directions.
 *    If an index is not available in the vector, the default value is
 *  returned. If an object is put in the vector beyond its size, the
 *  empty spots in between are also filled with the default value.
 */
template<class T>
class compl_vector {
public:
	compl_vector()
	{}

	void reset(T const & def)
	{
		default_ = def;
		Vp_.clear();
		Vn_.clear();
	}

	/// Gets the value at index. If it is not in the vector
	/// the default value is inserted and returned.
	T & operator[](int index) {
		vector<T> & V = index >= 0 ? Vp_ : Vn_;
		unsigned int const ii = index >= 0 ? index : -index - 1;
		while (ii >= V.size())
			V.push_back(default_);
		return V[ii];
	}

private:
	/// The vector for positive indices
	vector<T> Vp_;
	/// The vector for negative indices
	vector<T> Vn_;
	/// The default value that is inserted in the vector
	/// if more space is needed
	T default_;
};


/**
 * The implementation of the algorithm that does the comparison
 * between two documents.
 */
class Compare::Impl {
public:
	///
	explicit Impl(Compare const & compare)
		: abort_(false), n_(0), m_(0), offset_reverse_diagonal_(0),
		  odd_offset_(false), compare_(compare),
		  old_buf_(nullptr), new_buf_(nullptr), dest_buf_(nullptr),
		  dest_pars_(nullptr), recursion_level_(0), nested_inset_level_(0), D_(0)
	{}

	///
	~Impl()
	{}

	// Algorithm to find the shortest edit string. This algorithm
	// only needs a linear amount of memory (linear with the sum
	// of the number of characters in the two paragraph-lists).
	bool diff(Buffer const * new_buf, Buffer const * old_buf,
		Buffer const * dest_buf);

	/// Set to true to cancel the algorithm
	bool abort_;

	///
	QString status()
	{
		QString status;
		status += toqstr("recursion level:") + " " + QString::number(recursion_level_)
			+ " " + toqstr("differences:") + " " + QString::number(D_);
		return status;
	}

private:
	/// Finds the middle snake and returns the length of the
	/// shortest edit script.
	int findMiddleSnake(DocRangePair const & rp, DocPair & middle_snake);

	enum SnakeResult {
		NoSnake,
		SingleSnake,
		NormalSnake
	};

	/// Retrieve the middle snake when there is overlap between
	/// the forward and backward path.
	SnakeResult retrieveMiddleSnake(int k, int D, Direction direction,
		DocPair & middle_snake);

	/// Find the furthest reaching D-path (number of horizontal
	/// and vertical steps; differences between the old and new
	/// document) in the k-diagonal (vertical minus horizontal steps).
	void furthestDpathKdiagonal(int D, int k,
		DocRangePair const & rp, Direction direction);

	/// Is there overlap between the forward and backward path
	bool overlap(int k, int D);

	/// This function is called recursively by a divide and conquer
	/// algorithm. Each time, the string is divided into two split
	/// around the middle snake.
	void diff_i(DocRangePair const & rp);

	/// Processes the split chunks. It either adds them as deleted,
	/// as added, or call diff_i for further processing.
	void diffPart(DocRangePair const & rp);

	/// Runs the algorithm for the inset located at /c it and /c it_n
	/// and adds the result to /c pars.
	void diffInset(Inset * inset, DocPair const & p);

	/// Adds the snake to the destination buffer. The algorithm will
	/// recursively be applied to any InsetTexts that are within the snake.
	void processSnake(DocRangePair const & rp);

	/// Fix scattering of Myers' output (bug #6889). Called when the 
	/// paragraph list of a text level is complete (the end of diff/Inset).
	void cleanupChangeRuns(ParagraphList & pars);

	/// Writes the range to the destination buffer
	void writeToDestBuffer(DocRange const & range,
		Change::Type type = Change::UNCHANGED);

	/// Writes the paragraph list to the destination buffer
	void writeToDestBuffer(ParagraphList const & copy_pars) const;

	/// The length of the old chunk currently processed
	int n_;
	/// The length of the new chunk currently processed
	int m_;
	/// The offset diagonal of the reverse path of the
	/// currently processed chunk
	int offset_reverse_diagonal_;
	/// Is the offset odd or even ?
	bool odd_offset_;

	/// The thread object, used to emit signals to the GUI
	Compare const & compare_;

	/// The buffer containing text that will be marked as old
	Buffer const * old_buf_;
	/// The buffer containing text that will be marked as new
	Buffer const * new_buf_;
	/// The buffer containing text that will be marked as new
	Buffer const * dest_buf_;

	/// The paragraph list of the destination buffer
	ParagraphList * dest_pars_;

	/// The level of recursion
	int recursion_level_;

	/// The number of nested insets at this level
	int nested_inset_level_;

	/// The position/snake in the old/new document
	/// of the forward/reverse search
	compl_vector<DocIterator> ofp;
	compl_vector<DocIterator> nfp;
	compl_vector<DocIterator> ofs;
	compl_vector<DocIterator> nfs;
	compl_vector<DocIterator> orp;
	compl_vector<DocIterator> nrp;
	compl_vector<DocIterator> ors;
	compl_vector<DocIterator> nrs;

	/// The number of differences in the path the algorithm
	/// is currently processing.
	int D_;
};

/////////////////////////////////////////////////////////////////////
//
// Compare
//
/////////////////////////////////////////////////////////////////////

Compare::Compare(Buffer const * new_buf, Buffer const * old_buf,
	Buffer * const dest_buf, CompareOptions const & options)
	: new_buffer(new_buf), old_buffer(old_buf), dest_buffer(dest_buf),
	  options_(options), pimpl_(new Impl(*this))
{
	connect(&status_timer_, SIGNAL(timeout()),
		this, SLOT(doStatusMessage()));
	status_timer_.start(1000);
}


void Compare::doStatusMessage()
{
	statusMessage(pimpl_->status());
}


void Compare::run()
{
	if (!dest_buffer || !new_buffer || !old_buffer)
		return;

	// Copy the buffer params to the destination buffer
	dest_buffer->params() = options_.settings_from_new
		? new_buffer->params() : old_buffer->params();
	// Copy extra authors to the destination buffer
	AuthorList const & extra_authors = options_.settings_from_new ?
		old_buffer->params().authors() : new_buffer->params().authors();
	AuthorList::Authors::const_iterator it = extra_authors.begin();
	for (; it != extra_authors.end(); ++it)
		dest_buffer->params().authors().record(*it);

	// We will need this later
	DocumentClassConstPtr const olddc =
		dest_buffer->params().documentClassPtr();
	// We do not want to share the DocumentClass with the other Buffer.
	// See bug #10295.
	dest_buffer->params().makeDocumentClass(dest_buffer->isClone(), dest_buffer->isInternal());

	doStatusMessage();
	// Do the real work
	if (!doCompare())
		return;

	// The comparison routine simply copies the paragraphs over into the
	// new buffer with the document class from wherever they came from.
	// So we need to reset the document class of all the paragraphs.
	// See bug #10295.
	cap::switchBetweenClasses(
			olddc, dest_buffer->params().documentClassPtr(),
			static_cast<InsetText &>(dest_buffer->inset()));

	finished(pimpl_->abort_);
}


int Compare::doCompare()
{
	return pimpl_->diff(new_buffer, old_buffer, dest_buffer);
}


void Compare::abort()
{
	pimpl_->abort_ = true;
	condition_.wakeOne();
	wait();
	pimpl_->abort_ = false;
}


static void getParagraphList(DocRange const & range,
	ParagraphList & pars)
{
	// Clone the paragraphs within the selection.
	pit_type startpit = range.from.pit();
	pit_type endpit = range.to.pit();
	ParagraphList const & ps_ = range.text()->paragraphs();
	ParagraphList tmp_pars(ps_.iterator_at(startpit),
		ps_.iterator_at(endpit + 1));

	// Remove the end of the last paragraph; afterwards, remove the
	// beginning of the first paragraph. Keep this order - there may only
	// be one paragraph!
	Paragraph & back = tmp_pars.back();
	back.eraseChars(range.to.pos(), back.size(), false);
	Paragraph & front = tmp_pars.front();
	front.eraseChars(0, range.from.pos(), false);

	pars.insert(pars.begin(), tmp_pars.begin(), tmp_pars.end());
}


static bool equal(Inset const * i_o, Inset const * i_n)
{
	if (!i_o || !i_n)
		return false;

	// Different types of insets
	if (i_o->lyxCode() != i_n->lyxCode())
		return false;

	// Editable insets are assumed to be the same as they are of the
	// same type. If we later on decide that we insert them in the
	// document as being unchanged, we will run the algorithm on the
	// contents of the two insets.
	// FIXME: This fails if the parameters of the insets differ.
	// FIXME: We do not recurse into InsetTabulars.
	// FIXME: We need methods inset->equivalent(inset).
	if (i_o->editable() && !i_o->asInsetMath()
		  && i_o->asInsetText())
		return true;

	ostringstream o_os;
	ostringstream n_os;
	i_o->write(o_os);
	i_n->write(n_os);
	return o_os.str() == n_os.str();
}


static bool equal(DocIterator & o, DocIterator & n)
{
	// Explicitly check for this, so we won't call
	// Paragraph::getChar for the last pos.
	bool const o_lastpos = o.pos() == o.lastpos();
	bool const n_lastpos = n.pos() == n.lastpos();
	if (o_lastpos || n_lastpos)
		return o_lastpos && n_lastpos;

	Paragraph const & old_par = o.text()->getPar(o.pit());
	Paragraph const & new_par = n.text()->getPar(n.pit());

	char_type const c_o = old_par.getChar(o.pos());
	char_type const c_n = new_par.getChar(n.pos());
	if (c_o != c_n)
		return false;

	if (old_par.isInset(o.pos())) {
		Inset const * i_o = old_par.getInset(o.pos());
		Inset const * i_n = new_par.getInset(n.pos());

		if (i_o && i_n)
			return equal(i_o, i_n);
	}

	Font fo = old_par.getFontSettings(o.buffer()->params(), o.pos());
	Font fn = new_par.getFontSettings(n.buffer()->params(), n.pos());
	return fo == fn;
}


/// Traverses a snake in a certain direction. p points to a
/// position in the old and new file and they are synchronously
/// moved along the snake. The function returns true if a snake
/// was found.
static bool traverseSnake(DocPair & p, DocRangePair const & range,
	Direction direction)
{
	bool ret = false;
	DocPair const & p_end =
		direction == Forward ? range.to() : range.from();

	while (p != p_end) {
		if (direction == Backward)
			--p;
		if (!equal(p.o, p.n)) {
			if (direction == Backward)
				++p;
			return ret;
		}
		if (direction == Forward)
			++p;
		ret = true;
	}
	return ret;
}


/////////////////////////////////////////////////////////////////////
//
// Cleanup of the scattered comparison output (bug #6889)
//
// Structure of the cleanup:
//
//   diff() -------+
//   diffInset() --+--> cleanupChangeRuns(*dest_pars_)
//
//   cleanupChangeRuns(pars)
//     |
//     +-- for each paragraph par:
//           |
//           +-- collapseClusters(par, ...)               [IVa: within a word]
//                 |
//                 +-- for each cluster:
//                       hasInteriorCrumb(cluster)?
//                           -- no ---> keep as is
//                           -- yes --> rewriteAsRun(par, cluster)
//                                       |
//                                       +-- affixesToKeep(old, new)
//                                             -- <3 --> duplicate into both parts
//                                             -- 3+ --> keep affix unchanged
//
//
// collapseClusters (within a word): a changed region together with the
//    words it touches forms a cluster. If the characterwise diff inside a
//    cluster is unreadable (it contains an unchanged piece in the cluster
//    interior shorter than min_real_survivor), the cluster is collapsed
//    into one continuous run: deleted old words followed by inserted new
//    words, except for long shared affixes, which are left unchanged.
//    A single contiguous edit within a word (e.g. a typo fix) only has
//    unchanged pieces touching the cluster boundary, so it is kept as is.
//
// The collapse duplicates the affected unchanged characters (they appear
// once in the deleted and once in the inserted part of the run), trading
// mark precision for readability - except a long prefix/suffix shared by the two
// versions, which is kept as unchanged text instead (see affixesToKeep).
// Insets are never duplicated or moved: clusters are split at inset positions,
// so a rewritten range never contains an inset. Paragraph breaks are not
// crossed either, so all rewrites are local to one paragraph.
//
// The whole pass is skipped for CJK-type languages without whitespace word
// boundaries (Language::wordWrap() == false), where a single character
// already is a word and the character diff needs no fixing.
//
/////////////////////////////////////////////////////////////////////

/// A position range within a paragraph.
struct PosRange {
	pos_type begin;
	pos_type end;
};


/// We need to preserve each character's font across the
/// erase-and-reinsert that rewriteAsRun performs.
struct CharWithFont {
	char_type c;
	Font font;
};


/// Threshold for "real shared text, not coincidence" inside word.
/// The only knob of IVa, used at two separate stages:
///   - interior survivor shorter than this  -> a crumb, i.e. noise: collapse
///   - boundary survivor at least this long -> signal: keep it, do not duplicate
static pos_type const min_real_survivor = 3;


/// How much of a collapsed run's shared affix should be kept as unchanged text.
///
/// oldtext / newtext are the same paragraph range in its two versions:
///     the range holds   trans{p}[f]or{t}[m]
///     oldtext           "transport"    (every change rejected)
///     newtext           "transform"    (every change accepted)
///
/// Identical start(/end) makes the continuous run print that text twice, once
/// struck out and once inserted. affixesToKeep returns how much of it to keep
/// unchanged instead:
///     collapsed run                   after trimming           returns  shared affix
///     {transport}[transform]          trans{port}[form]        {5, 0}   "trans"
///     {transporting}[transforming]    trans{port}[form]ing     {5, 3}   "trans" + "ing"
///     {Some new footnote}[Footnote]   {Some new f}[F]ootnote   {0, 7}   "ootnote"
///
/// An affix shorter than min_real_survivor stays inside the collapsed run:
///     {unique}[single]                {unique}[single]         {0, 0}   "e"
///     {beating}[boaring]              {beat}[boar]ing          {0, 3}   "b" + "ing"
///
/// Fonts have to match as well, so a re-formatted stretch is never shown unchanged:
///     "trans" upright vs "trans" italic                        {0, 0}
///
/// Returns the {prefix, suffix} character counts, 0 where nothing is kept.
static pair<pos_type, pos_type> affixesToKeep(vector<CharWithFont> const & oldtext,
	vector<CharWithFont> const & newtext)
{
	pos_type const osize = static_cast<pos_type>(oldtext.size());
	pos_type const nsize = static_cast<pos_type>(newtext.size());
	pos_type const max_affix = min(osize, nsize);
	auto const same = [](CharWithFont const & a, CharWithFont const & b) {
		return a.c == b.c && a.font == b.font;
	};

	pos_type prefix = 0;
	while (prefix < max_affix && same(oldtext[prefix], newtext[prefix]))
		++prefix;
	if (prefix < min_real_survivor)
		prefix = 0;

	// stop at the prefix, so that prefix and suffix cannot overlap
	pos_type suffix = 0;
	while (suffix < max_affix - prefix
	       && same(oldtext[osize - 1 - suffix], newtext[nsize - 1 - suffix]))
		++suffix;
	if (suffix < min_real_survivor)
		suffix = 0;

	return {prefix, suffix};
}


/// Rewrite called when detector for scattered noise triggers.
/// scattered input: par[begin:end]  = "{u}[si]n{iqu}[gl]e"  
///    clean output: par[begin:end2] = "{unique}[single]"
/// Rewrites the range [begin, end) of par, which may hold any mixture of unchanged,
/// deleted and inserted positions, as one continuous run {old}[new], unchanged
/// chars duplicated into both parts. The range must not contain insets.
///
/// An affix common to the old and the new text is not duplicated but kept as unchanged
/// text, provided it is long enough. The previous detector triggers only on *interior*, not 
/// boundary survivors, and to be in sync this rewrite does not touch (long enough) affix:
/// scattered input: par[begin:end]  = "trans{p}[f]or{t}[m]"   (affix="trans")
///    clean output: par[begin:end2] = "trans{port}[form]"
static void rewriteAsRun(Paragraph & par, pos_type begin, pos_type end,
	BufferParams const & bparams, int author)
{
	// The callers guarantee an inset-free range.
	LASSERT(!par.hasInsets(begin, end), return);

	// what you get if you reject every change, "unique"
	vector<CharWithFont> oldtext;
	// what you get if you accept every change, "single"
	vector<CharWithFont> newtext;

	// 1. prepare clean range
	for (pos_type pos = begin; pos < end; ++pos) {
		CharWithFont const cf{par.getChar(pos),
			par.getFontSettings(bparams, pos)};
		Change::Type const type = par.lookupChange(pos).type;
		if (type != Change::INSERTED)	//unchanged + deleted
			oldtext.push_back(cf);
		if (type != Change::DELETED)	//unchanged + inserted
			newtext.push_back(cf);
	}

	// 2. keep a long enough shared affix instead of duplicating it.
	// Trimming a shorter one would re-create the very scatter we remove here.
	pos_type const osize = static_cast<pos_type>(oldtext.size());
	pos_type const nsize = static_cast<pos_type>(newtext.size());
	auto const [prefix, suffix] = affixesToKeep(oldtext, newtext);

	// 3. delete scattered range
	par.eraseChars(begin, end, false);

	// 4. insert clean range
	Change const unchanged(Change::UNCHANGED);
	Change const deleted(Change::DELETED, author);
	Change const inserted(Change::INSERTED, author);
	pos_type pos = begin;
	for (pos_type i = 0; i < prefix; ++i)
		par.insertChar(pos++, oldtext[i].c, oldtext[i].font, unchanged);
	for (pos_type i = prefix; i < osize - suffix; ++i)
		par.insertChar(pos++, oldtext[i].c, oldtext[i].font, deleted);
	for (pos_type i = prefix; i < nsize - suffix; ++i)
		par.insertChar(pos++, newtext[i].c, newtext[i].font, inserted);
	for (pos_type i = osize - suffix; i < osize; ++i)
		par.insertChar(pos++, oldtext[i].c, oldtext[i].font, unchanged);
}



/// Does the cluster [cbegin, cend) contain a crumb - an interior survivor
/// (changed text on both sides) shorter than min_real_survivor? A survivor
/// touching a cluster edge is a boundary survivor (the cluster's shared
/// prefix/suffix) and does not count.
///
///  Clear ones:
/// Input:  b{e}[o]a{t}[r]ing    -> true  (interior survivor "a", 1 char, is a crumb)
/// Input:  {d}[m]isprove{n}[d]  -> false (interior survivor "isprove", 7 chars, kept)
/// Input:  pre{heat}[boil]      -> false (boundary prefix survivor "pre", exempt)
/// Input:  {jump}[walk]ing      -> false (boundary suffix survivor "ing", exempt)
///
/// Less clear ones (see the "further work" in architecture description):
/// Input:  a{lpha}[ztec]        -> false (boundary prefix survivor "a", exempt)
/// Input:  {c}[b]at             -> false (boundary suffix survivor "at", exempt)
static bool hasInteriorCrumb(Paragraph const & par,
	pos_type cbegin, pos_type cend)
{
	pos_type pos = cbegin;
	while (pos < cend) {
		if (par.isChanged(pos)) {
			++pos;
			continue;
		}
		pos_type const sbegin = pos;	// survivor: [sbegin, pos)
		while (pos < cend && !par.isChanged(pos))
			++pos;

		// a boundary survivor is the real shared prefix/suffix, not a crumb
		bool interior_only = sbegin > cbegin && pos < cend;
		// a short unchanged run is coincidental overlap, not meaningful shared text
		bool too_short = pos - sbegin < min_real_survivor;
		if (interior_only && too_short)
			return true;
	}
	return false;
}


/// Collapse unreadable character changes at word boundaries.
///
/// A "cluster" here means the text span we decide in this pass (and may collapse):
/// one word, or several words when the separators between them were
/// themselves changed. The cluster boundaries define interior for hasInteriorCrumb
/// (i.e. the specification's survivor with "changed text on both sides").
///
///   the {cat}[dog] sat  -> one cluster = one word: the unchanged spaces around
///                          {cat}[dog] delimit it, so "the" and "sat" stay out
///                          and are not clusters themselves either.
///   {Some new f}[F]ootnote -> the whole string is ONE cluster across three words:
///                          the deleted run swallows the spaces between them,
///                          so nothing delimits - which is why a cluster is not
///                          just "a word".
/// in -> out:
/// "the {u}[si]n{iqu}[gl]e correct[i]on" -> "the {unique}[single] correct[i]on"
/// "{S}[F]o{me new fo}otnote"  ->  "{Some new footnote}[Footnote]"
static void collapseClusters(Paragraph & par, BufferParams const & bparams,
	int author)
{
	// A position takes part in a cluster if it is changed or if it is a
	// word character; unchanged word separators (spaces, punctuation,
	// ...) delimit the clusters. Insets always do, whatever their change
	// status, because a rewrite cannot move them.
	pos_type psize = par.size();
	vector<PosRange> clusters;
	pos_type pos = 0;
	while (pos < psize) {
		if (par.isInset(pos)						//insets are hard anchors
		    || (!par.isChanged(pos) && par.isWordSeparator(pos))) { 	//*unedited* space/punctuation
			++pos;
			// this position is gap between clusters, candidate for cluster opens on next non-separator
			continue;
		}
		pos_type cbegin = pos;
		// for candidate to become real cluster it needs to contain CT
		bool has_change = false;
		while (pos < psize && !par.isInset(pos)
		       && (par.isChanged(pos) || !par.isWordSeparator(pos))) {
			has_change |= par.isChanged(pos);
			++pos;
		}
		if (has_change)
			clusters.push_back(PosRange{cbegin, pos});
	}

	// Go through the collected clusters and collapse the scattered ones.
	// Rewrite changes par length, thus go from back to front so the positions remain valid.
	vector<PosRange>::const_reverse_iterator it = clusters.rbegin();
	for (; it != clusters.rend(); ++it) {
		if (hasInteriorCrumb(par, it->begin, it->end))
			rewriteAsRun(par, it->begin, it->end, bparams, author);
	}
}


/////////////////////////////////////////////////////////////////////
//
// Compare::Impl
//
/////////////////////////////////////////////////////////////////////


void Compare::Impl::cleanupChangeRuns(ParagraphList & pars)
{
	BufferParams const & bparams = dest_buf_->params();

	// CJK-type languages have no whitespace word boundaries
	if (!bparams.language->wordWrap())
		return;

	int const author = compare_.options_.author;

	ParagraphList::iterator it = pars.begin();
	for (; it != pars.end(); ++it)
		collapseClusters(*it, bparams, author);
}


void Compare::Impl::furthestDpathKdiagonal(int D, int k,
	 DocRangePair const & rp, Direction direction)
{
	compl_vector<DocIterator> & op = direction == Forward ? ofp : orp;
	compl_vector<DocIterator> & np = direction == Forward ? nfp : nrp;
	compl_vector<DocIterator> & os = direction == Forward ? ofs : ors;
	compl_vector<DocIterator> & ns = direction == Forward ? nfs : nrs;

	// A vertical step means stepping one character in the new document.
	bool vertical_step = k == -D;
	if (!vertical_step && k != D) {
		vertical_step = direction == Forward
			? op[k - 1] < op[k + 1] : op[k - 1] > op[k + 1];
	}

	// Where do we take the step from ?
	int const kk = vertical_step ? k + 1 : k - 1;
	DocPair p(op[kk], np[kk]);
	DocPair const s(os[kk], ns[kk]);

	// If D==0 we simulate a vertical step from (0,-1) by doing nothing.
	if (D != 0) {
		// Take a step
		if (vertical_step && direction == Forward)
			step(p.n, rp.n.to, direction);
		else if (vertical_step && direction == Backward)
			step(p.n, rp.n.from, direction);
		else if (!vertical_step && direction == Forward)
			step(p.o, rp.o.to, direction);
		else if (!vertical_step && direction == Backward)
			step(p.o, rp.o.from, direction);
	}

	// Traverse snake
	if (traverseSnake(p, rp, direction)) {
		// Record last snake
		os[k] = p.o;
		ns[k] = p.n;
	} else {
		// Copy last snake from the previous step
		os[k] = s.o;
		ns[k] = s.n;
	}

	//Record new position
	op[k] = p.o;
	np[k] = p.n;
}


bool Compare::Impl::overlap(int k, int D)
{
	// To generalize for the forward and reverse checks
	int kk = offset_reverse_diagonal_ - k;

	// Can we have overlap ?
	if (kk <= D && kk >= -D) {
		// Do we have overlap ?
		if (odd_offset_)
			return ofp[k] >= orp[kk] && nfp[k] >= nrp[kk];
		else
			return ofp[kk] >= orp[k] && nfp[kk] >= nrp[k];
	}
	return false;
}


Compare::Impl::SnakeResult Compare::Impl::retrieveMiddleSnake(
	int k, int D, Direction direction, DocPair & middle_snake)
{
	compl_vector<DocIterator> & os = direction == Forward ? ofs : ors;
	compl_vector<DocIterator> & ns = direction == Forward ? nfs : nrs;
	compl_vector<DocIterator> & os_r = direction == Forward ? ors : ofs;
	compl_vector<DocIterator> & ns_r = direction == Forward ? nrs : nfs;

	// The diagonal while doing the backward search
	int kk = -k + offset_reverse_diagonal_;

	// Did we find a snake ?
	if (os[k].empty() && os_r[kk].empty()) {
		// No, there is no snake at all, in which case
		// the length of the shortest edit script is M+N.
		LATTEST(2 * D - odd_offset_ == m_ + n_);
		return NoSnake;
	}

	if (os[k].empty()) {
		// Yes, but there is only 1 snake and we found it in the
		// reverse path.
		middle_snake.o = os_r[kk];
		middle_snake.n = ns_r[kk];
		return SingleSnake;
	}

	middle_snake.o = os[k];
	middle_snake.n = ns[k];
	return NormalSnake;
}


int Compare::Impl::findMiddleSnake(DocRangePair const & rp,
	DocPair & middle_snake)
{
	// The lengths of the old and new chunks.
	n_ = rp.o.length();
	m_ = rp.n.length();

	// Forward paths are centered around the 0-diagonal; reverse paths
	// are centered around the diagonal N - M. (Delta in the article)
	offset_reverse_diagonal_ = n_ - m_;

	// If the offset is odd, only check for overlap while extending forward
    // paths, otherwise only check while extending reverse paths.
	odd_offset_ = (offset_reverse_diagonal_ % 2 != 0);

	ofp.reset(rp.o.from);
	nfp.reset(rp.n.from);
	ofs.reset(DocIterator());
	nfs.reset(DocIterator());
	orp.reset(rp.o.to);
	nrp.reset(rp.n.to);
	ors.reset(DocIterator());
	nrs.reset(DocIterator());

	// In the formula below, the "+ 1" ensures we round like ceil()
	int const D_max = (m_ + n_ + 1)/2;
	// D is the number of horizontal and vertical steps, i.e.
	// different characters in the old and new chunk.
	for (int D = 0; D <= D_max; ++D) {
		// to be used in the status messages
		D_ = D;

		// Forward and reverse paths
		for (int f = 0; f < 2; ++f) {
			Direction direction = f == 0 ? Forward : Backward;

			// Diagonals between -D and D can be reached by a D-path
			for (int k = -D; k <= D; k += 2) {
				// Find the furthest reaching D-path on this diagonal
				furthestDpathKdiagonal(D, k, rp, direction);

				// Only check for overlap for forward paths if the offset is odd
				// and only for reverse paths if the offset is even.
				if (odd_offset_ == (direction == Forward)) {

					// Do the forward and backward paths overlap ?
					if (overlap(k, D - odd_offset_)) {
						retrieveMiddleSnake(k, D, direction, middle_snake);
						return 2 * D - odd_offset_;
					}
				}
				if (abort_)
					return 0;
			}
		}
	}
	// This should never be reached
	return -2;
}


bool Compare::Impl::diff(Buffer const * new_buf, Buffer const * old_buf,
	Buffer const * dest_buf)
{
	if (!new_buf || !old_buf || !dest_buf)
		return false;

	old_buf_ = old_buf;
	new_buf_ = new_buf;
	dest_buf_ = dest_buf;
	dest_pars_ = &dest_buf->inset().asInsetText()->paragraphs();
	dest_pars_->clear();

	recursion_level_ = 0;
	nested_inset_level_ = 0;

	DocRangePair rp(old_buf_, new_buf_);

	DocPair from = rp.from();
	traverseSnake(from, rp, Forward);
	DocRangePair const snake(rp.from(), from);
	processSnake(snake);

	// Start the recursive algorithm
	DocRangePair rp_new(from, rp.to());
	if (!rp_new.o.empty() || !rp_new.n.empty())
		diff_i(rp_new);

	cleanupChangeRuns(*dest_pars_);

	for (pit_type p = 0; p < (pit_type)dest_pars_->size(); ++p) {
		(*dest_pars_)[p].setInsetBuffers(const_cast<Buffer &>(*dest_buf));
		(*dest_pars_)[p].setInsetOwner(&dest_buf_->inset());
	}

	return true;
}


void Compare::Impl::diff_i(DocRangePair const & rp)
{
	if (abort_)
		return;

	// The middle snake
	DocPair middle_snake;

	// Divides the problem into two smaller problems, split around
	// the snake in the middle.
	int const L_ses = findMiddleSnake(rp, middle_snake);

	// Set maximum of progress bar
	if (++recursion_level_ == 1)
		compare_.progressMax(L_ses);

	// There are now three possibilities: the strings were the same,
	// the strings were completely different, or we found a middle
	// snake and we can split the string into two parts to process.
	if (L_ses == 0)
		// Two the same strings at this level, but nested insets may still
		// differ - processSnake recurses into them via diffInset().
		processSnake(rp);

	else if (middle_snake.o.empty()) {
		// Two totally different strings
		writeToDestBuffer(rp.o, Change::DELETED);
		writeToDestBuffer(rp.n, Change::INSERTED);

	} else {
		// Retrieve the complete snake
		DocPair first_part_end = middle_snake;
		traverseSnake(first_part_end, rp, Backward);
		DocRangePair first_part(rp.from(), first_part_end);

		DocPair second_part_begin = middle_snake;
		traverseSnake(second_part_begin, rp, Forward);
		DocRangePair second_part(second_part_begin, rp.to());

		// Split the string in three parts:
		// 1. in front of the snake
		diffPart(first_part);

		// 2. the snake itself, and
		DocRangePair const snake(first_part.to(), second_part.from());
		processSnake(snake);

		// 3. behind the snake.
		diffPart(second_part);
	}
	--recursion_level_;
}


void Compare::Impl::diffPart(DocRangePair const & rp)
{
	// Is there a finite length string in both buffers, if not there
	// is an empty string and we write the other one to the buffer.
	if (!rp.o.empty() && !rp.n.empty())
		diff_i(rp);

	else if (!rp.o.empty())
		writeToDestBuffer(rp.o, Change::DELETED);

	else if (!rp.n.empty())
		writeToDestBuffer(rp.n, Change::INSERTED);
}


void Compare::Impl::diffInset(Inset * inset, DocPair const & p)
{
	// Find the dociterators for the beginning and the
	// end of the inset, for the old and new document.
	DocRangePair const rp = stepIntoInset(p);

	// Recurse into the inset. Temporarily replace the dest_pars
	// paragraph list by the paragraph list of the nested inset.
	ParagraphList * backup_dest_pars = dest_pars_;
	dest_pars_ = &inset->asInsetText()->text().paragraphs();
	dest_pars_->clear();

	++nested_inset_level_;
	diff_i(rp);
	--nested_inset_level_;

	cleanupChangeRuns(*dest_pars_);

	dest_pars_ = backup_dest_pars;
}


void Compare::Impl::processSnake(DocRangePair const & rp)
{
	ParagraphList pars;
	getParagraphList(rp.o, pars);

	// Find insets in this paragaph list
	DocPair it = rp.from();
	for (; it.o < rp.o.to; ++it) {
		Inset * inset = it.o.text()->getPar(it.o.pit()).getInset(it.o.pos());
		if (inset && inset->editable() && inset->asInsetText()) {
			// Find the inset in the paragraph list that will be pasted into
			// the final document. The contents of the inset will be replaced
			// by the output of the algorithm below.
			pit_type const pit = it.o.pit() - rp.o.from.pit();
			pos_type const pos = pit ? it.o.pos() : it.o.pos() - rp.o.from.pos();
			inset = pars[pit].getInset(pos);
			LASSERT(inset, continue);
			diffInset(inset, it);
		}
	}
	writeToDestBuffer(pars);
}


void Compare::Impl::writeToDestBuffer(DocRange const & range,
	Change::Type type)
{
	ParagraphList pars;
	getParagraphList(range, pars);

	pos_type size = 0;

	// Set the change
	ParagraphList::iterator it = pars.begin();
	for (; it != pars.end(); ++it) {
		it->setChange(Change(type, compare_.options_.author));
		size += it->size();
	}

	writeToDestBuffer(pars);

	if (nested_inset_level_ == 0)
		compare_.progress(size);
}


void Compare::Impl::writeToDestBuffer(ParagraphList const & pars) const
{
	pit_type const pit = dest_pars_->size() - 1;
	dest_pars_->insert(dest_pars_->end(), pars.begin(), pars.end());
	if (pit >= 0)
		mergeParagraph(dest_buf_->params(), *dest_pars_, pit);
}

} // namespace lyx

#include "moc_Compare.cpp"
