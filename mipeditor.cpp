// ============================================================================
//  MIP Editor  -  black high-contrast tile level editor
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
//   * Black high-contrast workspace, separate PNG-order tiles window,
//     buffered painting, middle-drag camera, fullscreen, grid, zoom, and undo.
//
//  Build (cross compile on Linux):
//     x86_64-w64-mingw32-windres res.rc -O coff -o res.o
//     x86_64-w64-mingw32-g++ -O2 -mwindows mipeditor.cpp res.o -o MIPEditor.exe \
//         -lgdiplus -luxtheme -lcomdlg32 -lgdi32 -luser32 -lkernel32 -lshell32
// ============================================================================
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <windowsx.h>
#include <uxtheme.h>
#include <commdlg.h>
#include <gdiplus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <string>
#include <algorithm>
#include <utility>
#include <limits.h>
#include <math.h>
#include "resource.h"

using std::vector;
using std::max;
using std::min;
using namespace Gdiplus;

// ----------------------------------------------------------------------------
//  Constants & enums
// ----------------------------------------------------------------------------
static const int TILE = 16;                 // tile size in pixels
static const int DEFAULT_COLS = 160;        // a useful level, not a tiny demo grid
static const int DEFAULT_ROWS = 120;
static const int MAX_LEVEL_DIM = 4096;
// A maximum-size snapshot is 192 MiB.  Keep one such snapshot plus the
// current level, while retaining as many ordinary undo steps as fit.
static const size_t UNDO_MEMORY_BUDGET = 256u * 1024u * 1024u;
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
static HWND g_hwndBrand = NULL;
static HFONT g_hFont = NULL;
static HFONT g_hFontSmall = NULL;

// A deliberately plain black/gray/white workspace.  No gradients or colorful
// decoration: flat blocks and explicit state text keep selection unambiguous.
static const COLORREF COL_BG        = RGB(0, 0, 0);
static const COLORREF COL_PANEL     = RGB(0, 0, 0);
static const COLORREF COL_PANEL_DARK= RGB(0, 0, 0);
static const COLORREF COL_CANVAS    = RGB(0, 0, 0);
static const COLORREF COL_TOOL      = RGB(28, 28, 28);
static const COLORREF COL_TOOL_ACT  = RGB(245, 245, 245);
static const COLORREF COL_TEXT      = RGB(245, 245, 245);
static const COLORREF COL_MUTED     = RGB(155, 155, 155);
static const COLORREF COL_CYAN      = RGB(255, 255, 255);
static const COLORREF COL_ORANGE    = RGB(255, 255, 255);
static const COLORREF COL_MAGENTA   = RGB(180, 180, 180);
static const COLORREF COL_GRID      = RGB(55, 55, 55);

static HBRUSH g_hbrBg     = NULL;   // window background
static HBRUSH g_hbrPanel  = NULL;   // palette / panels
static HBRUSH g_hbrPanelDark = NULL;
static HBRUSH g_hbrCanvas = NULL;   // canvas background
static HPEN   g_hPenSel   = NULL;   // selection outline
static HPEN   g_hPenGrid  = NULL;
static HPEN   g_hPenLight = NULL;
static HPEN   g_hPenDark  = NULL;
static COLORREF g_colText = COL_TEXT;

// level state
static int  g_cols = DEFAULT_COLS, g_rows = DEFAULT_ROWS;
static int  g_scale = 2;                       // normal zoom: screen px per tile = TILE*scale
static bool g_fitMode = false;                 // fractional overview for very large levels
static double g_fitScale = 1.0;                // canvas pixels per source pixel in fit mode
static RECT g_fitBounds = { 0, 0, 0, 0 };      // level bounds in canvas coordinates
static int  g_activeLayer = L_MAIN;
static bool g_vis[3] = { true, true, true };
static Tool g_tool = TOOL_PENCIL;
static int  g_curTile = 0;
static bool g_showGrid = true;
static bool g_dirty = false;
static bool g_fullscreen = false;
static bool g_paletteVisibleBeforeFullscreen = false;
static DWORD g_savedStyle = 0;
static RECT g_windowedRect = { 0, 0, 1600, 1000 };

static vector<int> g_layer[3];                // each length cols*rows, -1 = empty
static int  g_tileCount = 0, g_tileCols = 0, g_tileRows = 0;
static vector<HBITMAP> g_tiles;               // 16x16 fallback DDBs
static HBITMAP g_srcBmp = NULL;
static Bitmap* g_srcImage = NULL;              // original image, including alpha
static Bitmap* g_srcRGBA = NULL;               // ARGB copy used by direct pixel rendering
static char g_tilesetPath[MAX_PATH] = { 0 };
static char g_levelPath[MAX_PATH]   = { 0 };

// canvas scrolling (in screen pixels)
static int g_scrollX = 0, g_scrollY = 0;
static int g_paletteScroll = 0;       // first visible PNG row
static int g_paletteScrollX = 0;      // first visible PNG column

// selection / drag state
static bool g_selecting = false, g_drawing = false, g_panning = false;
static POINT g_panOrigin = { 0, 0 };
static int  g_panScrollX = 0, g_panScrollY = 0;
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
static bool LoadPNGViaGDI(const char* path);
static void UpdateScrollInfo(HWND h);
static void FitLevelToCanvas();
static void UpdatePaletteScroll(HWND h);
static void ShowTilesWindow();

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
    if (v < 0 || v >= g_tileCount) return false;
    // The original GDI+ image is sufficient for alpha-aware drawing even if
    // an optional fallback HBITMAP could not be created for one tile.
    if (g_srcImage) return true;
    return v < (int)g_tiles.size() && g_tiles[v] != NULL;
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

static int FloorDivInt(int value, int divisor) {
    int quotient = value / divisor;
    if (value < 0 && value % divisor != 0) --quotient;
    return quotient;
}

static RECT LevelToCanvasRect(int x, int y, int w, int h) {
    if (g_fitMode) {
        double left = g_fitBounds.left + x * TILE * g_fitScale;
        double top = g_fitBounds.top + y * TILE * g_fitScale;
        double right = g_fitBounds.left + (x + w) * TILE * g_fitScale;
        double bottom = g_fitBounds.top + (y + h) * TILE * g_fitScale;
        RECT r = { (int)floor(left), (int)floor(top), (int)ceil(right), (int)ceil(bottom) };
        if (r.right <= r.left) r.right = r.left + 1;
        if (r.bottom <= r.top) r.bottom = r.top + 1;
        return r;
    }
    int cell = cellSize();
    RECT r = { x * cell - g_scrollX, y * cell - g_scrollY,
               (x + w) * cell - g_scrollX, (y + h) * cell - g_scrollY };
    return r;
}

static bool CanvasToLevelCell(int mx, int my, int& cx, int& cy) {
    if (g_fitMode) {
        if (g_fitScale <= 0.0 || mx < g_fitBounds.left || my < g_fitBounds.top ||
            mx >= g_fitBounds.right || my >= g_fitBounds.bottom) return false;
        double sx = (mx - g_fitBounds.left) / g_fitScale;
        double sy = (my - g_fitBounds.top) / g_fitScale;
        cx = (int)(sx / TILE);
        cy = (int)(sy / TILE);
    } else {
        int cell = cellSize();
        int sx = mx + g_scrollX, sy = my + g_scrollY;
        if (sx < 0 || sy < 0) return false;
        cx = sx / cell;
        cy = sy / cell;
    }
    return cx >= 0 && cy >= 0 && cx < g_cols && cy < g_rows;
}

// ----------------------------------------------------------------------------
//  Pixel-art drawing helpers
// ----------------------------------------------------------------------------
static RECT MakeRect(int left, int top, int right, int bottom) {
    RECT r = { left, top, right, bottom };
    return r;
}

static void PixelFill(HDC hdc, RECT r, COLORREF color) {
    HBRUSH b = CreateSolidBrush(color);
    if (b) {
        FillRect(hdc, &r, b);
        DeleteObject(b);
    }
}

static void PixelBox(HDC hdc, RECT r, COLORREF fill, bool pressed = false) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    PixelFill(hdc, r, fill);
    HPEN dark = g_hPenDark ? g_hPenDark : (HPEN)GetStockObject(BLACK_PEN);
    HPEN light = g_hPenLight ? g_hPenLight : (HPEN)GetStockObject(WHITE_PEN);
    HPEN old = (HPEN)SelectObject(hdc, pressed ? light : dark);
    MoveToEx(hdc, r.left, r.bottom - 1, NULL);
    LineTo(hdc, r.right - 1, r.bottom - 1);
    LineTo(hdc, r.right - 1, r.top);
    SelectObject(hdc, pressed ? dark : light);
    MoveToEx(hdc, r.left, r.bottom - 1, NULL);
    LineTo(hdc, r.left, r.top);
    LineTo(hdc, r.right - 1, r.top);
    SelectObject(hdc, old);
}

static void PixelText(HDC hdc, const char* text, RECT r, COLORREF color,
                      UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX,
                      HFONT font = NULL) {
    HFONT oldFont = font ? (HFONT)SelectObject(hdc, font) : NULL;
    int oldMode = SetBkMode(hdc, TRANSPARENT);
    COLORREF oldColor = SetTextColor(hdc, color);
    DrawTextA(hdc, text ? text : "", -1, &r, format);
    SetTextColor(hdc, oldColor);
    SetBkMode(hdc, oldMode);
    if (oldFont) SelectObject(hdc, oldFont);
}

static Graphics* CreateTileGraphics(HDC hdc) {
    Graphics* graphics = Graphics::FromHDC(hdc);
    if (graphics) {
        graphics->SetCompositingMode(CompositingModeSourceOver);
        graphics->SetCompositingQuality(CompositingQualityHighSpeed);
        graphics->SetInterpolationMode(InterpolationModeNearestNeighbor);
        graphics->SetPixelOffsetMode(PixelOffsetModeNone);
    }
    return graphics;
}

static void DrawTile(HDC destination, HDC source, int tileIndex,
                     int x, int y, int width, int height, Graphics* graphics = NULL) {
    if (!ValidTile(tileIndex)) return;
    if (g_srcImage) {
        if (graphics) {
            int tx = tileIndex % g_tileCols;
            int ty = tileIndex / g_tileCols;
            graphics->DrawImage(g_srcImage, Rect(x, y, width, height),
                                tx * TILE, ty * TILE, TILE, TILE, UnitPixel);
        }
        // Never route an alpha image through GetHBITMAP/SRCCOPY: that would
        // silently flatten its transparent pixels.
        return;
    }
    // Fallback for a BMP-only image when GDI+ is unavailable.
    if (tileIndex >= (int)g_tiles.size() || !g_tiles[tileIndex]) return;
    HBITMAP tile = g_tiles[tileIndex];
    HBITMAP old = (HBITMAP)SelectObject(source, tile);
    StretchBlt(destination, x, y, width, height, source, 0, 0, TILE, TILE, SRCCOPY);
    SelectObject(source, old);
}

static void PixelOutline(HDC hdc, RECT r, HPEN pen) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    HPEN oldPen = (HPEN)SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, r.left, r.top, r.right, r.bottom);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
}

