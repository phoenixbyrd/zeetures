/*
 *  SDLBackend.cpp
 *  openc2e
 *
 *  Created by Alyssa Milburn on Sun Oct 24 2004.
 *  Copyright (c) 2004 Alyssa Milburn. All rights reserved.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Lesser General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Lesser General Public License for more details.
 *
 */

#include "SDLBackend.h"
#include "TouchControls.h" // isEyeViewWindowName (c2-android54)
#include "TouchTranslator.h"
#include "ZLog.h"
#include "SDLViewports.h"
#include "common/devenv.h"

#include "common/UiPinch.h"
#include "common/UiPointer.h"
#include "openc2e_icon.h"
#include <cstdio>
#include <cstdlib>

#include "common/Exception.h"
#include "common/NumericCast.h"
#include "common/backend/Keycodes.h"
#include "common/creaturesImage.h"
#include "openc2e/Engine.h"
#include "openc2e/ExodusSave.h" // Android quit icon/dialog (android9)
#include "openc2e/PathResolver.h"
#include "openc2e/PointerAgent.h" // hand carrying, for long-hold grab (android17)
#include "openc2e/Camera.h" // virtual-mouse Hand sync (c2-android42)
#include "openc2e/MetaRoom.h"
#include "openc2e/openc2eimgui/C2Kits.h"
#include "openc2e/openc2eimgui/C2EyeView.h" // Android Back closes Eye View before quit
#include "openc2e/openc2eimgui/ImGuiUtils.h" // Android Back closes topmost kit (c2-android7)
#include "openc2e/World.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <array>
#include <cfloat>
#include <cassert>
#include <deque>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h>
#include <map>
#include <memory>
#include <vector>

static void uploadImGuiFontTexture();

Backend* SDLBackend::get_instance() {
	static SDLBackend s_sdl_backend;
	return &s_sdl_backend;
}

SDLBackend::SDLBackend()
	: mainrendertarget(std::make_shared<SDLRenderTarget>(this)) {
	mainrendertarget->texture = nullptr;
}

static void ImGuiInit(SDL_Window* window, SDL_Renderer* renderer) {
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
	io.IniFilename = nullptr; // don't save settings

	if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
		throw Exception("Couldn't initialize ImGui SDL3");
	}
	if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
		throw Exception("Couldn't initialize ImGui SDLRenderer");
	}
	SDLViewports::init(renderer);
	// (kits in their own windows: a window dragged out of the game window
	// becomes one only past the game window's edge, not while it still
	// overlaps; it keeps the system's title bar off, ImGui drawing its own;
	// and it is a utility window: no taskbar entry, and no opening animation
	// (GNOME zoomed each one in as it crossed the edge))
	io.ConfigViewportsNoAutoMerge = false;
	io.ConfigViewportsNoDecoration = true;
	io.ConfigViewportsNoTaskBarIcon = true;
#ifdef __APPLE__
	// (macOS: not child windows of the game window. With "Displays have
	// separate Spaces" (the default), macOS shows a child window only on its
	// parent's display, so a kit dragged to another monitor vanished (owner's
	// Mac test, 2026-11-24). They are floating palettes instead: see
	// ImGui_ImplSDL3_Openc2eMacPalette in imgui_impl_sdl3.cpp.)
	io.ConfigViewportsNoDefaultParent = true;
#endif

	io.Fonts->Flags |= ImFontAtlasFlags_NoBakedLines;
#ifdef __ANDROID__
	// Android-centric shell (c2-android7): touch-sized targets,
	// forgiving hit boxes, rounded Material-ish corners. The game
	// identity (Albia, kits, menu names) is unchanged; only the
	// interaction geometry is phone-first.
	{
		ImGuiStyle& st = ImGui::GetStyle();
		st.TouchExtraPadding = ImVec2(4, 4);
		st.FramePadding = ImVec2(6, 4);
		st.ItemSpacing = ImVec2(8, 5);
		st.WindowPadding = ImVec2(10, 8);
		st.ScrollbarSize = 28; // finger-sized (c2-android17: 16 was ~3mm at the screen edge, James's taps landed left of it)
		st.GrabMinSize = 16;
		st.WindowRounding = 10;
		st.ChildRounding = 8;
		st.FrameRounding = 6;
		st.PopupRounding = 8;
		st.ScrollbarRounding = 8;
		st.GrabRounding = 6;
		st.TabRounding = 6;
		io.ConfigWindowsResizeFromEdges = true; // drag any edge/corner by touch
	}
#endif

	// the default font first (Fonts[0], used everywhere), then a bold sans
	// at a few exact sizes for the Hatchery's shelf labels, headings and card
	// (named "nursery N"; ImGuiUtils::NurseryFont finds them). From the
	// system's fonts when one is there; otherwise the default stands in.
	io.Fonts->AddFontDefault();
	{
		static const char* candidates[] = {
			"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
			"/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
			"/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
			"/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
			"/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
			"/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf",
			"C:\\Windows\\Fonts\\arialbd.ttf",
			"/System/Library/Fonts/Supplemental/Arial Bold.ttf",
		};
		for (const char* path : candidates) {
			if (!std::filesystem::exists(path))
				continue;
			for (int size : {8, 9, 10, 11, 15, 17}) {
				ImFontConfig cfg;
				// drawn at its own size through a nearest-filtered texture:
				// no oversampling, glyphs on whole pixels
				cfg.OversampleH = cfg.OversampleV = 1;
				cfg.PixelSnapH = true;
				snprintf(cfg.Name, sizeof(cfg.Name), "nursery %d", size);
				io.Fonts->AddFontFromFileTTF(path, (float)size, &cfg);
			}
			break;
		}
	}

	uploadImGuiFontTexture();
}

// Where the window opens (owner, 2026-11-10: on the monitor it was last on).
// window-monitor.txt, beside the settings (OPENC2E_WINDOW_MEMORY names
// another file), holds a point inside the monitor the window was last on; it
// is written when the window moves to another monitor and at shutdown, and
// read at start: when that point is on a monitor that is connected now, the
// window opens there. Otherwise OPENC2E_WINDOW_POS="x,y" (desktop
// coordinates), otherwise the window system decides. Until 2026-12-24 there
// was no file without the variable, which only the owner's launcher sets, so
// every other player's window opened on the main monitor (Bunni).
// Not where it could do no good, or harm: Wayland neither lets a program
// place its window nor says where it is, and a test's off-screen window has
// no monitor.
static std::filesystem::path windowMemoryFile() {
	if (const char* file = getenv("OPENC2E_WINDOW_MEMORY"))
		return file;
	const char* driver = SDL_GetCurrentVideoDriver();
	if (!driver)
		return {};
	const std::string d = driver;
	if (d == "wayland" || d == "offscreen" || d == "dummy")
		return {};
	try {
		return storageBaseDirectory() / "window-monitor.txt";
	} catch (std::exception&) {
		return {};
	}
}

static void rememberWindowDisplay(SDL_Window* window) {
	const std::filesystem::path file = window ? windowMemoryFile() : std::filesystem::path();
	if (file.empty())
		return;
	SDL_DisplayID display = SDL_GetDisplayForWindow(window);
	SDL_Rect bounds;
	if (!display || !SDL_GetDisplayBounds(display, &bounds))
		return;
	if (std::ofstream f(file); f)
		f << bounds.x + bounds.w / 4 << "," << bounds.y + bounds.h / 4 << "\n";
}

static bool rememberedWindowPos(int& wx, int& wy) {
	const std::filesystem::path file = windowMemoryFile();
	if (file.empty())
		return false;
	std::ifstream f(file);
	char comma = 0;
	if (!(f >> wx >> comma >> wy) || comma != ',')
		return false;
	// is that monitor connected now? (SDL_GetDisplayForPoint gives the nearest
	// one when none holds the point, which would open the window out of sight)
	const SDL_Point p{wx, wy};
	SDL_Rect bounds;
	const SDL_DisplayID display = SDL_GetDisplayForPoint(&p);
	return display && SDL_GetDisplayBounds(display, &bounds) && SDL_PointInRect(&p, &bounds);
}

// the program's own windows' font, as a picture (fix for imgui#4768); again
// whenever it gains letters (g_beforeUiFrame)
static void uploadImGuiFontTexture() {
	ImGuiIO& io = ImGui::GetIO();
	ImGui_ImplSDLRenderer3_DestroyFontsTexture();
	auto* bd = ImGui_ImplSDLRenderer3_GetBackendData();
	unsigned char* pixels;
	int width, height;
	io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
	bd->FontTexture = SDL_CreateTexture(bd->Renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, width, height);
	if (bd->FontTexture == nullptr) {
		throw Exception("Couldn't create ImGui font texture");
	}
	SDL_UpdateTexture(bd->FontTexture, nullptr, pixels, 4 * width);
	SDL_SetTextureBlendMode(bd->FontTexture, SDL_BLENDMODE_BLEND);
	SDL_SetTextureScaleMode(bd->FontTexture, SDL_SCALEMODE_NEAREST);
	io.Fonts->SetTexID((ImTextureID)(intptr_t)bd->FontTexture);
}

// Kits in their own windows: a window whose title bar is on no connected
// monitor (its monitor unplugged, or a place remembered from a two-monitor
// desk) comes back into the game window, one below another from near its
// top-left corner (owner, 2026-11-24). Between frames.
static void bringLostWindowsHome() {
	ImGuiContext& g = *ImGui::GetCurrentContext();
	const ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
	if (!(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) || pio.Monitors.Size == 0)
		return;
	ImGuiViewport* main = ImGui::GetMainViewport();
	float next = 120;
	for (int i = 1; i < g.Viewports.Size; i++) {
		ImGuiWindow* w = g.Viewports[i]->Window;
		if (!w || (w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)))
			continue;
		// (not before it has a size: a window sizing itself to its contents
		// is 0 wide on its first frame, and was taken for one off every monitor)
		if (w->Hidden || w->Size.x < 48 || w->Size.y < 8)
			continue;
		const float x0 = w->Pos.x, x1 = w->Pos.x + w->Size.x, y0 = w->Pos.y, y1 = w->Pos.y + std::min(w->Size.y, 24.0f);
		bool seen = false;
		for (const ImGuiPlatformMonitor& m : pio.Monitors) {
			float ox = std::min(x1, m.MainPos.x + m.MainSize.x) - std::max(x0, m.MainPos.x);
			float oy = std::min(y1, m.MainPos.y + m.MainSize.y) - std::max(y0, m.MainPos.y);
			if (ox >= 48 && oy >= 8)
				seen = true;
		}
		if (seen)
			continue;
		ImGui::SetWindowPos(w, ImVec2(main->Pos.x + 120, main->Pos.y + next));
		next = std::min(next + 40, main->Size.y * 0.5f);
		fmt::print("* Kit windows: {} was on no monitor; brought into the game window\n", w->Name);
	}
}

// Sets ImGui's flags to match SDLBackend::ui_windows, between frames.
// Turned off, every window left outside comes back into the game window.
static void applyUiWindows(SDLBackend& b) {
	const bool wanted = b.ui_windows && !ImGui::g_Mirrored; // (windows turned round, imgui.h, have the game window's sides only)
	if (b.ui_windows_applied == wanted && ImGui::GetFrameCount() > 0)
		return;
	ImGuiIO& io = ImGui::GetIO();
	// (no docking: kits tabbed or tiled together lost their sizes and soon
	// made a muddle; owner, 2026-11-23)
	if (wanted) {
		if (io.BackendFlags & ImGuiBackendFlags_PlatformHasViewports)
			io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
	} else if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
		ImGuiContext& g = *ImGui::GetCurrentContext();
		{
			// from the desktop's coordinates to the game window's: windows in
			// the game window keep their places in it, the others come in
			// near its top-left corner, one below another
			ImGuiViewport* main = ImGui::GetMainViewport();
			float next = 120;
			for (ImGuiWindow* w : g.Windows) {
				if (w->ParentWindow || (w->Flags & ImGuiWindowFlags_ChildWindow))
					continue;
				if (w->Viewport == main || !w->Viewport) {
					ImGui::SetWindowPos(w, ImVec2(w->Pos.x - main->Pos.x, w->Pos.y - main->Pos.y));
				} else {
					ImGui::SetWindowPos(w, ImVec2(120, next));
					next = std::min(next + 40, main->Size.y * 0.5f);
				}
			}
			// (only the kits' windows: ImGui::DestroyPlatformWindows() would
			// also take the game window's handle from its viewport, after
			// which ImGui ignored the game window's pointer and keys)
			for (int i = 1; i < g.Viewports.Size; i++)
				ImGui::DestroyPlatformWindow(g.Viewports[i]);
		}
		io.ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;
	}
	b.ui_windows_applied = wanted;
}

