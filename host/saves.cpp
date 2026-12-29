/* host/saves.cpp -- the saves, in one folder beside the game: Savegame\JSRFDATA.SAV, and a folder for
   each graffiti the player made, Savegame\GRAFFITI001\save.dat. The game asks for them as the Xbox has
   them (XCreateSaveGame: a folder for each save, named by a hash of the save's name, with the name in its
   SaveMeta.xbx, under the title's id); the files themselves are the same in every release.

   Until p296 they were kept that way, in UDATA\<title id>. When there is no Savegame folder yet, the saves
   there are copied into the new one, and the old ones left as they are. */
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "port_log.h"
#include "host.h"

static const WCHAR kProgress[] = L"JSRF Game Save Data";   // the name of the game's own save
static const char kProgressFile[] = "JSRFDATA.SAV";
static const char kGraffiti[] = "GRAFFITI";                // the others: GRAFFITI and three digits
static const char kGraffitiFile[] = "save.dat";

static bool Exists(const char *path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }

// Where a save is: its folder, ending with a backslash, and its file. False for a name that isn't the game's
static bool Place(const char *root, LPCWSTR name, char dir[MAX_PATH], char file[MAX_PATH]) {
	int i = 0;
	while (kProgress[i] && name[i] == kProgress[i]) i++;
	if (!kProgress[i] && !name[i]) {
		snprintf(dir, MAX_PATH, "%s", root);
		snprintf(file, MAX_PATH, "%s%s", dir, kProgressFile);
		return true;
	}
	char plain[12];
	for (i = 0; i < 11 && name[i]; i++) {
		bool good = i < 8 ? name[i] == (WCHAR)kGraffiti[i] : name[i] >= '0' && name[i] <= '9';
		if (!good) return false;
		plain[i] = (char)name[i];
	}
	if (i != 11 || name[i]) return false;
	plain[i] = 0;
	snprintf(dir, MAX_PATH, "%s%s\\", root, plain);
	snprintf(file, MAX_PATH, "%s%s", dir, kGraffitiFile);
	return true;
}

