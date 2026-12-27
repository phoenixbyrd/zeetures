#include "BrainViewer.h"

#include "ImGuiUtils.h"
#include "World.h"
#include "common/UiPinch.h"
#include "creatures/CreatureAgent.h"
#include "creatures/c2eBrain.h"
#include "creatures/c2eCreature.h"
#include "creatures/oldBrain.h"
#include "creatures/oldCreature.h"

#include <algorithm>
#include <cmath>
#include <fmt/core.h>
#include <imgui.h>
#include <vector>

namespace Openc2eImgui {

static bool s_brain_viewer_open = false;
void SetBrainViewerOpen(bool value) { s_brain_viewer_open = value; }

// c2-android22: the original Brain kit, Android responsive. James:
// brain view was zoomed all the way in with scrollbars; pinch to
// zoom, finger to pan; and the original tabs were missing --
// Activity / Layout / Decisions, Display options (Class 0
// dendrites, Class 1 dendrites, Grid), Fire Neurons strength.
// Canvas transform: brain units are cells (20pt at scale 1, the old
// fixed drawing); scale/pan fit the whole brain on open.
enum class BrainTab { activity, layout, decisions };
static BrainTab s_tab = BrainTab::activity;
static float s_scale = 1.0f; // screen pt per 20pt cell / 20
static ImVec2 s_pan(0, 0); // screen offset of brain origin in canvas
static bool s_fitted = false;
static void* s_fittedFor = nullptr;
static bool s_showClass0 = true, s_showClass1 = true, s_showGrid = true;
static bool s_fireMode = false;
static float s_fireStrength = 100.0f; // percent, as the original
static std::string s_info = "Tap a neuron for its state. Pinch zooms, drag pans.";

struct NeuronHit { ImVec2 center; float r; std::string label; oldNeuron* old = nullptr; };
static std::vector<NeuronHit> s_hits;

static std::string niceNameForOldLobe(unsigned int id) {
	switch (id) {
		case 0: return "percept";
		case 1: return "drive";
		case 2: return "stim source";
		case 3: return "verb";
		case 4: return "noun";
		case 5: return "sensory";
		case 6: return "decision";
		case 7: return "attention";
		case 8: return "concept";
	}
	return fmt::format("lobe {}", id);
}

// brain size in cells (including the 4-cell margin the old drawing used)
static ImVec2 brainCells(Creature* creature, ImVec2* decisionRect = nullptr) {
	int w = 2, h = 2;
	if (c2eCreature* c = dynamic_cast<c2eCreature*>(creature)) {
		for (auto& i : c->getBrain()->lobes) {
			auto* lobe = i.second->getGene();
			w = std::max(w, (int)lobe->x + (int)lobe->width);
			h = std::max(h, (int)lobe->y + (int)lobe->height);
			if (decisionRect && i.first == "decn")
				*decisionRect = ImVec2(lobe->x + 4, lobe->y + 4);
		}
	} else if (oldCreature* oc = dynamic_cast<oldCreature*>(creature)) {
		unsigned int id = 0;
		for (auto& i : oc->getBrain()->lobes) {
			auto* lobe = i->getGene();
			w = std::max(w, (int)lobe->x + (int)i->getWidth());
			h = std::max(h, (int)lobe->y + (int)i->getHeight());
			if (decisionRect && id == 6)
				*decisionRect = ImVec2(lobe->x + 4, lobe->y + 4);
			id++;
		}
	} else return ImVec2(10, 20);
	return ImVec2(w + 10, h + 9);
}

struct Canvas {
	ImVec2 origin; // screen pos of canvas top-left
	float cell; // screen pt per brain cell
	ImVec2 toScreen(float cx, float cy) const {
		return ImVec2(origin.x + s_pan.x + cx * cell, origin.y + s_pan.y + cy * cell);
	}
};

static void drawLobe(const Canvas& cv, unsigned x, unsigned y, unsigned w, unsigned h,
	const std::string& text, ImU32 color) {
	ImDrawList* dl = ImGui::GetWindowDrawList();
	ImVec2 a = cv.toScreen(x + 4, y + 4), b = cv.toScreen(x + 4 + w, y + 4 + h);
	if (s_showGrid && cv.cell > 3) {
		ImU32 grid = IM_COL32(90, 90, 90, 90);
		for (unsigned gx = 0; gx <= w; gx++)
			dl->AddLine(cv.toScreen(x + 4 + gx, y + 4), cv.toScreen(x + 4 + gx, y + 4 + h), grid);
		for (unsigned gy = 0; gy <= h; gy++)
			dl->AddLine(cv.toScreen(x + 4, y + 4 + gy), cv.toScreen(x + 4 + w, y + 4 + gy), grid);
	}
	dl->AddRect(a, b, color, 0, 0, std::max(1.0f, cv.cell * 0.08f));
	float fs = std::clamp(cv.cell * 0.9f, 9.0f, 22.0f);
	dl->AddText(ImGui::GetFont(), fs, ImVec2(a.x, a.y - fs - 2), IM_COL32_WHITE, text.c_str());
}

static void drawOldBrain(const Canvas& cv, oldBrain* b) {
	ImDrawList* dl = ImGui::GetWindowDrawList();
	std::map<oldNeuron*, ImVec2> coords;
	unsigned int id = 0;
	for (auto& i : b->lobes) {
		auto* lobe = i->getGene();
		std::string name = niceNameForOldLobe(id);
		bool dim = s_tab == BrainTab::decisions && id != 6 && id != 3 && id != 4 && id != 7;
		drawLobe(cv, lobe->x, lobe->y, i->getWidth(), i->getHeight(), name,
			dim ? IM_COL32(110, 110, 110, 255) : IM_COL32_WHITE);
		for (unsigned y = 0; y < i->getHeight(); y++)
			for (unsigned x = 0; x < i->getWidth(); x++) {
				unsigned nid = x + y * i->getWidth();
				oldNeuron* n = i->getNeuron(nid);
				ImVec2 c = cv.toScreen(lobe->x + 4 + x + 0.5f, lobe->y + 4 + y + 0.5f);
				coords[n] = c;
				float var = n->output / 255.0f;
				float m = s_tab == BrainTab::layout ? 0.35f : 0.25f + var * 0.75f;
				if (dim) m *= 0.4f;
				// activity: firing neurons green-hot, quiet dark
				ImU32 col = s_tab == BrainTab::activity
					? IM_COL32(40 + 215 * var, 60 + 195 * var, 40, 255)
					: IM_COL32(255 * m, 255 * m, 255 * m, 255);
				float half = std::max(1.5f, cv.cell * 0.22f);
				dl->AddRectFilled(ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half), col);
				s_hits.push_back({c, std::max(10.0f, cv.cell * 0.6f),
					fmt::format("{} neuron {}: state {} output {}", name, nid, n->state, n->output), n});
			}
		id++;
	}
	if (s_tab == BrainTab::layout)
		return; // layout: lobes/grid only, as the original
	for (auto& lobe : b->lobes)
		for (unsigned j = 0; j < lobe->getNoNeurons(); j++) {
			oldNeuron* dest = lobe->getNeuron(j);
			for (int type = 0; type < 2; type++) {
				if ((type == 0 && !s_showClass0) || (type == 1 && !s_showClass1))
					continue;
				for (auto& d : dest->dendrites[type]) {
					float var = d.strength / 255.0f;
					if (var <= 0.02f) continue;
					// original colours: class 0 red, class 1 blue
					ImU32 col = type == 0
						? IM_COL32(120 + 135 * var, 40, 40, 200)
						: IM_COL32(40, 80, 140 + 115 * var, 200);
					dl->AddLine(coords[d.src], coords[dest], col,
						std::max(1.0f, cv.cell * 0.06f));
				}
			}
		}
}