void SDLBackend::init(const std::string& name, int32_t width, int32_t height) {
	// Kits in their own windows: Wayland lets no program place its own
	// windows or read where the pointer is outside them, which Dear ImGui's
	// windows need (imgui_impl_sdl3 offers them only on x11, Windows and
	// macOS). Under a Wayland session with XWayland, run as an X11 program
	// instead. OPENC2E_KIT_WINDOWS_WAYLAND=1 stays on Wayland (to compare).
#if defined(__linux__) || defined(__FreeBSD__)
	if (ui_windows && getenv("WAYLAND_DISPLAY") && getenv("DISPLAY") && !getenv("SDL_VIDEO_DRIVER") && !getenv("OPENC2E_KIT_WINDOWS_WAYLAND")) {
		SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
		fmt::print("* Kits in their own windows: running through XWayland\n");
	}
#endif
#ifdef __ANDROID__
	// touch is translated by hand (pollEvent), not synthesized into mouse
	// clicks; the on-screen keyboard stays down until a text box
	// asks for it (Android raises it by itself), though text input
	// itself stays on for
	// a physical keyboard and for speaking to the creatures
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
	SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
	// touch warps the SDL mouse to the finger (pollEvent); two warps to
	// the window centre with the cursor hidden would otherwise switch
	// SDL into warp-emulation relative mouse mode and break the hand
	SDL_SetHint(SDL_HINT_MOUSE_EMULATE_WARP_WITH_RELATIVE, "0");
	SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
	// the back button comes to us as a key (pollEvent turns it into a
	// quit request through the same gate as every other quit), instead
	// of Android finishing the activity with no warning (android9)
	SDL_SetHint("SDL_ANDROID_TRAP_BACK_BUTTON", "1");
#endif
	if (!SDL_Init(SDL_INIT_VIDEO)) {
		throw Exception(std::string("SDL error during initialization: ") + SDL_GetError());
	}

	window = SDL_CreateWindow(name.c_str(),
		width, height,
		SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN
#ifdef __ANDROID__
			| SDL_WINDOW_FULLSCREEN
#endif
	);
	if (!window) {
		throw Exception(std::string("SDL error creating window: ") + SDL_GetError());
	}
	// OPENC2E_WINDOW_POS="x,y" places the window's top-left corner there
	// (desktop coordinates, so it can pick a monitor); otherwise the window
	// system decides
	int wx = 0, wy = 0;
	bool placed = rememberedWindowPos(wx, wy);
	if (!placed)
		if (const char* pos = getenv("OPENC2E_WINDOW_POS"); pos && sscanf(pos, "%d,%d", &wx, &wy) == 2)
			placed = true;
	if (placed)
		SDL_SetWindowPosition(window, wx, wy);
	// the window icon: openc2e's winged egg
	if (SDL_Surface* icon = SDL_CreateSurfaceFrom(openc2e_icon_size, openc2e_icon_size, SDL_PIXELFORMAT_RGBA32,
			(void*)openc2e_icon_rgba, openc2e_icon_size * 4)) {
		SDL_SetWindowIcon(window, icon);
		SDL_DestroySurface(icon);
	}
	// start maximized, on whichever monitor the window opened on; it is
	// created hidden so that the position above is where it first appears
	// (a window placed after it is shown stays where the window manager put it)
	// (developer aid: OPENC2E_HIDDEN_WINDOW=1 never shows it, for test runs on
	// a computer someone is using, where SDL's offscreen driver has no Metal
	// or Direct3D)
	static const bool hidden = devenv("OPENC2E_HIDDEN_WINDOW") != nullptr;
	if (!hidden)
		SDL_ShowWindow(window);
	if (placed && !hidden) {
		// the window manager may place a new window itself as it maps it:
		// move it again once shown, and wait for that before maximizing
		SDL_SetWindowPosition(window, wx, wy);
		SDL_SyncWindow(window);
	}
	if (!hidden)
		SDL_MaximizeWindow(window);

	// (developer aid: OPENC2E_RENDERER=NAME picks one, to compare their speed)
	if (const char* which = devenv("OPENC2E_RENDERER"))
		renderer = SDL_CreateRenderer(window, which);
	else if (effects_asked) {
		// Without a screen (tests), only when asked: NVIDIA's driver crashes
		// there, and simulations have no use for them. Pictures taken on such
		// a computer also need VK_DRIVER_FILES=.../lvp_icd.json.
		const char* driver = SDL_GetCurrentVideoDriver();
		if (driver && std::string(driver) == "offscreen" && !devenv("OPENC2E_OFFSCREEN_EFFECTS"))
			fmt::print("* Picture effects: left out, as there is no screen\n");
		else
			renderer = createEffectsRenderer();
	}
	if (!renderer)
		renderer = SDL_CreateRenderer(window, nullptr);
	if (!renderer) {
		throw Exception(std::string("SDL error creating renderer: ") + SDL_GetError());
	}

	SDL_PropertiesID props = SDL_GetRendererProperties(renderer);
	fmt::print("* SDL Renderer: name={} max_texture_size={}x{} preferred_format={}\n",
		SDL_GetStringProperty(props, SDL_PROP_RENDERER_NAME_STRING, "unknown"),
		SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, -1),
		SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, -1),
		SDL_GetPixelFormatName(((const SDL_PixelFormat*)SDL_GetPointerProperty(props, SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr))[0]));

	SDL_HideCursor();
	SDL_StartTextInput(window);

	ImGuiInit(window, renderer);
	applyUiWindows(*this);
}

void SDLBackend::shutdown() {
	rememberWindowDisplay(window);
	// the windows' places saved as they are at the end (ImGui saves them
	// every few seconds; without this the last save could be one made in
	// the middle of a drag)
	if (ImGui::GetCurrentContext() && ImGui::GetIO().IniFilename)
		ImGui::SaveIniSettingsToDisk(ImGui::GetIO().IniFilename);
	if (ImGui::GetCurrentContext())
		SDLViewports::shutdown();
	effects = nullptr;
	SDL_Quit();
}

bool SDLBackend::uiWindowsActive() {
	return ImGui::GetCurrentContext() && (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) &&
		   (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_PlatformHasViewports);
}

void SDLBackend::setUiWindows(bool on) {
	ui_windows = on; // (taken up at the next frame's start; before init, by init)
}

// The system's pointer shows over the interface, and is hidden over the
// world, where the game draws its hand. With kits in their own windows it
// also shows whenever the pointer is in a window other than the game's
// (there is no hand there). Decided at every event and again every frame:
// decided at events alone, a pointer that crossed into a kit's window before
// ImGui noticed stayed hidden there until it moved again.
static void syncSystemPointer(SDL_Window* gameWindow) {
	auto& io = ImGui::GetIO();
	static bool shownPrev = false;
	SDL_Window* under = SDL_GetMouseFocus();
	// (over a window with a button held that was pressed over the world,
	// too: the hand is not drawn there either; UiPointer.h)
	bool shown = io.WantCaptureMouse || io.WantCaptureKeyboard || UiPointer::overInterface() || (under && under != gameWindow);
	if (shown != shownPrev) {
		if (shown) {
			io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
			SDL_ShowCursor();
		} else {
			io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
			SDL_HideCursor();
		}
		shownPrev = shown;
	}
}

static bool ImGuiConsumeEvent(const SDL_Event& event, SDL_Window* gameWindow) {
	// (developer aid: OPENC2E_WATCH_KIT_WINDOWS=1 also prints what the
	// window system does to the kits' own windows and the game window:
	// shown, hidden, moved, resized, focus, close asked)
	static const bool watchWindows = devenv("OPENC2E_WATCH_KIT_WINDOWS") != nullptr;
	if (watchWindows && event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST && event.type != SDL_EVENT_WINDOW_EXPOSED &&
		event.type != SDL_EVENT_WINDOW_MOUSE_ENTER && event.type != SDL_EVENT_WINDOW_MOUSE_LEAVE) {
		SDL_Window* w = SDL_GetWindowFromID(event.window.windowID);
		const char* what = event.type == SDL_EVENT_WINDOW_SHOWN ? "shown" : event.type == SDL_EVENT_WINDOW_HIDDEN ? "hidden" : event.type == SDL_EVENT_WINDOW_MOVED ? "moved" : event.type == SDL_EVENT_WINDOW_RESIZED ? "resized" : event.type == SDL_EVENT_WINDOW_FOCUS_GAINED ? "focus gained" : event.type == SDL_EVENT_WINDOW_FOCUS_LOST ? "focus lost" : event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ? "CLOSE ASKED" : event.type == SDL_EVENT_WINDOW_MINIMIZED ? "minimized" : event.type == SDL_EVENT_WINDOW_RESTORED ? "restored" : event.type == SDL_EVENT_WINDOW_OCCLUDED ? "occluded" : nullptr;
		if (what)
			fmt::print("* KIT WINDOWS t{}: {} window {}: {} {},{}\n", SDL_GetTicks(), w == gameWindow ? "game" : "kit", event.window.windowID, what, event.window.data1, event.window.data2);
	}
	ImGui_ImplSDL3_ProcessEvent(&event);

	auto& io = ImGui::GetIO();

	// developer aid: OPENC2E_WATCH_PINCH=1 prints each touchpad pinch event
	// as it arrives, and whether the interface takes it
	static const bool watchPinch = devenv("OPENC2E_WATCH_PINCH") != nullptr;
	if (watchPinch && (event.type == SDL_EVENT_PINCH_BEGIN || event.type == SDL_EVENT_PINCH_UPDATE || event.type == SDL_EVENT_PINCH_END))
		fmt::print("* WATCH PINCH {} scale {:.4f} window {} interface {}\n",
			event.type == SDL_EVENT_PINCH_BEGIN ? "begin" : event.type == SDL_EVENT_PINCH_UPDATE ? "update" : "end",
			event.pinch.scale, event.pinch.windowID, io.WantCaptureMouse ? "takes it" : "no");

	syncSystemPointer(gameWindow);

	if (io.WantCaptureMouse && (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP || event.type == SDL_EVENT_MOUSE_WHEEL ||
								   event.type == SDL_EVENT_PINCH_BEGIN || event.type == SDL_EVENT_PINCH_UPDATE || event.type == SDL_EVENT_PINCH_END)) {
		// a pinch over the interface is the interface's (UiPinch.h);
		// on Android pinch does nothing at all (c2-android13)
#ifndef __ANDROID__
		if (event.type == SDL_EVENT_PINCH_UPDATE) {
			// only the Brain Viewer / Relationships canvases
			// consume a pinch; anywhere else it must not sit
			// pending and jump one of them when opened later
			ImGuiWindow* hov = ImGui::GetCurrentContext()->HoveredWindow;
			if (hov && UiPinch::GestureWindowAllowed(hov->Name))
				UiPinch::Add(event.pinch.scale);
			else
				UiPinch::Clear();
		}
#endif
		return true;
	}
	if (io.WantCaptureKeyboard && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP || event.type == SDL_EVENT_TEXT_INPUT)) {
#ifdef __ANDROID__
		// Back is the pollEvent handler's (dismiss keyboard /
		// close kit / quit): consuming it here made Back dead
		// exactly while typing (c2-android72 audit)
		if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
			event.key.scancode == SDL_SCANCODE_AC_BACK)
			return false;
#endif
		return true;
	}

	return false;
}

