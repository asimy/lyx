# Standard textclass definition file. Taken from initial LyX source code
# Author : Matthias Ettrich <ettrich@informatik.uni-tuebingen.de>
# Transposed by Pascal André <andre@via.ecp.fr>
# Heavily modifed and enhanced by several developers.

# This file contains some special LyX environments that are used by
# all environment classes. Some of these are a bit peculiar and might
# be removed later.


Format 120

Style Code
	Category              MainText
	LatexType             Environment
	LatexName             alltt
	TopSep                0.7
	BottomSep             0.7
	Align                 Left
	AlignPossible         Block, Left, Right, Center
	LabelType             No_Label
	FreeSpacing           1
	KeepEmpty             1
	NewLine               0
	ParbreakIsNewline     1
	PassThruChars         " ~$^_"
	Requires              alltt
	Font
	  Family              Typewriter
	EndFont
	DocBookTag            programlisting
	DocBookTagType        paragraph
# FIXME: check this!
	DocBookAttr           language='lyx'
End

Style Address
	Category	      FrontMatter
	Margin                Static
	LatexType             Command
	LatexName             lyxaddress
	ParSkip               0.4
	BottomSep             1.5
	ParSep                1.5
	Align                 Left
	AlignPossible         Block, Left, Right, Center
	LabelType             No_Label
	Preamble
		\newcommand{\lyxaddress}[1]{
			\par {\raggedright #1
			\vspace{1.4em}
			\noindent\par}
		}
	EndPreamble
	DocBookTag            address
	DocBookTagType        paragraph
End


Style Right_Address
	Category	      FrontMatter
	Margin                Right_Address_Box
	LatexType             Command
	LatexName             lyxrightaddress
	ParSkip               0.4
	BottomSep             1.5
	ParSep                1.5
	Align                 Left
	Preamble
		\newcommand{\lyxrightaddress}[1]{
			\par {\raggedleft \begin{tabular}{l}\ignorespaces
			#1
			\end{tabular}
			\vspace{1.4em}
			\par}
		}
	EndPreamble
	DocBookTag            address
	DocBookTagType        paragraph
	DocBookAttr           role='right-address'
End