static void PixelDashedRect(HDC hdc, RECT r) {
    if (r.right <= r.left || r.bottom <= r.top) return;

    // A selection can be much larger than the dirty rectangle.  Keep the
    // original eight-pixel dash phase, but skip dashes that cannot intersect
    // the HDC clip instead of walking the entire perimeter on every repaint.
    RECT clip;
    int clipType = GetClipBox(hdc, &clip);
    if (clipType == NULLREGION) return;
    bool useClip = clipType == SIMPLEREGION || clipType == COMPLEXREGION;
    int firstX = r.left, firstY = r.top;
    if (useClip) {
        RECT intersection;
        if (!IntersectRect(&intersection, &r, &clip)) return;
        int minX = max(r.left, clip.left - 4);
        int minY = max(r.top, clip.top - 4);
        firstX = r.left + ((minX - r.left) / 8) * 8;
        firstY = r.top + ((minY - r.top) / 8) * 8;
    }

    HPEN old = (HPEN)SelectObject(hdc, g_hPenSel);
    for (int x = firstX; x < r.right && (!useClip || x <= clip.right); x += 8) {
        int x2 = min(x + 4, (int)r.right);
        if (!useClip || (r.top >= clip.top && r.top <= clip.bottom)) {
            MoveToEx(hdc, x, r.top, NULL); LineTo(hdc, x2, r.top);
        }
        if (!useClip || (r.bottom - 1 >= clip.top && r.bottom - 1 <= clip.bottom)) {
            MoveToEx(hdc, x, r.bottom - 1, NULL); LineTo(hdc, x2, r.bottom - 1);
        }
    }
    for (int y = firstY; y < r.bottom && (!useClip || y <= clip.bottom); y += 8) {
        int y2 = min(y + 4, (int)r.bottom);
        if (!useClip || (r.left >= clip.left && r.left <= clip.right)) {
            MoveToEx(hdc, r.left, y, NULL); LineTo(hdc, r.left, y2);
        }
        if (!useClip || (r.right - 1 >= clip.left && r.right - 1 <= clip.right)) {
            MoveToEx(hdc, r.right - 1, y, NULL); LineTo(hdc, r.right - 1, y2);
        }
    }
    SelectObject(hdc, old);
}

static void PixelSelection(HDC hdc, RECT r) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    PixelDashedRect(hdc, r);
    HPEN old = (HPEN)SelectObject(hdc, g_hPenLight);
    int c = min(10, (int)(min(r.right - r.left, r.bottom - r.top) / 2));
    if (c < 2) c = 2;
    // Chunky corner brackets make the selection readable at every zoom.
    MoveToEx(hdc, r.left, r.top + c, NULL); LineTo(hdc, r.left, r.top); LineTo(hdc, r.left + c, r.top);
    MoveToEx(hdc, r.right - c, r.top, NULL); LineTo(hdc, r.right - 1, r.top); LineTo(hdc, r.right - 1, r.top + c);
    MoveToEx(hdc, r.left, r.bottom - c, NULL); LineTo(hdc, r.left, r.bottom - 1); LineTo(hdc, r.left + c, r.bottom - 1);
    MoveToEx(hdc, r.right - c, r.bottom - 1, NULL); LineTo(hdc, r.right - 1, r.bottom - 1); LineTo(hdc, r.right - 1, r.bottom - c);
    SelectObject(hdc, old);
}

static void PixelCanvasFrame(HDC hdc, int width, int height) {
    if (width < 4 || height < 4) return;
    PixelFill(hdc, MakeRect(0, 0, width, 2), COL_PANEL);
    PixelFill(hdc, MakeRect(0, 0, 2, height), COL_PANEL);
    PixelFill(hdc, MakeRect(0, height - 2, width, height), COL_PANEL_DARK);
    PixelFill(hdc, MakeRect(width - 2, 0, width, height), COL_PANEL_DARK);
    PixelOutline(hdc, MakeRect(0, 0, width, height), g_hPenDark);
    PixelFill(hdc, MakeRect(2, 2, 6, 6), COL_CYAN);
    PixelFill(hdc, MakeRect(width - 6, 2, width - 2, 6), COL_ORANGE);
}

static RECT SelectionLabelRect(RECT r) {
    return MakeRect(r.left + 3, r.top + 3, r.left + 77, r.top + 21);
}

static void SelectionLabel(HDC hdc, RECT r, const char* text) {
    RECT label = SelectionLabelRect(r);
    PixelFill(hdc, label, COL_PANEL_DARK);
    PixelOutline(hdc, label, g_hPenDark);
    PixelText(hdc, text, label, COL_ORANGE, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
}

static void Repaint(HWND h) {
    if (h) InvalidateRect(h, NULL, FALSE);
}

static void RepaintCanvasRegion(RECT r) {
    if (!g_hwndCanvas) return;
    RECT client, clipped;
    GetClientRect(g_hwndCanvas, &client);
    if (IntersectRect(&clipped, &r, &client))
        InvalidateRect(g_hwndCanvas, &clipped, FALSE);
}

static void RepaintCanvasCell(int x, int y, int w, int h) {
    RECT r = LevelToCanvasRect(x, y, w, h);
    r.left -= 2; r.top -= 2; r.right += 2; r.bottom += 2;
    RepaintCanvasRegion(r);
}

// Selection and part previews also draw a label beside their top-left corner.
// Include that label when invalidating an old or new overlay, otherwise its
// pixels can be left behind when the overlay moves or changes size.
static RECT CanvasOverlayBounds(RECT r) {
    RECT label = SelectionLabelRect(r), bounds;
    UnionRect(&bounds, &r, &label);
    bounds.left -= 2; bounds.top -= 2;
    bounds.right += 2; bounds.bottom += 2;
    return bounds;
}

static void RepaintCanvasOverlayChange(RECT oldRect, RECT newRect, bool hadOld, bool hasNew) {
    RECT dirty = { 0, 0, 0, 0 };
    bool haveDirty = false;
    if (hadOld) {
        dirty = CanvasOverlayBounds(oldRect);
        haveDirty = true;
    }
    if (hasNew) {
        RECT next = CanvasOverlayBounds(newRect);
        if (!haveDirty) {
            dirty = next;
        } else {
            RECT joined;
            if (UnionRect(&joined, &dirty, &next)) {
                dirty = joined;
            } else {
                RepaintCanvasRegion(dirty);
                RepaintCanvasRegion(next);
                return;
            }
        }
        haveDirty = true;
    }
    if (haveDirty) RepaintCanvasRegion(dirty);
}

static void RedrawControl(HWND h) {
    if (h) RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
}

static void RefreshControlVisuals() {
    const char* toolLabels[6] = { "PENCIL", "ERASER", "FILL", "PICK", "SELECT", "PASTE" };
    const char* layerLabels[3] = { "BACKGROUND", "MAIN", "FOREGROUND" };
    char caption[160];
    for (int i = 0; i < 6; ++i) {
        if (!g_hwndTool[i]) continue;
        snprintf(caption, sizeof(caption), "%s%s", toolLabels[i], i == g_tool ? "  >" : "");
        SetWindowTextA(g_hwndTool[i], caption);
        RedrawControl(g_hwndTool[i]);
    }
    for (int i = 0; i < 3; ++i) {
        if (g_hwndLayer[i]) {
            snprintf(caption, sizeof(caption), "%s%s", layerLabels[i], i == g_activeLayer ? "  *" : "");
            SetWindowTextA(g_hwndLayer[i], caption);
            RedrawControl(g_hwndLayer[i]);
        }
        if (g_hwndVis[i]) {
            SetWindowTextA(g_hwndVis[i], g_vis[i] ? "[X] ON" : "[ ] OFF");
            RedrawControl(g_hwndVis[i]);
        }
    }
    Repaint(g_hwndLblLayer);
    Repaint(g_hwndLblVis);
    Repaint(g_hwndBrand);
    Repaint(g_hwndStatus);
}

static void UpdateTitle() {
    char t[600];
    const char* name = g_levelPath[0] ? g_levelPath : "Untitled";
    snprintf(t, sizeof(t), "MIP Editor - %s%s", name, g_dirty ? " *" : "");
    char old[600] = { 0 };
    if (GetWindowTextA(g_hwndMain, old, sizeof(old)) && strcmp(old, t) == 0) return;
    SetWindowTextA(g_hwndMain, t);
}

static void UpdateStatus() {
    if (!g_hwndStatus) return;
    const char* toolname[6] = { "Pencil", "Eraser", "Fill", "Pick", "Select", "Paste" };
    const char* layname[3]  = { "Background", "Main", "Foreground" };
    char zoom[40];
    if (g_fitMode) snprintf(zoom, sizeof(zoom), "Fit %d%%", (int)(g_fitScale * 100.0 + 0.5));
    else snprintf(zoom, sizeof(zoom), "%dx", g_scale);
    char s[300];
    snprintf(s, sizeof(s),
        "Tool: %s | Layer: %s | Tile: %d/%d | Zoom: %s | Cell: %d,%d | Tileset: %s%s",
        toolname[g_tool], layname[g_activeLayer], g_curTile, g_tileCount, zoom,
        g_hoverX, g_hoverY, g_tilesetPath[0] ? g_tilesetPath : "(none)",
        g_hasPart ? " | Part ready (click to stamp)" : "");
    char old[300] = { 0 };
    if (GetWindowTextA(g_hwndStatus, old, sizeof(old)) && strcmp(old, s) == 0) return;
    SetWindowTextA(g_hwndStatus, s);
    Repaint(g_hwndStatus);
}

static void SelectTool(Tool tool) {
    Tool oldTool = g_tool;
    g_tool = tool;
    RefreshControlVisuals();
    // Tool changes do not alter the level pixels; only part preview needs a
    // canvas repaint.  Avoid an expensive full render on every tool click.
    if (oldTool == TOOL_PART || tool == TOOL_PART) Repaint(g_hwndCanvas);
    UpdateStatus();
}

static void SelectLayer(int layer) {
    g_activeLayer = max((int)L_BG, min((int)L_FG, layer));
    RefreshControlVisuals();
    // The active layer changes editing target, not the rendered pixels.
    UpdateStatus();
}

static bool SetLayerVal(int L, int x, int y, int v) {
    if (x < 0 || y < 0 || x >= g_cols || y >= g_rows) return false;
    int& cell = g_layer[L][y * g_cols + x];
    if (cell == v) return false;
    cell = v;
    g_dirty = true;
    return true;
}
static int GetLayerVal(int L, int x, int y) {
    if (x < 0 || y < 0 || x >= g_cols || y >= g_rows) return -1;
    return g_layer[L][y * g_cols + x];
}

static void AllocLevel() {
    size_t n = (size_t)g_cols * (size_t)g_rows;
    for (int i = 0; i < 3; i++) g_layer[i].assign(n, -1);
}

// ----------------------------------------------------------------------------
//  Undo
// ----------------------------------------------------------------------------
static size_t SnapshotBytes(const Snap& s) {
    size_t bytes = 0;
    for (int i = 0; i < 3; ++i) bytes += s.L[i].size() * sizeof(int);
    return bytes;
}

static size_t UndoBytes() {
    size_t bytes = 0;
    for (size_t i = 0; i < g_undo.size(); ++i) bytes += SnapshotBytes(g_undo[i]);
    return bytes;
}

static void PushUndo() {
    size_t bytes = (size_t)g_cols * (size_t)g_rows * 3u * sizeof(int);
    // Make room before copying a snapshot.  At the maximum level size one
    // snapshot still fits in the budget, so large maps never lose undo
    // altogether; older snapshots are simply discarded first.
    while (!g_undo.empty() &&
           (g_undo.size() >= UNDO_MAX || UndoBytes() + bytes > UNDO_MEMORY_BUDGET)) {
        g_undo.erase(g_undo.begin());
    }
    Snap s;
    for (int i = 0; i < 3; i++) s.L[i] = g_layer[i];
    g_undo.push_back(std::move(s));
}
static void Undo() {
    if (g_undo.empty()) return;
    Snap s = std::move(g_undo.back());
    g_undo.pop_back();
    for (int i = 0; i < 3; i++) g_layer[i] = std::move(s.L[i]);
    g_dirty = true;
    InvalidateRect(g_hwndCanvas, NULL, FALSE);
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

static bool LoadImageFile(const char* path) {
    // GDI+ handles BMP and PNG (including paletted images) without losing
    // alpha.  The small BMP reader is only a fallback for systems where
    // GDI+ is unavailable.
    if (LoadPNGViaGDI(path)) return true;
    HBITMAP h = LoadBMPFile(path);
    if (!h) return false;
    g_srcBmp = h;
    return true;
}

static void FreeTiles() {
    for (HBITMAP b : g_tiles) if (b) DeleteObject(b);
    g_tiles.clear();
    g_tileCount = 0; g_tileCols = 0; g_tileRows = 0;
    g_paletteScroll = 0; g_paletteScrollX = 0;
    if (g_srcBmp) { DeleteObject(g_srcBmp); g_srcBmp = NULL; }
    if (g_srcImage) { delete g_srcImage; g_srcImage = NULL; }
    if (g_srcRGBA) { delete g_srcRGBA; g_srcRGBA = NULL; }
}

static void SliceTiles(HBITMAP src) {
    int w = 0, h = 0;
    if (g_srcImage) {
        w = g_srcImage->GetWidth();
        h = g_srcImage->GetHeight();
    } else {
        if (!src) return;
        BITMAP bm;
        if (!GetObject(src, sizeof(bm), &bm)) return;
        w = bm.bmWidth; h = bm.bmHeight;
    }
    g_tileCols = w / TILE; g_tileRows = h / TILE;
    if (g_tileCols < 1 || g_tileRows < 1) return;
    g_tileCount = g_tileCols * g_tileRows;
    g_tiles.assign(g_tileCount, NULL);
    if (g_srcImage) return; // DrawTile uses the original alpha image directly.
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
    if (!LoadImageFile(sourcePath)) {
        MessageBoxA(g_hwndMain, "Could not load tileset image.\nSupported: BMP (and PNG on most systems).",
                    "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    SliceTiles(g_srcBmp);
    if (g_tileCount == 0) {
        MessageBoxA(g_hwndMain, "Tileset contains no 16x16 tiles.", "MIP Editor", MB_OK | MB_ICONERROR);
        FreeTiles();
        return;
    }
    SetPath(g_tilesetPath, sourcePath);
    g_curTile = 0;
    g_paletteScroll = 0;
    g_paletteScrollX = 0;
    UpdatePaletteScroll(g_hwndPalette);
    InvalidateRect(g_hwndPalette, NULL, FALSE);
    InvalidateRect(g_hwndCanvas, NULL, FALSE);
    UpdateStatus(); UpdateTitle();
    if (g_fullscreen) g_paletteVisibleBeforeFullscreen = true;
    else ShowTilesWindow();
}

// ----------------------------------------------------------------------------
//  Text (txt) save / load
// ----------------------------------------------------------------------------
static bool ReadBlock(FILE* f, int w, int h, vector<int>& out) {
    if (w < 1 || h < 1 || (size_t)w > (size_t)-1 / (size_t)h) return false;
    out.assign((size_t)w * (size_t)h, -1);
    // Do not use a fixed-size line buffer here: a 4096-column row can be
    // tens of kilobytes long.  fscanf also accepts the existing whitespace-
    // separated TXT format without imposing a new row-length limit.
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            long value = 0;
            if (fscanf(f, "%ld", &value) != 1 || value < INT_MIN || value > INT_MAX)
                return false;
            out[(size_t)y * (size_t)w + (size_t)x] = (int)value;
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

    int cols = DEFAULT_COLS, rows = DEFAULT_ROWS;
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
            if (cols < 1 || rows < 1 || cols > MAX_LEVEL_DIM || rows > MAX_LEVEL_DIM ||
                !ReadBlock(f, cols, rows, data[l])) {
                ok = false;
            } else {
                seen[l] = true;
            }
        }
    }
    fclose(f);
    if (!ok || !seen[0] || !seen[1] || !seen[2] ||
        cols < 1 || rows < 1 || cols > MAX_LEVEL_DIM || rows > MAX_LEVEL_DIM ||
        data[0].size() != (size_t)cols * (size_t)rows ||
        data[1].size() != (size_t)cols * (size_t)rows ||
        data[2].size() != (size_t)cols * (size_t)rows) return false;

    g_cols = cols;
    g_rows = rows;
    for (int i = 0; i < 3; ++i) g_layer[i] = std::move(data[i]);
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
    InvalidateRect(g_hwndCanvas, NULL, FALSE);
    InvalidateRect(g_hwndPalette, NULL, FALSE);
    FitLevelToCanvas();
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
            if (w < 1 || h < 1 || w > MAX_LEVEL_DIM || h > MAX_LEVEL_DIM ||
                !ReadBlock(f, w, h, data[l])) {
                ok = false;
            } else {
                seen[l] = true;
            }
        }
    }
    fclose(f);
    if (!ok || !seen[0] || !seen[1] || !seen[2] || w < 1 || h < 1 ||
        w > MAX_LEVEL_DIM || h > MAX_LEVEL_DIM ||
        data[0].size() != (size_t)w * (size_t)h ||
        data[1].size() != (size_t)w * (size_t)h ||
        data[2].size() != (size_t)w * (size_t)h)
        return false;
    g_part.w = w;
    g_part.h = h;
    for (int i = 0; i < 3; ++i) g_part.L[i] = std::move(data[i]);
    g_hasPart = true;
    SelectTool(TOOL_PART);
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
    g_hasPart = true;
    SelectTool(TOOL_PART);
}

