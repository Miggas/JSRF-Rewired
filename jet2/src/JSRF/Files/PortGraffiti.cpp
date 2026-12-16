/* JSRF Rewired (port only, not part of the original game): bigger graffiti, as JSRF-Recomp's v310-v310k
(written again for the port).

The game doesn't draw a graffiti from its own file. At a stage's start the file manager packs them into
1024x1024 DXT3 sheets (readMarkPressOrTex's states): four bands of 256 pixels, each holding one
graffiti of each size at a fixed place (g_tagRects: x, y, width, height in 128-pixel cells; the band
adds 2 to y). CopyTagToImage copies the .prs just read (plain DXT3 of the slot's size, tagFile, its
size fileSize) into the sheet (g_combinedImage), or the player's own graffiti for a custom slot;
WriteCombinedImage0 / 1 write the finished sheet to the cache drive (JSRF_TEXS0/1.JTX), which the
stage loads as its graffiti textures. Every size there is fixed, so a bigger .prs came out scrambled.

Now a .prs 2, 4 or 8 times as wide and tall as its slot (a mod tool's) goes into the game's sheet
made small again, so the game sees what it always did, and is kept. When the sheet is written, a
sheet as many times bigger as its biggest graffiti is built from it (the game's sheet's blocks spread
out, which loses nothing, the big graffiti over their slots) and handed to the renderer as the
stand-in for the game's (render_tex_standin, matched by its bytes): the stage's sheet texture goes to
the GPU as the bigger one. Texture coordinates are 0..1, so walls, the HUD and the menus show the
detail with nothing else changed. A .grf beside the .prs (the graffiti select's picture of it, a
32-bit TGA, nothing lost) 2, 4 or 8 times the slot is used instead of the .prs's DXT3 when present:
then the bigger sheet goes up uncompressed (up to 4 times: 4096x4096).

The graffiti select reads its pictures from the .grf files (readMarkTex) and takes each to be its
slot's size: a bigger one is made its slot's size again in place (boxes averaged, the TGA's header
and size with it), and the big picture goes to the renderer as the stand-in for the texture the menu
makes of it (render_tex_standin_rgba, matched by its texels, both row orders).

RECOMP_HIRES_GRAFFITI=0 ([game] hires_graffiti=0) turns it off. */
#ifdef JSRF_PORT
#include "FileManager.hpp"
#include "SaveData.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
void port_log(const char * fmt, ...);
void render_tex_standin(const void * guest, size_t n, int w, int h, const void * data, size_t size);
void render_tex_standin_rgba(const void * small, int sw, int sh, const void * big, int w, int h);
void render_tex_standin_bgra(const void * guest, size_t n, int w, int h, const void * bgra);
void render_dxt3_decode(const void * src, int w, int h, void * bgra);
void render_dxt3_shrink(const void * src, int w, int h, int k, void * dst);
}
extern UINT g_tagRects[5][4];
extern char * g_MarkPressTextFilenames[150];
extern char * g_grfFileNames[175];

