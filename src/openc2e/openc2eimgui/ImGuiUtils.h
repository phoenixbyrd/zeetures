#pragma once

#include "common/backend/BackendTexture.h"

#include <imgui.h>
#include <stdint.h>
#include <string>
#include <vector>

static inline ImVec2 operator+(const ImVec2& lhs, const ImVec2& rhs) {
	return ImVec2(lhs.x + rhs.x, lhs.y + rhs.y);
}
static inline ImVec2 operator+(const ImVec2& lhs, double rhs) {
	return ImVec2(lhs.x + rhs, lhs.y + rhs);
}
static inline ImVec2 operator-(const ImVec2& lhs, const ImVec2& rhs) {
	return ImVec2(lhs.x - rhs.x, lhs.y - rhs.y);
}
static inline ImVec2 operator-(const ImVec2& lhs, double rhs) {
	return ImVec2(lhs.x - rhs, lhs.y - rhs);
}
static inline ImVec2 operator*(double lhs, const ImVec2& rhs) {
	return ImVec2(lhs * rhs.x, lhs * rhs.y);
}
static inline ImVec2 operator/(const ImVec2& lhs, double rhs) {
	return ImVec2(lhs.x / rhs, lhs.y / rhs);
}

struct SDL_Window;

namespace ImGuiUtils {

// The window a file dialog belongs to (SDL_Show*FileDialog's window): the
// one with the keyboard, else the game's first window. Without one, Windows
// can open the dialog behind the game (Caitlin, playtesting, 2026-12-14:
// Load from a file "opens behind the game .exe").
SDL_Window* DialogParent();

void Image(Texture texture);

Texture GetTextureFromExeFile(uint32_t resource);
Texture GetTextureFromExeFileWithTransparentTopLeft(uint32_t resource);
std::vector<Texture> LoadImageWithTransparentTopLeft(const std::string& name);

bool BeginWindow(const char* title, bool* is_open, ImGuiWindowFlags flags = ImGuiWindowFlags_None);
// Android (c2-android47): a smaller-than-fullscreen top-level
// window at a fixed place/size (the long-press creature list).
// Registered like a kit, so Back closes it and overlays hide;
// scrollable=false removes the scrollbar entirely when the
// content fits. Pair with ImGui::End().
bool BeginSmallWindow(const char* title, bool* is_open, ImVec2 pos, ImVec2 size, bool scrollable);
// Android (c2-android4): before Begin(title) of a kit window, clamp
// its size/position to the visible display so no panel is cut off
// (the Hatchery filled the phone screen, right detail panel and
// bottom clipped). Content scrolls (window scrollbars), the window
// stays resizable by its corner. No-op off Android.
void ClampKitWindow(const char* title);
// Android (c2-android16): kit windows are fullscreen top-level.
// Before a direct ImGui::Begin(title, &open, flags) for a kit, call
// this and OR the returned flags in; after Begin, call
// KitWindowBegan(). The window fills the display, title bar + X at
// the very top (overlays hide while a kit is open, so nothing covers
// the X), content scrolls both ways. No-op / 0 off Android.
ImGuiWindowFlags FullscreenKitFlags(const char* title);
void KitWindowBegan();
// Android: a kit window begun outside BeginWindow (the C2 kits) joins
// the same stack, so Back closes whichever kit is highest, C2 or not.
void RegisterKitWindow(const char* title, bool* is_open);
// Android: a small floating window (Tip/Update/Clip) joins the
// Back-close stack without hiding the touch overlays the way a
// fullscreen kit does (c2-android72: Back closed the kit under
// the Tip, or quit, instead of closing the Tip)
void RegisterBackWindow(const char* title, bool* is_open);
// Android touch: a canvas whose own drag is the point (the
// Relationships map's pan, the Breed Builder's joint and egg
// canvases) marks its rect every frame it is drawn; a finger drag
// starting there is the canvas's, never a touch-scroll of the kit
// around it (SDLBackend's uiScrollAllowed asks).
void MarkTouchDragCanvas(ImVec2 min, ImVec2 max);
bool TouchDragCanvasAt(float x, float y);
// True while a fullscreen kit was begun this frame (or last frame,
// for controls drawn before the kits).
bool FullscreenKitOpen();
// Android (c2-android60, James: every scrollable area fully
// scrolls independently): cap a fixed-height scroll pane/table
// to the height actually visible below the cursor in its
// fullscreen kit, so the pane's whole viewport (and scrollbar)
// is on screen and it scrolls without the parent kit having to
// move to reveal its clipped bottom. Desktop keeps the desired
// height. reserveBelow leaves room for controls under the pane.
float FitScrollHeight(float desired, float reserveBelow = 0);
// Android Back: close the highest kit window in z-order, C2 kits
// and fullscreen kits together (RegisterKitWindow), return its
// title or "" if none is drawn.
std::string CloseTopmostFullscreenKit();

// ImGui::SameLine, but only where there is room for one more of that width (a
// text; a checkbox, with its box); else it goes on the next line
void SameLineIfRoom(float width, float gap = -1);
float CheckboxWidth(const char* label);

// a place across the game window (the world is never turned round) as the
// windows have it: the same, but from the other side in a right-to-left
// language (ImGui::g_Mirrored)
float WindowX(float x);

// a word cut where a line may break inside it: Chinese, Japanese, and Thai
// have no spaces between words. Any other word is one piece.
std::vector<std::string> BreakableParts(const std::string& word);
// whether a line may break between two texts with no space between them
bool MayBreakBetween(const std::string& before, const std::string& after);

// Kits in their own windows (experimental): with ImGui's multi-viewports on,
// window places are the desktop's, so a place in the game window is offset
// by the game window's corner (0,0 otherwise)
ImVec2 GameWindowPos();
// the next window stays in the game window (the menus and toolbars, the
// status bar, scroll bars and notices): no window of its own, and with
// ImGuiWindowFlags_NoDocking in its flags nothing docks to it
// a tooltip that wraps its words at a comfortable width (about 36 letters'
// widths; owner, 2026-11-27: a long one ran off the side of the screen);
// its own line breaks are kept. Use it in place of ImGui::SetTooltip.
void SetTooltip(const char* fmt, ...) IM_FMTARGS(1);

void KeepInGameWindow();
// Before Begin(name) of a window that sizes itself to what it holds: if it
// hangs off the game window's left edge and its width changed, its right
// edge (the part in view) goes back where it was. Without this, a kit
// dragged mostly past the left edge that narrowed (the Mind Kit's Words
// page when a baby first heard a name) kept its left edge, and ImGui left
// only a sliver of it in view, as if it had closed (Caitlin, 0.63.3).
void KeepRightEdge(const char* name);
// before Begin, for a window that sizes itself: until the player has moved
// it, it is moved left as it needs, so that none of it is past the right edge
// of a small game window (owner, 2026-12-31: the Hatchery's last buttons)
void KeepFirstPlaceInView(const char* name);
// the places saved for windows outside the game window are forgotten: they
// open in the game window, one below another from near its top-left corner
void ForgetOutsidePlaces();
void EndWindow();

void DrawTexture(Texture texture, ImVec2 p, float transparency = 1.0);

// the bold sans loaded at start-up at an exact size (8, 9, 10, 11, 15 or
// 17: the Hatchery's labels, headings and card), or null if there is none
// (none, too, where it lacks a letter of the text: Greek, Russian, Japanese...)
ImFont* NurseryFont(int size, std::string_view text = {});

void DisabledButton(const char* text);
bool ImageButton(Texture texture, bool enabled = true);

class TextureRect {
  public:
	Texture parent;
	int32_t x;
	int32_t y;
	int32_t w;
	int32_t h;
};
// (drawn at size, when given; else at the picture's own)
bool ImageButton(TextureRect texture, bool enabled = true, ImVec2 size = ImVec2(0, 0));
// the picture fitted, at its own shape, into a square button `side` pixels
// tall (as tall as the lists beside it)
bool ImageButtonFit(TextureRect tex, bool enabled, float side);

// A text box of several lines whose lines wrap at the box's width, with a
// scroll bar once they pass its height (ImGui 1.91's InputTextMultiline
// keeps each line on one line: the Owner's Kit's Notes ran out of the box;
// Caitlin, 2026-12-16). Lines break at spaces: a space turned into a line
// break on screen, a space again in `value`; a line break typed is kept. A
// word wider than the box breaks between two letters, with a line break of
// ours that `value` never has (Caitlin, 2026-12-18: a note typed without
// spaces still ran out of the box). At most maxLen bytes. True when `value`
// changed.
bool InputTextWrapped(const char* label, std::string& value, size_t maxLen, const ImVec2& size);

} // namespace ImGuiUtils