// The folder made if it isn't there; its name without the backslash at the end
static bool MakeFolder(const char *dir) {
	char name[MAX_PATH];
	snprintf(name, sizeof name, "%s", dir);
	size_t n = strlen(name);
	if (n > 3 && name[n - 1] == '\\') name[n - 1] = 0;
	return CreateDirectoryA(name, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}

extern "C" DWORD WINAPI XCreateSaveGame(LPCSTR root, LPCWSTR name, DWORD disposition, DWORD flags, LPSTR pathOut, UINT size) {
	(void)flags;
	char dir[MAX_PATH], file[MAX_PATH];
	if (!Place(root, name, dir, file)) return ERROR_INVALID_PARAMETER;
	bool there = Exists(file);
	if (disposition == OPEN_EXISTING && !there) return ERROR_FILE_NOT_FOUND;
	if (disposition == CREATE_NEW && there) return ERROR_ALREADY_EXISTS;
	// (the folder of the saves too: it may have been deleted since the start)
	if (disposition != OPEN_EXISTING && !(MakeFolder(root) && MakeFolder(dir))) return GetLastError();
	if (pathOut) snprintf(pathOut, size, "%s", dir);
	return ERROR_SUCCESS;
}

extern "C" DWORD WINAPI XDeleteSaveGame(LPCSTR root, LPCWSTR name) {
	char dir[MAX_PATH], file[MAX_PATH];
	if (!Place(root, name, dir, file)) return ERROR_INVALID_PARAMETER;
	if (!Exists(file)) return ERROR_FILE_NOT_FOUND;
	if (!DeleteFileA(file)) return GetLastError();
	if (strcmp(dir, root)) {
		dir[strlen(dir) - 1] = 0;
		RemoveDirectoryA(dir);
	}
	return ERROR_SUCCESS;
}

/* ---- the saves of p296 and before ---- */

// The name in a save's SaveMeta.xbx (UTF-16, its "Name=" line)
static bool NameOf(const char *dir, WCHAR name[64]) {
	char path[MAX_PATH];
	snprintf(path, sizeof path, "%s\\SaveMeta.xbx", dir);
	HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (f == INVALID_HANDLE_VALUE) return false;
	WCHAR text[512];
	DWORD got = 0;
	ReadFile(f, text, sizeof text - sizeof(WCHAR), &got, NULL);
	CloseHandle(f);
	text[got / sizeof(WCHAR)] = 0;
	for (const WCHAR *p = text; *p; p++) {
		if (p[0] != 'N' || p[1] != 'a' || p[2] != 'm' || p[3] != 'e' || p[4] != '=') continue;
		int n = 0;
		for (p += 5; p[n] && p[n] != '\r' && p[n] != '\n' && n < 63; n++) name[n] = p[n];
		name[n] = 0;
		return true;
	}
	return false;
}

struct OldSaves {
	int count;              // saves of this game's
	bool progress;          // the game's own save among them
	ULONGLONG time;         // when that (or without it, any) was last written
};

// The saves in one title's folder, looked at, or copied to the new folder
static OldSaves Walk(const char *title, bool copy) {
	OldSaves r = {};
	char pattern[MAX_PATH];
	snprintf(pattern, sizeof pattern, "%s\\*", title);
	WIN32_FIND_DATAA folder;
	HANDLE find = FindFirstFileA(pattern, &folder);
	if (find == INVALID_HANDLE_VALUE) return r;
	do {
		if (folder.cFileName[0] == '.' || !(folder.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
		char old[MAX_PATH], dir[MAX_PATH], file[MAX_PATH], from[MAX_PATH];
		WCHAR name[64];
		snprintf(old, sizeof old, "%s\\%s", title, folder.cFileName);
		if (!NameOf(old, name) || !Place("U:\\", name, dir, file)) continue;
		bool progress = !strcmp(dir, "U:\\");
		snprintf(from, sizeof from, "%s\\%s", old, progress ? kProgressFile : kGraffitiFile);
		WIN32_FIND_DATAA save;
		HANDLE one = FindFirstFileA(from, &save);
		if (one == INVALID_HANDLE_VALUE) continue;
		FindClose(one);
		if (copy) {
			bool done = MakeFolder(dir) && CopyFileA(from, file, TRUE);
			port_log("saves: %s %s to Savegame\\%s\n", from + 3, done ? "copied" : "could not be copied", file + 3);
			if (!done) continue;
		}
		ULONGLONG time = (ULONGLONG)save.ftLastWriteTime.dwHighDateTime << 32 | save.ftLastWriteTime.dwLowDateTime;
		if (progress ? true : !r.progress && time > r.time) r.time = time;
		r.progress = r.progress || progress;
		r.count++;
	} while (FindNextFileA(find, &folder));
	FindClose(find);
	return r;
}

// At the start: the folder, and the first time the old saves, those of the release played last (a
// folder of several releases has a set for each)
extern "C" void host_saves_init(void) {
	if (Exists("U:\\")) return;
	if (!MakeFolder("U:\\")) {
		port_log("saves: the folder Savegame can't be made (error %lu): the game can't save\n", (unsigned long)GetLastError());
		return;
	}
	char best[MAX_PATH] = "";
	OldSaves most = {};
	int sets = 0;
	WIN32_FIND_DATAA title;
	HANDLE find = FindFirstFileA("D:\\UDATA\\*", &title);
	if (find == INVALID_HANDLE_VALUE) return;
	do {
		if (title.cFileName[0] == '.' || !(title.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
		char dir[MAX_PATH];
		snprintf(dir, sizeof dir, "D:\\UDATA\\%s", title.cFileName);
		OldSaves s = Walk(dir, false);
		if (!s.count) continue;
		sets++;
		if (!best[0] || s.progress > most.progress || (s.progress == most.progress && s.time > most.time)) {
			most = s;
			memcpy(best, dir, sizeof best);
		}
	} while (FindNextFileA(find, &title));
	FindClose(find);
	if (!best[0]) return;
	OldSaves got = Walk(best, true);
	if (sets > 1) port_log("saves: %d sets in UDATA, the one saved last taken: %s\n", sets, best + 3);
	if (!got.count) RemoveDirectoryA("U:");   // nothing came over: to be tried again at the next start
}