namespace {

const int kSheet = 1024;
const size_t kSheetBytes = 1024u * 1024u;   // DXT3: a byte a pixel

int On() {
	static int v = -1;
	if (v < 0) {
		const char * e = getenv("RECOMP_HIRES_GRAFFITI");
		v = !(e && e[0] == '0');
	}
	return v;
}

// the graffiti put in since the last sheet was written: the bigger ones only
struct Piece {
	int x, y, w, h;   // the slot, in the game's sheet's pixels
	int k;            // how many times bigger
	BYTE * dxt;       // (w k) x (h k) DXT3, or NULL
	BYTE * bgra;      // or from the .grf: B8G8R8A8, rows top first
};
const int kPieces = 16;
Piece s_pieces[kPieces];
int s_count;

void Clear() {
	for (int i = 0; i < s_count; i++) {
		free(s_pieces[i].dxt);
		free(s_pieces[i].bgra);
	}
	s_count = 0;
}

// DXT3 blocks: 16 bytes, 8 of alpha (4 bits a pixel), 4 of colours, 4 of indices (2 bits a pixel).
// Pixel (px, py) of block in put at (qx, qy) of block out.
void PixelCopy(const BYTE * in, int px, int py, BYTE * out, int qx, int qy) {
	int a = (in[px >> 1 | py << 1] >> ((px & 1) * 4)) & 15;
	int c = (in[12 + py] >> (px * 2)) & 3;
	BYTE * ab = &out[qx >> 1 | qy << 1];
	*ab = (BYTE)((*ab & ~(15 << ((qx & 1) * 4))) | a << ((qx & 1) * 4));
	out[12 + qy] = (BYTE)((out[12 + qy] & ~(3 << (qx * 2))) | c << (qx * 2));
}

// src (sw x sh, DXT3) made k times bigger into dst (rows dpitch bytes), each pixel a k x k square;
// each new block keeps the colours of the block its pixels come from, so nothing is lost
void DxtUp(const BYTE * src, int sw, int sh, int k, BYTE * dst, size_t dpitch) {
	int nbw = sw * k / 4, nbh = sh * k / 4;
	for (int by = 0; by < nbh; by++)
		for (int bx = 0; bx < nbw; bx++) {
			int ox = bx * 4 / k, oy = by * 4 / k;
			const BYTE * in = src + ((size_t)(oy / 4) * (size_t)(sw / 4) + (size_t)(ox / 4)) * 16;
			BYTE * out = dst + (size_t)by * dpitch + (size_t)bx * 16;
			memcpy(out + 8, in + 8, 4);
			for (int y = 0; y < 4; y++)
				for (int x = 0; x < 4; x++)
					PixelCopy(in, (bx * 4 + x) / k - (ox & ~3), (by * 4 + y) / k - (oy & ~3), out, x, y);
		}
}

// A whole file read with the game's own calls (its A: paths are the disc's); NULL when not there
BYTE * ReadAll(const char * path, DWORD * size) {
	HANDLE h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	DWORD n = GetFileSize(h, NULL), got = 0;
	BYTE * b = n != INVALID_FILE_SIZE && n >= 18 ? (BYTE *)malloc(n) : NULL;
	if (b && (!ReadFile(h, b, n, &got, NULL) || got != n)) { free(b); b = NULL; }
	CloseHandle(h);
	*size = n;
	return b;
}

// the .grf beside .prs number num, if it is a 32-bit TGA 2, 4 or 8 times sw x sh: B8G8R8A8, rows top
// first, its times in *k
BYTE * GrfBeside(UINT num, int sw, int sh, int * k) {
	if (num >= 150 || g_MarkPressTextFilenames[num] == NULL) return NULL;
	char path[160];
	strncpy(path, g_MarkPressTextFilenames[num], sizeof path - 5);
	path[sizeof path - 5] = 0;
	char * dot = strrchr(path, '.');
	if (dot == NULL || _stricmp(dot, ".prs")) return NULL;
	strcpy(dot, ".grf");
	DWORD n;
	BYTE * f = ReadAll(path, &n);
	if (f == NULL) return NULL;
	BYTE * out = NULL;
	if (f[2] == 2 && f[16] == 32) {
		int w = f[12] | f[13] << 8, h = f[14] | f[15] << 8, m;
		for (m = 2; m <= 8; m *= 2)
			if (w == sw * m && h == sh * m) break;
		size_t row = (size_t)w * 4, at = 18u + f[0];
		if (m <= 8 && at + row * h <= n && (out = (BYTE *)malloc(row * h)) != NULL) {
			for (int y = 0; y < h; y++) {   // TGA rows go bottom up unless bit 5 says not
				int dy = (f[17] & 0x20) ? y : h - 1 - y;
				memcpy(out + (size_t)dy * row, f + at + (size_t)y * row, row);
			}
			*k = m;
		} else if (m > 8 && (w != sw || h != sh)) {
			port_log("graffiti: %s is %dx%d, not 2, 4 or 8 times %dx%d: not used\n", path, w, h, sw, sh);
		}
	}
	free(f);
	return out;
}

// the bigger sheet, DXT3: the game's (g) spread out, the pieces' DXT3 over it
void SheetDxt(const BYTE * g, int k) {
	size_t pitch = (size_t)kSheet * k / 4 * 16;
	BYTE * big = (BYTE *)malloc(pitch * (size_t)(kSheet * k / 4));
	if (big == NULL) return;
	DxtUp(g, kSheet, kSheet, k, big, pitch);
	for (int i = 0; i < s_count; i++) {
		const Piece & p = s_pieces[i];
		if (p.dxt == NULL) continue;
		int f = k / p.k;
		BYTE * at = big + (size_t)(p.y * k / 4) * pitch + (size_t)(p.x * k / 4) * 16;
		if (f == 1) {
			size_t rb = (size_t)(p.w * p.k / 4) * 16;
			for (int row = 0; row < p.h * p.k / 4; row++)
				memcpy(at + (size_t)row * pitch, p.dxt + (size_t)row * rb, rb);
		} else {
			DxtUp(p.dxt, p.w * p.k, p.h * p.k, f, at, pitch);
		}
	}
	render_tex_standin(g, kSheetBytes, kSheet * k, kSheet * k, big, pitch * (size_t)(kSheet * k / 4));
	free(big);
}

// the bigger sheet uncompressed, when a piece has its .grf
void SheetBgra(const BYTE * g, int k) {
	const size_t W = (size_t)kSheet * k;
	DWORD * small = (DWORD *)malloc((size_t)kSheet * kSheet * 4);
	DWORD * big = (DWORD *)malloc(W * W * 4);
	if (small == NULL || big == NULL) {
		free(small);
		free(big);
		SheetDxt(g, k);
		return;
	}
	render_dxt3_decode(g, kSheet, kSheet, small);
	for (size_t y = 0; y < W; y++) {
		const DWORD * src = small + (y / k) * kSheet;
		DWORD * dst = big + y * W;
		for (size_t x = 0; x < W; x++) dst[x] = src[x / k];
	}
	for (int i = 0; i < s_count; i++) {
		const Piece & p = s_pieces[i];
		const size_t pw = (size_t)(p.w * p.k), ph = (size_t)(p.h * p.k);
		const int f = k / p.k;
		DWORD * pic = (DWORD *)p.bgra, * dec = NULL;
		if (pic == NULL && p.dxt != NULL && (dec = (DWORD *)malloc(pw * ph * 4)) != NULL) {
			render_dxt3_decode(p.dxt, (int)pw, (int)ph, dec);
			pic = dec;
		}
		if (pic == NULL) continue;
		for (size_t y = 0; y < ph * f; y++) {
			DWORD * dst = big + ((size_t)p.y * k + y) * W + (size_t)p.x * k;
			const DWORD * src = pic + (y / f) * pw;
			for (size_t x = 0; x < pw * f; x++) dst[x] = src[x / f];
		}
		free(dec);
	}
	render_tex_standin_bgra(g, kSheetBytes, (int)W, (int)W, big);
	free(small);
	free(big);
}

// "grf_1_01.grf" / "rpolice_04_31.grf": the size class (0-4) after the first '_', -1 none
int SizeClass(const char * name) {
	const char * b = strrchr(name, '\\');
	b = b ? b + 1 : name;
	const char * u = strchr(b, '_');
	if (u == NULL || u[1] < '0' || u[1] > '9') return -1;
	int c = atoi(u + 1);
	return c >= 0 && c <= 4 ? c : -1;
}

} // namespace

