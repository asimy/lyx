# Standard textclass definition file.
# Author : Jürgen Spitzmüller <spitz@lyx.org>

# This include files contains all structural divisions of
# a book-like document.


Format 120

Matter frontmatter
	GuiName "Front Matter"
	MenuString "Front Matter|F"
EndMatter

Matter mainmatter
	GuiName "Main Matter"
	MenuString "Main Matter|M"
	UseCounters 1
EndMatter

Matter backmatter
	GuiName "Back Matter"
	MenuString "Back Matter|B"
EndMatter

