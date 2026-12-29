// ============================================================================
//  MIP Editor  -  dark Amiga-style tile level editor
//  C++ / Win32 / GDI.  Saves EVERYTHING as plain text (.txt).
//
//  Features
//   * Load your own 16x16 tileset (BMP, or PNG via GDI+).
//   * Tile index 0 of the tileset is ALWAYS used as the background colour
//     (it is painted under every cell before any layer).
//   * 3 layers: Background, Main, Foreground (no parallax - they scroll together).
//   * 16x16 tiles.
//   * Levels saved/loaded as .txt.
//   * Select a rectangle of the level, save it as a .txt "part", and reuse it
//     later by loading + stamping it anywhere.
//   * Dark pixel-art Amiga look, fullscreen, grid toggle, zoom, undo.
//
//  Build (cross compile on Linux):
//     x86_64-w64-mingw32-windres res.rc -O coff -o res.o
//     x86_64-w64-mingw32-g++ -O2 -mwindows mipeditor.cpp res.o -o MIPEditor.exe \
//         -lgdiplus -luxtheme -lcomdlg32 -lgdi32 -luser32 -lkernel32 -lshell32
// ============================================================================
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <uxtheme.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <string>
#include <algorithm>
#include "resource.h"

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif

using std::vector;
using std::max;
using std::min;

// ----------------------------------------------------------------------------
//  Constants & enums
// ----------------------------------------------------------------------------
static const int TILE = 16;                 // tile size in pixels
enum Tool      { TOOL_PENCIL, TOOL_ERASER, TOOL_FILL, TOOL_PICK, TOOL_SELECT, TOOL_PART };
enum LayerIdx  { L_BG = 0, L_MAIN = 1, L_FG = 2 };

// ----------------------------------------------------------------------------
//  Globals
// ----------------------------------------------------------------------------
static HINSTANCE g_hinst    = NULL;
static HMENU     g_hMenu    = NULL;
static HACCEL    g_hAccel   = NULL;
static HWND g_hwndMain = NULL, g_hwndCanvas = NULL, g_hwndPalette = NULL, g_hwndStatus = NULL;
static HWND g_hwndTool[6] = { 0 };
static HWND g_hwndLayer[3] = { 0 };
static HWND g_hwndVis[3]   = { 0 };
static HWND g_hwndLblLayer = NULL, g_hwndLblVis = NULL;
static HFONT g_hFont = NULL;

// dark Amiga palette
static HBRUSH g_hbrBg     = NULL;   // window background
static HBRUSH g_hbrPanel  = NULL;   // palette / panels
static HBRUSH g_hbrCanvas = NULL;   // canvas background
static HBRUSH g_hbrSel    = NULL;   // selection fill
static HPEN   g_hPenSel   = NULL;   // selection outline
static COLORREF g_colText = RGB(225, 225, 240);
static COLORREF g_colAccent = RGB(255, 130, 40);   // copper orange
static COLORREF g_colAccent2 = RGB(90, 205, 255);  // cyan

// level state
static int  g_cols = 40, g_rows = 23;
static int  g_scale = 2;                       // screen px per tile = TILE*scale
static int  g_activeLayer = L_MAIN;
static bool g_vis[3] = { true, true, true };
static Tool g_tool = TOOL_PENCIL;
static int  g_curTile = 0;
static bool g_showGrid = true;
static bool g_dirty = false;
static bool g_fullscreen = false;
static DWORD g_savedStyle = 0;

static vector<int> g_layer[3];                // each length cols*rows, -1 = empty
static int  g_tileCount = 0, g_tileCols = 0, g_tileRows = 0;
static vector<HBITMAP> g_tiles;               // 16x16 DDBs
static HBITMAP g_srcBmp = NULL;
static char g_tilesetPath[MAX_PATH] = { 0 };
static char g_levelPath[MAX_PATH]   = { 0 };

// canvas scrolling (in screen pixels)
static int g_scrollX = 0, g_scrollY = 0;
static int g_paletteScroll = 0;

// selection / drag state
static bool g_selecting = false, g_drawing = false;
static int  g_selX = 0, g_selY = 0, g_selW = 0, g_selH = 0;
static int  g_anchorX = 0, g_anchorY = 0;
static int  g_hoverX = -1, g_hoverY = -1;

// reusable "part" buffer (selection copied / loaded, then stamped)
struct Part { int w = 0, h = 0; vector<int> L[3]; };
static Part g_part;
static bool g_hasPart = false;

// undo
struct Snap { vector<int> L[3]; };
static vector<Snap> g_undo;
static const size_t UNDO_MAX = 80;

// GDI+ token
static ULONG_PTR g_gdiToken = 0;

// forward declarations (defined further below)
static HBITMAP LoadPNGViaGDI(const char* path);
static void UpdateScrollInfo(HWND h);
static void UpdatePaletteScroll(HWND h);
static void CheckRadio();

// file dialog filters
static const char* FILTER_TXT  = "Text files (*.txt)\0*.txt\0All files (*.*)\0*.*\0\0";
static const char* FILTER_IMG  = "Images (*.bmp;*.png)\0*.bmp;*.png\0BMP (*.bmp)\0*.bmp\0PNG (*.png)\0*.png\0All files (*.*)\0*.*\0\0";
static const char* FILTER_BMP  = "Bitmap (*.bmp)\0*.bmp\0All files (*.*)\0*.*\0\0";

// ----------------------------------------------------------------------------
//  Small helpers
// ----------------------------------------------------------------------------
static int ToWide(const char* s, wchar_t* out, int outlen) {
    return MultiByteToWideChar(CP_ACP, 0, s, -1, out, outlen);
}
static bool LabelLine(const char* line, const char* label) {
    size_t n = strlen(label);
    if (strncmp(line, label, n) != 0) return false;
    const char* p = line + n;
    while (*p == ' ' || *p == '\t') ++p;
    return *p == 0 || *p == '\r' || *p == '\n';
}
static bool ValidTile(int v) {
    return v >= 0 && v < g_tileCount && v < (int)g_tiles.size() && g_tiles[v] != NULL;
}
static void SetPath(char* dest, const char* src) {
    if (!dest) return;
    if (!src) src = "";
    if (dest == src) {
        dest[MAX_PATH - 1] = 0;
        return;
    }
    strncpy(dest, src, MAX_PATH - 1);
    dest[MAX_PATH - 1] = 0;
}
static int cellSize() { return TILE * g_scale; }

static void UpdateTitle() {
    char t[600];
    const char* name = g_levelPath[0] ? g_levelPath : "Untitled";
    snprintf(t, sizeof(t), "MIP Editor - %s%s", name, g_dirty ? " *" : "");
    SetWindowTextA(g_hwndMain, t);
}

static void UpdateStatus() {
    if (!g_hwndStatus) return;
    const char* toolname[6] = { "Pencil", "Eraser", "Fill", "Pick", "Select", "Paste" };
    const char* layname[3]  = { "Background", "Main", "Foreground" };
    char s[300];
    snprintf(s, sizeof(s),
        "Tool: %s | Layer: %s | Tile: %d/%d | Zoom: %dx | Cell: %d,%d | Tileset: %s%s",
        toolname[g_tool], layname[g_activeLayer], g_curTile, g_tileCount, g_scale,
        g_hoverX, g_hoverY, g_tilesetPath[0] ? g_tilesetPath : "(none)",
        g_hasPart ? " | Part ready (click to stamp)" : "");
    SetWindowTextA(g_hwndStatus, s);
}

static void SetLayerVal(int L, int x, int y, int v) {
    if (x < 0 || y < 0 || x >= g_cols || y >= g_rows) return;
    g_layer[L][y * g_cols + x] = v;
    g_dirty = true;
}
static int GetLayerVal(int L, int x, int y) {
    if (x < 0 || y < 0 || x >= g_cols || y >= g_rows) return -1;
    return g_layer[L][y * g_cols + x];
}

static void AllocLevel() {
    int n = g_cols * g_rows;
    for (int i = 0; i < 3; i++) g_layer[i].assign(n, -1);
}