// CopyTagToImage is about to copy the graffiti just read into the sheet: a bigger one kept and made its
// slot's size in the game's buffer
void PortGraffitiTag(FileManager * fm, UINT size, UINT band) {
	if (!On() || size > 4 || fm->tagFile == NULL) return;
	int sx = (int)g_tagRects[size][0] * 128, sy = (int)(g_tagRects[size][1] + band * 2) * 128;
	int sw = (int)g_tagRects[size][2] * 128, sh = (int)g_tagRects[size][3] * 128;
	UINT need = (UINT)(sw * sh), have = fm->fileSize;
	if (sx + sw > kSheet || sy + sh > kSheet || have < need || s_count >= kPieces) return;
	if (g_SaveData.GetCustomTagSelected(fm->tagGangOrPlayer, (eTAGTYPE)fm->tagSize, fm->multiplayer)) return;
	int k;
	for (k = 2; k <= 8; k *= 2)
		if (have == need * (UINT)(k * k)) break;
	int pk = 0;
	BYTE * pic = GrfBeside(g_SaveData.GetSelectedTag(fm->tagGangOrPlayer, (eTAGTYPE)fm->tagSize, fm->multiplayer), sw, sh, &pk);
	BYTE * big = NULL;
	if (k <= 8) {   // the big one kept, the game's copy made small in place
		BYTE * small = (BYTE *)malloc(need);
		big = (BYTE *)malloc(have);
		if (big != NULL && small != NULL) {
			memcpy(big, fm->tagFile, have);
			render_dxt3_shrink(big, sw * k, sh * k, k, small);
			memcpy(fm->tagFile, small, need);
		} else {
			free(big);
			big = NULL;
		}
		free(small);
	}
	if (big == NULL && pic == NULL) return;
	Piece & p = s_pieces[s_count++];
	p.x = sx; p.y = sy; p.w = sw; p.h = sh;
	p.dxt = big != NULL && (pic == NULL || pk == k) ? big : NULL;
	if (big != NULL && p.dxt == NULL) free(big);
	p.bgra = pic;
	p.k = pic != NULL ? pk : k;
	port_log("graffiti: a %dx%d graffiti for the %dx%d slot at %d,%d (x%d%s)\n", sw * p.k, sh * p.k, sw, sh, sx, sy, p.k,
	         pic != NULL ? ", lossless from its .grf" : "");
}