#ifdef __ANDROID__
// Android touch (port): SDL's touch-to-mouse synthesis is off (init), and
// finger events are translated by TouchTranslator instead, so the hand's
// clicks mean what a finger means and land with a mouse's timing. A touch
// that starts on the interface (a kit, the toolbar, a menu: any ImGui
// window under the finger) is the interface's: it is fed to ImGui as a
// mouse press and never reaches the world. Touch has no hover, so the
// interface test is the windows' own rectangles, not WantCaptureMouse
// (which still holds last frame's pointer place).
namespace {
TouchTranslator g_touch;
SDL_Window* g_touch_window = nullptr;
DoubleTapDelivery g_double_tap; // c2-android3: see TouchTranslator.h
std::string g_touch_window_name; // interface window last routed to
std::string g_touch_window_rect; // its rect, for the tap log

// the interface under this point? (see above; child windows ride on
// their parent's rectangle, and no-input windows are decoration.
// WasActive, not Active: Active is reset in NewFrame and touch is
// polled before any Begin that frame, so it is false for every window
// at touch time -- routing on it sent kit touches to
// the world. See TouchTranslator.h.)
// Right-to-left languages (upstream v0.111, Arabic/Hebrew):
// ImGui's finished picture is mirrored and the desktop mouse
// comes in flipped (imgui_impl_sdl3), but Android finger touch
// bypasses that backend -- without flipping here, taps land on
// the mirror-image control (c2-android72 audit). World touch
// is not mirrored and never passes through this.
float touchUiX(float x) {
	if (!ImGui::g_Mirrored || !ImGui::GetCurrentContext())
		return x;
	return ImGui::GetIO().DisplaySize.x - 1.0f - x;
}

bool touchOverInterface(float x, float y) {
	x = touchUiX(x);
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g)
		return false;
	std::vector<TouchWindowRect> rects;
	for (ImGuiWindow* w : g->Windows)
		// NoMouseInputs alone, NOT the composite NoInputs: menu
		// popups carry NoNavFocus (part of NoInputs) and testing
		// the composite routed File > Exit taps to the world
		// (c2-android7)
		rects.push_back({w->Pos.x, w->Pos.y, w->Size.x, w->Size.y, w->WasActive, w->Hidden,
			(bool)(w->Flags & ImGuiWindowFlags_NoMouseInputs), (bool)(w->Flags & ImGuiWindowFlags_ChildWindow),
			w->Viewport == ImGui::GetMainViewport(), w->Name ? w->Name : "",
			(bool)(w->Flags & ImGuiWindowFlags_Popup), (bool)(w->Flags & ImGuiWindowFlags_Tooltip)});
	int which = -1;
	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const bool over = touchOverAnyWindow(rects, x, y, display.x, display.y, &which);
	g_touch_window_name = over && which >= 0 ? g->Windows[which]->Name : "";
	if (over && which >= 0) {
		char buf[96];
		snprintf(buf, sizeof(buf), "%.0f,%.0f %.0fx%.0f", rects[which].x,
			rects[which].y, rects[which].w, rects[which].h);
		g_touch_window_rect = buf;
	} else
		g_touch_window_rect.clear();
	return over;
}

// Feed ImGui a synthetic mouse event at this place (render
// coordinates, the space ImGui is laid out in). Directly through
// io, not as a fake SDL event (c2-android3): the SDL backend path
// set MouseButtonsDown for a button the system mouse never held,
// so its global-state check queued a release of its own, and
// ImGui's input trickling (a touchscreen button after a pos event
// waits a frame) spread one tap over ~5 frames -- on a busy frame
// rate the second tap's click landed outside ImGui's double-click
// window and kits never saw a double click, though the translator
// detected every double tap (James's log: 27 detections, no
// action). Position is set outright (motion coalesces to the
// latest finger place, as a finger has no hover trail to replay);
// only button changes queue, one frame each.
float g_touch_down_x = 0, g_touch_down_y = 0; // finger-down place (scrollbar/long-press checks)

// Independent nested scrolling (c2-android60, tightened
// c2-android64, James: "All scrollable areas everywhere must
// scroll independently of the parent window"). A scroll drag
// has exactly one owner for the whole drag: the innermost
// scrollable area under the finger where the drag started
// (independentScrollOwner, TouchControls.h). Crossing into a
// neighbouring pane must not hand the drag to that pane, and
// reaching the owner's limit discards the leftover delta --
// it never chains to the parent or any ancestor. The parent
// scrolls only when the drag starts on it or on a child with
// no scroll range of its own. Ancestors are captured by
// window ID at the scroll decision only to pick that owner;
// the owner ID is then fixed, so a window closing mid-drag
// cannot dangle or hand the drag upward.
std::vector<ImGuiID> g_touch_scroll_chain; // innermost first, for owner pick
ImGuiID g_touch_scroll_owner_id = 0; // the one window this drag may scroll
std::string g_touch_scroll_owner; // owner window name, for log
std::string g_touch_scroll_root; // its root window name
bool g_touch_scroll_popup = false; // owner chain ends at a popup (combo/menu/dialog)

ImGuiWindow* touchWindowAtPoint(float x, float y) {
	x = touchUiX(x);
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g)
		return nullptr;
	auto indexOf = [&](ImGuiWindow* w) {
		for (int i = 0; i < g->Windows.Size; i++)
			if (g->Windows[i] == w)
				return i;
		return -1;
	};
	ImGuiWindow* best = nullptr;
	int bestRoot = -1, bestDepth = -1, bestIndex = -1;
	for (int i = 0; i < g->Windows.Size; i++) {
		ImGuiWindow* w = g->Windows[i];
		if (!w->WasActive || w->Hidden || !w->Name ||
			w->Viewport != ImGui::GetMainViewport() ||
			(w->Flags & (ImGuiWindowFlags_NoMouseInputs | ImGuiWindowFlags_Tooltip)))
			continue;
		if (x < w->Pos.x || x >= w->Pos.x + w->Size.x ||
			y < w->Pos.y || y >= w->Pos.y + w->Size.y ||
			x < w->ClipRect.Min.x || x >= w->ClipRect.Max.x ||
			y < w->ClipRect.Min.y || y >= w->ClipRect.Max.y)
			continue;
		int depth = 0;
		ImGuiWindow* root = w;
		while (root->ParentWindow) {
			root = root->ParentWindow;
			depth++;
		}
		const int rootIndex = indexOf(root);
		// Topmost root wins (an overlay over a kit); within that
		// root the deepest child pane/list/table wins.
		if (rootIndex > bestRoot ||
			(rootIndex == bestRoot && depth > bestDepth) ||
			(rootIndex == bestRoot && depth == bestDepth && i > bestIndex)) {
			best = w;
			bestRoot = rootIndex;
			bestDepth = depth;
			bestIndex = i;
		}
	}
	return best ? best : g->HoveredWindow;
}

bool touchCaptureScrollChain(float x, float y) {
	g_touch_scroll_chain.clear();
	g_touch_scroll_owner_id = 0;
	g_touch_scroll_owner.clear();
	g_touch_scroll_root.clear();
	g_touch_scroll_popup = false;
	ImGuiWindow* innermost = touchWindowAtPoint(x, y);
	if (!innermost)
		return false;
	std::vector<ImGuiWindow*> chain;
	for (ImGuiWindow* w = innermost; w; w = w->ParentWindow) {
		chain.push_back(w);
		g_touch_scroll_chain.push_back(w->ID);
		g_touch_scroll_root = w->Name ? w->Name : "";
		if (w->Flags & ImGuiWindowFlags_Popup) {
			g_touch_scroll_popup = true;
			break; // never look past a popup to the kit behind it
		}
	}
	std::vector<ScrollPaneRange> ranges;
	for (ImGuiWindow* w : chain)
		ranges.push_back({w->ScrollMax.x, w->ScrollMax.y,
			!(w->Flags & ImGuiWindowFlags_NoScrollWithMouse)});
	const int ownerAt = independentScrollOwner(ranges.data(), (int)ranges.size());
	if (ownerAt >= 0) {
		g_touch_scroll_owner_id = chain[ownerAt]->ID;
		g_touch_scroll_owner = chain[ownerAt]->Name ? chain[ownerAt]->Name : "";
	}
	return true;
}

bool touchScrollChainHasRange(bool vertical) {
	if (!ImGui::GetCurrentContext() || !g_touch_scroll_owner_id)
		return false;
	ImGuiWindow* w = ImGui::FindWindowByID(g_touch_scroll_owner_id);
	return w && (vertical ? w->ScrollMax.y : w->ScrollMax.x) > 0;
}

// Is this point on a scrollbar (right or bottom strip) of the
// window under it or one of its ancestors? Those keep ImGui's
// native thumb/track handling and must not become a content
// scroll-drag or a long-press right click (a still hold on the
// thumb sent left-up and cancelled the drag).
bool touchOnScrollbar(float x, float y) {
	const float sb = ImGui::GetStyle().ScrollbarSize + 4; // forgiving
	const float ux = touchUiX(x); // logical x (mirrored in RTL; c2-android74)
	for (ImGuiWindow* w = touchWindowAtPoint(x, y); w; w = w->ParentWindow) {
		if ((w->ScrollMax.y > 0 && ux >= w->Pos.x + w->Size.x - sb && y >= w->Pos.y && y <= w->Pos.y + w->Size.y) ||
			(w->ScrollMax.x > 0 && y >= w->Pos.y + w->Size.y - sb && ux >= w->Pos.x && ux <= w->Pos.x + w->Size.x))
			return true;
		if (w->Flags & ImGuiWindowFlags_Popup)
			break;
	}
	return false;
}

// Cancelled left release (TouchTranslator::cancelUiLeft): the
// release is queued behind a parked, offscreen MousePos so the
// widget under the finger cannot activate on it. Position is
// normally set outright (see above), which would let the next
// finger motion put MousePos back on the widget before ImGui
// processes the queued release -- so while a parked release is
// still queued/unprocessed, motion does not move MousePos, and
// any real button press queues its position behind the release
// in order. The latch clears once the release has processed.
bool g_touch_mouse_parked = false;
void touchParkClearIfReleased() {
	if (!g_touch_mouse_parked || !ImGui::GetCurrentContext())
		return;
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (ImGui::GetIO().MouseDown[ImGuiMouseButton_Left])
		return;
	for (const ImGuiInputEvent& e : g->InputEventsQueue)
		if (e.Type == ImGuiInputEventType_MouseButton &&
			e.MouseButton.Button == ImGuiMouseButton_Left)
			return; // release still queued
	g_touch_mouse_parked = false;
}

void touchToImGui(int what, float x, float y, float xrel, float yrel, int /*clicks*/) {
	if (!ImGui::GetCurrentContext())
		return;
	touchParkClearIfReleased();
	ImGuiIO& io = ImGui::GetIO();
	io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
	if (what == 2 && x <= TouchTranslator::kParkedMousePos) {
		io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); // parked: no hover, no activation
		io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		g_touch_mouse_parked = true;
		return;
	}
	x = touchUiX(x); // parked sentinel already handled above
	if (ImGui::g_Mirrored)
		xrel = -xrel; // horizontal content scroll follows the finger visually
	if (g_touch_mouse_parked) {
		if (what >= 1 && what <= 4) {
			// queue position + button behind the parked
			// release, in order (long-press right click,
			// or a fresh tap right after a cancel)
			io.AddMousePosEvent(x, y);
			io.AddMouseButtonEvent(what <= 2 ? ImGuiMouseButton_Left : ImGuiMouseButton_Right,
				what == 1 || what == 3);
			return;
		}
		if (what == 0)
			return; // motion keeps MousePos parked until the release processes
		// what == 5 falls through: scroll delta applies, MousePos stays parked
	} else {
		io.MousePos = ImVec2(x, y);
		if (what == 1 || what == 2)
			io.AddMouseButtonEvent(ImGuiMouseButton_Left, what == 1);
		else if (what == 3 || what == 4) // long-press context (c2-android7)
			io.AddMouseButtonEvent(ImGuiMouseButton_Right, what == 3);
	}
	if (what == 5) {
		// Touch-drag content scroll (c2-android17; independent
		// of the parent window c2-android64): only the captured
		// owner -- the innermost scrollable area where the drag
		// started -- consumes the finger delta, 1:1, clamped to
		// its own extent. Leftover at its limit is discarded:
		// the parent window never moves from an inner drag, and
		// a neighbouring pane is never scrolled by this drag.
		ImGuiWindow* w = g_touch_scroll_owner_id
			? ImGui::FindWindowByID(g_touch_scroll_owner_id) : nullptr;
		if (w && !w->Hidden) {
			const ScrollConsume cx = consumeScrollDelta(w->Scroll.x, w->ScrollMax.x, xrel);
			const ScrollConsume cy = consumeScrollDelta(w->Scroll.y, w->ScrollMax.y, yrel);
			if (cx.scroll != w->Scroll.x || cy.scroll != w->Scroll.y) {
				ImGui::SetScrollX(w, cx.scroll);
				ImGui::SetScrollY(w, cy.scroll);
				static int scrolllog = 0;
				if (scrolllog < 60) {
					scrolllog++;
					zlog::logf("kit touch-scroll %s (owner %s) to %.0f,%.0f (max %.0f,%.0f)",
						w->Name, g_touch_scroll_owner.c_str(),
						cx.scroll, cy.scroll, w->ScrollMax.x, w->ScrollMax.y);
				}
			}
		}
	}
}