static void StampPart(int cx, int cy) {
    if (!g_hasPart) return;
    PushUndo();
    bool changed = false;
    for (int l = 0; l < 3; l++)
        for (int y = 0; y < g_part.h; y++)
            for (int x = 0; x < g_part.w; x++)
                changed = SetLayerVal(l, cx + x, cy + y, g_part.L[l][(size_t)y * g_part.w + x]) || changed;
    if (changed) {
        RepaintCanvasCell(cx, cy, g_part.w, g_part.h);
        UpdateTitle(); UpdateStatus();
    }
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
static bool WriteBMPFile(const char* path, const unsigned char* bits, int W, int H) {
    if (!bits || W < 1 || H < 1) return false;
    size_t rowBytes = (size_t)W * 4;
    size_t dataSize = rowBytes * (size_t)H;
    size_t headerSize = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    if (dataSize > 0xFFFFFFFFu - headerSize) return false;

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    BITMAPFILEHEADER bf;
    memset(&bf, 0, sizeof(bf));
    bf.bfType = 0x4D42;
    bf.bfSize = (DWORD)(headerSize + dataSize);
    bf.bfOffBits = (DWORD)headerSize;
    BITMAPINFOHEADER bi;
    memset(&bi, 0, sizeof(bi));
    bi.biSize = sizeof(bi);
    bi.biWidth = W;
    bi.biHeight = H;                       // standard bottom-up in the file
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    bi.biSizeImage = (DWORD)dataSize;

    bool ok = fwrite(&bf, sizeof(bf), 1, f) == 1 &&
              fwrite(&bi, sizeof(bi), 1, f) == 1;
    // The export DIB is top-down; BMP stores its rows bottom-up.
    for (int y = H - 1; ok && y >= 0; --y) {
        if (fwrite(bits + (size_t)y * rowBytes, 1, rowBytes, f) != rowBytes) ok = false;
    }
    if (fclose(f) != 0) ok = false;
    return ok;
}

static void ExportBMP() {
    if (!ValidTile(0)) {
        MessageBoxA(g_hwndMain, "Load a tileset first.", "MIP Editor", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!g_srcImage && g_tilesetPath[0]) LoadPNGViaGDI(g_tilesetPath);
    char path[MAX_PATH] = { 0 };
    if (!SaveDlg(path, FILTER_BMP, "bmp")) return;
    int es = 2;
    if (g_cols > 32767 / (TILE * es) || g_rows > 32767 / (TILE * es)) es = 1;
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
    HBITMAP hb = hdc ? CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (!hdc || !hb || !bits) {
        if (hdc) ReleaseDC(NULL, hdc);
        if (hb) DeleteObject(hb);
        MessageBoxA(g_hwndMain, "Could not allocate the export bitmap.", "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    HDC dst = CreateCompatibleDC(hdc);
    HDC src = CreateCompatibleDC(hdc);
    if (!dst || !src) {
        if (dst) DeleteDC(dst);
        if (src) DeleteDC(src);
        ReleaseDC(NULL, hdc);
        DeleteObject(hb);
        MessageBoxA(g_hwndMain, "Could not create the export device context.", "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    HGDIOBJ oldDst = SelectObject(dst, hb);
    HGDIOBJ oldSrc = g_tiles[0] ? SelectObject(src, g_tiles[0]) : NULL;
    GdiFlush();
    // Start with a transparent destination.  SourceCopy preserves the
    // background tile's alpha; SourceOver then composites the layers.
    memset(bits, 0, (size_t)W * (size_t)H * 4);
    Graphics* exportGraphics = CreateTileGraphics(dst);
    if (!exportGraphics || !g_srcImage) {
        delete exportGraphics;
        if (oldSrc) SelectObject(src, oldSrc);
        SelectObject(dst, oldDst);
        DeleteDC(src); DeleteDC(dst); ReleaseDC(NULL, hdc); DeleteObject(hb);
        MessageBoxA(g_hwndMain, "Alpha-aware BMP export requires GDI+ image support.",
                    "MIP Editor", MB_OK | MB_ICONERROR);
        return;
    }
    for (int y = 0; y < g_rows; y++) {
        for (int x = 0; x < g_cols; x++) {
            int sx = x * cell, sy = y * cell;
            exportGraphics->SetCompositingMode(CompositingModeSourceCopy);
            DrawTile(dst, src, 0, sx, sy, cell, cell, exportGraphics);
            exportGraphics->SetCompositingMode(CompositingModeSourceOver);
            for (int l = 0; l < 3; l++) {
                int v = GetLayerVal(l, x, y);
                if (g_vis[l] && ValidTile(v)) {
                    DrawTile(dst, src, v, sx, sy, cell, cell, exportGraphics);
                }
            }
        }
    }
    if (exportGraphics) {
        delete exportGraphics;
        exportGraphics = NULL;
    }
    GdiFlush(); // finish GDI+ drawing before reading the DIB bytes
    if (oldSrc) SelectObject(src, oldSrc);
    SelectObject(dst, oldDst);
    DeleteDC(src);
    DeleteDC(dst);
    ReleaseDC(NULL, hdc);
    if (WriteBMPFile(path, (const unsigned char*)bits, W, H)) {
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
    if (g_fitMode) {
        g_scrollX = g_scrollY = 0;
        SCROLLINFO fitInfo; memset(&fitInfo, 0, sizeof(fitInfo));
        fitInfo.cbSize = sizeof(fitInfo); fitInfo.fMask = SIF_ALL;
        fitInfo.nMin = 0; fitInfo.nMax = 0; fitInfo.nPage = r.right; fitInfo.nPos = 0;
        SetScrollInfo(h, SB_HORZ, &fitInfo, TRUE);
        fitInfo.nPage = r.bottom;
        SetScrollInfo(h, SB_VERT, &fitInfo, TRUE);
        return;
    }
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

static void FitLevelToCanvas() {
    if (!g_hwndCanvas) return;
    RECT r;
    GetClientRect(g_hwndCanvas, &r);
    int availableW = max(1, (int)r.right - 4);
    int availableH = max(1, (int)r.bottom - 4);
    double fitScale = min((double)availableW / (g_cols * TILE),
                          (double)availableH / (g_rows * TILE));
    fitScale = min(8.0, fitScale);
    g_scrollX = g_scrollY = 0;
    if (fitScale >= 1.0) {
        // Keep ordinary levels on the original crisp integer-zoom renderer.
        g_fitMode = false;
        g_scale = max(1, min(8, (int)fitScale));
    } else {
        // Below 1x, use direct pixel sampling so even a 4096x4096 level can
        // be seen in full instead of being clamped to an unusable 1x view.
        g_fitMode = true;
        g_fitScale = fitScale;
        int drawW = max(1, (int)floor(g_cols * TILE * g_fitScale));
        int drawH = max(1, (int)floor(g_rows * TILE * g_fitScale));
        g_fitBounds.left = 2 + (availableW - drawW) / 2;
        g_fitBounds.top = 2 + (availableH - drawH) / 2;
        g_fitBounds.right = g_fitBounds.left + drawW;
        g_fitBounds.bottom = g_fitBounds.top + drawH;
    }
    UpdateScrollInfo(g_hwndCanvas);
    Repaint(g_hwndCanvas);
    UpdateStatus();
}

static void RefreshCanvasView() {
    UpdateScrollInfo(g_hwndCanvas);
    Repaint(g_hwndCanvas);
    UpdateStatus();
}

static void ZoomIn() {
    if (g_fitMode) {
        g_fitMode = false;
        g_scale = 1;
    } else {
        g_scale = min(8, g_scale + 1);
    }
    RefreshCanvasView();
}

static void ZoomOut() {
    // Fit is already the most zoomed-out view; leave it unchanged.
    if (!g_fitMode) g_scale = max(1, g_scale - 1);
    RefreshCanvasView();
}

static void ResetZoom() {
    g_fitMode = false;
    g_scale = 2;
    RefreshCanvasView();
}

static void Layout() {
    RECT r;
    GetClientRect(g_hwndMain, &r);
    int W = r.right, H = r.bottom;
    const int tbH = 48, stH = 26;
    const int layW = 240;
    const int top = tbH;

    // Hard-edged owner-drawn toolbar.  Keeping these as push buttons also
    // lets us draw radio buttons and checkboxes ourselves without Windows
    // replacing the pixel-art appearance with themed controls.
    const int bw = 88, bgap = 6, bx = 8, by = 8, bh = 32;
    const char* tlab[6] = { "PENCIL", "ERASER", "FILL", "PICK", "SELECT", "PASTE" };
    for (int i = 0; i < 6; ++i) {
        int x = bx + i * (bw + bgap);
        if (!g_hwndTool[i]) {
            g_hwndTool[i] = CreateWindowA("BUTTON", tlab[i],
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW | BS_FLAT,
                x, by, bw, bh, g_hwndMain,
                (HMENU)(INT_PTR)(IDC_TOOL_BASE + 1 + i), g_hinst, NULL);
            SetWindowTheme(g_hwndTool[i], L"", L"");
            SendMessageA(g_hwndTool[i], WM_SETFONT, (WPARAM)g_hFont, TRUE);
        } else {
            MoveWindow(g_hwndTool[i], x, by, bw, bh, FALSE);
        }
    }

    if (!g_hwndBrand) {
        g_hwndBrand = CreateWindowA("STATIC", "MIP//LEVEL EDITOR",
            WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            max(bx + 6 * (bw + bgap) + 12, W - 184), by, 176, bh,
            g_hwndMain, (HMENU)(INT_PTR)IDC_BRAND, g_hinst, NULL);
        SendMessageA(g_hwndBrand, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    } else {
        int brandX = max(bx + 6 * (bw + bgap) + 12, W - 184);
        MoveWindow(g_hwndBrand, brandX, by, max(1, W - brandX - 8), bh, FALSE);
    }

    // The tileset is a separate top-level window, not a docked panel.
    if (g_hwndCanvas) {
        MoveWindow(g_hwndCanvas, 0, top, max(80, W - layW), max(80, H - stH - top), FALSE);
    }

    // Right-hand layer panel: each editing switch and its visibility switch
    // share a row, so there is no ambiguity about which layer is affected.
    int rx = W - layW + 12;
    int rw = layW - 24;
    if (!g_hwndLblLayer) {
        g_hwndLblLayer = CreateWindowA("STATIC", "LAYER / VISIBILITY",
            WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            rx, top + 8, rw, 22, g_hwndMain,
            (HMENU)(INT_PTR)IDC_LABEL_LAYER, g_hinst, NULL);
        SendMessageA(g_hwndLblLayer, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        g_hwndLblVis = CreateWindowA("STATIC", "White = active layer",
            WS_CHILD | WS_VISIBLE | SS_OWNERDRAW,
            rx, top + 32, rw, 20, g_hwndMain,
            (HMENU)(INT_PTR)IDC_LABEL_VIS, g_hinst, NULL);
        SendMessageA(g_hwndLblVis, WM_SETFONT, (WPARAM)g_hFontSmall, TRUE);
        const char* ln[3] = { "BACKGROUND", "MAIN", "FOREGROUND" };
        for (int i = 0; i < 3; ++i) {
            int y = top + 62 + i * 62;
            g_hwndLayer[i] = CreateWindowA("BUTTON", ln[i],
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW | BS_FLAT,
                rx, y, rw - 80, 44, g_hwndMain,
                (HMENU)(INT_PTR)(IDC_LAYER_BASE + 1 + i), g_hinst, NULL);
            SetWindowTheme(g_hwndLayer[i], L"", L"");
            SendMessageA(g_hwndLayer[i], WM_SETFONT, (WPARAM)g_hFont, TRUE);
            g_hwndVis[i] = CreateWindowA("BUTTON", "[X] ON",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_OWNERDRAW | BS_FLAT,
                rx + rw - 72, y, 72, 44, g_hwndMain,
                (HMENU)(INT_PTR)(IDC_VIS_BASE + 1 + i), g_hinst, NULL);
            SetWindowTheme(g_hwndVis[i], L"", L"");
            SendMessageA(g_hwndVis[i], WM_SETFONT, (WPARAM)g_hFontSmall, TRUE);
        }
    } else {
        MoveWindow(g_hwndLblLayer, rx, top + 8, rw, 22, FALSE);
        MoveWindow(g_hwndLblVis, rx, top + 32, rw, 20, FALSE);
        for (int i = 0; i < 3; ++i) {
            int y = top + 62 + i * 62;
            MoveWindow(g_hwndLayer[i], rx, y, rw - 80, 44, FALSE);
            MoveWindow(g_hwndVis[i], rx + rw - 72, y, 72, 44, FALSE);
        }
    }

    if (g_hwndStatus) MoveWindow(g_hwndStatus, 0, H - stH, W, stH, FALSE);
    RefreshControlVisuals();
}

static void ToggleFullscreen() {
    g_fullscreen = !g_fullscreen;
    if (g_fullscreen) {
        g_paletteVisibleBeforeFullscreen = g_hwndPalette && IsWindowVisible(g_hwndPalette);
        if (g_paletteVisibleBeforeFullscreen) ShowWindow(g_hwndPalette, SW_HIDE);
        GetWindowRect(g_hwndMain, &g_windowedRect);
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
        int width = max(900, (int)(g_windowedRect.right - g_windowedRect.left));
        int height = max(620, (int)(g_windowedRect.bottom - g_windowedRect.top));
        SetWindowPos(g_hwndMain, HWND_TOP, g_windowedRect.left, g_windowedRect.top,
            width, height, SWP_FRAMECHANGED);
        if (g_paletteVisibleBeforeFullscreen) ShowTilesWindow();
        g_paletteVisibleBeforeFullscreen = false;
    }
    Layout();
    if (g_fitMode) FitLevelToCanvas();
    else UpdateScrollInfo(g_hwndCanvas);
    InvalidateRect(g_hwndCanvas, NULL, FALSE);
}

// ----------------------------------------------------------------------------
//  Fractional fit rendering
// ----------------------------------------------------------------------------
// Blend straight-alpha BGRA pixels using the SourceOver equation.  The fit
// view needs this because a small level tile can cover only a fraction of a
// screen pixel; GDI's SRCCOPY cannot represent that operation.
static void BlendPixel(unsigned char* dst, const unsigned char* src) {
    int sa = src[3], da = dst[3];
    if (sa == 0) return;
    if (sa == 255 || da == 0) {
        dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = (unsigned char)sa;
        return;
    }
    int outA = sa + (da * (255 - sa) + 127) / 255;
    int denominator = 255 * outA;
    for (int c = 0; c < 3; ++c) {
        int value = (src[c] * sa * 255 + dst[c] * da * (255 - sa) + denominator / 2) / denominator;
        dst[c] = (unsigned char)min(255, value);
    }
    dst[3] = (unsigned char)outA;
}

static void CompositeTilePixel(unsigned char* dst, int tileIndex, int localX, int localY,
                               const BitmapData& data) {
    if (!ValidTile(tileIndex)) return;
    int tx = tileIndex % g_tileCols;
    int ty = tileIndex / g_tileCols;
    int px = tx * TILE + localX, py = ty * TILE + localY;
    if (px < 0 || py < 0 || px >= (int)data.Width || py >= (int)data.Height) return;
    long long offset = (long long)py * data.Stride + px * 4;
    const unsigned char* src = (const unsigned char*)data.Scan0 + offset;
    BlendPixel(dst, src);
}

static bool DrawFitLevel(HDC out, int width, int height, const RECT& paint) {
    if (!g_srcRGBA || g_fitScale <= 0.0 || paint.right <= paint.left || paint.bottom <= paint.top) return false;
    BitmapData data;
    Rect lockRect(0, 0, g_srcRGBA->GetWidth(), g_srcRGBA->GetHeight());
    if (g_srcRGBA->LockBits(&lockRect, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok)
        return false;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HDC screen = GetDC(NULL);
    HBITMAP dib = screen ? CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    HDC dc = dib ? CreateCompatibleDC(screen) : NULL;
    if (!dc || !bits) {
        if (dc) DeleteDC(dc);
        if (dib) DeleteObject(dib);
        if (screen) ReleaseDC(NULL, screen);
        g_srcRGBA->UnlockBits(&data);
        return false;
    }

    HGDIOBJ old = SelectObject(dc, dib);
    FillRect(dc, &paint, g_hbrCanvas);
    unsigned char* pixels = (unsigned char*)bits;
    int stride = width * 4;
    int x0 = max((int)paint.left, (int)g_fitBounds.left), y0 = max((int)paint.top, (int)g_fitBounds.top);
    int x1 = min((int)paint.right, (int)g_fitBounds.right), y1 = min((int)paint.bottom, (int)g_fitBounds.bottom);
    for (int y = y0; y < y1; ++y) {
        int sourceY = (int)((y - g_fitBounds.top) / g_fitScale);
        if (sourceY < 0 || sourceY >= g_rows * TILE) continue;
        int tileY = sourceY / TILE, localY = sourceY % TILE;
        for (int x = x0; x < x1; ++x) {
            int sourceX = (int)((x - g_fitBounds.left) / g_fitScale);
            if (sourceX < 0 || sourceX >= g_cols * TILE) continue;
            int tileX = sourceX / TILE, localX = sourceX % TILE;
            unsigned char* dst = pixels + y * stride + x * 4;
            dst[0] = GetBValue(COL_CANVAS);
            dst[1] = GetGValue(COL_CANVAS);
            dst[2] = GetRValue(COL_CANVAS);
            dst[3] = 255;

            CompositeTilePixel(dst, 0, localX, localY, data);
            int levelIndex = tileY * g_cols + tileX;
            for (int l = 0; l < 3; ++l) {
                if (g_vis[l]) CompositeTilePixel(dst, g_layer[l][levelIndex], localX, localY, data);
            }

            // The part preview is composited over the level just as it is in
            // the normal canvas path, including transparent part pixels.
            if (g_tool == TOOL_PART && g_hasPart && g_hoverX >= 0 && g_hoverY >= 0) {
                int partX = tileX - g_hoverX, partY = tileY - g_hoverY;
                if (partX >= 0 && partY >= 0 && partX < g_part.w && partY < g_part.h) {
                    CompositeTilePixel(dst, 0, localX, localY, data);
                    for (int l = 0; l < 3; ++l) {
                        if (!g_vis[l]) continue;
                        int v = g_part.L[l][(size_t)partY * g_part.w + partX];
                        CompositeTilePixel(dst, v, localX, localY, data);
                    }
                }
            }
        }
    }
    GdiFlush(); // make direct DIB writes visible to GDI before BitBlt
    bool drawn = BitBlt(out, paint.left, paint.top, paint.right - paint.left, paint.bottom - paint.top,
                        dc, paint.left, paint.top, SRCCOPY) != 0;
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(dib);
    ReleaseDC(NULL, screen);
    g_srcRGBA->UnlockBits(&data);
    return drawn;
}

// ----------------------------------------------------------------------------
//  Canvas window procedure
// ----------------------------------------------------------------------------
static void DrawCanvasContents(HDC out, HDC tileDC, int width, int height, const RECT& paint) {
    RECT rc = { 0, 0, width, height };
    RECT clip;
    if (!IntersectRect(&clip, &rc, &paint)) return;
    PixelFill(out, clip, COL_CANVAS);
    IntersectClipRect(out, clip.left, clip.top, clip.right, clip.bottom);

    if (!ValidTile(0)) {
        int cx = width / 2, cy = height / 2;
        RECT icon = { cx - 34, cy - 82, cx + 34, cy - 14 };
        PixelBox(out, icon, COL_PANEL, false);
        for (int yy = 0; yy < 3; ++yy) {
            for (int xx = 0; xx < 3; ++xx) {
                RECT block = { icon.left + 8 + xx * 18, icon.top + 8 + yy * 18,
                               icon.left + 22 + xx * 18, icon.top + 22 + yy * 18 };
                PixelFill(out, block, (xx + yy) % 2 ? COL_CYAN : COL_MAGENTA);
            }
        }
        RECT text = { 20, cy - 2, width - 20, cy + 24 };
        PixelText(out, "NO TILESET // LOAD BMP OR PNG", text, COL_CYAN,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFont);
        RECT hint = { 20, cy + 28, width - 20, cy + 52 };
        PixelText(out, "FILE > LOAD TILESET     MIDDLE-DRAG = CAMERA", hint, COL_MUTED,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
        PixelCanvasFrame(out, width, height);
        return;
    }

    const int cell = cellSize();
    SetStretchBltMode(out, COLORONCOLOR);
    bool fitDrawn = false;
    if (g_fitMode) {
        fitDrawn = DrawFitLevel(out, width, height, clip);
        if (!fitDrawn) {
            g_fitMode = false; // use the normal renderer as a fallback
            UpdateScrollInfo(g_hwndCanvas);
        }
    }
    // Calculate visible cells after a possible fit-to-normal fallback so the
    // ranges always use the current scroll position.
    int viewLeft = g_scrollX + clip.left, viewTop = g_scrollY + clip.top;
    int viewRight = g_scrollX + clip.right, viewBottom = g_scrollY + clip.bottom;
    int firstCol = max(0, viewLeft / cell);
    int firstRow = max(0, viewTop / cell);
    int lastCol = min(g_cols - 1, viewRight / cell);
    int lastRow = min(g_rows - 1, viewBottom / cell);
    Graphics* tileGraphics = fitDrawn ? NULL : CreateTileGraphics(out);

    if (!fitDrawn) {
    // Draw the level with SourceOver compositing.  Transparent pixels in a
    // layer now reveal the tiles underneath instead of becoming black.
    for (int y = firstRow; y <= lastRow; ++y) {
        for (int x = firstCol; x <= lastCol; ++x) {
            int sx = x * cell - g_scrollX;
            int sy = y * cell - g_scrollY;
            int i = y * g_cols + x;
            DrawTile(out, tileDC, 0, sx, sy, cell, cell, tileGraphics);
            if (g_vis[L_BG]   && ValidTile(g_layer[L_BG][i]))   DrawTile(out, tileDC, g_layer[L_BG][i],   sx, sy, cell, cell, tileGraphics);
            if (g_vis[L_MAIN] && ValidTile(g_layer[L_MAIN][i])) DrawTile(out, tileDC, g_layer[L_MAIN][i], sx, sy, cell, cell, tileGraphics);
            if (g_vis[L_FG]   && ValidTile(g_layer[L_FG][i]))   DrawTile(out, tileDC, g_layer[L_FG][i],   sx, sy, cell, cell, tileGraphics);
        }
    }

    // Draw the reusable-part preview with the same alpha-aware path.
    if (g_tool == TOOL_PART && g_hasPart && g_hoverX >= 0 && g_hoverY >= 0) {
        // Only visit part cells whose screen rectangles intersect the dirty
        // viewport.  A large copied part must not be walked in full on every
        // pencil or selection repaint.
        int partFirstX = max(0, FloorDivInt(clip.left + g_scrollX, cell) - g_hoverX);
        int partLastX = min(g_part.w - 1, FloorDivInt(clip.right - 1 + g_scrollX, cell) - g_hoverX);
        int partFirstY = max(0, FloorDivInt(clip.top + g_scrollY, cell) - g_hoverY);
        int partLastY = min(g_part.h - 1, FloorDivInt(clip.bottom - 1 + g_scrollY, cell) - g_hoverY);
        for (int py = partFirstY; py <= partLastY; ++py) {
            for (int px = partFirstX; px <= partLastX; ++px) {
                int dx = (g_hoverX + px) * cell - g_scrollX;
                int dy = (g_hoverY + py) * cell - g_scrollY;
                if (dx + cell <= clip.left || dy + cell <= clip.top || dx >= clip.right || dy >= clip.bottom) continue;
                DrawTile(out, tileDC, 0, dx, dy, cell, cell, tileGraphics);
                for (int l = 0; l < 3; ++l) {
                    if (!g_vis[l]) continue;
                    int v = g_part.L[l][(size_t)py * g_part.w + px];
                    if (ValidTile(v)) DrawTile(out, tileDC, v, dx, dy, cell, cell, tileGraphics);
                }
            }
        }
    }
    } // normal integer-zoom tile pass
    if (tileGraphics) {
        delete tileGraphics;
        tileGraphics = NULL;
    }

    // Grid and overlays are GDI drawing, done after the GDI+ tile pass.
    if (g_showGrid && (!fitDrawn || g_fitScale * TILE >= 4.0)) {
        HPEN oldGrid = (HPEN)SelectObject(out, g_hPenGrid);
        if (fitDrawn) {
            // Invert the fit transform for just the dirty viewport.  The
            // one-cell margin covers the floor/ceil rounding in
            // LevelToCanvasRect without walking the whole level.
            double fittedCell = TILE * g_fitScale;
            int gridFirstCol = max(0, (int)floor((clip.left - g_fitBounds.left) / fittedCell) - 1);
            int gridLastCol = min(g_cols - 1, (int)floor((clip.right - 1 - g_fitBounds.left) / fittedCell) + 1);
            int gridFirstRow = max(0, (int)floor((clip.top - g_fitBounds.top) / fittedCell) - 1);
            int gridLastRow = min(g_rows - 1, (int)floor((clip.bottom - 1 - g_fitBounds.top) / fittedCell) + 1);
            for (int y = gridFirstRow; y <= gridLastRow; ++y) {
                for (int x = gridFirstCol; x <= gridLastCol; ++x) {
                    RECT cr = LevelToCanvasRect(x, y, 1, 1);
                    if (cr.right <= clip.left || cr.bottom <= clip.top || cr.left >= clip.right || cr.top >= clip.bottom) continue;
                    MoveToEx(out, cr.left, cr.top, NULL); LineTo(out, cr.right, cr.top);
                    MoveToEx(out, cr.left, cr.top, NULL); LineTo(out, cr.left, cr.bottom);
                }
            }
        } else {
            for (int y = firstRow; y <= lastRow; ++y) {
                for (int x = firstCol; x <= lastCol; ++x) {
                    int sx = x * cell - g_scrollX;
                    int sy = y * cell - g_scrollY;
                    MoveToEx(out, sx, sy, NULL); LineTo(out, sx + cell, sy);
                    MoveToEx(out, sx, sy, NULL); LineTo(out, sx, sy + cell);
                }
            }
        }
        SelectObject(out, oldGrid);
    }

    RECT bounds = LevelToCanvasRect(0, 0, g_cols, g_rows);
    PixelOutline(out, bounds, g_hPenDark);

    if (g_selW > 0 && g_selH > 0) {
        RECT sr = LevelToCanvasRect(g_selX, g_selY, g_selW, g_selH);
        PixelSelection(out, sr);
        char label[64];
        snprintf(label, sizeof(label), "SELECT %d x %d", g_selW, g_selH);
        SelectionLabel(out, sr, label);
    }

    if (g_tool == TOOL_PART && g_hasPart && g_hoverX >= 0 && g_hoverY >= 0) {
        RECT pr = LevelToCanvasRect(g_hoverX, g_hoverY, g_part.w, g_part.h);
        PixelSelection(out, pr);
        char label[64];
        snprintf(label, sizeof(label), "PART %d x %d", g_part.w, g_part.h);
        SelectionLabel(out, pr, label);
    }
    PixelCanvasFrame(out, width, height);
}

static LRESULT CALLBACK CanvasProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        // The off-screen bitmap is the only thing painted to the client area.
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int width = max(1, (int)rc.right), height = max(1, (int)rc.bottom);
        RECT paint = ps.rcPaint;
        if (paint.right <= paint.left || paint.bottom <= paint.top) paint = rc;
        RECT damaged;
        if (!IntersectRect(&damaged, &paint, &rc)) damaged = rc;
        HDC out = CreateCompatibleDC(target);
        HBITMAP buffer = CreateCompatibleBitmap(target, width, height);
        if (out && buffer) {
            HBITMAP oldBuffer = (HBITMAP)SelectObject(out, buffer);
            HDC tileDC = CreateCompatibleDC(target);
            DrawCanvasContents(out, tileDC, width, height, damaged);
            BitBlt(target, damaged.left, damaged.top, damaged.right - damaged.left, damaged.bottom - damaged.top,
                   out, damaged.left, damaged.top, SRCCOPY);
            DeleteDC(tileDC);
            SelectObject(out, oldBuffer);
            DeleteObject(buffer);
        } else {
            // Allocation failure is exceptional; clear the whole client area
            // because BeginPaint has validated the complete update region.
            PixelFill(target, rc, COL_CANVAS);
            if (buffer) DeleteObject(buffer);
        }
        if (out) DeleteDC(out);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MBUTTONDOWN: {
        if (g_drawing || g_selecting || g_fitMode) return 0;
        g_panning = true;
        g_panOrigin.x = GET_X_LPARAM(lParam);
        g_panOrigin.y = GET_Y_LPARAM(lParam);
        g_panScrollX = g_scrollX;
        g_panScrollY = g_scrollY;
        SetCapture(hwnd);
        SetCursor(LoadCursorA(NULL, IDC_SIZEALL));
        return 0;
    }

    case WM_MBUTTONUP: {
        if (g_panning) {
            g_panning = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            SetCursor(LoadCursorA(NULL, IDC_CROSS));
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        if (!ValidTile(0) || g_panning) return 0;
        int cx = -1, cy = -1;
        if (!CanvasToLevelCell(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), cx, cy)) return 0;

        if (g_tool == TOOL_PART) {
            StampPart(cx, cy);
            return 0;
        }
        if (g_tool == TOOL_PICK) {
            int v = GetLayerVal(g_activeLayer, cx, cy);
            if (ValidTile(v)) {
                g_curTile = v;
                Repaint(g_hwndPalette);
            }
            UpdateStatus();
            return 0;
        }
        if (g_tool == TOOL_FILL) {
            PushUndo();
            FloodFill(g_activeLayer, cx, cy, g_curTile);
            Repaint(hwnd);
            UpdateTitle();
            return 0;
        }
        if (g_tool == TOOL_SELECT) {
            RECT oldSelection = { 0, 0, 0, 0 };
            bool hadSelection = g_selW > 0 && g_selH > 0;
            if (hadSelection) oldSelection = LevelToCanvasRect(g_selX, g_selY, g_selW, g_selH);
            g_selecting = true;
            g_anchorX = cx;
            g_anchorY = cy;
            g_selX = cx;
            g_selY = cy;
            g_selW = g_selH = 1;
            SetCapture(hwnd);
            RECT newSelection = LevelToCanvasRect(g_selX, g_selY, g_selW, g_selH);
            RepaintCanvasOverlayChange(oldSelection, newSelection, hadSelection, true);
            return 0;
        }
        PushUndo();
        g_drawing = true;
        SetCapture(hwnd);
        bool changed = SetLayerVal(g_activeLayer, cx, cy, (g_tool == TOOL_ERASER) ? -1 : g_curTile);
        if (changed) {
            RepaintCanvasCell(cx, cy, 1, 1);
            UpdateTitle();
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        int mx = GET_X_LPARAM(lParam), my = GET_Y_LPARAM(lParam);
        if (g_panning) {
            SetCursor(LoadCursorA(NULL, IDC_SIZEALL));
            int oldX = g_scrollX, oldY = g_scrollY;
            g_scrollX = g_panScrollX - (mx - g_panOrigin.x);
            g_scrollY = g_panScrollY - (my - g_panOrigin.y);
            UpdateScrollInfo(hwnd);
            if (oldX != g_scrollX || oldY != g_scrollY) Repaint(hwnd);
            UpdateStatus();
            return 0;
        }

        int previousHoverX = g_hoverX, previousHoverY = g_hoverY;
        RECT oldSelection = { 0, 0, 0, 0 }, oldPart = { 0, 0, 0, 0 };
        bool hadSelection = g_selecting && g_selW > 0 && g_selH > 0;
        if (hadSelection) oldSelection = LevelToCanvasRect(g_selX, g_selY, g_selW, g_selH);
        bool hadPartPreview = g_tool == TOOL_PART && g_hasPart && previousHoverX >= 0 && previousHoverY >= 0;
        if (hadPartPreview) oldPart = LevelToCanvasRect(previousHoverX, previousHoverY, g_part.w, g_part.h);

        int cx = -1, cy = -1;
        CanvasToLevelCell(mx, my, cx, cy);
        bool changed = (cx != g_hoverX || cy != g_hoverY);
        g_hoverX = cx;
        g_hoverY = cy;
        int editX = max(0, min(cx, g_cols - 1));
        int editY = max(0, min(cy, g_rows - 1));
        if (g_drawing && (g_tool == TOOL_PENCIL || g_tool == TOOL_ERASER)) {
            if (SetLayerVal(g_activeLayer, editX, editY, (g_tool == TOOL_ERASER) ? -1 : g_curTile)) {
                RepaintCanvasCell(editX, editY, 1, 1);
                UpdateTitle();
            }
        } else if (g_selecting) {
            int x0 = min(g_anchorX, editX), y0 = min(g_anchorY, editY);
            int x1 = max(g_anchorX, editX), y1 = max(g_anchorY, editY);
            g_selX = x0;
            g_selY = y0;
            g_selW = x1 - x0 + 1;
            g_selH = y1 - y0 + 1;
            RECT newSelection = LevelToCanvasRect(g_selX, g_selY, g_selW, g_selH);
            RepaintCanvasOverlayChange(oldSelection, newSelection, hadSelection, true);
        } else if (g_tool == TOOL_PART && g_hasPart && changed) {
            bool hasNewPart = g_hoverX >= 0 && g_hoverY >= 0;
            RECT newPart = { 0, 0, 0, 0 };
            if (hasNewPart) newPart = LevelToCanvasRect(g_hoverX, g_hoverY, g_part.w, g_part.h);
            RepaintCanvasOverlayChange(oldPart, newPart, hadPartPreview, hasNewPart);
        }
        if (changed) UpdateStatus();
        return 0;
    }

    case WM_LBUTTONUP: {
        if (g_drawing || g_selecting) {
            g_drawing = g_selecting = false;
            if (GetCapture() == hwnd) ReleaseCapture();
        }
        return 0;
    }

    case WM_CAPTURECHANGED:
        if ((HWND)wParam != hwnd) {
            g_drawing = g_selecting = g_panning = false;
            SetCursor(LoadCursorA(NULL, IDC_CROSS));
        }
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            SetCursor(LoadCursorA(NULL, g_panning ? IDC_SIZEALL : IDC_CROSS));
            return TRUE;
        }
        break;

    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        if (GetKeyState(VK_CONTROL) < 0) {
            if (delta > 0) ZoomIn(); else ZoomOut();
        } else if (!g_fitMode) {
            g_scrollY -= delta * cellSize() / WHEEL_DELTA;
            UpdateScrollInfo(hwnd);
            Repaint(hwnd);
            UpdateStatus();
        }
        return 0;
    }

    case WM_HSCROLL:
    case WM_VSCROLL: {
        if (g_fitMode) return 0;
        int bar = (msg == WM_HSCROLL) ? SB_HORZ : SB_VERT;
        int* pv = (bar == SB_HORZ) ? &g_scrollX : &g_scrollY;
        SCROLLINFO si;
        memset(&si, 0, sizeof(si));
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, bar, &si);
        int maxp = max(0, si.nMax - (int)si.nPage + 1);
        int pos = si.nPos;
        int code = LOWORD(wParam);
        if (code == SB_LINEUP) pos -= cellSize();
        else if (code == SB_LINEDOWN) pos += cellSize();
        else if (code == SB_PAGEUP) pos -= (int)si.nPage;
        else if (code == SB_PAGEDOWN) pos += (int)si.nPage;
        else if (code == SB_THUMBTRACK || code == SB_THUMBPOSITION) pos = si.nTrackPos;
        pos = max(0, min(pos, maxp));
        *pv = pos;
        si.fMask = SIF_POS;
        si.nPos = pos;
        SetScrollInfo(hwnd, bar, &si, TRUE);
        Repaint(hwnd);
        return 0;
    }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// ----------------------------------------------------------------------------
//  Palette scrolling and window procedure
// ----------------------------------------------------------------------------
static const int PALETTE_TILE = 48;   // 3x the 16px source tile: crisp, larger selection previews
static const int PALETTE_GAP = 8;
static const int PALETTE_PAD = 8;
static const int PALETTE_TOP = 38;

static void ShowTilesWindow() {
    if (!g_hwndPalette) return;
    UpdatePaletteScroll(g_hwndPalette);
    ShowWindow(g_hwndPalette, SW_SHOW);
    Repaint(g_hwndPalette);
}

static void PaletteMetrics(HWND hwnd, int& visibleCols, int& visibleRows) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int usableWidth = max(1, (int)rc.right - PALETTE_PAD * 2);
    int usableHeight = max(1, (int)rc.bottom - PALETTE_TOP - PALETTE_PAD);
    visibleCols = max(1, usableWidth / (PALETTE_TILE + PALETTE_GAP));
    visibleRows = max(1, usableHeight / (PALETTE_TILE + PALETTE_GAP));
}

static void UpdatePaletteScroll(HWND h) {
    if (!h) return;
    int visibleCols = 1, visibleRows = 1;
    PaletteMetrics(h, visibleCols, visibleRows);
    int sourceCols = max(1, g_tileCols);
    int sourceRows = g_tileRows;
    int maxX = max(0, sourceCols - visibleCols);
    int maxY = max(0, sourceRows - visibleRows);
    g_paletteScrollX = max(0, min(g_paletteScrollX, maxX));
    g_paletteScroll = max(0, min(g_paletteScroll, maxY));

    SCROLLINFO si;
    memset(&si, 0, sizeof(si));
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    si.nMin = 0;
    si.nMax = sourceCols > 0 ? sourceCols - 1 : 0;
    si.nPage = visibleCols;
    si.nPos = g_paletteScrollX;
    SetScrollInfo(h, SB_HORZ, &si, TRUE);
    si.nMax = sourceRows > 0 ? sourceRows - 1 : 0;
    si.nPage = visibleRows;
    si.nPos = g_paletteScroll;
    SetScrollInfo(h, SB_VERT, &si, TRUE);
}

static void PaintPalette(HWND hwnd, HDC target, int width, int height) {
    HDC out = CreateCompatibleDC(target);
    HBITMAP buffer = CreateCompatibleBitmap(target, width, height);
    if (!out || !buffer) {
        if (buffer) DeleteObject(buffer);
        if (out) DeleteDC(out);
        PixelFill(target, MakeRect(0, 0, width, height), COL_BG);
        return;
    }
    HBITMAP oldBuffer = (HBITMAP)SelectObject(out, buffer);
    HDC tileDC = CreateCompatibleDC(target);
    PixelFill(out, MakeRect(0, 0, width, height), COL_BG);
    PixelFill(out, MakeRect(0, 0, width, 30), COL_PANEL);
    PixelFill(out, MakeRect(0, 29, width, 31), COL_TEXT);
    char header[160];
    snprintf(header, sizeof(header), "TILES // PNG ORDER  |  %d columns", g_tileCols);
    PixelText(out, header, MakeRect(10, 3, width - 8, 27), COL_TEXT,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);

    if (!ValidTile(0)) {
        RECT message = { PALETTE_PAD, PALETTE_TOP + 8, width - PALETTE_PAD, height - 8 };
        PixelText(out, "NO TILESET\n\nLoad a tileset from the main window.\n\n48px previews\nPNG row/column order preserved",
                  message, COL_MUTED, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX, g_hFont);
    } else {
        int visibleCols = 1, visibleRows = 1;
        PaletteMetrics(hwnd, visibleCols, visibleRows);
        int firstRow = g_paletteScroll;
        int lastRow = min(g_tileRows - 1, firstRow + visibleRows - 1);
        int firstCol = g_paletteScrollX;
        int lastCol = min(g_tileCols - 1, firstCol + visibleCols - 1);
        SetStretchBltMode(out, COLORONCOLOR);

        // Use the source PNG's own column count.  Resizing this window must
        // never reflow tiles into a different order.
        for (int rr = firstRow; rr <= lastRow; ++rr) {
            for (int cc = firstCol; cc <= lastCol; ++cc) {
                int t = rr * g_tileCols + cc;
                if (t >= g_tileCount) continue;
                int x = PALETTE_PAD + (cc - firstCol) * (PALETTE_TILE + PALETTE_GAP);
                int y = PALETTE_TOP + (rr - firstRow) * (PALETTE_TILE + PALETTE_GAP);
                RECT frame = { x - 2, y - 2, x + PALETTE_TILE + 2, y + PALETTE_TILE + 2 };
                PixelBox(out, frame, COL_TOOL, false);
            }
        }
        Graphics* tileGraphics = CreateTileGraphics(out);
        for (int rr = firstRow; rr <= lastRow; ++rr) {
            for (int cc = firstCol; cc <= lastCol; ++cc) {
                int t = rr * g_tileCols + cc;
                if (t >= g_tileCount) continue;
                int x = PALETTE_PAD + (cc - firstCol) * (PALETTE_TILE + PALETTE_GAP);
                int y = PALETTE_TOP + (rr - firstRow) * (PALETTE_TILE + PALETTE_GAP);
                DrawTile(out, tileDC, t, x, y, PALETTE_TILE, PALETTE_TILE, tileGraphics);
            }
        }
        if (tileGraphics) {
            delete tileGraphics;
            tileGraphics = NULL;
        }
        for (int rr = firstRow; rr <= lastRow; ++rr) {
            for (int cc = firstCol; cc <= lastCol; ++cc) {
                int t = rr * g_tileCols + cc;
                if (t >= g_tileCount) continue;
                int x = PALETTE_PAD + (cc - firstCol) * (PALETTE_TILE + PALETTE_GAP);
                int y = PALETTE_TOP + (rr - firstRow) * (PALETTE_TILE + PALETTE_GAP);
                RECT frame = { x - 2, y - 2, x + PALETTE_TILE + 2, y + PALETTE_TILE + 2 };
                if (t == g_curTile) PixelSelection(out, frame);
                else PixelOutline(out, frame, g_hPenGrid);
                char index[16];
                snprintf(index, sizeof(index), "%d", t);
                RECT id = { x + 2, y + 2, x + 36, y + 16 };
                PixelFill(out, id, COL_BG);
                PixelText(out, index, id, t == g_curTile ? COL_TEXT : COL_MUTED,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
            }
        }
    }
    PixelCanvasFrame(out, width, height);
    BitBlt(target, 0, 0, width, height, out, 0, 0, SRCCOPY);
    DeleteDC(tileDC);
    SelectObject(out, oldBuffer);
    DeleteObject(buffer);
    DeleteDC(out);
}

static LRESULT CALLBACK PaletteProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC target = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        PaintPalette(hwnd, target, max(1, (int)rc.right), max(1, (int)rc.bottom));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        UpdatePaletteScroll(hwnd);
        Repaint(hwnd);
        return 0;
    case WM_CLOSE:
        // Closing the tiles window hides it; View > Tiles Window reopens it.
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_DESTROY:
        if (g_hwndPalette == hwnd) g_hwndPalette = NULL;
        return 0;
    case WM_LBUTTONDOWN: {
        if (!ValidTile(0)) break;
        int visibleCols = 1, visibleRows = 1;
        PaletteMetrics(hwnd, visibleCols, visibleRows);
        (void)visibleCols; (void)visibleRows;
        int mx = GET_X_LPARAM(lParam), my = GET_Y_LPARAM(lParam);
        if (mx < PALETTE_PAD || my < PALETTE_TOP) break;
        int localX = (mx - PALETTE_PAD) % (PALETTE_TILE + PALETTE_GAP);
        int localY = (my - PALETTE_TOP) % (PALETTE_TILE + PALETTE_GAP);
        if (localX >= PALETTE_TILE || localY >= PALETTE_TILE) break;
        int cc = (mx - PALETTE_PAD) / (PALETTE_TILE + PALETTE_GAP) + g_paletteScrollX;
        int rr = (my - PALETTE_TOP) / (PALETTE_TILE + PALETTE_GAP) + g_paletteScroll;
        if (cc < 0 || cc >= g_tileCols || rr < 0 || rr >= g_tileRows) break;
        int t = rr * g_tileCols + cc;
        if (t >= 0 && t < g_tileCount) {
            g_curTile = t;
            SetFocus(hwnd);
            Repaint(hwnd);
            UpdateStatus();
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        g_paletteScroll -= GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        UpdatePaletteScroll(hwnd);
        Repaint(hwnd);
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL: {
        bool horizontal = msg == WM_HSCROLL;
        int bar = horizontal ? SB_HORZ : SB_VERT;
        int visibleCols = 1, visibleRows = 1;
        PaletteMetrics(hwnd, visibleCols, visibleRows);
        int visible = horizontal ? visibleCols : visibleRows;
        int count = horizontal ? max(1, g_tileCols) : g_tileRows;
        int maxScroll = max(0, count - visible);
        SCROLLINFO si;
        memset(&si, 0, sizeof(si));
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, bar, &si);
        int pos = horizontal ? g_paletteScrollX : g_paletteScroll;
        switch (LOWORD(wParam)) {
        case SB_LINEUP: pos -= 1; break;       // line left for horizontal bars
        case SB_LINEDOWN: pos += 1; break;     // line right for horizontal bars
        case SB_PAGEUP: pos -= visible; break;
        case SB_PAGEDOWN: pos += visible; break;
        case SB_TOP: pos = 0; break;           // far left for horizontal bars
        case SB_BOTTOM: pos = maxScroll; break;// far right for horizontal bars
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        pos = max(0, min(pos, maxScroll));
        if (horizontal) g_paletteScrollX = pos;
        else g_paletteScroll = pos;
        UpdatePaletteScroll(hwnd);
        Repaint(hwnd);
        return 0;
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
        SetDlgItemTextA(h, 1003, "COLUMNS // TILES");
        SetDlgItemTextA(h, 1004, "ROWS // TILES");
        const int controls[] = { IDC_COLS, IDC_ROWS, IDOK, IDCANCEL, 1003, 1004, IDC_PRESET_LABEL,
                                 IDC_PRESET_SMALL, IDC_PRESET_MEDIUM, IDC_PRESET_LARGE };
        for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); ++i) {
            HWND control = GetDlgItem(h, controls[i]);
            if (control) {
                SetWindowTheme(control, L"", L"");
                SendMessageA(control, WM_SETFONT, (WPARAM)g_hFontSmall, TRUE);
            }
        }
        return TRUE;
    }
    if (m == WM_ERASEBKGND) {
        HDC hdc = (HDC)wParam;
        RECT rc;
        GetClientRect(h, &rc);
        PixelFill(hdc, rc, COL_PANEL_DARK);
        return 1;
    }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN || m == WM_CTLCOLOREDIT) {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, m == WM_CTLCOLOREDIT ? COL_CYAN : COL_TEXT);
        SetBkColor(hdc, COL_PANEL_DARK);
        return (LRESULT)(m == WM_CTLCOLORBTN ? g_hbrPanel : g_hbrPanelDark);
    }
    if (m == WM_COMMAND) {
        int command = LOWORD(wParam);
        if (command == IDC_PRESET_SMALL || command == IDC_PRESET_MEDIUM || command == IDC_PRESET_LARGE) {
            int c = 160, r = 120;
            if (command == IDC_PRESET_SMALL) { c = 80; r = 60; }
            else if (command == IDC_PRESET_LARGE) { c = 320; r = 240; }
            SetDlgItemInt(h, IDC_COLS, c, FALSE);
            SetDlgItemInt(h, IDC_ROWS, r, FALSE);
            return TRUE;
        }
        if (command == IDOK) {
            int c = GetDlgItemInt(h, IDC_COLS, NULL, FALSE);
            int r = GetDlgItemInt(h, IDC_ROWS, NULL, FALSE);
            if (c < 1 || c > MAX_LEVEL_DIM || r < 1 || r > MAX_LEVEL_DIM) {
                char message[128];
                snprintf(message, sizeof(message), "Columns and rows must be between 1 and %d.", MAX_LEVEL_DIM);
                MessageBoxA(h, message, "MIP Editor", MB_OK | MB_ICONERROR);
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
    int buf[2] = { DEFAULT_COLS, DEFAULT_ROWS };
    if (DialogBoxParamA(g_hinst, MAKEINTRESOURCEA(IDD_NEW), g_hwndMain, NewDlgProc, (LPARAM)buf) == 1) {
        g_cols = buf[0]; g_rows = buf[1];
        AllocLevel();
        g_undo.clear();
        g_scrollX = g_scrollY = 0; g_selW = 0; g_dirty = false; g_levelPath[0] = 0;
        UpdateTitle();
        FitLevelToCanvas();
    }
}

// ----------------------------------------------------------------------------
//  Owner-drawn pixel controls
// ----------------------------------------------------------------------------
static void DrawOwnerItem(DRAWITEMSTRUCT* item) {
    if (!item) return;
    HDC hdc = item->hDC;
    RECT rc = item->rcItem;
    int id = item->itemID;
    bool pressed = (item->itemState & ODS_SELECTED) != 0;
    bool disabled = (item->itemState & ODS_DISABLED) != 0;
    char text[160] = { 0 };
    if (item->hwndItem) GetWindowTextA(item->hwndItem, text, sizeof(text));
    const char* toolLabels[6] = { "PENCIL", "ERASER", "FILL", "PICK", "SELECT", "PASTE" };
    const char* layerLabels[3] = { "BACKGROUND", "MAIN", "FOREGROUND" };
    if (!text[0]) {
        if (id >= IDC_TOOL_BASE + 1 && id <= IDC_TOOL_BASE + 6)
            strcpy(text, toolLabels[id - IDC_TOOL_BASE - 1]);
        else if (id >= IDC_LAYER_BASE + 1 && id <= IDC_LAYER_BASE + 3)
            strcpy(text, layerLabels[id - IDC_LAYER_BASE - 1]);
        else if (id == IDC_LABEL_LAYER) strcpy(text, "LAYER / VISIBILITY");
        else if (id == IDC_LABEL_VIS) strcpy(text, "White = active layer");
        else if (id == IDC_BRAND) strcpy(text, "MIP EDITOR");
    }

    if (id >= IDC_TOOL_BASE + 1 && id <= IDC_TOOL_BASE + 6) {
        int tool = id - IDC_TOOL_BASE - 1;
        bool active = tool == g_tool;
        PixelBox(hdc, rc, active ? COL_TOOL_ACT : COL_TOOL, pressed);
        if (active) PixelFill(hdc, MakeRect(rc.left + 2, rc.top + 2, rc.left + 6, rc.bottom - 2), COL_BG);
        PixelText(hdc, text, rc, disabled ? COL_MUTED : (active ? COL_BG : COL_TEXT),
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFont);
    } else if (id >= IDC_LAYER_BASE + 1 && id <= IDC_LAYER_BASE + 3) {
        int layer = id - IDC_LAYER_BASE - 1;
        bool active = layer == g_activeLayer;
        PixelBox(hdc, rc, active ? COL_TOOL_ACT : COL_TOOL, pressed);
        PixelOutline(hdc, rc, active ? g_hPenDark : g_hPenLight);
        PixelText(hdc, text[0] ? text : layerLabels[layer],
                  MakeRect(rc.left + 10, rc.top + 3, rc.right - 8, rc.top + 23),
                  active ? COL_BG : COL_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFont);
        PixelText(hdc, active ? "ACTIVE" : "SELECT",
                  MakeRect(rc.left + 10, rc.top + 22, rc.right - 8, rc.bottom - 3),
                  active ? COL_BG : COL_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
    } else if (id >= IDC_VIS_BASE + 1 && id <= IDC_VIS_BASE + 3) {
        int layer = id - IDC_VIS_BASE - 1;
        bool visible = g_vis[layer];
        PixelBox(hdc, rc, COL_TOOL, pressed);
        RECT box = MakeRect(rc.left + 8, rc.top + 13, rc.left + 24, rc.top + 29);
        PixelFill(hdc, box, visible ? COL_TEXT : COL_PANEL_DARK);
        PixelOutline(hdc, box, visible ? g_hPenDark : g_hPenLight);
        if (visible) PixelText(hdc, "X", box, COL_BG,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
        PixelText(hdc, visible ? "ON" : "OFF",
                  MakeRect(rc.left + 29, rc.top, rc.right - 3, rc.bottom),
                  visible ? COL_TEXT : COL_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
    } else if (id == IDC_LABEL_LAYER || id == IDC_LABEL_VIS) {
        PixelFill(hdc, rc, COL_PANEL_DARK);
        PixelText(hdc, text, rc, id == IDC_LABEL_LAYER ? COL_TEXT : COL_MUTED,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
    } else if (id == IDC_STATUS) {
        PixelFill(hdc, rc, COL_PANEL_DARK);
        PixelFill(hdc, MakeRect(rc.left, rc.top, rc.right, rc.top + 2), COL_TEXT);
        PixelText(hdc, text, MakeRect(rc.left + 8, rc.top + 3, rc.right - 8, rc.bottom - 2),
                  COL_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
    } else if (id == IDC_BRAND) {
        PixelFill(hdc, rc, COL_BG);
        PixelText(hdc, "MIP EDITOR", MakeRect(rc.left + 4, rc.top + 1, rc.right, rc.top + 17),
                  COL_TEXT, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
        PixelText(hdc, "BLACK WORKSPACE  //  TXT", MakeRect(rc.left + 4, rc.top + 17, rc.right, rc.bottom),
                  COL_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFontSmall);
    } else {
        PixelBox(hdc, rc, COL_TOOL, pressed);
        PixelText(hdc, text, rc, COL_TEXT, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, g_hFont);
    }
    if (item->itemState & ODS_FOCUS) PixelOutline(hdc, rc, g_hPenLight);
}

// ----------------------------------------------------------------------------
//  Main window procedure
// ----------------------------------------------------------------------------
static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        g_hFont = CreateFontA(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, FIXED_PITCH | FF_DONTCARE, "Terminal");
        if (!g_hFont) {
            g_hFont = CreateFontA(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                NONANTIALIASED_QUALITY, FIXED_PITCH | FF_DONTCARE, "Lucida Console");
        }
        if (!g_hFont) g_hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        g_hFontSmall = CreateFontA(10, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            NONANTIALIASED_QUALITY, FIXED_PITCH | FF_DONTCARE, "Terminal");
        if (!g_hFontSmall) g_hFontSmall = g_hFont;

        g_hwndPalette = CreateWindowA("MIPPalette", "Tiles // PNG order",
            WS_OVERLAPPEDWINDOW | WS_HSCROLL | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            CW_USEDEFAULT, CW_USEDEFAULT, 560, 420, NULL, NULL, g_hinst, NULL);
        g_hwndCanvas = CreateWindowA("MIPCanvas", NULL,
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_HSCROLL | WS_VSCROLL | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 100, 100, hwnd, NULL, g_hinst, NULL);
        g_hwndStatus = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE | SS_OWNERDRAW | WS_BORDER,
            0, 0, 100, 26, hwnd, (HMENU)(INT_PTR)IDC_STATUS, g_hinst, NULL);
        SetWindowTheme(g_hwndStatus, L"", L"");
        SetWindowTheme(hwnd, L"", L"");
        SetWindowTheme(g_hwndPalette, L"", L"");
        SetWindowTheme(g_hwndCanvas, L"", L"");
        SendMessageA(g_hwndStatus, WM_SETFONT, (WPARAM)g_hFontSmall, TRUE);

        Layout();
        UpdateStatus();
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        PixelFill(hdc, rc, COL_BG);
        PixelFill(hdc, MakeRect(0, 0, rc.right, 48), COL_PANEL_DARK);
        PixelFill(hdc, MakeRect(0, 46, rc.right, 48), COL_MAGENTA);
        PixelFill(hdc, MakeRect(0, rc.bottom - 26, rc.right, rc.bottom), COL_PANEL_DARK);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_GETMINMAXINFO: {
        MINMAXINFO* limits = (MINMAXINFO*)lParam;
        limits->ptMinTrackSize.x = 900;
        limits->ptMinTrackSize.y = 620;
        return 0;
    }

    case WM_SIZE:
        Layout();
        if (g_fitMode) FitLevelToCanvas();
        else UpdateScrollInfo(g_hwndCanvas);
        Repaint(g_hwndCanvas);
        Repaint(hwnd);
        return 0;

    case WM_DRAWITEM:
        DrawOwnerItem((DRAWITEMSTRUCT*)lParam);
        return TRUE;

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (HIWORD(wParam) == BN_CLICKED || HIWORD(wParam) == 1) {
            if (id >= IDC_TOOL_BASE + 1 && id <= IDC_TOOL_BASE + 6) {
                SelectTool((Tool)(id - IDC_TOOL_BASE - 1));
                return 0;
            }
            if (id >= IDC_LAYER_BASE + 1 && id <= IDC_LAYER_BASE + 3) {
                SelectLayer(id - IDC_LAYER_BASE - 1);
                return 0;
            }
            if (id >= IDC_VIS_BASE + 1 && id <= IDC_VIS_BASE + 3) {
                int l = id - IDC_VIS_BASE - 1;
                g_vis[l] = !g_vis[l];
                RefreshControlVisuals();
                Repaint(g_hwndCanvas);
                return 0;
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
        case ID_EDIT_SELECTALL: g_selX = 0; g_selY = 0; g_selW = g_cols; g_selH = g_rows; InvalidateRect(g_hwndCanvas, NULL, FALSE); break;
        case ID_EDIT_CLEARSEL:  g_selW = 0; g_selH = 0; InvalidateRect(g_hwndCanvas, NULL, FALSE); break;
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
            if (g_hasPart) SelectTool(TOOL_PART);
            else MessageBoxA(hwnd, "No part ready. Copy or Load a part first.", "MIP Editor", MB_OK | MB_ICONINFORMATION);
            break;

        case ID_LAYER_BG:   SelectLayer(L_BG); break;
        case ID_LAYER_MAIN: SelectLayer(L_MAIN); break;
        case ID_LAYER_FG:   SelectLayer(L_FG); break;
        case ID_VIEW_GRID:  g_showGrid = !g_showGrid; Repaint(g_hwndCanvas); break;

        case ID_VIEW_FULL:    ToggleFullscreen(); break;
        case ID_VIEW_ZIN:     ZoomIn(); break;
        case ID_VIEW_ZOUT:    ZoomOut(); break;
        case ID_VIEW_ZRESET:  ResetZoom(); break;
        case ID_VIEW_FIT:     FitLevelToCanvas(); break;
        case ID_VIEW_TILES:   ShowTilesWindow(); break;

        case ID_HELP_ABOUT:
            MessageBoxA(hwnd,
                "MIP EDITOR - black high-contrast workspace.\n\n"
                "Everything saves as plain .txt.\n\n"
                "16x16 tiles  -  tile 0 = background colour.\n"
                "Layers: Background / Main / Foreground (no parallax).\n"
                "Middle-drag the canvas to move the camera.\n"
                "Select a region, save it as a .txt part, reuse it later.\n\n"
                "Shortcuts:  Ctrl+N/O/S/T  Ctrl+Z  F11  Ctrl+G  +/-/0  Ctrl+0=Fit  Esc",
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
            case 'A': g_selX = 0; g_selY = 0; g_selW = g_cols; g_selH = g_rows; InvalidateRect(g_hwndCanvas, NULL, FALSE); return 0;
            case 'G': g_showGrid = !g_showGrid; InvalidateRect(g_hwndCanvas, NULL, FALSE); return 0;
            case '0': FitLevelToCanvas(); return 0;
            }
        }
        switch (wParam) {
        case VK_HOME:
            g_scrollX = g_scrollY = 0;
            UpdateScrollInfo(g_hwndCanvas);
            Repaint(g_hwndCanvas);
            return 0;
        case VK_F11: ToggleFullscreen(); return 0;
        case VK_ESCAPE: g_selW = 0; g_selH = 0; InvalidateRect(g_hwndCanvas, NULL, FALSE); return 0;
        case VK_OEM_PLUS:  ZoomIn(); return 0;
        case VK_OEM_MINUS: ZoomOut(); return 0;
        case '0': ResetZoom(); return 0;
        case '1': SelectLayer(L_BG);   return 0;
        case '2': SelectLayer(L_MAIN); return 0;
        case '3': SelectLayer(L_FG);   return 0;
        case 'B': SelectTool(TOOL_PENCIL); return 0;
        case 'E': SelectTool(TOOL_ERASER); return 0;
        case 'F': SelectTool(TOOL_FILL);   return 0;
        case 'I': SelectTool(TOOL_PICK);   return 0;
        case 'S': SelectTool(TOOL_SELECT); return 0;
        case 'P': if (g_hasPart) SelectTool(TOOL_PART); return 0;
        }
        return 0;
    }

    case WM_CTLCOLORBTN:
    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetTextColor(hdc, g_colText);
        SetBkColor(hdc, COL_PANEL_DARK);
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
        if (g_hwndPalette && IsWindow(g_hwndPalette)) DestroyWindow(g_hwndPalette);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

// ----------------------------------------------------------------------------
//  GDI+ image loader (BMP and PNG, including paletted images)
// ----------------------------------------------------------------------------
static Bitmap* MakeARGBCopy(Bitmap* source) {
    if (!source) return NULL;
    int w = source->GetWidth(), h = source->GetHeight();
    if (w < 1 || h < 1) return NULL;
    Bitmap* copy = new Bitmap(w, h, PixelFormat32bppARGB);
    if (!copy || copy->GetLastStatus() != Ok) {
        delete copy;
        return NULL;
    }
    Graphics* graphics = Graphics::FromImage(copy);
    if (!graphics) {
        delete copy;
        return NULL;
    }
    // SourceCopy is important here: SourceOver onto a new transparent image
    // would lose the source alpha in some GDI+ versions.
    graphics->Clear(Color(0, 0, 0, 0));
    graphics->SetCompositingMode(CompositingModeSourceCopy);
    graphics->SetInterpolationMode(InterpolationModeNearestNeighbor);
    graphics->SetPixelOffsetMode(PixelOffsetModeNone);
    Status status = graphics->DrawImage(source, Rect(0, 0, w, h),
                                        0, 0, w, h, UnitPixel);
    delete graphics;
    if (status != Ok) {
        delete copy;
        return NULL;
    }
    return copy;
}

static bool LoadPNGViaGDI(const char* path) {
    wchar_t wp[MAX_PATH];
    if (!ToWide(path, wp, MAX_PATH)) return false;
    Bitmap* bmp = Bitmap::FromFile(wp);
    if (!bmp || bmp->GetLastStatus() != Ok) {
        if (bmp) delete bmp;
        return false;
    }
    Bitmap* rgba = MakeARGBCopy(bmp);
    if (!rgba) {
        delete bmp;
        return false;
    }
    // Keep both the original image for SourceOver drawing and an ARGB copy
    // for direct pixel sampling in the fractional fit view.  Do not call
    // GetHBITMAP here: it can discard the source alpha channel.
    if (g_srcImage) { delete g_srcImage; g_srcImage = NULL; }
    if (g_srcRGBA) { delete g_srcRGBA; g_srcRGBA = NULL; }
    g_srcImage = bmp;
    g_srcRGBA = rgba;
    return true;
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

    g_hbrBg      = CreateSolidBrush(COL_BG);
    g_hbrPanel   = CreateSolidBrush(COL_PANEL);
    g_hbrPanelDark = CreateSolidBrush(COL_PANEL_DARK);
    g_hbrCanvas  = CreateSolidBrush(COL_CANVAS);
    g_hPenSel    = CreatePen(PS_SOLID, 2, COL_ORANGE);
    g_hPenGrid   = CreatePen(PS_SOLID, 1, COL_GRID);
    g_hPenLight  = CreatePen(PS_SOLID, 1, COL_CYAN);
    g_hPenDark  = CreatePen(PS_SOLID, 1, COL_BG);

    WNDCLASSEXA wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInstance;
    wc.hbrBackground = g_hbrBg;
    wc.lpszClassName = "MIPEditor";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassExA(&wc);

    WNDCLASSEXA wcp;
    memset(&wcp, 0, sizeof(wcp));
    wcp.cbSize = sizeof(wcp);
    wcp.style = CS_DBLCLKS;
    wcp.lpfnWndProc = PaletteProc;
    wcp.hInstance = hInstance;
    wcp.hbrBackground = g_hbrPanel;
    wcp.lpszClassName = "MIPPalette";
    wcp.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassExA(&wcp);

    WNDCLASSEXA wcc;
    memset(&wcc, 0, sizeof(wcc));
    wcc.cbSize = sizeof(wcc);
    wcc.style = CS_DBLCLKS;
    wcc.lpfnWndProc = CanvasProc;
    wcc.hInstance = hInstance;
    wcc.hbrBackground = g_hbrCanvas;
    wcc.lpszClassName = "MIPCanvas";
    wcc.hCursor = LoadCursorA(NULL, IDC_CROSS);
    RegisterClassExA(&wcc);

    g_hinst = hInstance;
    g_hMenu = LoadMenuA(hInstance, MAKEINTRESOURCEA(IDR_MAINMENU));

    g_hwndMain = CreateWindowExA(0, "MIPEditor", "MIP Editor - Untitled",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        CW_USEDEFAULT, CW_USEDEFAULT, 1600, 1000,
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
        { FVIRTKEY | FCONTROL, '0', ID_VIEW_FIT },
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
    FitLevelToCanvas();

    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0)) {
        if (!TranslateAccelerator(g_hwndMain, g_hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    if (g_hAccel) DestroyAcceleratorTable(g_hAccel);

    FreeTiles(); // release GDI+ bitmaps before shutting down GDI+
    if (g_gdiToken) GdiplusShutdown(g_gdiToken);
    return (int)msg.wParam;
}