static void drawC2eBrain(const Canvas& cv, c2eBrain* b) {
	ImDrawList* dl = ImGui::GetWindowDrawList();
	std::map<c2eNeuron*, ImVec2> coords;
	for (auto& i : b->lobes) {
		auto* lobe = i.second->getGene();
		drawLobe(cv, lobe->x, lobe->y, lobe->width, lobe->height, i.first,
			IM_COL32(lobe->red, lobe->green, lobe->blue, 255));
		for (unsigned y = 0; y < lobe->height; y++)
			for (unsigned x = 0; x < lobe->width; x++) {
				unsigned nid = x + y * lobe->width;
				c2eNeuron* n = i.second->getNeuron(nid);
				ImVec2 c = cv.toScreen(lobe->x + 4 + x + 0.5f, lobe->y + 4 + y + 0.5f);
				coords[n] = c;
				float var = std::clamp(n->variables[0], 0.0f, 1.0f);
				float m = s_tab == BrainTab::layout ? 0.35f : 0.25f + var * 0.75f;
				ImU32 col = IM_COL32(lobe->red * m, lobe->green * m, lobe->blue * m, 255);
				float half = std::max(1.5f, cv.cell * 0.22f);
				dl->AddRectFilled(ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half), col);
				s_hits.push_back({c, std::max(10.0f, cv.cell * 0.6f),
					fmt::format("{} neuron {}: {:.2f}", i.first, nid, n->variables[0]), nullptr});
			}
	}
	if (s_tab == BrainTab::layout)
		return;
	for (auto* tract : b->tracts) {
		auto* gene = tract->getGene();
		std::string destname((char*)gene->destlobe, 4);
		if (!b->lobes.count(destname)) continue;
		auto* destlobe = b->lobes[destname]->getGene();
		for (unsigned j = 0; j < tract->getNoDendrites(); j++) {
			c2eDendrite* d = tract->getDendrite(j);
			float var = std::clamp(d->variables[0], 0.0f, 1.0f);
			if (var <= 0.02f) continue;
			float m = 0.3f + var * 0.7f;
			dl->AddLine(coords[d->source], coords[d->dest],
				IM_COL32(destlobe->red * m, destlobe->green * m, destlobe->blue * m, 200),
				std::max(1.0f, cv.cell * 0.06f));
		}
	}
}