// After ImGui::NewFrame: if the translator detected a double tap,
// mark this frame's left click as the double click it is, whatever
// ImGui's own timing made of the queued events (c2-android3).
void touchApplyDoubleTap() {
	if (!g_double_tap.pending || !ImGui::GetCurrentContext())
		return;
	ImGuiIO& io = ImGui::GetIO();
	ImGuiWindow* hov = ImGui::GetCurrentContext()->HoveredWindow;
	const std::string win = hov ? hov->Name : "";
	const float ax = g_double_tap.x, ay = g_double_tap.y;
	const std::string awin = g_double_tap.window;
	const int r = g_double_tap.apply(io.MouseClicked[ImGuiMouseButton_Left],
		SDL_GetTicks(), io.MousePos.x, io.MousePos.y, win);
	if (r == 1) {
		io.MouseClickedCount[ImGuiMouseButton_Left] = 2;
		io.MouseDoubleClicked[ImGuiMouseButton_Left] = true;
		zlog::logf("double tap -> ImGui double click at %.0f,%.0f (window %s)",
			io.MousePos.x, io.MousePos.y, win.c_str());
	} else if (r == -1) {
		zlog::logf("double tap at %.0f,%.0f (window %s) expired undelivered",
			ax, ay, awin.c_str());
	} else if (r == -2) {
		zlog::logf("double tap at %.0f,%.0f (window %s) not delivered to unrelated click at %.0f,%.0f (window %s)",
			ax, ay, awin.c_str(), io.MousePos.x, io.MousePos.y, win.c_str());
	}
}

// Every floating window fits the phone screen (c2-android7):
// kits already clamp themselves, but dialogs and one-off windows
// drawn with plain Begin could sit partly off-screen with their
// close button unreachable. Clamp position/size of every active
// non-child, non-popup window into the display; bars that span
// the screen by design are left alone. Only acts when a window
// actually exceeds the bounds, so dragging/resizing is untouched.
void androidClampWindows() {
	ImGuiContext* g = ImGui::GetCurrentContext();
	if (!g)
		return;
	const ImVec2 disp = ImGui::GetIO().DisplaySize;
	if (disp.x <= 0 || disp.y <= 0)
		return;
	for (ImGuiWindow* w : g->Windows) {
		if (!w->WasActive || w->Hidden || !w->Name)
			continue;
		if (w->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup |
				ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoMove))
			continue;
		const std::string name = w->Name;
		if (name == "MainMenuBar" || name == "Statusbar" ||
			name.rfind("##", 0) == 0 || name.find("##Default") != std::string::npos)
			continue;
		ImVec2 size(std::min(w->Size.x, disp.x - 8), std::min(w->Size.y, disp.y - 8));
		ImVec2 pos(w->Pos.x, w->Pos.y);
		pos.x = std::clamp(pos.x, 4.0f, std::max(4.0f, disp.x - size.x - 4));
		pos.y = std::clamp(pos.y, 4.0f, std::max(4.0f, disp.y - size.y - 4));
		if (size.x != w->Size.x || size.y != w->Size.y)
			ImGui::SetWindowSize(w, size, ImGuiCond_Always);
		if (pos.x != w->Pos.x || pos.y != w->Pos.y)
			ImGui::SetWindowPos(w, pos, ImGuiCond_Always);
	}
}

void touchInit() {
	androidClampWindows();
	// ImGui's double-click defaults (0.30s, 6px) are mouse-sized: a
	// finger double tap in kits (Hatchery egg, Agent Injector) could
	// never land inside them (c2-android2). Match the translator,
	// re-asserted every poll so nothing can quietly put them back.
	if (ImGui::GetCurrentContext()) {
		ImGuiIO& io = ImGui::GetIO();
		io.MouseDoubleClickTime = TouchTranslator::kDoubleTapMs / 1000.0f;
		io.MouseDoubleClickMaxDist = TouchTranslator::kDoubleTapDist;
	}
	static bool done = false;
	if (done)
		return;
	done = true;
	g_touch.overInterface = touchOverInterface;
	g_touch.toImGui = touchToImGui;
	// Tap to type, tap outside to dismiss (c2-android77, James:
	// "No automatic keyboard popping up, tap to type, tap outside
	// keyboard to make it vanish"). The keyboard is up exactly
	// while a text box has the typing (WantTextInput drives the
	// SDL hint below). A touch-down inside any text box drawn last
	// frame routes normally -- same box places the cursor, another
	// box takes the typing with the keyboard staying up. A
	// touch-down anywhere else only dismisses: clear the text
	// focus (the hint sync hides the keyboard next frame) and
	// consume the whole touch, so it cannot click the world,
	// select, drop, or press the control under the finger.
	g_touch.consumeTouchDown = [](float x, float y) {
		ImGuiContext* g = ImGui::GetCurrentContext();
		if (!g || !ImGui::GetIO().WantTextInput)
			return false;
		const float ux = touchUiX(x);
		// drop boxes not drawn for a couple of frames (kit closed,
		// scrolled away): they are not there to tap
		for (int i = ImGui::g_TextInputRects.Size - 1; i >= 0; i--)
			if (ImGui::g_TextInputRects[i].Frame < g->FrameCount - 1)
				ImGui::g_TextInputRects.erase(ImGui::g_TextInputRects.Data + i);
		for (const ImGui::TextInputRect& r : ImGui::g_TextInputRects)
			if (ux >= r.Min.x && ux < r.Max.x && y >= r.Min.y && y < r.Max.y)
				return false; // a text box: tap to type there
		ImGui::ClearActiveID();
		zlog::logf("tap outside text box at %.0f,%.0f: keyboard dismissed, touch consumed", x, y);
		return true;
	};
	// kit pinch (c2-android22): Brain Viewer / relationship map
	g_touch.onUiPinch = [](float ratio, float dx, float dy, float cx, float cy) {
		// Only the Brain Viewer / Owner's Kit Relationships
		// canvases consume a pinch. A pinch on any other kit
		// or overlay is dropped (and any stale pending
		// gesture cleared), never applied to a canvas
		// opened later. g_touch_window_name is the window
		// the first finger routed to.
		if (UiPinch::GestureWindowAllowed(g_touch_window_name.c_str()))
			UiPinch::AddGesture(ratio, ImGui::g_Mirrored ? -dx : dx, dy, touchUiX(cx), cy);
		else
			UiPinch::Clear();
	};
	// Overlay controls: holding a bar button or resting on
	// Prev/Next must not become a long-press right click.
	g_touch.uiLongPressAllowed = [] {
		// holding the Eye View title bar still is a window move
		// taking shape, not a context click (c2-android54)
		return !isEyeViewWindowName(g_touch_window_name) &&
			g_touch_window_name != "Brain Viewer" &&
			g_touch_window_name != "##kitpanel" &&
			g_touch_window_name != "##creaturenav" &&
			g_touch_window_name != "##joystick" &&
			g_touch_window_name != "##settingsoverlay" &&
			g_touch_window_name != "##helpoverlay" &&
			g_touch_window_name != "##actionpanel" &&
			// resting on power/zoom is not a context click:
			// a still hold there must not right-click (and
			// its parked left release must not fire them)
			g_touch_window_name != "##poweroverlay" &&
			g_touch_window_name != "##zoomoverlay" &&
			// holding the scrollbar thumb still is a drag taking
			// shape, not a context click (c2-android17)
			!touchOnScrollbar(g_touch_down_x, g_touch_down_y);
	};
	// Touch-drag scrolls kit content (c2-android17; every
	// scrollable area independently of its parent,
	// c2-android64). The owner captured here -- innermost
	// scrollable pane/list/table/popup under the finger at the
	// drag's start -- owns the whole drag alone.
	// Vertical-dominant drags scroll;
	// horizontal drags scroll a horizontally overflowing area
	// too, but keep their item where the item itself is a
	// horizontal control already being edited (sliders/drags)
	// or the Hatchery egg strip. Scrollbar strip, overlays and
	// text editing never scroll-drag; a scrollable popup
	// (combo/menu list) does, without moving the kit behind it.
	g_touch.uiScrollAllowed = [](float sx, float sy, float dx, float dy) {
		if (!touchCaptureScrollChain(sx, sy))
			return false;
		// Brain Viewer canvas pans by finger, never scrolls (c2-android22)
		if (g_touch_scroll_root == "Brain Viewer" || g_touch_window_name == "Brain Viewer")
			return false;
		// Eye View title/edge drags move/resize the window,
		// never scroll its content (c2-android54: a vertical
		// title drag cancelled the click as a content scroll)
		if (isEyeViewWindowName(g_touch_scroll_root) || isEyeViewWindowName(g_touch_window_name))
			return false;
		if (g_touch_scroll_root == "##kitpanel" ||
			g_touch_scroll_root == "##creaturenav" ||
			g_touch_scroll_root == "##joystick" ||
			g_touch_scroll_root == "##settingsoverlay" ||
			g_touch_scroll_root == "##helpoverlay" ||
			g_touch_scroll_root == "##actionpanel" ||
			g_touch_scroll_root == "MainMenuBar" ||
			g_touch_scroll_root == "Statusbar")
			return false;
		if (touchOnScrollbar(sx, sy))
			return false;
		ImGuiContext* g = ImGui::GetCurrentContext();
		if (!g)
			return false;
		if (ImGui::GetIO().WantTextInput && g->ActiveId != 0)
			return false;
		const bool vertical = std::fabs(dy) >= std::fabs(dx);
		if (g_touch_scroll_popup)
			return touchScrollChainHasRange(vertical);
		// a drag canvas's own drag (Relationships map pan, Breed
		// Builder joint/egg): never a scroll of the kit around it
		if (ImGuiUtils::TouchDragCanvasAt(touchUiX(sx), sy))
			return false;
		if (vertical)
			// only where the owner can actually move that way:
			// a vertical drag with no owner, or no vertical
			// range, must not cancel the click it started as
			return touchScrollChainHasRange(true);
		if (g->HoveredId == 0 && g->ActiveId == 0)
			// only where the owner can actually move sideways:
			// a horizontal drag on a vertical-only area must
			// not cancel the click and scroll nothing (android72)
			return touchScrollChainHasRange(false);
		// A horizontal drag over rows in a horizontally
		// overflowing pane/list/table scrolls that area; a
		// slider/drag control that has already taken the
		// movement as an edit keeps it, as does the Hatchery
		// shelf strip (its own sideways drag).
		return touchScrollChainHasRange(false) &&
			!g->ActiveIdHasBeenEditedBefore &&
			g_touch_scroll_root != "Hatchery";
	};
	// long-hold grab (android17) must know whether the Hand already
	// carries something, and whether its pickup actually took
	g_touch.handCarrying = [] {
		return world.hand() && (Agent*)world.hand()->carrying != nullptr;
	};
	// Virtual mouse (c2-android42; joystick back c2-android49
	// for panning, left-side pan gone): a swipe moves
	// the Hand by the finger delta from wherever it is -- it
	// never jumps to the finger, and tap/long-hold/two-finger
	// click at the Hand. Sync its real screen place on every
	// world touch-down (follow-centring, action buttons,
	// joystick pan and zoom all move it between touches); x
	// wraps at the
	// metaroom seam exactly as Engine's handViewX does.
	g_touch.handScreenPos = [](float& hx, float& hy) {
		if (!world.hand() || !engine.camera)
			return false;
		int dx = world.hand()->pointerX() - (int)engine.camera->getX();
		if (MetaRoom* m = engine.camera->getMetaRoom(); m && m->wraparound() && m->width() > 0) {
			int w = (int)m->width();
			dx = ((dx % w) + w) % w;
			if (dx > w / 2)
				dx -= w;
		}
		hx = dx * engine.zoom;
		hy = (world.hand()->pointerY() - (int)engine.camera->getY()) * engine.zoom + g_touch.yoffset;
		return true;
	};
	// A swipe past the slop is the player taking the Hand: break
	// camera follow, or follow-centring snaps the Hand back onto
	// the followed creature every frame. Selection is untouched.
	g_touch.onSwipeDrag = [] {
		if (engine.camera && engine.camera->trackedAgent()) {
			engine.camera->trackAgent(AgentRef(), 0, 0, brittle, none);
			zlog::logf("swipe: virtual-mouse Hand move, camera follow broken");
		}
	};
	// Finger tap directly on a creature selects AND follows it
	// wherever the Hand is (c2-android51; single tap follows too,
	// James c2-android56: "tap creature where it is -> selected
	// AND followed"). No Hand click/tickle lands elsewhere.
	// Hit test is the drawn creature (World::creatureTapAt),
	// not the 50px physics box: head/arms/legs drawn outside
	// that box were missed, the tap clicking at the Hand and
	// unfollowing instead. Tolerance keeps the target about
	// 24 render points at any zoom. Tapping anywhere else
	// returns false and the Hand click happens as before.
	g_touch.onWorldTap = [](float x, float y, bool doubleTap) {
		if (engine.version >= 3 || !engine.camera || engine.zoom <= 0)
			return false;
		int wx = (int)engine.camera->getX() + (int)std::lround(x / engine.zoom);
		int wy = (int)engine.camera->getY() +
			(int)std::lround((y - g_touch.yoffset) / engine.zoom);
		int tol = (int)std::lround(24.0f / engine.zoom);
		if (tol < 12) tol = 12;
		if (tol > 64) tol = 64;
		int how = -1;
		float nearest = -1.0f;
		Agent* c = world.creatureTapAt(wx, wy, tol, how, nearest);
		if (!c) {
			zlog::logf("finger %stap at %.0f,%.0f world %d,%d zoom %.2f tol %d: no creature, nearest %.0f world px away (Hand click)",
				doubleTap ? "double " : "", x, y, wx, wy, engine.zoom, tol, nearest);
			return false;
		}
		world.selectCreature(AgentRef(c).lock());
		engine.camera->trackAgent(AgentRef(c), 0, 0, flexible, none);
		zlog::logf("finger %stap at %.0f,%.0f world %d,%d zoom %.2f: creature %d %d %d at %.0f,%.0f selected + camera follow (%s)",
			doubleTap ? "double " : "", x, y, wx, wy, engine.zoom,
			(int)c->family, (int)c->genus, c->species, c->x, c->y,
			how == 0 ? "drawn pixel" : how == 1 ? "near miss" : "box");
		return true;
	};
	// Finger held / two-finger tap directly on a creature:
	// select+follow only, no grab/drop at the Hand
	// (c2-android70). Same drawn-pixel hit test as the tap.
	g_touch.onWorldCreatureTouch = [](float x, float y) {
		if (engine.version >= 3 || !engine.camera || engine.zoom <= 0)
			return false;
		int wx = (int)engine.camera->getX() + (int)std::lround(x / engine.zoom);
		int wy = (int)engine.camera->getY() +
			(int)std::lround((y - g_touch.yoffset) / engine.zoom);
		int tol = (int)std::lround(24.0f / engine.zoom);
		if (tol < 12) tol = 12;
		if (tol > 64) tol = 64;
		int how = -1;
		float nearest = -1.0f;
		Agent* c = world.creatureTapAt(wx, wy, tol, how, nearest);
		if (!c)
			return false;
		world.selectCreature(AgentRef(c).lock());
		engine.camera->trackAgent(AgentRef(c), 0, 0, flexible, none);
		zlog::logf("finger touch on creature at %.0f,%.0f world %d,%d zoom %.2f: creature %d %d %d selected + camera follow only (c2-android70)",
			x, y, wx, wy, engine.zoom, (int)c->family, (int)c->genus, c->species);
		return true;
	};
	g_touch.onDoubleTap = [](float x, float y) {
		// Only interface double taps arm ImGui delivery. A world
		// double tap is the Hand's clicks=2 press (PointerAgent:
		// creature select+follow, object activate) and must never
		// leak into a later interface click.
		if (!g_touch_window_name.empty())
			g_double_tap.arm(touchUiX(x), y, SDL_GetTicks(), g_touch_window_name);
		zlog::logf("double tap detected at %.0f,%.0f (double click, window %s)",
			x, y, g_touch_window_name.empty() ? "(world)" : g_touch_window_name.c_str());
	};
}

