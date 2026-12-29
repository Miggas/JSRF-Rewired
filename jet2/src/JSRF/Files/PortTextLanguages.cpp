/* Port only: the sixth text language of the European release.

The text of an event (.dat) and of a talk event (TalkEvent\*.bin) is four header words, the number of lines
in each language, five tables of one word a line (pages, speaker, style, second box, wait), the frames of
each page, then the strings. The game reads five languages. The European release has files with six, marked by
bit 4 of the fourth header word, and its own program reads them so; read as five, every table after the
counts is off, and a speaker number was taken for a text box.

The sixth language comes last in every table, so it is taken out before the game reads the file: what
stands ahead of its words is moved up over them, from the last table to the first. The strings need nothing: the
game steps over the languages before its own, and those are among the first five.
*/

#include <string.h>
#include <xtl.h>

enum { LANGUAGES = 5, HEADER_WORDS = 4, LINE_TABLES = 5, SIXTH_LANGUAGE = 4 };

// Returns the text as the game reads it: file itself, or a later place in it
UINT * PortFiveLanguages(UINT * file) {
	if (!(file[3] & SIXTH_LANGUAGE)) return file;

	UINT * counts = file + HEADER_WORDS;
	UINT * pages = counts + LANGUAGES + 1;
	UINT sixthLines = counts[LANGUAGES];
	UINT lines = 0;
	for (int i = 0; i < LANGUAGES; i++) lines += counts[i];

	UINT frames = 0;
	UINT sixthFrames = 0;
	for (UINT i = 0; i < lines; i++) frames += pages[i];
	for (UINT i = 0; i < sixthLines; i++) sixthFrames += pages[lines + i];

	// from the end back: the frames, the tables, then the header with the counts
	UINT * from = pages + LINE_TABLES * (lines + sixthLines) + frames;
	UINT * to = from + sixthFrames;
	from -= frames;
	to -= frames;
	memmove(to, from, frames * sizeof(UINT));
	for (int i = 0; i < LINE_TABLES; i++) {
		from -= sixthLines + lines;
		to -= lines;
		memmove(to, from, lines * sizeof(UINT));
	}
	from -= 1 + LANGUAGES + HEADER_WORDS;
	to -= LANGUAGES + HEADER_WORDS;
	memmove(to, from, (LANGUAGES + HEADER_WORDS) * sizeof(UINT));
	return to;
}
