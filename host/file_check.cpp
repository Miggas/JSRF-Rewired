/* host/file_check.cpp -- before the game starts: are its files all there? The game takes that for granted, as its
   disc couldn't lose any: with the title's music gone, say, it waits for it for ever. So the player is told which
   are missing, or empty (a copy that broke off), and the game goes on, as it may do without them; all are in the log.
   What every release has is in game_files.h (tools/file_list.py). [debug] check_files=0 leaves this out. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "host.h"
#include "../os/os.h"
#include "game_files.h"

namespace {

enum { NAME = 32, FOLDER_FILES = 1024, SHOWN = 8 };
char s_there[FOLDER_FILES][NAME];   // the names in the folder looked at, in order

int ByName(const void *a, const void *b) { return _stricmp((const char *)a, (const char *)b); }

int ReadFolder(const char *folder) {
	char path[MAX_PATH];
	WIN32_FIND_DATAA found;
	int n = 0;
	_snprintf(path, sizeof path, "D:\\Media\\%s\\*", folder);
	path[sizeof path - 1] = 0;
	HANDLE find = FindFirstFileA(path, &found);
	if (find == INVALID_HANDLE_VALUE) return 0;
	do {
		if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || strlen(found.cFileName) >= NAME) continue;
		if (!found.nFileSizeLow && !found.nFileSizeHigh) continue;
		if (n < FOLDER_FILES) strcpy(s_there[n++], found.cFileName);
	} while (FindNextFileA(find, &found));
	FindClose(find);
	qsort(s_there, n, NAME, ByName);
	return n;
}

// The message's list: whole folders by name, else files, as many lines as fit the screen
struct Report {
	char text[1024];
	int lines, files, unsaid;
	void Add(int count, const char *format, ...) {
		files += count;
		size_t at = strlen(text);
		if (lines >= SHOWN || at + MAX_PATH > sizeof text) { unsaid += count; return; }
		va_list args;
		va_start(args, format);
		_vsnprintf(text + at, sizeof text - at - 1, format, args);
		va_end(args);
		lines++;
	}
};

}

void host_files_check(void) {
	static Report report;
	char on[8];
	os_ini_get("debug", "check_files", "1", on, sizeof on);
	if (on[0] == '0') return;
	for (const auto &folder : kGameFiles) {
		static char missing[FOLDER_FILES][NAME];
		const int there = ReadFolder(folder.folder);
		int all = 0, gone = 0;
		for (const char *at = folder.files; *at; ) {
			char name[NAME] = { 0 };
			const size_t length = strcspn(at, " ");
			memcpy(name, at, length < NAME ? length : NAME - 1);
			at += length + 1;
			all++;
			if (!bsearch(name, s_there, there, NAME, ByName) && gone < FOLDER_FILES) strcpy(missing[gone++], name);
		}
		if (!gone) continue;
		port_log("files missing or empty in Media\\%s, %d of %d:", folder.folder, gone, all);
		for (int i = 0; i < gone && gone < all; i++) port_log(" %s", missing[i]);
		port_log("\n");
		if (gone == all) report.Add(gone, "Media\\%s  (all %d files)\n", folder.folder, all);
		else for (int i = 0; i < gone; i++) report.Add(1, "Media\\%s\\%s\n", folder.folder, missing[i]);
	}
	if (!report.files) return;
	static char text[sizeof report.text + MAX_PATH + 512];
	char more[48] = "";
	if (report.unsaid) _snprintf(more, sizeof more, "and %d more\n", report.unsaid);
	_snprintf(text, sizeof text - 1, "%d of the game's files %s missing or empty:\n\n%s%s\n"
	          "The game may stop at a loading screen or close.\n"
	          "Copy the whole Media folder from your disc again, into:\n%s\n\n"
	          "The full list is in jsrf_rewired.log.",
	          report.files, report.files == 1 ? "is" : "are", report.text, more, host_game_dir());
	os_tell("JSRF Rewired", text);
}