// Finger events arrive normalized (0..1). They are NOT put through
// SDL_ConvertEventToRenderCoordinates: that divides by the renderer's
// current view scale, whose value depends on what was drawn last, and
// the hand/clicks then land somewhere other than the finger (pan, which
// only used deltas, still worked). Instead the render coordinates are
// computed directly from the main render target's size -- the exact
// space the engine draws the world in and expects mouse events in.
// The SDL mouse is also warped to the finger, so SDL's own mouse state
// (which ImGui polls every frame for hover/capture, and which decides
// whether the hand is drawn) agrees with where the finger is; the
// translator's BackendEvents alone never updated it.
void touchHandle(const SDL_Event& event, SDL_Window* window, int yoffset, int renderw, int renderh) {
	touchInit();
	g_touch_window = window;
	g_touch.window_id = window ? SDL_GetWindowID(window) : 0;
	g_touch.yoffset = yoffset;
	g_touch.displayW = (float)renderw;
	g_touch.displayH = (float)renderh;
	using Finger = TouchTranslator::Finger;
	const Finger type = event.type == SDL_EVENT_FINGER_DOWN ? Finger::down
		: event.type == SDL_EVENT_FINGER_MOTION ? Finger::motion
		: event.type == SDL_EVENT_FINGER_CANCELED ? Finger::canceled
		: Finger::up;
	const float x = event.tfinger.x * renderw;
	const float y = event.tfinger.y * renderh;
	if (type == Finger::down) {
		g_touch_down_x = x;
		g_touch_down_y = y;
	}
	g_touch.handle(type, (int64_t)event.tfinger.fingerID, x, y, SDL_GetTicks());
	if (type == Finger::down) {
		// every tap, capped: where it landed, interface or world
		static int taplog = 0;
		if (taplog < 200) {
			taplog++;
			zlog::logf("tap down at %.0f,%.0f (window %s rect %s)", x, y,
				g_touch_window_name.empty() ? "(world)" : g_touch_window_name.c_str(),
				g_touch_window_rect.empty() ? "-" : g_touch_window_rect.c_str());
		}
	}
	if (window && type != Finger::up && type != Finger::canceled) {
		int windoww = 0, windowh = 0;
		SDL_GetWindowSize(window, &windoww, &windowh);
		// SDL's mouse state must agree with the virtual mouse:
		// on the world it sits at the Hand, not the finger
		// (c2-android42); interface touches keep the finger.
		using Mode = TouchTranslator::Mode;
		if ((g_touch.mode == Mode::pending || g_touch.mode == Mode::pressed ||
				g_touch.mode == Mode::grabbing || g_touch.mode == Mode::dragging ||
				g_touch.mode == Mode::joystick ||
				g_touch.mode == Mode::twofinger) && renderw > 0 && renderh > 0)
			SDL_WarpMouseInWindow(window, g_touch.handx / renderw * windoww,
				g_touch.handy / renderh * windowh);
		else
			SDL_WarpMouseInWindow(window, event.tfinger.x * windoww, event.tfinger.y * windowh);
	}
}

void touchTick() {
	touchInit();
	g_touch.tick(SDL_GetTicks());
}
} // namespace
#endif // __ANDROID__

bool SDLBackend::pollEvent(BackendEvent& e) {
#ifdef __ANDROID__
	touchTick();
	if (!g_touch.queue.empty()) {
		e = g_touch.queue.front();
		g_touch.queue.pop_front();
		return true;
	}
#endif
	SDL_Event event;
retry:
	if (!SDL_PollEvent(&event)) {
#ifdef __ANDROID__
		touchTick();
		if (!g_touch.queue.empty()) {
			e = g_touch.queue.front();
			g_touch.queue.pop_front();
			return true;
		}
#endif
		return false;
	}

	{
#ifdef __ANDROID__
		// finger events first, in their raw normalized form: the
		// translator gets render coordinates computed from the render
		// target's size (touchHandle), not SDL's conversion (see there)
		if (event.type == SDL_EVENT_FINGER_DOWN || event.type == SDL_EVENT_FINGER_UP ||
			event.type == SDL_EVENT_FINGER_MOTION || event.type == SDL_EVENT_FINGER_CANCELED) {
			const int renderw = mainrendertarget->getWidth() + mainrendertarget->viewport_offset_right;
			const int renderh = mainrendertarget->getHeight() + mainrendertarget->viewport_offset_top +
				mainrendertarget->viewport_offset_bottom;
			touchHandle(event, window, mainrendertarget->viewport_offset_top, renderw, renderh);
			if (!g_touch.queue.empty()) {
				e = g_touch.queue.front();
				g_touch.queue.pop_front();
				return true;
			}
			goto retry;
		}
		// the warp to the finger echoes back as a mouse-motion event
		// (which == 0, SDL_GLOBAL_MOUSE_ID; a real mouse is 1). Nobody
		// gets it: the translator already moved the hand and fed ImGui
		// the finger's place in render coordinates, and this echo's
		// window coordinates, put through the render-scale conversion,
		// could overwrite ImGui's MousePos with a scale-dependent
		// place (android7; android6 fed it to ImGui)
		if (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.which == 0)
			goto retry;
#endif
		// (with kits in their own windows, ImGui works in the window system's
		// own coordinates, and the game in the game window's render ones)
		const bool viewports = ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable;
		SDL_Event raw = event;
		if (!SDL_ConvertEventToRenderCoordinates(renderer, &event)) {
			throw Exception(fmt::format("error converting event to render coordinates: {}", SDL_GetError()));
		}
		if (ImGuiConsumeEvent(viewports ? raw : event, window)) {
			goto retry;
		}
	}

	// a kit's own window: closing the game window quits (SDL quits only when
	// the last window closes); other windows' pointer and window events are
	// ImGui's alone (keys and typing go on to the game, as from the game window)
	if (SDL_Window* from = SDL_GetWindowFromEvent(&event); from && from != window) {
		switch (event.type) {
			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
			case SDL_EVENT_TEXT_INPUT:
				break;
			default:
				goto retry;
		}
	} else if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ImGui::GetPlatformIO().Viewports.Size > 1) {
		e.type = eventquit;
		return true;
	}

	switch (event.type) {
		case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
			rememberWindowDisplay(window);
			goto retry;
		case SDL_EVENT_WINDOW_RESIZED:
			e.window_id = event.window.windowID;
			e.type = eventresizewindow;
			e.x = event.window.data1;
			e.y = event.window.data2;
			return true;

		case SDL_EVENT_MOUSE_MOTION:
			e.window_id = event.motion.windowID;
			e.type = eventmousemove;
			e.x = event.motion.x;
			e.y = event.motion.y - mainrendertarget->viewport_offset_top;
			e.xrel = event.motion.xrel;
			e.yrel = event.motion.yrel;
			e.button = 0;
			if (event.motion.state & SDL_BUTTON_MASK(1))
				e.button |= buttonleft;
			if (event.motion.state & SDL_BUTTON_MASK(2))
				e.button |= buttonmiddle;
			if (event.motion.state & SDL_BUTTON_MASK(3))
				e.button |= buttonright;
			break;

		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			e.window_id = event.button.windowID;
			if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
				e.type = eventmousebuttondown;
			else
				e.type = eventmousebuttonup;
			switch (event.button.button) {
				case SDL_BUTTON_LEFT: e.button = buttonleft; break;
				case SDL_BUTTON_RIGHT: e.button = buttonright; break;
				case SDL_BUTTON_MIDDLE: e.button = buttonmiddle; break;
				default: goto retry;
			}
			e.x = event.button.x;
			e.y = event.button.y - mainrendertarget->viewport_offset_top;
			e.clicks = event.button.clicks; // double click count (android17)
			break;

		case SDL_EVENT_PINCH_UPDATE:
			e.window_id = event.pinch.windowID;
			e.type = eventpinch;
			e.pinch = event.pinch.scale;
			break;

		case SDL_EVENT_MOUSE_WHEEL:
			e.window_id = event.wheel.windowID;
			e.type = eventmousebuttondown;
			e.wheel_x = event.wheel.x;
			e.wheel_y = event.wheel.y;
			if (event.wheel.y > 0) {
				e.button = buttonwheeldown;
				break;
			} else if (event.wheel.y < 0) {
				e.button = buttonwheelup;
				break;
			} else if (event.wheel.x != 0) {
				e.button = 0; // horizontal-only scroll (touchpad)
				break;
			} else {
				goto retry;
			}
			break;

		case SDL_EVENT_TEXT_INPUT:
			e.window_id = event.text.windowID;
			e.type = eventtextinput;
			e.text = event.text.text;
			break;

		case SDL_EVENT_KEY_UP: {
			e.window_id = event.key.windowID;
			int key = translateScancode(event.key.scancode);
			if (key != -1) {
				e.type = eventrawkeyup;
				e.key = key;
				return true;
			}
			goto retry;
		}

		case SDL_EVENT_KEY_DOWN: {
			e.window_id = event.key.windowID;
#ifdef __ANDROID__
			// Back button (trapped in init), Android semantics
			// (c2-android7): close popup/keyboard/topmost kit
			// first; only with nothing open does Back save+exit
			// through the same gate as every other quit.
			if (event.key.scancode == SDL_SCANCODE_AC_BACK) {
				if (event.key.repeat)
					goto retry; // holding Back must not cascade popup->kit->quit
				ImGuiContext* g = ImGui::GetCurrentContext();
				const bool popup = g && g->OpenPopupStack.Size > 0;
				const bool text = g && ImGui::GetIO().WantTextInput;
				// kit check is destructive, so only ask when the
				// cheaper layers are closed
				BackAction act = androidBackAction(popup, text, false);
				if (act == BackAction::quit && engine.version == 2) {
					// the highest kit in front, C2 and fullscreen
					// together; a C2 kit not drawn yet is the fallback
					std::string kit = ImGuiUtils::CloseTopmostFullscreenKit();
					if (kit.empty())
						kit = Openc2eImgui::CloseTopmostC2Kit();
					if (!kit.empty()) {
						zlog::logf("Android back button: closed kit %s", kit.c_str());
						goto retry;
					}
					// Eye View floats over the world under the
					// kits: Back closes it before quit. (Tip /
					// Update / Clip register on the kit stack
					// for Back only, c2-android72.)
					act = androidBackAction(false, false, false,
						Openc2eImgui::IsEyeViewOpen());
				}
				switch (act) {
					case BackAction::closePopup:
						// only the top popup level: a menu under a
						// dialog (or a combo over a modal) stays open
						ImGui::ClosePopupToLevel(g->OpenPopupStack.Size - 1, true);
						zlog::logf("Android back button: closed top popup/menu");
						goto retry;
					case BackAction::dismissKeyboard:
						ImGui::ClearActiveID();
						zlog::logf("Android back button: dismissed keyboard");
						goto retry;
					case BackAction::closeEyeView:
						Openc2eImgui::SetEyeViewOpen(false);
						zlog::logf("Android back button: closed Eye View");
						goto retry;
					default:
						zlog::logf("Android back button: quit request (gate decides)");
						e.type = eventquit;
						return true;
				}
			}
#endif
			int key = translateScancode(event.key.scancode);
			if (key != -1) {
				e.type = eventrawkeydown;
				e.key = key;
				return true;
			}
			goto retry;
		}

		case SDL_EVENT_QUIT:
			e.type = eventquit;
			break;

		default:
			goto retry;
	}

	return true;
}