static void fitBrain(ImVec2 avail, ImVec2 cells) {
	float cell = std::min(avail.x / cells.x, avail.y / cells.y);
	s_scale = std::clamp(cell / 20.0f, 0.02f, 4.0f);
	s_pan = ImVec2((avail.x - cells.x * 20 * s_scale) / 2,
		(avail.y - cells.y * 20 * s_scale) / 2);
	s_fitted = true;
}

void DrawBrainViewer() {
	if (!ImGuiUtils::BeginWindow("Brain Viewer", &s_brain_viewer_open,
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
		return;
	CreatureAgent* ca = dynamic_cast<CreatureAgent*>(world.selectedcreature.get());
	Creature* creature = ca ? ca->getCreature() : nullptr;
	if (!creature) {
		ImGui::TextWrapped("Select a creature first, then open the Brain Viewer.");
		ImGui::End();
		return;
	}
	// tabs, finger-sized (original Brain kit)
	auto tabBtn = [](const char* label, BrainTab t) {
		bool on = s_tab == t;
		if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
		if (ImGui::Button(label, ImVec2(110, 40))) {
			s_tab = t;
			s_fitted = false; // decisions fits its lobe, others whole brain
		}
		if (on) ImGui::PopStyleColor();
		ImGui::SameLine();
	};
	tabBtn("Activity", BrainTab::activity);
	tabBtn("Layout", BrainTab::layout);
	tabBtn("Decisions", BrainTab::decisions);
	if (ImGui::Button("Fit", ImVec2(70, 40))) s_fitted = false;
	ImGui::SameLine();
	if (ImGui::Button("-", ImVec2(44, 40))) s_scale = std::clamp(s_scale / 1.25f, 0.02f, 4.0f);
	ImGui::SameLine();
	if (ImGui::Button("+", ImVec2(44, 40))) s_scale = std::clamp(s_scale * 1.25f, 0.02f, 4.0f);
	ImGui::SameLine();
	ImGui::Text("%.0f%%", s_scale * 100);
	// display options + fire neurons (original)
	ImGui::Checkbox("Class 0 dendrites", &s_showClass0);
	ImGui::SameLine();
	ImGui::Checkbox("Class 1 dendrites", &s_showClass1);
	ImGui::SameLine();
	ImGui::Checkbox("Grid", &s_showGrid);
	ImGui::SameLine();
	ImGui::Checkbox("Fire Neurons", &s_fireMode);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(150);
	ImGui::SliderFloat("Strength", &s_fireStrength, 0, 100, "%.0f%%");
	ImGui::TextWrapped("%s", s_info.c_str());

	ImVec2 avail = ImGui::GetContentRegionAvail();
	avail.y = std::max(80.0f, avail.y);
	ImVec2 cells = brainCells(creature);
	if (!s_fitted || s_fittedFor != (void*)creature) {
		s_fittedFor = (void*)creature;
		if (s_tab == BrainTab::decisions) {
			ImVec2 dpos;
			brainCells(creature, &dpos);
			// fit roughly a third of the brain around the decision lobe
			fitBrain(avail, ImVec2(cells.x * 0.45f, cells.y * 0.45f));
			s_pan.x = avail.x / 2 - (dpos.x + 6) * 20 * s_scale;
			s_pan.y = avail.y / 2 - (dpos.y + 4) * 20 * s_scale;
		} else
			fitBrain(avail, cells);
	}
	// pinch zoom/pan (c2-android22): zoom around the pinch centre
	auto gesture = UiPinch::TakeGesture();
	if (gesture.scale != 1.0f || gesture.dx != 0 || gesture.dy != 0) {
		ImVec2 canvasPos = ImGui::GetCursorScreenPos();
		float old = s_scale;
		s_scale = std::clamp(s_scale * gesture.scale, 0.02f, 4.0f);
		float k = s_scale / old;
		ImVec2 c(gesture.cx - canvasPos.x, gesture.cy - canvasPos.y);
		s_pan = ImVec2(c.x - (c.x - s_pan.x) * k + gesture.dx,
			c.y - (c.y - s_pan.y) * k + gesture.dy);
	}
	ImVec2 canvasPos = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton("##braincanvas", avail);
	bool active = ImGui::IsItemActive();
	ImVec2 drag = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 4.0f);
	static bool s_dragged = false;
	static ImVec2 s_lastDrag(0, 0);
	if (active && (drag.x != 0 || drag.y != 0)) {
		s_pan.x += drag.x - s_lastDrag.x;
		s_pan.y += drag.y - s_lastDrag.y;
		s_lastDrag = drag;
		s_dragged = true;
	}
	if (ImGui::IsItemDeactivated()) {
		// tap (not drag): neuron info, or fire it in Fire mode
		if (!s_dragged) {
			ImVec2 m = ImGui::GetIO().MousePos;
			const NeuronHit* best = nullptr;
			float bestd = 1e9;
			for (auto& h : s_hits) {
				float d = std::hypot(m.x - h.center.x, m.y - h.center.y);
				if (d < h.r && d < bestd) { bestd = d; best = &h; }
			}
			if (best) {
				s_info = best->label;
				if (s_fireMode && best->old) {
					unsigned char v = (unsigned char)std::clamp(s_fireStrength * 2.55f, 0.0f, 255.0f);
					best->old->state = v;
					best->old->output = v;
					s_info += fmt::format(" -- fired at {:.0f}%", s_fireStrength);
				} else if (s_fireMode)
					s_info += " (firing needs a Creatures 2 brain)";
			}
		}
		s_dragged = false;
		// reset drag accumulator
		s_lastDrag = ImVec2(0, 0);
		ImGui::ResetMouseDragDelta(ImGuiMouseButton_Left);
	}
	Canvas cv{canvasPos, 20.0f * s_scale};
	s_hits.clear();
	if (c2eCreature* c = dynamic_cast<c2eCreature*>(creature))
		drawC2eBrain(cv, c->getBrain());
	else if (oldCreature* oc = dynamic_cast<oldCreature*>(creature))
		drawOldBrain(cv, oc->getBrain());
	ImGui::End();
}

} // namespace Openc2eImgui