// ----------------------------------------------------------------------------
//  Undo
// ----------------------------------------------------------------------------
static void PushUndo() {
    Snap s;
    for (int i = 0; i < 3; i++) s.L[i] = g_layer[i];
    g_undo.push_back(s);
    if (g_undo.size() > UNDO_MAX) g_undo.erase(g_undo.begin());
}
static void Undo() {
    if (g_undo.empty()) return;
    Snap s = g_undo.back();
    g_undo.pop_back();
    for (int i = 0; i < 3; i++) g_layer[i] = s.L[i];
    g_dirty = true;
    InvalidateRect(g_hwndCanvas, NULL, TRUE);
    UpdateTitle(); UpdateStatus();
}

// ----------------------------------------------------------------------------
//  Image loading
// ----------------------------------------------------------------------------
static HBITMAP LoadBMPFile(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    BITMAPFILEHEADER bf;
    if (fread(&bf, sizeof(bf), 1, f) != 1) { fclose(f); return NULL; }
    if (bf.bfType != 0x4D42) { fclose(f); return NULL; }
    BITMAPINFOHEADER bi;
    if (fread(&bi, sizeof(bi), 1, f) != 1) { fclose(f); return NULL; }
    int w = bi.biWidth, h = abs(bi.biHeight);
    int bpp = bi.biBitCount;
    if (!(bpp == 24 || bpp == 32)) { fclose(f); return NULL; }
    int srcRow = ((w * bpp / 8 + 3) & ~3);
    vector<unsigned char> src((size_t)srcRow * h);
    fseek(f, bf.bfOffBits, SEEK_SET);
    if (fread(src.data(), 1, src.size(), f) != src.size()) { fclose(f); return NULL; }
    fclose(f);

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;          // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP hb = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, hdc);
    if (!hb) return NULL;

    unsigned char* dst = (unsigned char*)bits;
    int dstRow = w * 4;
    for (int y = 0; y < h; y++) {
        int sy = (bi.biHeight > 0) ? (h - 1 - y) : y;   // flip BMP bottom-up rows
        unsigned char* srow = &src[(size_t)sy * srcRow];
        unsigned char* drow = dst + (size_t)y * dstRow;
        for (int x = 0; x < w; x++) {
            unsigned char* s = srow + x * (bpp / 8);
            unsigned char* d = drow + x * 4;
            d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = (bpp == 32) ? s[3] : 255;
        }
    }
    return hb;
}

static HBITMAP LoadImageFile(const char* path) {
    // GDI+ handles BMP and PNG (including paletted BMPs).  The small BMP
    // reader below is a fallback for systems where GDI+ is unavailable.
    HBITMAP h = LoadPNGViaGDI(path);
    if (h) return h;
    return LoadBMPFile(path);
}

static void FreeTiles() {
    for (HBITMAP b : g_tiles) if (b) DeleteObject(b);
    g_tiles.clear();
    g_tileCount = 0; g_tileCols = 0; g_tileRows = 0;
    if (g_srcBmp) { DeleteObject(g_srcBmp); g_srcBmp = NULL; }
}

static void SliceTiles(HBITMAP src) {
    if (!src) return;
    BITMAP bm; GetObject(src, sizeof(bm), &bm);
    int w = bm.bmWidth, h = bm.bmHeight;
    g_tileCols = w / TILE; g_tileRows = h / TILE;
    if (g_tileCols < 1 || g_tileRows < 1) return;
    g_tileCount = g_tileCols * g_tileRows;
    g_tiles.assign(g_tileCount, NULL);
    HDC hdc = GetDC(NULL);
    HDC srcdc = CreateCompatibleDC(hdc);
    HDC dstdc = CreateCompatibleDC(hdc);
    HBITMAP oldsrc = (HBITMAP)SelectObject(srcdc, src);
    for (int ty = 0; ty < g_tileRows; ty++) {
        for (int tx = 0; tx < g_tileCols; tx++) {
            int idx = ty * g_tileCols + tx;
            HBITMAP tb = CreateCompatibleBitmap(hdc, TILE, TILE);
            HBITMAP olddst = (HBITMAP)SelectObject(dstdc, tb);
            BitBlt(dstdc, 0, 0, TILE, TILE, srcdc, tx * TILE, ty * TILE, SRCCOPY);
            SelectObject(dstdc, olddst);
            g_tiles[idx] = tb;
        }
    }
    SelectObject(srcdc, oldsrc);
    DeleteDC(srcdc); DeleteDC(dstdc); ReleaseDC(NULL, hdc);
}

static void LoadTileset(const char* path) {
    char sourcePath[MAX_PATH];
    SetPath(sourcePath, path);
    FreeTiles();
    g_tilesetPath[0] = 0;
    HBITMAP src = LoadImageFile(sourcePath);
    if (!src) {
        MessageBoxA(g_hwndMain, "Could not load tileset image.\nSupported: BMP (and PNG on most systems).",
                    "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    g_srcBmp = src;
    SliceTiles(src);
    if (g_tileCount == 0) {
        MessageBoxA(g_hwndMain, "Tileset contains no 16x16 tiles.", "MIP Editor", MB_OK | MB_ICONERROR);
        FreeTiles();
        return;
    }
    SetPath(g_tilesetPath, sourcePath);
    g_curTile = 0;
    g_paletteScroll = 0;
    UpdatePaletteScroll(g_hwndPalette);
    InvalidateRect(g_hwndPalette, NULL, TRUE);
    InvalidateRect(g_hwndCanvas, NULL, TRUE);
    UpdateStatus(); UpdateTitle();
}

// ----------------------------------------------------------------------------
//  Text (txt) save / load
// ----------------------------------------------------------------------------
static bool ReadBlock(FILE* f, int w, int h, vector<int>& out) {
    if (w < 1 || h < 1) return false;
    out.assign((size_t)w * h, -1);
    char line[16384];
    for (int y = 0; y < h; y++) {
        if (!fgets(line, sizeof(line), f)) return false;
        char* p = line;
        for (int x = 0; x < w; x++) {
            while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
            if (*p == 0) return false;
            char* end = NULL;
            long value = strtol(p, &end, 10);
            if (end == p) return false;
            out[(size_t)y * w + x] = (int)value;
            p = end;
        }
    }
    return true;
}

static bool WriteLayers(FILE* f, int w, int h, const vector<int> L[3]) {
    const char* names[3] = { "BG", "MAIN", "FG" };
    for (int l = 0; l < 3; l++) {
        fprintf(f, "%s\n", names[l]);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                fprintf(f, "%d%c", L[l][(size_t)y * w + x], (x == w - 1) ? '\n' : ' ');
            }
        }
    }
    return true;
}

static bool SaveLevel(const char* path) {
    FILE* f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "MIPL1\n");
    fprintf(f, "COLS %d\n", g_cols);
    fprintf(f, "ROWS %d\n", g_rows);
    fprintf(f, "TILESET %s\n", g_tilesetPath);
    fprintf(f, "TILESIZE %d\n", TILE);
    WriteLayers(f, g_cols, g_rows, g_layer);
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false;
    if (!ok) return false;
    SetPath(g_levelPath, path);
    g_dirty = false; UpdateTitle();
    return true;
}