SDLRenderTarget::SDLRenderTarget(SDLBackend* parent_)
	: parent(parent_) {
}

SDLRenderTarget::~SDLRenderTarget() {
	if (texture != nullptr) {
		SDL_DestroyTexture(texture);
	}
}

void SDLRenderTarget::renderLine(float x1, float y1, float x2, float y2, Color color) {
	SDL_SetRenderTarget(parent->renderer, texture);
	SDL_SetRenderDrawColor(parent->renderer, color.r, color.g, color.b, color.a);
	// (blended when see-through: SDL draws lines without blending unless
	// asked, so a colour's alpha was ignored and every line was solid)
	SDL_SetRenderDrawBlendMode(parent->renderer, color.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
	SDL_RenderLine(parent->renderer, x1, y1 + viewport_offset_top, x2, y2 + viewport_offset_top);
}

Texture SDLBackend::createTexture(int32_t width, int32_t height) {
	// TODO: make sure we get an alpha-capable texture format. seems to always
	// happen by default, but should check just in case.
	Texture tex(
		SDL_CreateTexture(renderer, SDL_PIXELFORMAT_UNKNOWN, SDL_TEXTUREACCESS_STATIC, width, height),
		width, height, &SDL_DestroyTexture);
	if (!tex) {
		throw Exception(fmt::format("error creating texture: {}", SDL_GetError()));
	}
	// enable alpha blending
	SDL_SetTextureBlendMode(tex.as<SDL_Texture*>(), SDL_BLENDMODE_BLEND);
	// nearest pixel sampling for source textures
	SDL_SetTextureScaleMode(tex.as<SDL_Texture*>(), SDL_SCALEMODE_NEAREST);
	return tex;
}

struct SDLSurfaceDeleter {
	void operator()(SDL_Surface* ptr) {
		SDL_DestroySurface(ptr);
	}
};

void SDLBackend::updateTexture(Texture& tex, Rect2i location, const Image& image) {
	assert(tex);
	assert(image.data);
	assert(image.width > 0);
	assert(image.height > 0);
	if (image.format != if_index8) {
		assert(image.palette.data() == nullptr);
	}

	// map our format enum to SDL's format enum
	SDL_PixelFormat sdlformat = SDL_PIXELFORMAT_UNKNOWN;
	switch (image.format) {
		case if_index8:
			sdlformat = SDL_PIXELFORMAT_INDEX8;
			break;
		case if_rgb555:
			sdlformat = SDL_PIXELFORMAT_XRGB1555;
			break;
		case if_rgb565:
			sdlformat = SDL_PIXELFORMAT_RGB565;
			break;
		case if_bgr24:
			sdlformat = SDL_PIXELFORMAT_BGR24;
			break;
		case if_rgb24:
			sdlformat = SDL_PIXELFORMAT_RGB24;
			break;
		case if_rgba32:
			sdlformat = SDL_PIXELFORMAT_RGBA32;
			break;
	}

	// create initial surface
	std::unique_ptr<SDL_Surface, SDLSurfaceDeleter> surf{SDL_CreateSurfaceFrom(
		image.width,
		image.height,
		sdlformat,
		const_cast<uint8_t*>(image.data.data()),
		image.width * SDL_BYTESPERPIXEL(sdlformat) // pitch
		)};
	assert(surf);

	// set palette
	if (image.format == if_index8) {
		if (!image.palette) {
			throw Exception("Got indexed image without palette");
		}
		shared_array<SDL_Color> palette(image.palette.size());
		for (size_t i = 0; i < image.palette.size(); ++i) {
			palette[i].r = image.palette[i].r;
			palette[i].g = image.palette[i].g;
			palette[i].b = image.palette[i].b;
			palette[i].a = image.palette[i].a;
		}
		SDL_SetPaletteColors(SDL_CreateSurfacePalette(surf.get()), palette.data(), 0, palette.size());
	}

	// set colour-keying
	if (image.colorkey.a > 0) {
		if (image.colorkey.a != 255) {
			throw Exception("Expected alpha value of transparent color to be 255");
		}
		const Uint32 sdlcolorkey = SDL_MapRGB(
			SDL_GetPixelFormatDetails(surf->format),
			SDL_GetSurfacePalette(surf.get()),
			image.colorkey.r,
			image.colorkey.g,
			image.colorkey.b);
		SDL_SetSurfaceColorKey(surf.get(), true, sdlcolorkey);
	}

	// convert surface to texture format
	std::unique_ptr<SDL_Surface, SDLSurfaceDeleter> converted{
		SDL_ConvertSurface(surf.get(), tex.as<SDL_Texture*>()->format)};
	assert(converted);

	// update texture
	SDL_Rect rect;
	rect.x = location.x;
	rect.y = location.y;
	rect.w = location.width;
	rect.h = location.height;
	if (!SDL_UpdateTexture(tex.as<SDL_Texture*>(), location == Rect2i{} ? nullptr : &rect,
			converted->pixels, converted->pitch)) {
		throw Exception(fmt::format("error updating texture: {}", SDL_GetError()));
	};
	// (its copies in kits' windows)
	SDLViewports::textureUpdated(tex.as<SDL_Texture*>(), converted.get(), location == Rect2i{} ? nullptr : &rect);
}

int32_t SDLRenderTarget::getWidth() const {
	if (knownw < 0) {
		if (texture) {
			float width;
			SDL_GetTextureSize(texture, &width, nullptr);
			knownw = numeric_cast<int32_t>(width);
		} else {
			int width;
			SDL_GetWindowSizeInPixels(parent->window, &width, nullptr);
			knownw = numeric_cast<int32_t>(width / SDL_GetWindowDisplayScale(parent->window));
		}
	}
	return texture ? knownw : knownw - viewport_offset_right;
}

int32_t SDLRenderTarget::getHeight() const {
	if (knownh < 0) {
		if (texture) {
			float height;
			SDL_GetTextureSize(texture, nullptr, &height);
			assert(viewport_offset_top == 0);
			assert(viewport_offset_bottom == 0);
			knownh = numeric_cast<int32_t>(height);
		} else {
			int height;
			SDL_GetWindowSizeInPixels(parent->window, nullptr, &height);
			knownh = numeric_cast<int32_t>(height / SDL_GetWindowDisplayScale(parent->window));
		}
	}
	return texture ? knownh : knownh - viewport_offset_top - viewport_offset_bottom;
}

void SDLRenderTarget::setClip(Rect2f dest) {
	// TODO: SDL_RenderSetClipRectF doesn't seem to exist?
	// (in this target's drawing coordinates, as renderCreaturesImage's x, y:
	// SDL keeps a clip for each target, so this one is made current first;
	// set while another was, it clipped that one, 2026-12-11)
	SDL_Rect clip;
	clip.x = (int)std::floor(dest.x);
	clip.y = (int)std::floor(dest.y) + viewport_offset_top;
	clip.w = (int)std::ceil(dest.x + dest.width) - clip.x;
	clip.h = (int)std::ceil(dest.y + dest.height) + viewport_offset_top - clip.y;
	SDL_SetRenderTarget(parent->renderer, texture);
	if (!SDL_SetRenderClipRect(parent->renderer, dest == Rect2f{} ? nullptr : &clip)) {
		throw Exception(fmt::format("error in SDL_RenderSetClipRect(): {}", SDL_GetError()));
	}
}

void SDLRenderTarget::setViewportOffsetTop(int offset_top) {
	viewport_offset_top = offset_top;
}

void SDLRenderTarget::setViewportOffsetRight(int offset_right) {
	viewport_offset_right = offset_right;
}

void SDLRenderTarget::setViewportOffsetBottom(int offset_bottom) {
	viewport_offset_bottom = offset_bottom;
}

void SDLRenderTarget::renderTexture(const Texture& tex_, Rect2i src, Rect2f dest, RenderOptions options) {
	// dest is in window coordinates (callers have already added viewport_offset_top),
	// so the visible area ends at the viewport height plus that offset
	if (dest.right() + tex_.width <= 0 || dest.x >= getWidth() || dest.bottom() <= 0 || dest.y >= getHeight() + viewport_offset_top) {
		// cull non-visible textures
		return;
	}

	SDL_Texture* tex = const_cast<Texture&>(tex_).as<SDL_Texture*>();
	assert(tex);

	SDL_SetTextureAlphaMod(tex, options.alpha);
	SDL_SetTextureColorMod(tex, options.tintr, options.tintg, options.tintb);
	SDL_SetTextureBlendMode(tex, options.multiply ? SDL_BLENDMODE_MOD : options.brighten ? SDL_BLENDMODE_MUL // (beneath * colour + beneath * (1 - alpha))
									  : options.additive ? SDL_BLENDMODE_ADD
														 : SDL_BLENDMODE_BLEND);
	if (options.smooth)
		SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
	SDL_FlipMode flip = options.mirror ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;

	SDL_FRect srcrect;
	srcrect.x = src.x;
	srcrect.y = src.y;
	srcrect.w = src.width;
	srcrect.h = src.height;

	SDL_FRect destrect;
	destrect.x = dest.x;
	destrect.y = dest.y;
	destrect.w = (options.override_drawsize ? options.overridden_drawwidth : dest.width) * options.scale;
	destrect.h = (options.override_drawsize ? options.overridden_drawheight : dest.height) * options.scale;

	SDL_SetRenderTarget(parent->renderer, texture);
	const bool seasons = parent->seasonsShader(true); // (Effects.cpp)
	SDL_RenderTextureRotated(parent->renderer, tex, &srcrect, &destrect, 0, nullptr, flip);
	if (seasons)
		parent->seasonsShader(false);
}

void SDLRenderTarget::renderCreaturesImage(creaturesImage& img, unsigned int frame, int x, int y, RenderOptions options) {
	// (culled by the size it is drawn at: a stretched image, like the light
	// filter, is far bigger than its picture)
	int drawnw = options.override_drawsize ? options.overridden_drawwidth : numeric_cast<int>(img.width(frame));
	int drawnh = options.override_drawsize ? options.overridden_drawheight : numeric_cast<int>(img.height(frame));
	if (x + drawnw * options.scale <= 0 || x >= numeric_cast<int>(getWidth()) || y + drawnh * options.scale <= 0 || y >= numeric_cast<int>(getHeight())) {
		return;
	}
	// a picture with nothing in it: no texture can be made of it (a limb's
	// file with fewer pictures than poses, from a breed pack, stopped the game)
	if (img.width(frame) == 0 || img.height(frame) == 0)
		return;

	if (!img.getTextureForFrame(frame)) {
		img.getTextureForFrame(frame) = parent->createTextureFromImage(img.getImageForFrame(frame));
	}

	Rect2i src;
	src.x = img.getXOffsetForFrame(frame);
	src.y = img.getYOffsetForFrame(frame);
	src.width = img.width(frame);
	src.height = img.height(frame);

	Rect2f dest;
	dest.x = x;
	dest.y = y + viewport_offset_top;
	dest.width = (options.override_drawsize ? options.overridden_drawwidth : img.width(frame)) * options.scale;
	dest.height = (options.override_drawsize ? options.overridden_drawheight : img.height(frame)) * options.scale;

	return renderTexture(img.getTextureForFrame(frame), src, dest, options);
}

bool SDLRenderTarget::saveToFile(const std::string& path) {
	if (!texture)
		return false;
	SDL_SetRenderTarget(parent->renderer, texture);
	SDL_Surface* shot = SDL_RenderReadPixels(parent->renderer, nullptr);
	SDL_SetRenderTarget(parent->renderer, nullptr);
	if (!shot)
		return false;
	// a plain 24-bit BMP, which every reader takes
	SDL_Surface* rgb = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_BGR24);
	SDL_DestroySurface(shot);
	if (!rgb)
		return false;
	bool ok = SDL_SaveBMP(rgb, path.c_str());
	SDL_DestroySurface(rgb);
	return ok;
}

