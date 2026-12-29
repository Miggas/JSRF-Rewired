/* Port only: the sixth text language of the European release.

The text of an event (.dat) and of a talk event (TalkEvent\*.bin) is four header words, the number of lines
in each language, five tables of one word a line (pages, speaker, style, second box, wait), the frames of
each page, then the strings. The game reads five languages. The European release has files with six, marked by
bit 4 of the fourth header word, and its own program reads them so; read as five, every table after the
counts is off, and a speaker number was taken for a text box.

The sixth language comes last in every table, so it is taken out before the game reads the file: what
stands ahead of its words is moved up over them, from the last table to the first. The strings need nothing: the
game steps over the languages before its own, and those are among the first five.

Such a file's pages are timed from their first letter, where the others' are from the last one written: a
page's frames are the American file's and, for each letter, the frames it takes (the third header word). That is
taken off (e045: 152 frames and 38 letters at 2, the American 76), or the text would stay up long after the voice.
*/

#include <string.h>
#include <xtl.h>

enum { LANGUAGES = 5, HEADER_WORDS = 4, LINE_TABLES = 5, SIXTH_LANGUAGE = 4 };

// The pages' frames counted from the last letter, in a text of five languages
static void HoldAfterWriting(UINT * text) {
	const UINT letterFrames = text[2];
	UINT * counts = text + HEADER_WORDS;
	UINT * pages = counts + LANGUAGES;
	UINT lines = 0;
	for (int i = 0; i < LANGUAGES; i++) lines += counts[i];
	UINT * frames = pages + LINE_TABLES * lines;
	UINT total = 0;
	for (UINT i = 0; i < lines; i++) total += pages[i];
	const BYTE * at = (const BYTE *)(frames + total);
	UINT line = 0;
	for (int language = 0; language < LANGUAGES; language++) {
		for (UINT i = 0; i < counts[language]; i++, line++) {
			for (UINT page = 0; page < pages[line]; page++, frames++) {
				UINT letters = 0;
				while (!(at[0] == '$' && at[1] == 'r')) {
					bool code = at[0] == '$';
					bool wide = language == 0 && at[0] >= 0x81 && (at[0] <= 0x9F || at[0] >= 0xE0);   // Shift JIS
					if (!code) letters++;
					at += code || wide ? 2 : 1;
				}
				at += 2;
				UINT writing = letters * letterFrames;
				if (*frames > 0) *frames = *frames > writing ? *frames - writing : 1;
			}
		}
	}
}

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
	HoldAfterWriting(to);
	return to;
}