static bool LoadLevel(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[16384];
    if (!fgets(line, sizeof(line), f) || strncmp(line, "MIPL1", 5) != 0) {
        fclose(f);
        return false;
    }

    int cols = 40, rows = 23;
    char tileset[MAX_PATH] = { 0 };
    vector<int> data[3];
    bool seen[3] = { false, false, false };
    bool ok = true;

    while (ok && fgets(line, sizeof(line), f)) {
        if (strncmp(line, "COLS ", 5) == 0) {
            ok = sscanf(line, "COLS %d", &cols) == 1;
        } else if (strncmp(line, "ROWS ", 5) == 0) {
            ok = sscanf(line, "ROWS %d", &rows) == 1;
        } else if (strncmp(line, "TILESET ", 8) == 0) {
            char* p = line + 8;
            while (*p == ' ') ++p;
            p[strcspn(p, "\r\n")] = 0;
            SetPath(tileset, p);
        } else if (LabelLine(line, "BG") || LabelLine(line, "MAIN") || LabelLine(line, "FG")) {
            int l = LabelLine(line, "BG") ? L_BG : (LabelLine(line, "MAIN") ? L_MAIN : L_FG);
            if (cols < 1 || rows < 1 || cols > 4096 || rows > 4096 ||
                !ReadBlock(f, cols, rows, data[l])) {
                ok = false;
            } else {
                seen[l] = true;
            }
        }
    }
    fclose(f);
    if (!ok || !seen[0] || !seen[1] || !seen[2] ||
        cols < 1 || rows < 1 || cols > 4096 || rows > 4096) return false;

    g_cols = cols;
    g_rows = rows;
    for (int i = 0; i < 3; ++i) g_layer[i] = data[i];
    g_undo.clear();
    if (tileset[0]) {
        SetPath(g_tilesetPath, tileset);
        LoadTileset(g_tilesetPath);
    }
    g_scrollX = g_scrollY = 0;
    g_selW = g_selH = 0;
    g_hoverX = g_hoverY = -1;
    g_dirty = false;
    SetPath(g_levelPath, path);
    UpdateTitle();
    InvalidateRect(g_hwndCanvas, NULL, TRUE);
    InvalidateRect(g_hwndPalette, NULL, TRUE);
    UpdateScrollInfo(g_hwndCanvas);
    UpdateStatus();
    return true;
}

static bool SavePart(const char* path) {
    if (g_selW <= 0 || g_selH <= 0) return false;
    FILE* f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "MIPP1\nW %d\nH %d\n", g_selW, g_selH);
    vector<int> L[3];
    for (int l = 0; l < 3; l++) {
        L[l].assign((size_t)g_selW * g_selH, -1);
        for (int y = 0; y < g_selH; y++)
            for (int x = 0; x < g_selW; x++)
                L[l][(size_t)y * g_selW + x] = GetLayerVal(l, g_selX + x, g_selY + y);
    }
    WriteLayers(f, g_selW, g_selH, L);
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool LoadPart(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[16384];
    if (!fgets(line, sizeof(line), f) || strncmp(line, "MIPP1", 5) != 0) {
        fclose(f);
        return false;
    }
    int w = 0, h = 0;
    vector<int> data[3];
    bool seen[3] = { false, false, false };
    bool ok = true;
    while (ok && fgets(line, sizeof(line), f)) {
        if (strncmp(line, "W ", 2) == 0) {
            ok = sscanf(line, "W %d", &w) == 1;
        } else if (strncmp(line, "H ", 2) == 0) {
            ok = sscanf(line, "H %d", &h) == 1;
        } else if (LabelLine(line, "BG") || LabelLine(line, "MAIN") || LabelLine(line, "FG")) {
            int l = LabelLine(line, "BG") ? L_BG : (LabelLine(line, "MAIN") ? L_MAIN : L_FG);
            if (w < 1 || h < 1 || w > 4096 || h > 4096 ||
                !ReadBlock(f, w, h, data[l])) {
                ok = false;
            } else {
                seen[l] = true;
            }
        }
    }
    fclose(f);
    if (!ok || !seen[0] || !seen[1] || !seen[2] || w < 1 || h < 1 || w > 4096 || h > 4096)
        return false;
    g_part.w = w;
    g_part.h = h;
    for (int i = 0; i < 3; ++i) g_part.L[i] = data[i];
    g_hasPart = true;
    g_tool = TOOL_PART;
    UpdateStatus();
    return true;
}

static void CopyPart() {
    if (g_selW <= 0 || g_selH <= 0) {
        MessageBoxA(g_hwndMain, "Make a selection first (Select tool, then drag a rectangle).",
                    "MIP Editor", MB_OK | MB_ICONINFORMATION);
        return;
    }
    g_part.w = g_selW; g_part.h = g_selH;
    for (int l = 0; l < 3; l++) {
        g_part.L[l].assign((size_t)g_selW * g_selH, -1);
        for (int y = 0; y < g_selH; y++)
            for (int x = 0; x < g_selW; x++)
                g_part.L[l][(size_t)y * g_selW + x] = GetLayerVal(l, g_selX + x, g_selY + y);
    }
    g_hasPart = true; g_tool = TOOL_PART;
    UpdateStatus();
}

static void StampPart(int cx, int cy) {
    if (!g_hasPart) return;
    PushUndo();
    for (int l = 0; l < 3; l++)
        for (int y = 0; y < g_part.h; y++)
            for (int x = 0; x < g_part.w; x++)
                SetLayerVal(l, cx + x, cy + y, g_part.L[l][(size_t)y * g_part.w + x]);
    InvalidateRect(g_hwndCanvas, NULL, TRUE);
    UpdateTitle(); UpdateStatus();
}

// ----------------------------------------------------------------------------
//  Flood fill (on active layer)
// ----------------------------------------------------------------------------
static void FloodFill(int L, int x, int y, int nv) {
    int target = GetLayerVal(L, x, y);
    if (target == nv) return;
    vector<int> stk;
    stk.push_back(y * g_cols + x);
    while (!stk.empty()) {
        int idx = stk.back(); stk.pop_back();
        if (g_layer[L][idx] != target) continue;
        g_layer[L][idx] = nv;
        int cx = idx % g_cols, cy = idx / g_cols;
        if (cx > 0        && g_layer[L][idx - 1] == target) stk.push_back(idx - 1);
        if (cx < g_cols-1 && g_layer[L][idx + 1] == target) stk.push_back(idx + 1);
        if (cy > 0        && g_layer[L][idx - g_cols] == target) stk.push_back(idx - g_cols);
        if (cy < g_rows-1 && g_layer[L][idx + g_cols] == target) stk.push_back(idx + g_cols);
    }
    g_dirty = true;
}

// ----------------------------------------------------------------------------
//  File dialogs
// ----------------------------------------------------------------------------
static bool OpenDlg(char* out, const char* filter, const char* defext) {
    OPENFILENAMEA ofn; memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwndMain; ofn.hInstance = g_hinst;
    ofn.lpstrFilter = filter; ofn.lpstrFile = out; ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY; ofn.lpstrDefExt = defext;
    return GetOpenFileNameA(&ofn) != 0;
}
static bool SaveDlg(char* out, const char* filter, const char* defext) {
    OPENFILENAMEA ofn; memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwndMain; ofn.hInstance = g_hinst;
    ofn.lpstrFilter = filter; ofn.lpstrFile = out; ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT; ofn.lpstrDefExt = defext;
    return GetSaveFileNameA(&ofn) != 0;
}