void SDLRenderTarget::renderClear() {
	SDL_SetRenderDrawColor(parent->renderer, 0, 0, 0, 255);
	SDL_SetRenderTarget(parent->renderer, texture);
	SDL_RenderClear(parent->renderer);
}

void SDLRenderTarget::blitRenderTarget(RenderTarget* s, Rect2f dest) {
	SDLRenderTarget* src = dynamic_cast<SDLRenderTarget*>(s);
	assert(src);

	SDL_FRect r;
	r.x = dest.x;
	r.y = dest.y + viewport_offset_top;
	r.w = dest.width;
	r.h = dest.height;
	SDL_SetRenderTarget(parent->renderer, texture);
	SDL_RenderTexture(parent->renderer, src->texture, nullptr, &r);
}

void SDLRenderTarget::blitRenderTargetPart(RenderTarget* s, Rect2f from, Rect2f dest) {
	SDLRenderTarget* src = dynamic_cast<SDLRenderTarget*>(s);
	assert(src);
	SDL_FRect f{from.x, from.y, from.width, from.height};
	SDL_FRect r{dest.x, dest.y + viewport_offset_top, dest.width, dest.height};
	SDL_SetRenderTarget(parent->renderer, texture);
	SDL_RenderTexture(parent->renderer, src->texture, &f, &r);
}

RenderTarget* SDLBackend::getMainRenderTarget() {
	return mainrendertarget.get();
}

std::shared_ptr<RenderTarget> SDLBackend::newRenderTarget(int32_t w, int32_t h) {
	SDL_Texture* texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_UNKNOWN, SDL_TEXTUREACCESS_TARGET, w, h);
	assert(texture);

	auto newtarget = std::make_shared<SDLRenderTarget>(this);
	newtarget->texture = texture;
	return std::dynamic_pointer_cast<RenderTarget>(newtarget);
}

// left out: menu, select, execute, snapshot, numeric keypad
struct _keytrans {
	int sdl;
	Openc2eKeycode openc2e;
};
static const std::array<_keytrans, 72> keytrans = {{
	{SDL_SCANCODE_BACKSPACE, OPENC2E_KEY_BACKSPACE},
	{SDL_SCANCODE_TAB, OPENC2E_KEY_TAB},
	{SDL_SCANCODE_CLEAR, OPENC2E_KEY_CLEAR},
	{SDL_SCANCODE_RETURN, OPENC2E_KEY_RETURN},
	{SDL_SCANCODE_RSHIFT, OPENC2E_KEY_SHIFT},
	{SDL_SCANCODE_LSHIFT, OPENC2E_KEY_SHIFT},
	{SDL_SCANCODE_RCTRL, OPENC2E_KEY_CTRL},
	{SDL_SCANCODE_LCTRL, OPENC2E_KEY_CTRL},
	{SDL_SCANCODE_PAUSE, OPENC2E_KEY_PAUSE},
	{SDL_SCANCODE_CAPSLOCK, OPENC2E_KEY_CAPSLOCK},
	{SDL_SCANCODE_ESCAPE, OPENC2E_KEY_ESCAPE},
	{SDL_SCANCODE_SPACE, OPENC2E_KEY_SPACE},
	{SDL_SCANCODE_PAGEUP, OPENC2E_KEY_PAGEUP},
	{SDL_SCANCODE_PAGEDOWN, OPENC2E_KEY_PAGEDOWN},
	{SDL_SCANCODE_END, OPENC2E_KEY_END},
	{SDL_SCANCODE_HOME, OPENC2E_KEY_HOME},
	{SDL_SCANCODE_LEFT, OPENC2E_KEY_LEFT},
	{SDL_SCANCODE_UP, OPENC2E_KEY_UP},
	{SDL_SCANCODE_RIGHT, OPENC2E_KEY_RIGHT},
	{SDL_SCANCODE_DOWN, OPENC2E_KEY_DOWN},
	{SDL_SCANCODE_PRINTSCREEN, OPENC2E_KEY_PRINTSCREEN},
	{SDL_SCANCODE_INSERT, OPENC2E_KEY_INSERT},
	{SDL_SCANCODE_DELETE, OPENC2E_KEY_DELETE},
	{SDL_SCANCODE_0, OPENC2E_KEY_0},
	{SDL_SCANCODE_1, OPENC2E_KEY_1},
	{SDL_SCANCODE_2, OPENC2E_KEY_2},
	{SDL_SCANCODE_3, OPENC2E_KEY_3},
	{SDL_SCANCODE_4, OPENC2E_KEY_4},
	{SDL_SCANCODE_5, OPENC2E_KEY_5},
	{SDL_SCANCODE_6, OPENC2E_KEY_6},
	{SDL_SCANCODE_7, OPENC2E_KEY_7},
	{SDL_SCANCODE_8, OPENC2E_KEY_8},
	{SDL_SCANCODE_9, OPENC2E_KEY_9},
	{SDL_SCANCODE_A, OPENC2E_KEY_A},
	{SDL_SCANCODE_B, OPENC2E_KEY_B},
	{SDL_SCANCODE_C, OPENC2E_KEY_C},
	{SDL_SCANCODE_D, OPENC2E_KEY_D},
	{SDL_SCANCODE_E, OPENC2E_KEY_E},
	{SDL_SCANCODE_F, OPENC2E_KEY_F},
	{SDL_SCANCODE_G, OPENC2E_KEY_G},
	{SDL_SCANCODE_H, OPENC2E_KEY_H},
	{SDL_SCANCODE_I, OPENC2E_KEY_I},
	{SDL_SCANCODE_J, OPENC2E_KEY_J},
	{SDL_SCANCODE_K, OPENC2E_KEY_K},
	{SDL_SCANCODE_L, OPENC2E_KEY_L},
	{SDL_SCANCODE_M, OPENC2E_KEY_M},
	{SDL_SCANCODE_N, OPENC2E_KEY_N},
	{SDL_SCANCODE_O, OPENC2E_KEY_O},
	{SDL_SCANCODE_P, OPENC2E_KEY_P},
	{SDL_SCANCODE_Q, OPENC2E_KEY_Q},
	{SDL_SCANCODE_R, OPENC2E_KEY_R},
	{SDL_SCANCODE_S, OPENC2E_KEY_S},
	{SDL_SCANCODE_T, OPENC2E_KEY_T},
	{SDL_SCANCODE_U, OPENC2E_KEY_U},
	{SDL_SCANCODE_V, OPENC2E_KEY_V},
	{SDL_SCANCODE_W, OPENC2E_KEY_W},
	{SDL_SCANCODE_X, OPENC2E_KEY_X},
	{SDL_SCANCODE_Y, OPENC2E_KEY_Y},
	{SDL_SCANCODE_Z, OPENC2E_KEY_Z},
	{SDL_SCANCODE_F1, OPENC2E_KEY_F1},
	{SDL_SCANCODE_F2, OPENC2E_KEY_F2},
	{SDL_SCANCODE_F3, OPENC2E_KEY_F3},
	{SDL_SCANCODE_F4, OPENC2E_KEY_F4},
	{SDL_SCANCODE_F5, OPENC2E_KEY_F5},
	{SDL_SCANCODE_F6, OPENC2E_KEY_F6},
	{SDL_SCANCODE_F7, OPENC2E_KEY_F7},
	{SDL_SCANCODE_F8, OPENC2E_KEY_F8},
	{SDL_SCANCODE_F9, OPENC2E_KEY_F9},
	{SDL_SCANCODE_F10, OPENC2E_KEY_F10},
	{SDL_SCANCODE_F11, OPENC2E_KEY_F11},
	{SDL_SCANCODE_F12, OPENC2E_KEY_F12},
	{SDL_SCANCODE_NUMLOCKCLEAR, OPENC2E_KEY_NUMLOCK},
}};

int SDLBackend::translateScancode(int key) {
	for (auto keytran : keytrans) {
		if (keytran.sdl == key)
			return keytran.openc2e;
	}

	return -1;
}

// TODO: this is possibly not a great idea, we should maybe maintain our own state table
bool SDLBackend::keyDown(Openc2eKeycode key) {
	const bool* keystate = SDL_GetKeyboardState(nullptr);

	for (auto keytran : keytrans) {
		if (keytran.openc2e == key)
			if (keystate[keytran.sdl])
				return true;
	}

	return false;
}

static constexpr int OPENC2E_MAX_FPS = 60;
static constexpr int OPENC2E_MIN_FPS = 20;

static bool should_quit = false;

bool sdl_event_watcher(void* userdata, SDL_Event* event) {
	(void)userdata;
	if (event->type == SDL_EVENT_QUIT) {
		zlog::logf("SDL_EVENT_QUIT (system quit): routed through gate");
		should_quit = true;
	}
	return true;
}

void SDLBackend::setWindowTitle(const std::string& title) {
	if (window)
		SDL_SetWindowTitle(window, title.c_str());
}

bool SDLBackend::isFullscreen() {
	return window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
}

void SDLBackend::hideWindows() {
	int n = 0;
	if (SDL_Window** all = SDL_GetWindows(&n)) { // (the kits' own windows too)
		for (int i = 0; i < n; i++)
			SDL_HideWindow(all[i]);
		SDL_free(all);
	}
}

// the picture about to be shown, for the frame sink (Backend.h)
static ScreenFrame readScreenFrame(SDL_Renderer* renderer) {
	ScreenFrame f;
	SDL_SetRenderTarget(renderer, nullptr);
	SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr);
	if (!shot)
		return f;
	// which byte of each pixel is which channel, if they are whole bytes of
	// four (they are on every renderer met so far; others are converted)
	auto byteOf = [](Uint8 shift) { return SDL_BYTEORDER == SDL_LIL_ENDIAN ? shift / 8 : 3 - shift / 8; };
	const SDL_PixelFormatDetails* d = SDL_GetPixelFormatDetails(shot->format);
	if (!d || d->bytes_per_pixel != 4 || d->Rbits != 8 || d->Gbits != 8 || d->Bbits != 8) {
		SDL_Surface* converted = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_XRGB8888);
		SDL_DestroySurface(shot);
		shot = converted;
		if (!shot)
			return f;
		d = SDL_GetPixelFormatDetails(shot->format);
	}
	f.keep = std::shared_ptr<const void>(shot, [](const void* s) { SDL_DestroySurface(static_cast<SDL_Surface*>(const_cast<void*>(s))); });
	f.pixels = static_cast<const uint8_t*>(shot->pixels);
	f.width = shot->w;
	f.height = shot->h;
	f.pitch = shot->pitch;
	f.r = byteOf(d->Rshift);
	f.g = byteOf(d->Gshift);
	f.b = byteOf(d->Bshift);
	return f;
}

void SDLBackend::setFullscreen(bool on) {
	if (window)
		SDL_SetWindowFullscreen(window, on); // no mode set: the desktop's own size
}