// The finished sheet is about to be written: the bigger one built from it, for the renderer
void PortGraffitiSheet(const void * sheet) {
	if (On() && s_count && sheet != NULL) {
		const BYTE * g = (const BYTE *)sheet;
		int k = 1, lossless = 0;
		for (int i = 0; i < s_count; i++) {
			if (s_pieces[i].k > k) k = s_pieces[i].k;
			lossless |= s_pieces[i].bgra != NULL;
		}
		if (lossless && k <= 4) SheetBgra(g, k);
		else SheetDxt(g, k);
		port_log("graffiti: a sheet with %d bigger graffiti, %dx%d%s\n", s_count, kSheet * k, kSheet * k,
		         lossless && k <= 4 ? ", uncompressed" : "");
	}
	Clear();
}

// The graffiti select's picture just read (readMarkTex): a bigger one made its slot's size, the big one
// the stand-in for the texture the menu makes of it
void PortGraffitiMenuPicture(FileManager * fm) {
	UINT num = fm->markTexIndex, have = fm->fileSize;
	BYTE * p = (BYTE *)fm->markTexFile;
	if (!On() || num >= 175 || p == NULL || have < 18) return;
	int c = SizeClass(g_grfFileNames[num]);
	if (c < 0 || p[2] != 2 || p[16] != 32) return;
	UINT idl = p[0], w = p[12] | p[13] << 8, h = p[14] | p[15] << 8;
	UINT sw = g_tagRects[c][2] * 128, sh = g_tagRects[c][3] * 128;
	if (!sw || !sh || w <= sw) return;
	int k;
	for (k = 2; k <= 8; k *= 2)
		if (w == sw * (UINT)k && h == sh * (UINT)k) break;
	if (k > 8 || 18u + idl + w * h * 4 > have) return;
	UINT px = 18u + idl, tail = have - px - w * h * 4;   // a TGA footer, kept
	BYTE * big = (BYTE *)malloc((size_t)w * h * 4);
	if (big != NULL) memcpy(big, p + px, (size_t)w * h * 4);
	for (UINT y = 0; y < sh; y++)   // in place: row y only reads rows y k and after
		for (UINT x = 0; x < sw; x++) {
			UINT sum[4] = { 0, 0, 0, 0 };
			for (int j = 0; j < k; j++)
				for (int i = 0; i < k; i++) {
					const BYTE * s = p + px + ((size_t)(y * k + j) * w + (x * k + i)) * 4;
					for (int q = 0; q < 4; q++) sum[q] += s[q];
				}
			for (int q = 0; q < 4; q++)
				p[px + ((size_t)y * sw + x) * 4 + q] = (BYTE)((sum[q] + (UINT)(k * k) / 2) / (UINT)(k * k));
		}
	memmove(p + px + sw * sh * 4, p + px + w * h * 4, tail);
	p[12] = (BYTE)sw; p[13] = (BYTE)(sw >> 8);
	p[14] = (BYTE)sh; p[15] = (BYTE)(sh >> 8);
	fm->fileSize = px + sw * sh * 4 + tail;
	if (big != NULL) {   // the stand-in, in the file's row order and turned over (TGA rows go bottom up)
		BYTE * sf = (BYTE *)malloc((size_t)sw * sh * 4), * bf = (BYTE *)malloc((size_t)w * h * 4);
		render_tex_standin_rgba(p + px, (int)sw, (int)sh, big, (int)w, (int)h);
		if (sf != NULL && bf != NULL) {
			for (UINT y = 0; y < sh; y++) memcpy(sf + (size_t)y * sw * 4, p + px + (size_t)(sh - 1 - y) * sw * 4, (size_t)sw * 4);
			for (UINT y = 0; y < h; y++) memcpy(bf + (size_t)y * w * 4, big + (size_t)(h - 1 - y) * w * 4, (size_t)w * 4);
			render_tex_standin_rgba(sf, (int)sw, (int)sh, bf, (int)w, (int)h);
		}
		free(sf);
		free(bf);
		free(big);
	}
	port_log("graffiti: the graffiti select's picture %u: %ux%u made %ux%u (x%d)\n", num, w, h, sw, sh, k);
}
#endif