// ----------------------------------------------------------------------------
//  BMP export (composite the 3 layers + background tile)
// ----------------------------------------------------------------------------
static bool WriteBMPFile(const char* path, HBITMAP hb) {
    BITMAP bm; GetObject(hb, sizeof(bm), &bm);
    int W = bm.bmWidth, H = bm.bmHeight;
    BITMAPINFO bmi; memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H;          // top-down read
    bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
    vector<unsigned char> buf((size_t)W * H * 4);
    HDC hdc = GetDC(NULL);
    if (!GetDIBits(hdc, hb, 0, H, buf.data(), &bmi, DIB_RGB_COLORS)) { ReleaseDC(NULL, hdc); return false; }
    ReleaseDC(NULL, hdc);
    // BMP export is opaque; do not leave undefined alpha bytes in 32bpp output.
    for (size_t i = 3; i < buf.size(); i += 4) buf[i] = 255;

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    BITMAPFILEHEADER bf;
    bf.bfType = 0x4D42;
    int rowBytes = W * 4;
    int dataSize = rowBytes * H;
    bf.bfSize = sizeof(bf) + sizeof(BITMAPINFOHEADER) + dataSize;
    bf.bfReserved1 = 0; bf.bfReserved2 = 0;
    bf.bfOffBits = sizeof(bf) + sizeof(BITMAPINFOHEADER);
    fwrite(&bf, sizeof(bf), 1, f);
    bmi.bmiHeader.biHeight = H;           // standard bottom-up in file
    fwrite(&bmi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
    for (int y = H - 1; y >= 0; y--)      // reverse to store bottom-up
        fwrite(&buf[(size_t)y * rowBytes], 1, rowBytes, f);
    fclose(f);
    return true;
}

static void ExportBMP() {
    if (!ValidTile(0)) {
        MessageBoxA(g_hwndMain, "Load a tileset first.", "MIP Editor", MB_OK | MB_ICONINFORMATION);
        return;
    }
    char path[MAX_PATH] = { 0 };
    if (!SaveDlg(path, FILTER_BMP, "bmp")) return;
    int es = 2;
    int cell = TILE * es;
    if (g_cols > 32767 / cell || g_rows > 32767 / cell) {
        MessageBoxA(g_hwndMain, "Level is too large to export as one BMP.", "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    int W = g_cols * cell, H = g_rows * cell;
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC hdc = GetDC(NULL);
    HBITMAP hb = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!hb) {
        ReleaseDC(NULL, hdc);
        MessageBoxA(g_hwndMain, "Could not allocate the export bitmap.", "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    HDC dst = CreateCompatibleDC(hdc);
    HDC src = CreateCompatibleDC(hdc);
    HGDIOBJ oldDst = SelectObject(dst, hb);
    HGDIOBJ oldSrc = SelectObject(src, g_tiles[0]);
    RECT all = { 0, 0, W, H };
    FillRect(dst, &all, g_hbrCanvas);
    for (int y = 0; y < g_rows; y++) {
        for (int x = 0; x < g_cols; x++) {
            int sx = x * cell, sy = y * cell;
            SelectObject(src, g_tiles[0]);
            StretchBlt(dst, sx, sy, cell, cell, src, 0, 0, TILE, TILE, SRCCOPY);
            for (int l = 0; l < 3; l++) {
                int v = GetLayerVal(l, x, y);
                if (g_vis[l] && ValidTile(v)) {
                    SelectObject(src, g_tiles[v]);
                    StretchBlt(dst, sx, sy, cell, cell, src, 0, 0, TILE, TILE, SRCCOPY);
                }
            }
        }
    }
    SelectObject(src, oldSrc);
    SelectObject(dst, oldDst);
    DeleteDC(src);
    DeleteDC(dst);
    ReleaseDC(NULL, hdc);
    if (WriteBMPFile(path, hb)) {
        MessageBoxA(g_hwndMain, "Level exported as BMP.", "MIP Editor", MB_OK);
    } else {
        MessageBoxA(g_hwndMain, "Could not write the BMP file.", "MIP Editor", MB_OK | MB_ICONERROR);
    }
    DeleteObject(hb);
}

// ----------------------------------------------------------------------------
//  Layout / scroll
// ----------------------------------------------------------------------------
static void UpdateScrollInfo(HWND h) {
    if (!h) return;
    RECT r; GetClientRect(h, &r);
    int cw = g_cols * cellSize(), ch = g_rows * cellSize();
    int maxX = max(0, cw - (int)r.right);
    int maxY = max(0, ch - (int)r.bottom);
    g_scrollX = max(0, min(g_scrollX, maxX));
    g_scrollY = max(0, min(g_scrollY, maxY));
    SCROLLINFO si; memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si); si.fMask = SIF_ALL;
    si.nMin = 0; si.nMax = cw > 0 ? cw - 1 : 0; si.nPage = r.right; si.nPos = g_scrollX;
    SetScrollInfo(h, SB_HORZ, &si, TRUE);
    si.nMax = ch > 0 ? ch - 1 : 0; si.nPage = r.bottom; si.nPos = g_scrollY;
    SetScrollInfo(h, SB_VERT, &si, TRUE);
}

static void Layout() {
    RECT r; GetClientRect(g_hwndMain, &r);
    int W = r.right, H = r.bottom;
    int tbH = 34, stH = 22;
    int palW = 184, layW = 156;
    int top = tbH;

    // toolbar row
    int bw = 84, bgap = 4, bx = 4, by = 3, bh = 28;
    const char* tlab[6] = { "Pencil", "Eraser", "Fill", "Pick", "Select", "Paste" };
    for (int i = 0; i < 6; i++) {
        if (!g_hwndTool[i]) {
            g_hwndTool[i] = CreateWindowA("BUTTON", tlab[i],
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_FLAT,
                bx + i * (bw + bgap), by, bw, bh, g_hwndMain,
                (HMENU)(INT_PTR)(IDC_TOOL_BASE + 1 + i), g_hinst, NULL);
            SetWindowTheme(g_hwndTool[i], L"", L"");
            SendMessageA(g_hwndTool[i], WM_SETFONT, (WPARAM)g_hFont, TRUE);
        } else {
            MoveWindow(g_hwndTool[i], bx + i * (bw + bgap), by, bw, bh, TRUE);
        }
    }

    // palette (left)
    if (g_hwndPalette) {
        MoveWindow(g_hwndPalette, 0, top, palW, H - stH - top, TRUE);
        UpdatePaletteScroll(g_hwndPalette);
    }

    // canvas (middle)
    if (g_hwndCanvas) MoveWindow(g_hwndCanvas, palW, top, W - palW - layW, H - stH - top, TRUE);

    // layer panel (right)
    int rx = W - layW + 8;
    if (!g_hwndLblLayer) {
        g_hwndLblLayer = CreateWindowA("STATIC", "ACTIVE LAYER", WS_CHILD | WS_VISIBLE | SS_LEFT,
            rx, top + 4, layW - 12, 16, g_hwndMain, NULL, g_hinst, NULL);
        SendMessageA(g_hwndLblLayer, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        const char* ln[3] = { "Background", "Main", "Foreground" };
        for (int i = 0; i < 3; i++) {
            g_hwndLayer[i] = CreateWindowA("BUTTON", ln[i],
                WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP : 0),
                rx, top + 22 + i * 20, layW - 12, 18, g_hwndMain,
                (HMENU)(INT_PTR)(IDC_LAYER_BASE + 1 + i), g_hinst, NULL);
            SetWindowTheme(g_hwndLayer[i], L"", L"");
            SendMessageA(g_hwndLayer[i], WM_SETFONT, (WPARAM)g_hFont, TRUE);
            if (i == g_activeLayer) SendMessageA(g_hwndLayer[i], BM_SETCHECK, BST_CHECKED, 0);
        }
        g_hwndLblVis = CreateWindowA("STATIC", "VISIBLE", WS_CHILD | WS_VISIBLE | SS_LEFT,
            rx, top + 100, layW - 12, 16, g_hwndMain, NULL, g_hinst, NULL);
        SendMessageA(g_hwndLblVis, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        const char* vn[3] = { "Bg", "Main", "Fg" };
        for (int i = 0; i < 3; i++) {
            g_hwndVis[i] = CreateWindowA("BUTTON", vn[i],
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | (i == 0 ? WS_GROUP : 0),
                rx, top + 118 + i * 20, layW - 12, 18, g_hwndMain,
                (HMENU)(INT_PTR)(IDC_VIS_BASE + 1 + i), g_hinst, NULL);
            SetWindowTheme(g_hwndVis[i], L"", L"");
            SendMessageA(g_hwndVis[i], WM_SETFONT, (WPARAM)g_hFont, TRUE);
            SendMessageA(g_hwndVis[i], BM_SETCHECK, g_vis[i] ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    } else {
        MoveWindow(g_hwndLblLayer, rx, top + 4, layW - 12, 16, TRUE);
        for (int i = 0; i < 3; i++) MoveWindow(g_hwndLayer[i], rx, top + 22 + i * 20, layW - 12, 18, TRUE);
        MoveWindow(g_hwndLblVis, rx, top + 100, layW - 12, 16, TRUE);
        for (int i = 0; i < 3; i++) MoveWindow(g_hwndVis[i], rx, top + 118 + i * 20, layW - 12, 18, TRUE);
    }

    // status (bottom)
    if (g_hwndStatus) MoveWindow(g_hwndStatus, 0, H - stH, W, stH, TRUE);
}

static void ToggleFullscreen() {
    g_fullscreen = !g_fullscreen;
    if (g_fullscreen) {
        g_savedStyle = GetWindowLongPtrA(g_hwndMain, GWL_STYLE);
        SetMenu(g_hwndMain, NULL);
        SetWindowLongPtrA(g_hwndMain, GWL_STYLE,
            g_savedStyle & ~(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MAXIMIZEBOX | WS_MINIMIZEBOX));
        HMONITOR hm = MonitorFromWindow(g_hwndMain, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi; mi.cbSize = sizeof(mi); GetMonitorInfo(hm, &mi);
        SetWindowPos(g_hwndMain, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
            mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
            SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        SetWindowLongPtrA(g_hwndMain, GWL_STYLE, g_savedStyle);
        SetMenu(g_hwndMain, g_hMenu);
        ShowWindow(g_hwndMain, SW_RESTORE);
        SetWindowPos(g_hwndMain, HWND_TOP, 0, 0, 1200, 760, SWP_FRAMECHANGED);
    }
    Layout();
    UpdateScrollInfo(g_hwndCanvas);
    InvalidateRect(g_hwndCanvas, NULL, TRUE);
}

// ----------------------------------------------------------------------------
//  Canvas window procedure
// ----------------------------------------------------------------------------
static LRESULT CALLBACK CanvasProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_hbrCanvas);

        if (g_tiles.empty() || !g_tiles[0]) {
            SetTextColor(hdc, g_colAccent2);
            SetBkMode(hdc, TRANSPARENT);
            DrawTextA(hdc, "Load a tileset:  File > Load Tileset", -1, &rc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            EndPaint(hwnd, &ps);
            return 0;
        }

        int cell = cellSize();
        HDC mem = CreateCompatibleDC(hdc);
        int firstCol = max(0, g_scrollX / cell);
        int firstRow = max(0, g_scrollY / cell);
        int lastCol = min(g_cols - 1, (int)((g_scrollX + rc.right) / cell));
        int lastRow = min(g_rows - 1, (int)((g_scrollY + rc.bottom) / cell));

        for (int y = firstRow; y <= lastRow; y++) {
            for (int x = firstCol; x <= lastCol; x++) {
                int sx = x * cell - g_scrollX;
                int sy = y * cell - g_scrollY;
                int i = y * g_cols + x;
                HBITMAP o = (HBITMAP)SelectObject(mem, g_tiles[0]);   // background tile (always)
                SetStretchBltMode(hdc, COLORONCOLOR);
                StretchBlt(hdc, sx, sy, cell, cell, mem, 0, 0, TILE, TILE, SRCCOPY);
                if (g_vis[L_BG]   && ValidTile(g_layer[L_BG][i]))   { SelectObject(mem, g_tiles[g_layer[L_BG][i]]);   StretchBlt(hdc, sx, sy, cell, cell, mem, 0, 0, TILE, TILE, SRCCOPY); }
                if (g_vis[L_MAIN] && ValidTile(g_layer[L_MAIN][i])) { SelectObject(mem, g_tiles[g_layer[L_MAIN][i]]); StretchBlt(hdc, sx, sy, cell, cell, mem, 0, 0, TILE, TILE, SRCCOPY); }
                if (g_vis[L_FG]   && ValidTile(g_layer[L_FG][i]))   { SelectObject(mem, g_tiles[g_layer[L_FG][i]]);   StretchBlt(hdc, sx, sy, cell, cell, mem, 0, 0, TILE, TILE, SRCCOPY); }
                SelectObject(mem, o);

                if (g_showGrid) {
                    HPEN gp = CreatePen(PS_SOLID, 1, RGB(70, 64, 92));
                    HPEN op = (HPEN)SelectObject(hdc, gp);
                    MoveToEx(hdc, sx, sy, NULL); LineTo(hdc, sx + cell, sy);
                    MoveToEx(hdc, sx, sy, NULL); LineTo(hdc, sx, sy + cell);
                    SelectObject(hdc, op); DeleteObject(gp);
                }
            }
        }
        DeleteDC(mem);

        // selection rectangle
        if (g_selW > 0 && g_selH > 0) {
            int sx = g_selX * cell - g_scrollX;
            int sy = g_selY * cell - g_scrollY;
            HPEN op = (HPEN)SelectObject(hdc, g_hPenSel);
            SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, sx, sy, sx + g_selW * cell, sy + g_selH * cell);
            SelectObject(hdc, op);
        }

        // part preview while stamping
        if (g_tool == TOOL_PART && g_hasPart && g_hoverX >= 0) {
            int sx = g_hoverX * cell - g_scrollX;
            int sy = g_hoverY * cell - g_scrollY;
            HPEN op = (HPEN)SelectObject(hdc, g_hPenSel);
            SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, sx, sy, sx + g_part.w * cell, sy + g_part.h * cell);
            SelectObject(hdc, op);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        if (g_tiles.empty() || !g_tiles[0]) break;
        int cell = cellSize();
        int cx = (GET_X_LPARAM(lParam) + g_scrollX) / cell;
        int cy = (GET_Y_LPARAM(lParam) + g_scrollY) / cell;
        if (cx < 0 || cy < 0 || cx >= g_cols || cy >= g_rows) break;

        if (g_tool == TOOL_PART) {
            StampPart(cx, cy);
            break;
        }
        if (g_tool == TOOL_PICK) {
            int v = GetLayerVal(g_activeLayer, cx, cy);
            if (ValidTile(v)) { g_curTile = v; InvalidateRect(g_hwndPalette, NULL, TRUE); }
            UpdateStatus();
            break;
        }
        if (g_tool == TOOL_FILL) {
            PushUndo();
            FloodFill(g_activeLayer, cx, cy, g_curTile);
            InvalidateRect(hwnd, NULL, TRUE); UpdateTitle();
            break;
        }
        if (g_tool == TOOL_SELECT) {
            g_selecting = true;
            g_anchorX = cx; g_anchorY = cy;
            g_selX = cx; g_selY = cy; g_selW = 1; g_selH = 1;
            SetCapture(hwnd);
            InvalidateRect(hwnd, NULL, TRUE);
            break;
        }
        // pencil / eraser
        PushUndo();
        g_drawing = true;
        SetCapture(hwnd);
        SetLayerVal(g_activeLayer, cx, cy, (g_tool == TOOL_ERASER) ? -1 : g_curTile);
        InvalidateRect(hwnd, NULL, TRUE); UpdateTitle();
        break;
    }

    case WM_MOUSEMOVE: {
        int cell = cellSize();
        int cx = (GET_X_LPARAM(lParam) + g_scrollX) / cell;
        int cy = (GET_Y_LPARAM(lParam) + g_scrollY) / cell;
        bool changed = (cx != g_hoverX || cy != g_hoverY);
        g_hoverX = cx; g_hoverY = cy;
        int editX = max(0, min(cx, g_cols - 1));
        int editY = max(0, min(cy, g_rows - 1));
        if (g_drawing && (g_tool == TOOL_PENCIL || g_tool == TOOL_ERASER)) {
            SetLayerVal(g_activeLayer, editX, editY, (g_tool == TOOL_ERASER) ? -1 : g_curTile);
            InvalidateRect(hwnd, NULL, TRUE); UpdateTitle();
        } else if (g_selecting) {
            int x0 = min(g_anchorX, editX), y0 = min(g_anchorY, editY);
            int x1 = max(g_anchorX, editX), y1 = max(g_anchorY, editY);
            g_selX = x0; g_selY = y0; g_selW = x1 - x0 + 1; g_selH = y1 - y0 + 1;
            InvalidateRect(hwnd, NULL, TRUE);
        } else if (g_tool == TOOL_PART && g_hasPart) {
            if (changed) InvalidateRect(hwnd, NULL, TRUE);
        }
        if (changed) UpdateStatus();
        break;
    }

    case WM_LBUTTONUP: {
        if (g_drawing) { g_drawing = false; ReleaseCapture(); }
        if (g_selecting) { g_selecting = false; ReleaseCapture(); }
        break;
    }

    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (GetKeyState(VK_CONTROL) < 0) {
            if (delta > 0) g_scale = min(8, g_scale + 1);
            else g_scale = max(1, g_scale - 1);
        } else {
            g_scrollY -= delta * cellSize() / WHEEL_DELTA;
        }
        UpdateScrollInfo(hwnd);
        InvalidateRect(hwnd, NULL, TRUE);
        UpdateStatus();
        break;
    }

    case WM_HSCROLL:
    case WM_VSCROLL: {
        int bar = (msg == WM_HSCROLL) ? SB_HORZ : SB_VERT;
        int* pv = (bar == SB_HORZ) ? &g_scrollX : &g_scrollY;
        SCROLLINFO si; si.cbSize = sizeof(si); si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, bar, &si);
        int maxp = si.nMax - (int)si.nPage + 1; if (maxp < 0) maxp = 0;
        int pos = si.nPos;
        int code = LOWORD(wParam);
        if (code == SB_LINEUP)   pos -= cellSize();
        else if (code == SB_LINEDOWN)  pos += cellSize();
        else if (code == SB_PAGEUP)    pos -= (int)si.nPage;
        else if (code == SB_PAGEDOWN)  pos += (int)si.nPage;
        else if (code == SB_THUMBTRACK || code == SB_THUMBPOSITION) pos = si.nTrackPos;
        if (pos < 0) pos = 0; if (pos > maxp) pos = maxp;
        *pv = pos;
        si.fMask = SIF_POS; si.nPos = pos;
        SetScrollInfo(hwnd, bar, &si, TRUE);
        InvalidateRect(hwnd, NULL, TRUE);
        break;
    }

    case WM_DESTROY:
        return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// ----------------------------------------------------------------------------
//  Palette scrolling and window procedure
// ----------------------------------------------------------------------------
static void PaletteMetrics(HWND hwnd, int& cols, int& visibleRows) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    const int pz = 24, gap = 6;
    cols = max(1, (int)((rc.right - 16) / (pz + gap)));
    visibleRows = max(1, (int)((rc.bottom - 26) / (pz + gap)));
}

static void UpdatePaletteScroll(HWND h) {
    if (!h) return;
    int cols = 1, visibleRows = 1;
    PaletteMetrics(h, cols, visibleRows);
    int rows = g_tileCount > 0 ? (g_tileCount + cols - 1) / cols : 0;
    int maxScroll = max(0, rows - visibleRows);
    g_paletteScroll = max(0, min(g_paletteScroll, maxScroll));
    SCROLLINFO si;
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    si.nMin = 0;
    si.nMax = rows > 0 ? rows - 1 : 0;
    si.nPage = visibleRows;
    si.nPos = g_paletteScroll;
    SetScrollInfo(h, SB_VERT, &si, TRUE);
}

static LRESULT CALLBACK PaletteProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_hbrPanel);
        // title
        SetBkMode(hdc, TRANSPARENT); SetTextColor(hdc, g_colAccent);
        RECT tr = { 8, 4, rc.right - 8, 20 };
        DrawTextA(hdc, "TILESET", -1, &tr, DT_LEFT);
        SetTextColor(hdc, g_colText);

        if (g_tiles.empty() || !g_tiles[0]) {
            RECT mr = { 8, 28, rc.right - 8, rc.bottom - 8 };
            DrawTextA(hdc, "No tileset loaded.\nUse File > Load Tileset.", -1, &mr, DT_LEFT);
            EndPaint(hwnd, &ps); return 0;
        }

        const int pz = 24, gap = 6;
        int cols = 1, visibleRows = 1;
        PaletteMetrics(hwnd, cols, visibleRows);
        HDC mem = CreateCompatibleDC(hdc);
        int first = g_paletteScroll * cols;
        int last = min(g_tileCount, first + cols * visibleRows);
        for (int t = first; t < last; ++t) {
            int cc = t % cols;
            int rr = t / cols - g_paletteScroll;
            int x = 8 + cc * (pz + gap);
            int y = 26 + rr * (pz + gap);
            HBITMAP o = (HBITMAP)SelectObject(mem, g_tiles[t]);
            StretchBlt(hdc, x, y, pz, pz, mem, 0, 0, TILE, TILE, SRCCOPY);
            SelectObject(mem, o);
            if (t == g_curTile) {
                HPEN op = (HPEN)SelectObject(hdc, g_hPenSel);
                SelectObject(hdc, GetStockObject(NULL_BRUSH));
                Rectangle(hdc, x - 1, y - 1, x + pz + 1, y + pz + 1);
                SelectObject(hdc, op);
            }
        }
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (g_tiles.empty() || !g_tiles[0]) break;
        const int pz = 24, gap = 6;
        int cols = 1, visibleRows = 1;
        PaletteMetrics(hwnd, cols, visibleRows);
        int mx = GET_X_LPARAM(lParam), my = GET_Y_LPARAM(lParam);
        if (mx < 8 || my < 26) break;
        int localX = (mx - 8) % (pz + gap);
        int localY = (my - 26) % (pz + gap);
        if (localX >= pz || localY >= pz) break;
        int cc = (mx - 8) / (pz + gap);
        int rr = (my - 26) / (pz + gap) + g_paletteScroll;
        if (cc < 0 || cc >= cols || rr < 0) break;
        int t = rr * cols + cc;
        if (t >= 0 && t < g_tileCount) {
            g_curTile = t;
            InvalidateRect(hwnd, NULL, TRUE);
            UpdateStatus();
        }
        break;
    }
    case WM_MOUSEWHEEL: {
        g_paletteScroll -= GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        UpdatePaletteScroll(hwnd);
        InvalidateRect(hwnd, NULL, TRUE);
        break;
    }
    case WM_VSCROLL: {
        int cols = 1, visibleRows = 1;
        PaletteMetrics(hwnd, cols, visibleRows);
        int rows = g_tileCount > 0 ? (g_tileCount + cols - 1) / cols : 0;
        int maxScroll = max(0, rows - visibleRows);
        SCROLLINFO si;
        memset(&si, 0, sizeof(si));
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = g_paletteScroll;
        switch (LOWORD(wParam)) {
        case SB_LINEUP: pos -= 1; break;
        case SB_LINEDOWN: pos += 1; break;
        case SB_PAGEUP: pos -= visibleRows; break;
        case SB_PAGEDOWN: pos += visibleRows; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        g_paletteScroll = max(0, min(pos, maxScroll));
        UpdatePaletteScroll(hwnd);
        InvalidateRect(hwnd, NULL, TRUE);
        break;
    }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// ----------------------------------------------------------------------------
//  New level dialog
// ----------------------------------------------------------------------------
static INT_PTR CALLBACK NewDlgProc(HWND h, UINT m, WPARAM wParam, LPARAM lParam) {
    static int* buf;
    if (m == WM_INITDIALOG) {
        buf = (int*)lParam;
        SetDlgItemInt(h, IDC_COLS, buf[0], FALSE);
        SetDlgItemInt(h, IDC_ROWS, buf[1], FALSE);
        return TRUE;
    }
    if (m == WM_COMMAND) {
        if (LOWORD(wParam) == IDOK) {
            int c = GetDlgItemInt(h, IDC_COLS, NULL, FALSE);
            int r = GetDlgItemInt(h, IDC_ROWS, NULL, FALSE);
            if (c < 1 || c > 4096 || r < 1 || r > 4096) {
                MessageBoxA(h, "Columns and rows must be between 1 and 4096.", "MIP Editor", MB_OK | MB_ICONERROR);
                return TRUE;
            }
            buf[0] = c; buf[1] = r;
            EndDialog(h, 1);
        } else if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(h, 0);
        }
    }
    return FALSE;
}

static void DoNewLevel() {
    int buf[2] = { g_cols, g_rows };
    if (DialogBoxParamA(g_hinst, MAKEINTRESOURCEA(IDD_NEW), g_hwndMain, NewDlgProc, (LPARAM)buf) == 1) {
        g_cols = buf[0]; g_rows = buf[1];
        AllocLevel();
        g_undo.clear();
        g_scrollX = g_scrollY = 0; g_selW = 0; g_dirty = false; g_levelPath[0] = 0;
        UpdateTitle(); UpdateScrollInfo(g_hwndCanvas);
        InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus();
    }
}

// ----------------------------------------------------------------------------
//  Main window procedure
// ----------------------------------------------------------------------------
static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_hFont = CreateFontA(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            DEFAULT_QUALITY, FIXED_PITCH | FF_DONTCARE, "Lucida Console");
        if (!g_hFont) g_hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

        g_hwndPalette = CreateWindowA("MIPPalette", NULL,
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL, 0, 0, 184, 100, hwnd, NULL, g_hinst, NULL);
        g_hwndCanvas = CreateWindowA("MIPCanvas", NULL,
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_HSCROLL | WS_VSCROLL, 0, 0, 100, 100, hwnd, NULL, g_hinst, NULL);
        g_hwndStatus = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE | SS_LEFT | WS_BORDER,
            0, 0, 100, 22, hwnd, NULL, g_hinst, NULL);
        SetWindowTheme(g_hwndStatus, L"", L"");
        SendMessageA(g_hwndStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);

        Layout();
        UpdateStatus();
        return 0;
    }

    case WM_SIZE:
        Layout();
        UpdateScrollInfo(g_hwndCanvas);
        InvalidateRect(g_hwndCanvas, NULL, TRUE);
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (HIWORD(wParam) == BN_CLICKED || HIWORD(wParam) == 1) {
            if (id >= IDC_TOOL_BASE + 1 && id <= IDC_TOOL_BASE + 6) {
                g_tool = (Tool)(id - IDC_TOOL_BASE - 1); UpdateStatus(); return 0;
            }
            if (id >= IDC_LAYER_BASE + 1 && id <= IDC_LAYER_BASE + 3) {
                g_activeLayer = id - IDC_LAYER_BASE - 1; UpdateStatus();
                InvalidateRect(g_hwndCanvas, NULL, TRUE); return 0;
            }
            if (id >= IDC_VIS_BASE + 1 && id <= IDC_VIS_BASE + 3) {
                int l = id - IDC_VIS_BASE - 1;
                g_vis[l] = (SendMessageA(g_hwndVis[l], BM_GETCHECK, 0, 0) == BST_CHECKED);
                InvalidateRect(g_hwndCanvas, NULL, TRUE); return 0;
            }
        }
        // menu
        switch (id) {
        case ID_FILE_NEW:    DoNewLevel(); break;
        case ID_FILE_OPEN: {
            char p[MAX_PATH] = { 0 };
            if (OpenDlg(p, FILTER_TXT, "txt") && !LoadLevel(p))
                MessageBoxA(hwnd, "Could not load this level TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
            break;
        }
        case ID_FILE_SAVE: {
            bool ok = false;
            if (g_levelPath[0]) {
                ok = SaveLevel(g_levelPath);
            } else {
                char p[MAX_PATH] = { 0 };
                if (!SaveDlg(p, FILTER_TXT, "txt")) break;
                ok = SaveLevel(p);
            }
            if (!ok) MessageBoxA(hwnd, "Could not save the level TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
            break;
        }
        case ID_FILE_SAVEAS: {
            char p[MAX_PATH] = { 0 };
            if (SaveDlg(p, FILTER_TXT, "txt") && !SaveLevel(p))
                MessageBoxA(hwnd, "Could not save the level TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
            break;
        }
        case ID_FILE_TILESET: {
            char p[MAX_PATH] = { 0 };
            if (OpenDlg(p, FILTER_IMG, "bmp")) LoadTileset(p);
            break;
        }
        case ID_FILE_EXPORT:  ExportBMP(); break;
        case ID_FILE_EXIT:    SendMessageA(hwnd, WM_CLOSE, 0, 0); break;

        case ID_EDIT_UNDO:      Undo(); break;
        case ID_EDIT_SELECTALL: g_selX = 0; g_selY = 0; g_selW = g_cols; g_selH = g_rows; InvalidateRect(g_hwndCanvas, NULL, TRUE); break;
        case ID_EDIT_CLEARSEL:  g_selW = 0; g_selH = 0; InvalidateRect(g_hwndCanvas, NULL, TRUE); break;
        case ID_EDIT_COPYPART:  CopyPart(); break;
        case ID_EDIT_SAVEPART: {
            if (g_selW <= 0 || g_selH <= 0) {
                MessageBoxA(hwnd, "Make a selection first (Select tool, drag).", "MIP Editor", MB_OK | MB_ICONINFORMATION);
                break;
            }
            char p[MAX_PATH] = { 0 };
            if (SaveDlg(p, FILTER_TXT, "txt")) {
                if (SavePart(p)) MessageBoxA(hwnd, "Part saved as txt.", "MIP Editor", MB_OK);
                else MessageBoxA(hwnd, "Could not save the part TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
            }
            break;
        }
        case ID_EDIT_LOADPART: {
            char p[MAX_PATH] = { 0 };
            if (OpenDlg(p, FILTER_TXT, "txt")) {
                if (LoadPart(p))
                    MessageBoxA(hwnd, "Part loaded. Click on the canvas to stamp it.", "MIP Editor", MB_OK | MB_ICONINFORMATION);
                else
                    MessageBoxA(hwnd, "Could not load this part TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
            }
            break;
        }
        case ID_EDIT_PASTE:
            if (g_hasPart) { g_tool = TOOL_PART; UpdateStatus(); }
            else MessageBoxA(hwnd, "No part ready. Copy or Load a part first.", "MIP Editor", MB_OK | MB_ICONINFORMATION);
            break;

        case ID_LAYER_BG:   g_activeLayer = L_BG;   CheckRadio(); break;
        case ID_LAYER_MAIN: g_activeLayer = L_MAIN; CheckRadio(); break;
        case ID_LAYER_FG:   g_activeLayer = L_FG;   CheckRadio(); break;
        case ID_VIEW_GRID:  g_showGrid = !g_showGrid; InvalidateRect(g_hwndCanvas, NULL, TRUE); break;

        case ID_VIEW_FULL:    ToggleFullscreen(); break;
        case ID_VIEW_ZIN:     g_scale = min(8, g_scale + 1); UpdateScrollInfo(g_hwndCanvas); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); break;
        case ID_VIEW_ZOUT:    g_scale = max(1, g_scale - 1); UpdateScrollInfo(g_hwndCanvas); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); break;
        case ID_VIEW_ZRESET:  g_scale = 2; UpdateScrollInfo(g_hwndCanvas); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); break;

        case ID_HELP_ABOUT:
            MessageBoxA(hwnd,
                "MIP Editor\n\n"
                "Dark Amiga-style tile level editor.\n"
                "Everything saves as plain .txt.\n\n"
                "16x16 tiles  -  tile 0 = background colour.\n"
                "Layers: Background / Main / Foreground (no parallax).\n"
                "Select a region, save it as a .txt part, reuse it later.\n\n"
                "Shortcuts:  Ctrl+N/O/S/T  Ctrl+Z  F11  Ctrl+G  +/-/0  Esc",
                "About - MIP Editor", MB_OK);
            break;
        }
        return 0;
    }

    case WM_KEYDOWN: {
        if (GetKeyState(VK_CONTROL) < 0) {
            switch (wParam) {
            case 'N': DoNewLevel(); return 0;
            case 'O': {
                char p[MAX_PATH] = { 0 };
                if (OpenDlg(p, FILTER_TXT, "txt") && !LoadLevel(p))
                    MessageBoxA(hwnd, "Could not load this level TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
                return 0;
            }
            case 'S': {
                bool ok = false;
                if (g_levelPath[0]) {
                    ok = SaveLevel(g_levelPath);
                } else {
                    char p[MAX_PATH] = { 0 };
                    if (!SaveDlg(p, FILTER_TXT, "txt")) return 0;
                    ok = SaveLevel(p);
                }
                if (!ok) MessageBoxA(hwnd, "Could not save the level TXT file.", "MIP Editor", MB_OK | MB_ICONERROR);
                return 0;
            }
            case 'T': { char p[MAX_PATH] = { 0 }; if (OpenDlg(p, FILTER_IMG, "bmp")) LoadTileset(p); return 0; }
            case 'Z': Undo(); return 0;
            case 'A': g_selX = 0; g_selY = 0; g_selW = g_cols; g_selH = g_rows; InvalidateRect(g_hwndCanvas, NULL, TRUE); return 0;
            case 'G': g_showGrid = !g_showGrid; InvalidateRect(g_hwndCanvas, NULL, TRUE); return 0;
            }
        }
        switch (wParam) {
        case VK_F11: ToggleFullscreen(); return 0;
        case VK_ESCAPE: g_selW = 0; g_selH = 0; InvalidateRect(g_hwndCanvas, NULL, TRUE); return 0;
        case VK_OEM_PLUS:  g_scale = min(8, g_scale + 1); UpdateScrollInfo(g_hwndCanvas); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); return 0;
        case VK_OEM_MINUS: g_scale = max(1, g_scale - 1); UpdateScrollInfo(g_hwndCanvas); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); return 0;
        case '0': g_scale = 2; UpdateScrollInfo(g_hwndCanvas); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); return 0;
        case '1': g_activeLayer = L_BG;   CheckRadio(); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); return 0;
        case '2': g_activeLayer = L_MAIN; CheckRadio(); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); return 0;
        case '3': g_activeLayer = L_FG;   CheckRadio(); InvalidateRect(g_hwndCanvas, NULL, TRUE); UpdateStatus(); return 0;
        case 'B': g_tool = TOOL_PENCIL; UpdateStatus(); return 0;
        case 'E': g_tool = TOOL_ERASER; UpdateStatus(); return 0;
        case 'F': g_tool = TOOL_FILL;   UpdateStatus(); return 0;
        case 'I': g_tool = TOOL_PICK;   UpdateStatus(); return 0;
        }
        return 0;
    }

    case WM_CTLCOLORBTN:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, g_colText);
        SetBkColor(hdc, RGB(28, 24, 38));
        return (LRESULT)g_hbrPanel;
    }

    case WM_CLOSE: {
        if (g_dirty) {
            int choice = MessageBoxA(hwnd,
                "The level has unsaved changes. Save before closing?",
                "MIP Editor", MB_YESNOCANCEL | MB_ICONWARNING);
            if (choice == IDCANCEL) return 0;
            if (choice == IDYES) {
                SendMessageA(hwnd, WM_COMMAND, ID_FILE_SAVE, 0);
                if (g_dirty) return 0;
            }
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// helper declared after MainProc to keep ordering simple
static void CheckRadio() {
    for (int i = 0; i < 3; i++)
        SendMessageA(g_hwndLayer[i], BM_SETCHECK, (i == g_activeLayer) ? BST_CHECKED : BST_UNCHECKED, 0);
}

// ----------------------------------------------------------------------------
//  GDI+ image loader (BMP and PNG, including paletted images)
// ----------------------------------------------------------------------------
#include <gdiplus.h>
using namespace Gdiplus;
static HBITMAP LoadPNGViaGDI(const char* path) {
    wchar_t wp[MAX_PATH];
    if (!ToWide(path, wp, MAX_PATH)) return NULL;
    Bitmap* bmp = Bitmap::FromFile(wp);
    if (!bmp || bmp->GetLastStatus() != Ok) {
        if (bmp) delete bmp;
        return NULL;
    }
    HBITMAP hb = NULL;
    Color bg(255, 0, 0, 0);
    if (bmp->GetHBITMAP(bg, &hb) != Ok) {
        delete bmp;
        return NULL;
    }
    delete bmp;
    return hb;
}

// ----------------------------------------------------------------------------
//  WinMain
// ----------------------------------------------------------------------------
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrev, LPSTR lpCmdLine, int nShowCmd) {
    (void)hPrev; (void)lpCmdLine;
    SetProcessDPIAware();

    // GDI+ startup (for BMP and PNG). Best-effort.
    {
        GdiplusStartupInput gsi;
        gsi.GdiplusVersion = 1;
        GdiplusStartup(&g_gdiToken, &gsi, NULL);
    }

    g_hbrBg     = CreateSolidBrush(RGB(18, 16, 24));
    g_hbrPanel  = CreateSolidBrush(RGB(28, 24, 38));
    g_hbrCanvas = CreateSolidBrush(RGB(12, 11, 18));
    g_hbrSel    = CreateSolidBrush(RGB(90, 205, 255));
    g_hPenSel   = CreatePen(PS_SOLID, 2, RGB(255, 130, 40));

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInstance;
    wc.hbrBackground = g_hbrBg;
    wc.lpszClassName = "MIPEditor";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassExA(&wc);

    WNDCLASSEXA wcp;
    memset(&wcp, 0, sizeof(wcp));
    wcp.cbSize = sizeof(wcp);
    wcp.style = CS_HREDRAW | CS_VREDRAW;
    wcp.lpfnWndProc = PaletteProc;
    wcp.hInstance = hInstance;
    wcp.hbrBackground = g_hbrPanel;
    wcp.lpszClassName = "MIPPalette";
    wcp.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassExA(&wcp);

    WNDCLASSEXA wcc;
    memset(&wcc, 0, sizeof(wcc));
    wcc.cbSize = sizeof(wcc);
    wcc.style = CS_HREDRAW | CS_VREDRAW;
    wcc.lpfnWndProc = CanvasProc;
    wcc.hInstance = hInstance;
    wcc.hbrBackground = g_hbrCanvas;
    wcc.lpszClassName = "MIPCanvas";
    wcc.hCursor = LoadCursorA(NULL, IDC_CROSS);
    RegisterClassExA(&wcc);

    g_hinst = hInstance;
    g_hMenu = LoadMenuA(hInstance, MAKEINTRESOURCEA(IDR_MAINMENU));

    g_hwndMain = CreateWindowExA(0, "MIPEditor", "MIP Editor - Untitled",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1200, 760,
        NULL, g_hMenu, hInstance, NULL);
    if (!g_hwndMain) return 1;

    ACCEL accel[] = {
        { FVIRTKEY | FCONTROL, 'N', ID_FILE_NEW },
        { FVIRTKEY | FCONTROL, 'O', ID_FILE_OPEN },
        { FVIRTKEY | FCONTROL, 'S', ID_FILE_SAVE },
        { FVIRTKEY | FCONTROL, 'T', ID_FILE_TILESET },
        { FVIRTKEY | FCONTROL, 'E', ID_FILE_EXPORT },
        { FVIRTKEY | FCONTROL, 'Z', ID_EDIT_UNDO },
        { FVIRTKEY | FCONTROL, 'A', ID_EDIT_SELECTALL },
        { FVIRTKEY | FCONTROL, 'G', ID_VIEW_GRID },
        { FVIRTKEY, VK_F11, ID_VIEW_FULL },
        { FVIRTKEY, VK_ESCAPE, ID_EDIT_CLEARSEL },
        { FVIRTKEY, VK_DELETE, ID_EDIT_CLEARSEL },
        { FVIRTKEY, VK_OEM_PLUS, ID_VIEW_ZIN },
        { FVIRTKEY, VK_OEM_MINUS, ID_VIEW_ZOUT },
        { FVIRTKEY, '0', ID_VIEW_ZRESET },
        { FVIRTKEY, '1', ID_LAYER_BG },
        { FVIRTKEY, '2', ID_LAYER_MAIN },
        { FVIRTKEY, '3', ID_LAYER_FG },
        { FVIRTKEY, 'B', IDC_TOOL_BASE + 1 },
        { FVIRTKEY, 'E', IDC_TOOL_BASE + 2 },
        { FVIRTKEY, 'F', IDC_TOOL_BASE + 3 },
        { FVIRTKEY, 'I', IDC_TOOL_BASE + 4 },
        { FVIRTKEY, 'S', IDC_TOOL_BASE + 5 },
        { FVIRTKEY, 'P', IDC_TOOL_BASE + 6 }
    };
    g_hAccel = CreateAcceleratorTableA(accel, (int)(sizeof(accel) / sizeof(accel[0])));

    AllocLevel();
    ShowWindow(g_hwndMain, nShowCmd);
    UpdateWindow(g_hwndMain);

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0)) {
        if (!TranslateAccelerator(g_hwndMain, g_hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    if (g_hAccel) DestroyAcceleratorTable(g_hAccel);

    if (g_gdiToken) GdiplusShutdown(g_gdiToken);
    return (int)msg.wParam;
}