void SDLBackend::run(std::function<bool()> update_callback) {
	SDL_AddEventWatch(sdl_event_watcher, nullptr);

	uint32_t last_frame_end = 0;

	while (true) {
		// TODO: we have to calculate renderer sizes when the backend is initialized,
		// otherwise side panels get in weird locations. related to issue with panels
		// when resizing in general?

		// (the window may have changed size since the last frame)
		mainrendertarget->knownw = mainrendertarget->knownh = -1;
		SDL_SetRenderTarget(renderer, nullptr); // (the scale is kept per target)
		SDL_SetRenderScale(renderer, SDL_GetWindowDisplayScale(window), SDL_GetWindowDisplayScale(window));

		bool focused = SDL_GetWindowFlags(window) & (SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS);
		// (or one of the kits' own windows)
		focused = focused || SDL_GetKeyboardFocus() || SDL_GetMouseFocus();
		// (developer aid: OPENC2E_FULL_RATE draws at the focused window's rate,
		// for measuring with a window nobody is looking at)
		static const bool fullRate = devenv("OPENC2E_FULL_RATE") != nullptr;
		focused = focused || fullRate;
		Uint32 desired_ticks_per_frame = 1000 / (focused ? OPENC2E_MAX_FPS : OPENC2E_MIN_FPS);
		Uint32 frame_end = SDL_GetTicks();
		if (frame_end - last_frame_end < desired_ticks_per_frame && !g_unseenFrames) {
			SDL_Delay(desired_ticks_per_frame - (frame_end - last_frame_end));
		}
		last_frame_end = SDL_GetTicks();

		// Closing a text box stops text input for the window, and typing to
		// the creatures needs it too: naming a new world left the hand unable
		// to speak until the world was opened again (reported 2026-11-22)
		if (!SDL_TextInputActive(window))
			SDL_StartTextInput(window);
		// and for a kit in its own window, when it has the keyboard: a box
		// such as Preferences' "Save as..." name can open in another window
		// of its own that does not take the keyboard, so typed letters still
		// come from the kit's window, which had text input off and sent
		// none (a Windows player, 2026-11-27: typing worked only with the
		// kit back on the game window)
		if (SDL_Window* focus = SDL_GetKeyboardFocus(); focus && focus != window && !SDL_TextInputActive(focus))
			SDL_StartTextInput(focus);

		applyUiWindows(*this);
		bringLostWindowsHome();
		syncSystemPointer(window);
		if (g_beforeUiFrame && g_beforeUiFrame())
			uploadImGuiFontTexture();
		ImGui_ImplSDLRenderer3_NewFrame();
		ImGui_ImplSDL3_NewFrame();
		ImGui::NewFrame();
#ifdef __ANDROID__
		touchApplyDoubleTap(); // c2-android3: detected double tap = ImGui double click
#endif
		ImGui_ImplSDL3_Openc2eKeepOnOneDisplay(); // (macOS only)

		effectsFrame();
		// developer aid: OPENC2E_FRAME_TIME=N prints, every N frames, how long
		// a frame takes to work out and draw, waiting for the graphics card to
		// finish it (by reading one pixel back)
		static const int timed = devenv("OPENC2E_FRAME_TIME") ? std::max(1, atoi(devenv("OPENC2E_FRAME_TIME"))) : 0;
		const Uint64 frameFrom = timed ? SDL_GetTicksNS() : 0;
		bool result = update_callback();
#ifdef __ANDROID__
		// A system quit (SDL_EVENT_QUIT: back/recents/system) goes
		// through the same gate as every quit, not straight out of
		// the loop: routing it into engine.done lets Engine::tick
		// hold an Exodus quit and the warning below be drawn.
		// (Before android10 this broke here, before the dialog
		// draw, so the exit in James's recording at ~5s showed no
		// warning at all.)
		if (routeSystemQuit(should_quit, engine.done))
			result = true; // keep looping: the gate decides next tick
		if (!result) {
			break;
		}
#else
		if (should_quit || !result) {
			break;
		}
#endif

#ifdef __ANDROID__
		// the on-screen keyboard (c2-android5: no keyboard icon --
		// Android raises its keyboard by itself while a text box
		// has the typing, James confirmed). Text input stays
		// active either way; the hint decides whether it shows.
		{
			static bool keysShown = false;
			ImGuiIO& io = ImGui::GetIO();
			const bool show = io.WantTextInput;
			if (show != keysShown) {
				keysShown = show;
				SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, show ? "1" : "0");
				SDL_StopTextInput(window);
				SDL_StartTextInput(window);
			}
		}
		// Exodus quit confirmation (android8 gate, android9 dialog):
		// drawn here, after the frame and the icons, as a plain window
		// -- not a modal popup inside drawWorld, whose appearance
		// depended on the world-draw path. The world waits while this
		// is up (Engine::tick), frames and touches keep flowing.
		if (engine.quitGate.dialogVisible()) {
			ImGuiIO& io = ImGui::GetIO();
			ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
				ImGuiCond_Always, ImVec2(0.5f, 0.5f));
			ImGui::SetNextWindowFocus();
			if (ImGui::Begin("Quit##exodus", nullptr,
					ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
						ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
				ImGui::Text("Couldn't save your world:");
				ImGui::TextWrapped("%s", engine.quitGate.saveError.c_str());
				ImGui::Text("Quitting now loses everything since");
				ImGui::Text("the last successful save.");
				ImGui::Spacing();
				if (ImGui::Button("Retry save", ImVec2(180, 64))) {
					std::string err;
					if (ExodusSave::saveNow(err, "quit-retry")) {
						zlog::logf("Exodus save-failure dialog: retry saved, exiting");
						engine.quitGate.confirm();
						engine.done = true;
					} else {
						zlog::logf("Exodus save-failure dialog: retry failed (%s)", err.c_str());
						engine.quitGate.holdForSaveFailure(err);
					}
				}
				ImGui::SameLine();
				if (ImGui::Button("Stay", ImVec2(180, 64))) {
					zlog::logf("Exodus save-failure dialog: Stay tapped");
					engine.quitGate.stay();
				}
				if (ImGui::Button("Quit anyway", ImVec2(180, 64))) {
					zlog::logf("Exodus save-failure dialog: Quit anyway tapped (world not saved)");
					engine.quitGate.confirm();
					engine.done = true;
				}
			}
			ImGui::End();
		}
#endif

		ImGui::Render();
		if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
			// kits in their own windows: the game window's part, then each
			// other window (its own renderer, presented at once)
			// (developer aid: OPENC2E_WATCH_KIT_WINDOWS=1 prints the frames
			// over 40 ms spent here, with how many windows there are)
			static const bool watch = devenv("OPENC2E_WATCH_KIT_WINDOWS") != nullptr;
			Uint64 t0 = watch ? SDL_GetTicksNS() : 0;
			SDLViewports::renderMainDrawData(ImGui::GetDrawData(), renderer);
			ImGui::UpdatePlatformWindows();
			ImGui::RenderPlatformWindowsDefault();
			SDL_SetRenderTarget(renderer, nullptr);
			if (watch) {
				double ms = (SDL_GetTicksNS() - t0) / 1e6;
				if (ms > 40)
					fmt::print("* Kit windows: {:.0f} ms drawing {} windows\n", ms, ImGui::GetPlatformIO().Viewports.Size);
				// where ImGui thinks each window is, and where it is, when either changes
				static std::map<ImGuiID, std::string> said;
				for (ImGuiViewport* vp : ImGui::GetPlatformIO().Viewports) {
					if (vp == ImGui::GetMainViewport())
						continue;
					SDL_Window* w = SDL_GetWindowFromID((SDL_WindowID)(intptr_t)vp->PlatformHandle);
					int x = 0, y = 0;
					if (w)
						SDL_GetWindowPosition(w, &x, &y);
					auto* iw = ((ImGuiViewportP*)vp)->Window;
					std::string now = fmt::format("{} imgui {:.0f},{:.0f} sdl {},{}", iw ? iw->Name : "?", vp->Pos.x, vp->Pos.y, x, y);
					if (said[vp->ID] != now) {
						said[vp->ID] = now;
						fmt::print("* Kit windows: {}\n", now);
					}
				}
			}
		} else if (!g_unseenFrames) {
			ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
		}

		// developer aid (the trailer, owner 2026-11-21): OPENC2E_RECORD=FILE.mp4
		// records what is drawn through ffmpeg at 30 frames a second of real
		// time (a frame drawn late is repeated, one drawn early skipped);
		// OPENC2E_RECORD_SECONDS=N stops after N seconds (the file is then
		// finished while the game runs on); OPENC2E_RECORD_FPS=N records N
		// frames a second instead of 30; OPENC2E_RECORD_PER_TICK=1 records one
		// frame for each world tick instead (shown at 10 a second, unless
		// OPENC2E_RECORD_FPS says otherwise), so the video runs on the game's
		// own time even when the machine recording it cannot keep up
		if (const char* out = devenv("OPENC2E_RECORD")) {
			static const bool perTick = devenv("OPENC2E_RECORD_PER_TICK") != nullptr;
			static const int fps = devenv("OPENC2E_RECORD_FPS") ? std::max(1, atoi(devenv("OPENC2E_RECORD_FPS"))) : perTick ? 10 : 30;
			static unsigned int lastTick = 0;
			static FILE* rec = nullptr;
			static bool started = false, stopped = false;
			static Uint64 startMs = 0;
			static long frames = 0;
			static int rw = 0, rh = 0;
			static const double stopAfter = devenv("OPENC2E_RECORD_SECONDS") ? atof(devenv("OPENC2E_RECORD_SECONDS")) : 0.0;
			if (!stopped) {
				SDL_SetRenderTarget(renderer, nullptr);
				if (SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr)) {
					if (SDL_Surface* rgb = SDL_ConvertSurface(shot, SDL_PIXELFORMAT_RGB24)) {
						if (!started) {
							started = true;
							rw = rgb->w;
							rh = rgb->h;
							std::string cmd = fmt::format("ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgb24 -s {}x{} -r {} -i - "
														  "-c:v libx264 -preset veryfast -crf 14 -pix_fmt yuv420p \"{}\"",
								rw, rh, fps, out);
#ifdef _WIN32
							rec = _popen(cmd.c_str(), "wb");
#else
							rec = popen(cmd.c_str(), "w");
#endif
							startMs = SDL_GetTicks();
							fmt::print("* Recording to {} ({}x{}, {} fps)\n", out, rw, rh, fps);
						}
						double t = (SDL_GetTicks() - startMs) / 1000.0;
						long want = (long)(t * fps) + 1;
						if (perTick) {
							// (ticks run since the last frame drawn: each gets a frame,
							// the later ones repeating this picture)
							want = frames + (lastTick ? std::min(5u, devWorldTick - lastTick) : 1);
							lastTick = devWorldTick;
							t = frames / (double)fps;
						}
						while (rec && frames < want && rgb->w == rw && rgb->h == rh) {
							for (int y = 0; y < rh; y++)
								fwrite((const uint8_t*)rgb->pixels + (size_t)y * rgb->pitch, 1, (size_t)rw * 3, rec);
							frames++;
						}
						if (rec && stopAfter > 0 && t >= stopAfter) {
#ifdef _WIN32
							_pclose(rec);
#else
							pclose(rec);
#endif
							rec = nullptr;
							stopped = true;
							fmt::print("* Recording finished: {} ({} frames)\n", out, frames);
						}
						SDL_DestroySurface(rgb);
					}
					SDL_DestroySurface(shot);
				}
			}
		}

		if (!pending_screenshot.empty()) {
			SDL_SetRenderTarget(renderer, nullptr);
			if (SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr)) {
				SDL_SaveBMP(shot, pending_screenshot.c_str());
				SDL_DestroySurface(shot);
				fmt::print("* Screenshot saved: {}\n", pending_screenshot);
			}
			pending_screenshot.clear();
		}

		if (timed) {
			static std::vector<float> took;
			SDL_SetRenderTarget(renderer, nullptr);
			const SDL_Rect one{0, 0, 1, 1};
			SDL_DestroySurface(SDL_RenderReadPixels(renderer, &one));
			took.push_back((SDL_GetTicksNS() - frameFrom) / 1e6f);
			if ((int)took.size() >= timed) {
				std::sort(took.begin(), took.end());
				fmt::print("* FRAME TIME {} frames: middle {:.2f} ms, fastest tenth {:.2f}, slowest tenth {:.2f}\n", took.size(), took[took.size() / 2], took[took.size() / 10], took[took.size() * 9 / 10]);
				took.clear();
			}
		}

		// (Help > Record a Clip: ClipRecorder.h)
		if (frame_sink.wanted && frame_sink.wanted()) {
			ScreenFrame f = readScreenFrame(renderer);
			if (f.pixels)
				frame_sink.take(std::move(f));
		}

		SDL_RenderPresent(renderer);
	}
}