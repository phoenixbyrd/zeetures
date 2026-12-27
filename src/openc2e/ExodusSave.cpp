/* Exodus Tier A saving (Android port): see ExodusSave.h. */

#include "ExodusSave.h"
#include "ExodusSaveFormat.h"

#include "Agent.h"
#include "ButtonPart.h"
#include "CallButton.h"
#include "Camera.h"
#include "CameraPart.h"
#include "CompoundAgent.h"
#include "DullPart.h"
#include "FixedTextPart.h"
#include "GraphPart.h"
#include "PointerAgent.h"
#include "TextEntryPart.h"
#include "Vehicle.h"
#include "caosVM.h"
#include "caosScript.h"
#include "Engine.h"
#include "SimpleAgent.h"
#include "SpritePart.h"
#include "TextPart.h"
#include "World.h"
#include "caosValue.h"
#include "common/creaturesImage.h"
#include "common/io/FileReader.h"
#include "common/io/FileWriter.h"
#include "creatures/SkeletalCreature.h"
#include "creatures/CompoundCreature.h"
#include "creatures/CreatureAgent.h"
#include "creatures/c2eBrain.h"
#include "creatures/c2eCreature.h"
#include "fileformats/genomeFile.h"
#include "historyManager.h"
#include "sdlbackend/ZLog.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fmt/core.h>
#include <fstream>
#include <map>
#include <set>
#include <system_error>
#include <typeinfo>

namespace fs = std::filesystem;
using namespace exodussave;

namespace ExodusSave {
namespace {

bool s_restored = false;
int s_lastSaved = 0;
int s_lastRestored = 0;
int s_lastSavedAgents = 0;
int s_lastRestoredAgents = 0;
int s_welcomeScanTicks = 0; // >0: still watching for DS welcome dialog
bool s_sessionStarted = false; // loadAfterBootstrap ran: world is live

std::string timestamp() {
	std::time_t t = std::time(nullptr);
	char buf[64];
	std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", std::localtime(&t));
	return buf;
}

std::string datestamp() {
	std::time_t t = std::time(nullptr);
	char buf[64];
	std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", std::localtime(&t));
	return buf;
}

using IdMap = std::map<Agent*, int>;
using AgentMap = std::map<int, Agent*>;

int refId(Agent* a, const IdMap& ids) {
	if (!a)
		return -1;
	if (world.hand() && a == (Agent*)world.hand())
		return -2; // the Hand is never saved; refs to it restore to it
	auto it = ids.find(a);
	return it == ids.end() ? -1 : it->second;
}
int refId(const AgentRef& r, const IdMap& ids) { return refId(r.get(), ids); }

Agent* resolveRef(int id, const AgentMap& made) {
	if (id == -2)
		return (Agent*)world.hand();
	auto it = made.find(id);
	return it == made.end() ? nullptr : it->second;
}

Var varOf(int index, const caosValue& v, const IdMap& ids) {
	Var out;
	out.index = index;
	if (v.hasInt()) {
		out.type = 'i';
		out.i = v.getInt();
	} else if (v.hasFloat()) {
		out.type = 'f';
		out.f = v.getFloat();
	} else if (v.hasAgent()) {
		out.type = 'a';
		out.agent = refId(v.getAgent().get(), ids);
	} else if (v.hasByteStr()) {
		out.type = 'b';
		for (unsigned char b : v.getByteStr())
			out.bytes.push_back(b);
	} else if (v.hasVector()) {
		out.type = 'v';
		out.vx = v.getVector().x;
		out.vy = v.getVector().y;
	} else {
		out.type = 's';
		out.s = v.getString();
	}
	return out;
}

bool varIsSet(const caosValue& v, const IdMap& ids) {
	if (v.hasInt())
		return v.getInt() != 0;
	if (v.hasAgent())
		return refId(v.getAgent().get(), ids) != -1;
	return v.hasFloat() || v.hasString() || v.hasByteStr() || v.hasVector();
}

void collectVars(Agent* a, std::vector<Var>& vars, std::vector<Var>& namevars,
	const IdMap& ids) {
	for (int i = 0; i < 100; i++)
		if (varIsSet(a->var[i], ids))
			vars.push_back(varOf(i, a->var[i], ids));
	for (auto& [k, v] : a->name_variables) {
		if (!k.hasString() || !varIsSet(v, ids))
			continue;
		Var out = varOf(-1, v, ids);
		out.name = k.getString();
		namevars.push_back(out);
	}
}

void applyVars(Agent* a, const std::vector<Var>& vars, const std::vector<Var>& namevars,
	const AgentMap& made) {
	auto toValue = [&](const Var& v) {
		caosValue out;
		if (v.type == 'i')
			out.setInt((int)v.i);
		else if (v.type == 'f')
			out.setFloat((float)v.f);
		else if (v.type == 'a') {
			if (Agent* t = resolveRef(v.agent, made))
				out.setAgent(t);
		} else if (v.type == 'b') {
			bytestring_t bs;
			for (int b : v.bytes)
				bs.push_back((unsigned char)b);
			out.setByteStr(bs);
		} else if (v.type == 'v')
			out.setVector(Vector<float>((float)v.vx, (float)v.vy));
		else
			out.setString(v.s);
		return out;
	};
	for (auto& v : vars)
		if (v.index >= 0 && v.index < 100)
			a->var[v.index] = toValue(v);
	for (auto& v : namevars) {
		caosValue k;
		k.setString(v.name);
		a->name_variables[k] = toValue(v);
	}
}

// Full-world agents (android16): plain/compound/vehicle/call-button
// agents are saved; creatures and eggs have their own records; the
// Hand, speech bubbles and blackboards are transient/C1-C2 and are
// not saved (refs to the Hand restore to the Hand).
std::string kindOf(Agent* a) {
	const std::type_info& t = typeid(*a);
	if (t == typeid(SimpleAgent)) return "simp";
	if (t == typeid(CompoundAgent)) return "comp";
	if (t == typeid(Vehicle)) return "vhcl";
	if (t == typeid(CallButton)) return "call";
	return "";
}

std::string partType(CompoundPart* cp) {
	if (dynamic_cast<TextEntryPart*>(cp)) return "textentry";
	if (dynamic_cast<FixedTextPart*>(cp)) return "fixed";
	if (dynamic_cast<ButtonPart*>(cp)) return "button";
	if (dynamic_cast<CameraPart*>(cp)) return "camera";
	if (dynamic_cast<GraphPart*>(cp)) return "graph";
	return "dull";
}

std::string fingerprint(const std::string& kind, int family, int genus, int species,
	const std::vector<std::pair<int, std::string>>& parts) {
	std::string fp = fmt::format("{} {} {} {}", kind, family, genus, species);
	for (auto& [id, type] : parts)
		fp += fmt::format(" {}:{}", id, type);
	return fp;
}

std::string liveFingerprint(Agent* a) {
	std::vector<std::pair<int, std::string>> parts;
	if (CompoundAgent* comp = dynamic_cast<CompoundAgent*>(a)) {
		for (auto* cp : comp->parts)
			parts.push_back({(int)cp->id, partType(cp)});
	} else if (a->part(0)) {
		parts.push_back({0, partType(a->part(0))});
	}
	return fingerprint(kindOf(a), a->family, a->genus, a->species, parts);
}

std::string savedFingerprint(const AgentRecord& r) {
	std::vector<std::pair<int, std::string>> parts;
	for (auto& pt : r.parts)
		parts.push_back({pt.id, pt.type});
	return fingerprint(r.kind, r.family, r.genus, r.species, parts);
}

// Mid-script at save time (not its timer): the script does not run
// on after a load, so velocity/attr are kept as they were before it
// (the C2 WorldSave rule).
bool isBusy(Agent* a) {
	return a->vm && a->vm->currentscript && a->vm->currentscript->scrp != 9;
}
unsigned int savedAttr(Agent* a) {
	return isBusy(a) ? a->attrBeforeScript : a->attr;
}

SpritePart* spritePart0(Agent* a) {
	return dynamic_cast<SpritePart*>(a->part(0));
}

// Creature/egg counts in the save currently on disk (-1/-1: none),
// by record-header lines -- tolerant of a save the full parser would
// reject, so the empty-save guard still protects it.
void existingCounts(int& creatures, int& eggs) {
	creatures = eggs = -1;
	std::ifstream in(saveDir() / "state.txt", std::ios::binary);
	if (!in)
		return;
	creatures = eggs = 0;
	std::string line;
	while (std::getline(in, line)) {
		if (line == "creature")
			creatures++;
		else if (line == "egg")
			eggs++;
	}
}


PartRecord collectPart(CompoundPart* cp) {
	PartRecord r;
	r.id = (int)cp->id;
	r.type = partType(cp);
	r.x = cp->x;
	r.y = cp->y;
	r.z = (int)cp->zorder;
	r.alpha = cp->alpha;
	if (SpritePart* sp = dynamic_cast<SpritePart*>(cp)) {
		if (sp->getSprite())
			r.sprite = sp->getSprite()->getName();
		r.firstimg = sp->getFirstImg();
		r.imagecount = sp->getImageCount();
		r.base = sp->getBase();
		r.pose = sp->getPose();
		r.framerate = sp->framerate;
		r.framedelay = sp->getFrameDelay();
		r.frameno = sp->getFrameNo();
		r.transparent = sp->is_transparent;
		for (unsigned char f : sp->animation)
			r.animation.push_back(f);
	}
	if (ButtonPart* bp = dynamic_cast<ButtonPart*>(cp)) {
		r.messageid = bp->getMessageId();
		r.option = bp->getOption();
		for (unsigned char f : bp->getHoverAnimation())
			r.hoveranimation.push_back(f);
	}
	if (TextPart* tp = dynamic_cast<TextPart*>(cp)) {
		r.text = tp->getText();
		r.fontsprite = tp->getFontSprite();
		r.page = tp->getPage();
		r.margins[0] = tp->getLeftMargin();
		r.margins[1] = tp->getTopMargin();
		r.margins[2] = tp->getRightMargin();
		r.margins[3] = tp->getBottomMargin();
		r.linespacing = tp->getLineSpacing();
		r.charspacing = tp->getCharSpacing();
		r.horzalign = tp->getHorzAlign();
		r.vertalign = tp->getVertAlign();
		r.lastpagescroll = tp->getLastPageScroll() ? 1 : 0;
	}
	if (TextEntryPart* te = dynamic_cast<TextEntryPart*>(cp)) {
		r.messageid = te->getMessageId();
		r.caretpos = te->getCaretPos();
	}
	if (CameraPart* cam = dynamic_cast<CameraPart*>(cp)) {
		r.viewwidth = cam->viewWidth();
		r.viewheight = cam->viewHeight();
		r.camerawidth = cam->cameraPartWidth();
		r.cameraheight = cam->cameraPartHeight();
	}
	if (GraphPart* gp = dynamic_cast<GraphPart*>(cp))
		r.novalues = gp->getNoValues();
	return r;
}

void applyPartState(CompoundPart* cp, const PartRecord& r) {
	cp->x = r.x;
	cp->y = r.y;
	cp->alpha = (uint8_t)r.alpha;
	SpritePart* sp = dynamic_cast<SpritePart*>(cp);
	if (!sp)
		return;
	if (!r.sprite.empty() && sp->getSprite() &&
		(sp->getSprite()->getName() != r.sprite || sp->getFirstImg() != r.firstimg)) {
		try {
			sp->changeSprite(r.sprite, r.firstimg);
		} catch (std::exception& ex) {
			zlog::logf("Exodus load: part sprite %s failed: %s", r.sprite.c_str(), ex.what());
		}
	}
	sp->is_transparent = r.transparent;
	try {
		sp->setBase(r.base);
		sp->setPose(r.pose);
	} catch (std::exception&) {
		// pose past the sprite file: keep the part as made
	}
	sp->setFramerate((unsigned char)r.framerate);
	sp->animation.clear();
	for (int f : r.animation)
		sp->animation.push_back((unsigned char)f);
	if (!sp->animation.empty() && r.frameno < sp->animation.size() &&
		sp->animation[r.frameno] != 255)
		sp->setFrameNo(r.frameno);
	else if (!sp->animation.empty() && r.frameno >= sp->animation.size())
		sp->animation.clear(); // finished animation
	sp->setFrameDelay(r.framedelay);
	if (TextPart* tp = dynamic_cast<TextPart*>(cp)) {
		tp->setFormat(r.margins[0], r.margins[1], r.margins[2], r.margins[3],
			r.linespacing, r.charspacing, (horizontalalign)r.horzalign,
			(verticalalign)r.vertalign, r.lastpagescroll != 0);
		tp->setText(r.text);
		if (r.page < tp->noPages())
			tp->setPage(r.page);
	}
	if (TextEntryPart* te = dynamic_cast<TextEntryPart*>(cp))
		te->setCaretPos(r.caretpos);
}

CompoundPart* createPart(Agent* a, const PartRecord& r) {
	bytestring_t hover;
	for (int f : r.hoveranimation)
		hover.push_back((unsigned char)f);
	if (r.type == "button")
		return new ButtonPart(a, r.id, r.sprite, r.firstimg, r.x, r.y, r.z, hover, r.messageid, r.option);
	if (r.type == "fixed")
		return new FixedTextPart(a, r.id, r.sprite, r.firstimg, r.x, r.y, r.z, r.fontsprite);
	if (r.type == "textentry")
		return new TextEntryPart(a, r.id, r.sprite, r.firstimg, r.x, r.y, r.z, r.messageid, r.fontsprite);
	if (r.type == "camera")
		return new CameraPart(a, r.id, r.sprite, r.firstimg, r.x, r.y, r.z,
			r.viewwidth, r.viewheight, r.camerawidth, r.cameraheight);
	if (r.type == "graph")
		return new GraphPart(a, r.id, r.sprite, r.firstimg, r.x, r.y, r.z, r.novalues);
	return new DullPart(a, r.id, r.sprite, r.firstimg, r.x, r.y, r.z);
}

AgentRecord collectAgent(Agent* a, const IdMap& ids, const fs::path& tmp) {
	AgentRecord r;
	r.id = refId(a, ids);
	r.kind = kindOf(a);
	r.family = a->family;
	r.genus = a->genus;
	r.species = a->species;
	r.plane = a->zorder;
	if (CompoundAgent* comp = dynamic_cast<CompoundAgent*>(a)) {
		r.sprite = comp->getSpriteFile();
		r.firstimg = comp->getFirstImage();
		r.imagecount = comp->getImageCount();
		if (r.sprite.empty() && comp->part(0)) {
			PartRecord p0 = collectPart(comp->part(0));
			r.sprite = p0.sprite;
			r.firstimg = p0.firstimg;
			r.imagecount = p0.imagecount;
		}
		for (auto* cp : comp->parts)
			r.parts.push_back(collectPart(cp));
	} else if (a->part(0)) {
		PartRecord p0 = collectPart(a->part(0));
		r.sprite = p0.sprite;
		r.firstimg = p0.firstimg;
		r.imagecount = p0.imagecount;
		r.parts.push_back(p0);
	}
	r.x = a->x;
	r.y = a->y;
	r.velx = isBusy(a) ? 0 : a->velx;
	r.vely = isBusy(a) ? 0 : a->vely;
	r.attr = savedAttr(a);
	r.actv = a->actv;
	for (int i = 0; i < 3; i++)
		r.clac[i] = a->clac[i];
	r.clik = a->clik;
	r.category = a->category;
	r.timerrate = a->timerrate;
	r.timerphase = a->timerrate ? a->getTimerPhase() : 0;
	r.accg = a->accg;
	r.aero = a->aero;
	r.rest = a->rest;
	r.size = a->size;
	r.thrt = a->thrt;
	r.range = a->range;
	r.falling = a->falling;
	r.paused = a->paused;
	r.visible = a->visible;
	r.avel = a->avel; r.fvel = a->fvel; r.svel = a->svel;
	r.admp = a->admp; r.fdmp = a->fdmp; r.sdmp = a->sdmp; r.spin = a->spin;
	r.spritesperrotation = a->spritesperrotation;
	r.numberrotations = a->numberrotations;
	r.friction = a->friction;
	r.perm = a->perm;
	r.elas = a->elas;
	r.bhvr = (a->cr_can_push ? 1 : 0) | (a->cr_can_pull ? 2 : 0) | (a->cr_can_stop ? 4 : 0) |
		(a->cr_can_hit ? 8 : 0) | (a->cr_can_eat ? 16 : 0) | (a->cr_can_pickup ? 32 : 0);
	r.imsk = (a->imsk_key_down ? 1 : 0) | (a->imsk_key_up ? 2 : 0) | (a->imsk_mouse_move ? 4 : 0) |
		(a->imsk_mouse_down ? 8 : 0) | (a->imsk_mouse_up ? 16 : 0) | (a->imsk_mouse_wheel ? 32 : 0) |
		(a->imsk_translated_char ? 64 : 0);
	r.emitca_index = a->emitca_index;
	r.emitca_amount = a->emitca_amount;
	if (a->has_custom_core_size) {
		r.core = true;
		r.coretop = a->custom_core_ytop;
		r.corebottom = a->custom_core_ybottom;
		r.coreleft = a->custom_core_xleft;
		r.coreright = a->custom_core_xright;
	}
	for (auto& [pose, pt] : a->carried_points)
		r.puhl.push_back({(int)pose, pt});
	for (auto& [pose, pt] : a->carry_points)
		r.pupt.push_back({(int)pose, pt});
	r.carrying = refId(a->carrying, ids);
	r.carriedby = refId(a->carriedby, ids);
	r.invehicle = refId(a->invehicle, ids);
	r.floating = refId(a->floatingagent, ids);
	r.objp = refId(a->objp, ids);
	for (auto& [slot, genome] : a->genome_slots) {
		if (!genome)
			continue;
		std::string file = fmt::format("g{}_{}.gen", r.id, slot);
		FileWriter w(tmp / "genomes" / file);
		w << *genome;
		r.genomeslots.push_back({(int)slot, file});
	}
	collectVars(a, r.vars, r.namevars, ids);
	for (auto& [id, port] : a->inports) {
		PortRecord po;
		po.input = true;
		po.id = (int)id;
		po.x = port->x;
		po.y = port->y;
		po.name = port->name;
		po.description = port->description;
		po.messageno = port->messageno;
		po.source = refId(port->source, ids);
		po.sourceid = port->sourceid;
		r.ports.push_back(po);
	}
	for (auto& [id, port] : a->outports) {
		PortRecord po;
		po.input = false;
		po.id = (int)id;
		po.x = port->x;
		po.y = port->y;
		po.name = port->name;
		po.description = port->description;
		for (auto& [dest, destid] : port->dests)
			po.dests.push_back({refId(dest, ids), (int)destid});
		r.ports.push_back(po);
	}
	if (Vehicle* v = dynamic_cast<Vehicle*>(a)) {
		r.hasCabin = true;
		r.cabin[0] = v->cabinleft;
		r.cabin[1] = v->cabintop;
		r.cabin[2] = v->cabinright;
		r.cabin[3] = v->cabinbottom;
		r.cabin[4] = v->cabinplane;
		r.capacity = v->getCapacity();
		r.bump = v->getBump();
		r.xvec = v->xvec;
		r.yvec = v->yvec;
		for (auto& passenger : v->passengers)
			r.passengers.push_back(refId(passenger, ids));
	}
	if (CallButton* cb = dynamic_cast<CallButton*>(a)) {
		r.lift = refId(cb->lift, ids);
		r.buttonid = cb->buttonid;
	}
	return r;
}

void applyAgentState(Agent* a, const AgentRecord& r, const fs::path& dir) {
	a->setClassifier((unsigned char)r.family, (unsigned char)r.genus, (unsigned short)r.species);
	if (a->zorder != r.plane)
		a->setZOrder(r.plane);
	// parts: remove extras, create missing, apply saved state
	if (CompoundAgent* comp = dynamic_cast<CompoundAgent*>(a)) {
		std::set<int> want;
		for (auto& pt : r.parts)
			want.insert(pt.id);
		std::vector<int> extra;
		for (auto* cp : comp->parts)
			if (cp->id != 0 && !want.count((int)cp->id))
				extra.push_back((int)cp->id);
		for (int id : extra) {
			try { comp->delPart(id); } catch (std::exception&) {}
		}
		for (auto& pt : r.parts) {
			CompoundPart* cp = comp->part(pt.id);
			if (!cp && pt.id != 0) {
				try {
					cp = createPart(a, pt);
					comp->addPart(cp);
				} catch (std::exception& ex) {
					zlog::logf("Exodus load: part %d of agent %d %d %d failed: %s",
						pt.id, r.family, r.genus, r.species, ex.what());
					continue;
				}
			}
			if (cp) {
				if ((int)cp->zorder != pt.z) {
					cp->zapZOrder();
					cp->zorder = pt.z;
					cp->addZOrder();
				}
				applyPartState(cp, pt);
			}
		}
	} else if (!r.parts.empty() && a->part(0)) {
		applyPartState(a->part(0), r.parts[0]);
	}
	a->attr = r.attr;
	a->actv = r.actv;
	for (int i = 0; i < 3; i++)
		a->clac[i] = r.clac[i];
	a->clik = r.clik;
	a->category = r.category;
	a->timerrate = r.timerrate;
	if (r.timerrate)
		a->setTimerPhase(r.timerphase % r.timerrate);
	a->accg = r.accg;
	a->aero = r.aero;
	a->rest = r.rest;
	a->size = r.size;
	a->thrt = r.thrt;
	a->range = r.range;
	a->falling = r.falling;
	a->paused = r.paused;
	a->visible = r.visible;
	a->avel = r.avel; a->fvel = r.fvel; a->svel = r.svel;
	a->admp = r.admp; a->fdmp = r.fdmp; a->sdmp = r.sdmp; a->spin = r.spin;
	a->spritesperrotation = r.spritesperrotation;
	a->numberrotations = r.numberrotations;
	a->friction = r.friction;
	a->perm = r.perm;
	a->elas = r.elas;
	a->cr_can_push = r.bhvr & 1;
	a->cr_can_pull = r.bhvr & 2;
	a->cr_can_stop = r.bhvr & 4;
	a->cr_can_hit = r.bhvr & 8;
	a->cr_can_eat = r.bhvr & 16;
	a->cr_can_pickup = r.bhvr & 32;
	a->imsk_key_down = r.imsk & 1;
	a->imsk_key_up = r.imsk & 2;
	a->imsk_mouse_move = r.imsk & 4;
	a->imsk_mouse_down = r.imsk & 8;
	a->imsk_mouse_up = r.imsk & 16;
	a->imsk_mouse_wheel = r.imsk & 32;
	a->imsk_translated_char = r.imsk & 64;
	a->emitca_index = r.emitca_index;
	a->emitca_amount = r.emitca_amount;
	if (r.core) {
		a->has_custom_core_size = true;
		a->custom_core_ytop = r.coretop;
		a->custom_core_ybottom = r.corebottom;
		a->custom_core_xleft = r.coreleft;
		a->custom_core_xright = r.coreright;
	}
	a->carried_points.clear();
	for (auto& [pose, pt] : r.puhl)
		a->carried_points[pose] = pt;
	a->carry_points.clear();
	for (auto& [pose, pt] : r.pupt)
		a->carry_points[pose] = pt;
	a->genome_slots.clear();
	for (auto& [slot, file] : r.genomeslots) {
		try {
			auto genome = std::make_shared<genomeFile>();
			FileReader fr(dir / "genomes" / file);
			fr >> *genome;
			a->genome_slots[slot] = genome;
		} catch (std::exception& ex) {
			zlog::logf("Exodus load: genome slot %s failed: %s", file.c_str(), ex.what());
		}
	}
	if (Vehicle* v = dynamic_cast<Vehicle*>(a); v && r.hasCabin) {
		v->setCabinRect(r.cabin[0], r.cabin[1], r.cabin[2], r.cabin[3]);
		v->cabinplane = r.cabin[4];
		v->setCapacity(r.capacity);
		v->setBump(r.bump);
		v->xvec = r.xvec;
		v->yvec = r.yvec;
	}
	a->velx = r.velx;
	a->vely = r.vely;
	a->moveTo(r.x, r.y, true);
}

Agent* createAgent(const AgentRecord& r) {
	Agent* a = nullptr;
	std::string sprite = r.sprite;
	unsigned int first = r.firstimg, count = r.imagecount;
	if (sprite.empty() && !r.parts.empty()) {
		sprite = r.parts[0].sprite;
		first = r.parts[0].firstimg;
		count = r.parts[0].imagecount;
	}
	if (r.kind == "call")
		a = new CallButton((unsigned char)r.family, (unsigned char)r.genus,
			(unsigned short)r.species, r.plane, sprite, first, count);
	else if (r.kind == "vhcl")
		a = new Vehicle((unsigned char)r.family, (unsigned char)r.genus,
			(unsigned short)r.species, r.plane, sprite, first, count);
	else if (r.kind == "comp")
		a = new CompoundAgent((unsigned char)r.family, (unsigned char)r.genus,
			(unsigned short)r.species, r.plane, sprite, first, count);
	else
		a = new SimpleAgent((unsigned char)r.family, (unsigned char)r.genus,
			(unsigned short)r.species, r.plane, sprite, first, count);
	a->finishInit();
	// A restored agent was already constructed in the saved world:
	// its constructor script must not rerun over the saved state.
	// Scripts restart from timers/messages after load (C2 rule).
	a->stopScript();
	return a;
}

void applyAgentRefs(Agent* a, const AgentRecord& r, const AgentMap& made) {
	for (int i = 0; i < 100; i++)
		a->var[i].setInt(0);
	a->name_variables.clear();
	applyVars(a, r.vars, r.namevars, made);
	a->carrying = resolveRef(r.carrying, made);
	// held by the Hand at save time: the Hand is not holding it now
	a->carriedby = r.carriedby == -2 ? AgentRef() : AgentRef(resolveRef(r.carriedby, made));
	a->invehicle = resolveRef(r.invehicle, made);
	{
		Agent* floating = resolveRef(r.floating, made);
		// Reconcile unconditionally (android21): a bootstrap-matched
		// agent whose saved attr gained the floatable bit (or a
		// created one) was never registered as floated when its
		// floatingagent was already null, so it stayed world-anchored
		// while the camera moved. floatSetup/Release are idempotent.
		if (a->floatable())
			a->floatRelease();
		a->floatingagent = floating;
		if (a->floatable())
			a->floatSetup();
	}
	a->objp = resolveRef(r.objp, made);
	// ports rebuilt exactly as saved, connections by identity
	a->inports.clear();
	a->outports.clear();
	for (auto& po : r.ports) {
		if (po.input) {
			auto port = std::make_shared<InputPort>(po.x, po.y, po.name, po.description, po.messageno);
			port->source = resolveRef(po.source, made);
			port->sourceid = po.sourceid;
			a->inports[po.id] = port;
		} else {
			auto port = std::make_shared<OutputPort>(po.x, po.y, po.name, po.description);
			for (auto& [dest, destid] : po.dests)
				if (Agent* t = resolveRef(dest, made))
					port->dests.push_back({AgentRef(t), (unsigned int)destid});
			a->outports[po.id] = port;
		}
	}
	if (CallButton* cb = dynamic_cast<CallButton*>(a)) {
		cb->lift = resolveRef(r.lift, made);
		cb->buttonid = (unsigned char)r.buttonid;
	}
}

} // namespace

fs::path saveDir() {
	const char* home = std::getenv("HOME");
	return (home && *home ? fs::path(home) : fs::path("/sdcard/Zeetures")) / "ExodusSave";
}

bool hasSave() {
	std::error_code ec;
	return fs::exists(saveDir() / "state.txt", ec);
}

bool restoredThisSession() { return s_restored; }
int lastSavedCount() { return s_lastSaved; }
int lastRestoredCount() { return s_lastRestored; }
int lastSavedAgents() { return s_lastSavedAgents; }
int lastRestoredAgents() { return s_lastRestoredAgents; }

bool saveNow(std::string& error, const char* why) {
	if (engine.version < 3) {
		error = "not an Exodus world";
		return false;
	}
	if (!s_sessionStarted) {
		// startup/shutdown before the world loaded must never
		// overwrite a good save with a partial/empty world
		error = "world not started yet";
		return false;
	}
	if (world.agents.empty()) {
		error = "nothing in the world to save";
		return false;
	}
	SaveData d;
	d.saved = timestamp();
	if (engine.camera) {
		d.hasCamera = true;
		d.cameraX = (int)engine.camera->getX();
		d.cameraY = (int)engine.camera->getY();
		d.cameraZoom = engine.zoom;
	}
	d.worldtick = world.worldtickcount;

	fs::path dir = saveDir();
	fs::path tmp = dir;
	tmp += ".new";
	std::error_code ec;
	fs::remove_all(tmp, ec);
	fs::create_directories(tmp / "genomes", ec);
	if (ec) {
		error = "couldn't create save folder: " + ec.message();
		zlog::logf("Exodus save FAILED (%s): %s", why, error.c_str());
		return false;
	}

	// Identity map first (android16): every saveable agent gets an
	// id, so variables, carrying/vehicle refs and port connections
	// restore to the same agent, not a lookalike.
	IdMap ids;
	{
		int nextId = 0;
		for (auto& ap : world.agents) {
			Agent* a = ap.get();
			if (!a || a->isDying())
				continue;
			CreatureAgent* ca = dynamic_cast<CreatureAgent*>(a);
			c2eCreature* c = ca ? dynamic_cast<c2eCreature*>(ca->getCreature()) : nullptr;
			AgentClass cls = classifyAgent(a->family == 4, ca != nullptr,
				c != nullptr, c && c->isAlive(), c && c->getGenome(),
				!a->genome_slots.empty());
			bool egg = cls == AgentClass::EggCandidate && kindOf(a) == "simp" &&
				spritePart0(a) && spritePart0(a)->getSprite();
			if (cls == AgentClass::SaveableCreature || egg || !kindOf(a).empty())
				ids[a] = nextId++;
		}
	}
	for (auto& [name, v] : world.variables) {
		if (!varIsSet(v, ids))
			continue;
		Var out = varOf(-1, v, ids);
		out.name = name;
		d.gamevars.push_back(out);
	}

	int ncreatures = 0, neggs = 0, nworldagents = 0, nskippedAgents = 0;
	// Classification counts (android15): James's android14 log saved
	// 0 creatures from a live world with no way to tell whether none
	// existed or detection failed. Every save now logs how the whole
	// agent list classified, and each creature-like agent that was
	// not saved logs its classifier and the check it failed.
	int nAgents = 0, nDying = 0, nFamily4 = 0, nCreatureAgent = 0,
		nSkeletal = 0, nCompoundCreature = 0, nC2e = 0, nAlive = 0,
		nGenome = 0, nEggCandidates = 0;
	for (auto& ap : world.agents) {
		Agent* a = ap.get();
		if (!a)
			continue;
		nAgents++;
		if (a->isDying()) {
			nDying++;
			if (a->family == 4 || dynamic_cast<CreatureAgent*>(a))
				zlog::logf("Exodus save: agent %s not saved (dying)",
					a->identify().c_str());
			continue;
		}
		CreatureAgent* ca = dynamic_cast<CreatureAgent*>(a);
		c2eCreature* c = ca ? dynamic_cast<c2eCreature*>(ca->getCreature()) : nullptr;
		if (a->family == 4)
			nFamily4++;
		if (ca)
			nCreatureAgent++;
		if (dynamic_cast<SkeletalCreature*>(a))
			nSkeletal++;
		if (dynamic_cast<CompoundCreature*>(a))
			nCompoundCreature++;
		if (c) {
			nC2e++;
			if (c->isAlive())
				nAlive++;
			if (c->getGenome())
				nGenome++;
		}
		AgentClass cls = classifyAgent(a->family == 4, ca != nullptr,
			c != nullptr, c && c->isAlive(), c && c->getGenome(),
			!a->genome_slots.empty());
		if (cls == AgentClass::EggCandidate)
			nEggCandidates++;
		if (cls != AgentClass::SaveableCreature &&
			cls != AgentClass::EggCandidate && cls != AgentClass::Other)
			zlog::logf("Exodus save: agent %s not saved (%s)",
				a->identify().c_str(),
				cls == AgentClass::Family4Only ? "family 4 but no CreatureAgent" :
				cls == AgentClass::CreatureAgentOnly ? "CreatureAgent but creature missing/not c2e" :
				cls == AgentClass::DeadCreature ? "dead creature" : "creature has no genome");
		if (cls == AgentClass::SaveableCreature) {
			SpritePart* sp = spritePart0(a); // null for SkeletalCreature (DS norm)
			CreatureRecord r;
			r.id = refId(a, ids);
			r.carrying = refId(a->carrying, ids);
			r.carriedby = refId(a->carriedby, ids);
			r.invehicle = refId(a->invehicle, ids);
			r.genome = fmt::format("c{}.gen", ncreatures);
			{
				FileWriter w(tmp / "genomes" / r.genome);
				w << *c->getGenome();
			}
			r.family = a->family;
			r.genus = a->genus;
			r.species = a->species;
			r.plane = a->zorder;
			if (sp && sp->getSprite()) {
				r.sprite = sp->getSprite()->getName();
				r.firstimg = sp->getFirstImg();
				r.imagecount = sp->getSprite()->numframes();
			}
			r.female = c->isFemale();
			r.variant = c->getVariant();
			r.stage = (int)c->getStage();
			r.age = c->getAge();
			r.ticks = c->getTicks();
			r.asleep = c->isAsleep();
			r.selected = world.selectedcreature && world.selectedcreature.get() == a;
			r.x = a->x;
			r.y = a->y;
			r.attr = a->attr;
			r.actv = a->actv;
			r.timerrate = a->timerrate;
			r.timerphase = a->getTimerPhase();
			r.moniker = world.history->findMoniker(c->getGenome());
			if (!r.moniker.empty()) {
				monikerData& m = world.history->getMoniker(r.moniker);
				r.name = m.name;
				r.mother = m.mother;
				r.father = m.father;
			}
			for (int i = 1; i < 256; i++) {
				float v = c->getChemical((unsigned char)i);
				if (v != 0.0f)
					r.chemicals.push_back({i, v});
			}
			for (int i = 0; i < 20; i++)
				r.drives[i] = c->getDrive(i);
			for (unsigned int i = 0; i < c->noOrgans(); i++) {
				auto o = c->getOrgan(i);
				r.organs.push_back({o->getInitialLifeforce(), o->getShortTermLifeforce(),
					o->getLongTermLifeforce()});
			}
			if (c2eBrain* brain = c->getBrain()) {
				for (auto& [id, lobe] : brain->lobes) {
					Lobe l;
					l.id = id;
					for (unsigned int i = 0; i < lobe->getNoNeurons(); i++) {
						c2eNeuron* n = lobe->getNeuron(i);
						std::array<float, 9> rec{};
						for (int k = 0; k < 8; k++)
							rec[k] = n->variables[k];
						rec[8] = n->input;
						l.neurons.push_back(rec);
					}
					r.lobes.push_back(std::move(l));
				}
				for (size_t i = 0; i < brain->tracts.size(); i++) {
					Tract t;
					t.index = (int)i;
					for (unsigned int j = 0; j < brain->tracts[i]->getNoDendrites(); j++) {
						c2eDendrite* dn = brain->tracts[i]->getDendrite(j);
						std::array<float, 8> rec{};
						for (int k = 0; k < 8; k++)
							rec[k] = dn->variables[k];
						t.dendrites.push_back(rec);
					}
					r.tracts.push_back(std::move(t));
				}
			}
			collectVars(a, r.vars, r.namevars, ids);
			for (auto& [slot, genome] : a->genome_slots) {
				if (!genome)
					continue;
				std::string file = fmt::format("g{}_{}.gen", r.id, slot);
				FileWriter w(tmp / "genomes" / file);
				w << *genome;
				r.genomeslots.push_back({(int)slot, file});
			}
			d.creatures.push_back(std::move(r));
			ncreatures++;
		} else if (cls == AgentClass::EggCandidate && kindOf(a) == "simp") {
			// an egg: save body + genome. Compound genome carriers
			// (splicers and the like) are world agents below, so
			// their parts survive too.
			SpritePart* sp = spritePart0(a);
			if (!sp || !sp->getSprite()) {
				zlog::logf("Exodus save: egg candidate %s not saved (no sprite part)",
					a->identify().c_str());
				continue;
			}
			for (auto& [slot, genome] : a->genome_slots) {
				if (!genome)
					continue;
				EggRecord r;
				r.id = refId(a, ids);
				r.carrying = refId(a->carrying, ids);
				r.carriedby = refId(a->carriedby, ids);
				r.invehicle = refId(a->invehicle, ids);
				r.genome = fmt::format("e{}.gen", neggs);
				{
					FileWriter w(tmp / "genomes" / r.genome);
					w << *genome;
				}
				r.genomeslot = (int)slot;
				r.family = a->family;
				r.genus = a->genus;
				r.species = a->species;
				r.plane = a->zorder;
				r.sprite = sp->getSprite()->getName();
				r.firstimg = sp->getFirstImg();
				r.imagecount = sp->getSprite()->numframes();
				r.pose = sp->getPose();
				r.x = a->x;
				r.y = a->y;
				r.attr = a->attr;
				r.actv = a->actv;
				r.timerrate = a->timerrate;
				r.timerphase = a->getTimerPhase();
				collectVars(a, r.vars, r.namevars, ids);
				for (auto& [slot2, genome2] : a->genome_slots) {
					if (!genome2 || slot2 == slot)
						continue;
					std::string file = fmt::format("g{}_{}.gen", r.id, slot2);
					FileWriter w(tmp / "genomes" / file);
					w << *genome2;
					r.genomeslots.push_back({(int)slot2, file});
				}
				d.eggs.push_back(std::move(r));
				neggs++;
				break; // primary genome in the egg record, rest as slots
			}
		} else if (!kindOf(a).empty()) {
			// Full-world agent (android16): machines, objects,
			// vehicles and the DS interface itself.
			try {
				d.agents.push_back(collectAgent(a, ids, tmp));
				nworldagents++;
			} catch (std::exception& ex) {
				nskippedAgents++;
				zlog::logf("Exodus save: agent %s not saved (%s)",
					a->identify().c_str(), ex.what());
			}
		} else if (cls == AgentClass::Other) {
			nskippedAgents++; // Hand, bubbles, blackboards: transient
		}
	}
	zlog::logf("Exodus save scan (%s): %d agents, %d dying, %d family4, "
		"%d CreatureAgent (%d skeletal, %d compound), %d c2eCreature, "
		"%d alive, %d with genome, %d egg candidates -> %d creatures, %d eggs, %d world agents (%d skipped)",
		why, nAgents, nDying, nFamily4, nCreatureAgent, nSkeletal,
		nCompoundCreature, nC2e, nAlive, nGenome, nEggCandidates,
		ncreatures, neggs, nworldagents, nskippedAgents);
	// Empty-save guard: never overwrite a previous save that has
	// creatures/eggs with one that has none (quitting a fresh world
	// before anything hatched). Keeping the old save is success --
	// the quit proceeds, the population survives.
	if (ncreatures == 0 && neggs == 0) {
		int exCreatures, exEggs;
		existingCounts(exCreatures, exEggs);
		if (emptySaveWouldClobber(ncreatures, neggs, exCreatures, exEggs)) {
			s_lastSaved = exCreatures;
			zlog::logf("Exodus save skipped (%s): world has no creatures or eggs; "
				"keeping previous save (%d creatures, %d eggs)",
				why, exCreatures, exEggs);
		} else if (nworldagents == 0) {
			fs::remove_all(tmp, ec);
			s_lastSaved = 0;
			zlog::logf("Exodus save skipped (%s): no creatures or eggs to save", why);
			return true;
		} else {
			// a world with machines/interface but no creatures yet
			// still saves (full-world resume), as long as it is not
			// clobbering a populated save (handled above)
			zlog::logf("Exodus save (%s): no creatures or eggs, saving %d world agents",
				why, nworldagents);
		}
		if (emptySaveWouldClobber(ncreatures, neggs, exCreatures, exEggs)) {
			fs::remove_all(tmp, ec);
			return true;
		}
	}

	{
		std::ofstream out(tmp / "state.txt", std::ios::binary);
		writeSave(out, d);
		out.close();
		if (!out) {
			error = "couldn't write the save file";
			zlog::logf("Exodus save FAILED (%s): %s", why, error.c_str());
			return false;
		}
	}
	// atomic swap, like the C1/C2 world save
	fs::path old = dir;
	old += ".old";
	fs::remove_all(old, ec);
	if (fs::exists(dir))
		fs::rename(dir, old, ec);
	fs::rename(tmp, dir, ec);
	if (ec) {
		error = "couldn't put the new save in place: " + ec.message();
		zlog::logf("Exodus save FAILED (%s): %s", why, error.c_str());
		return false;
	}
	fs::remove_all(old, ec);
	s_lastSaved = ncreatures;
	s_lastSavedAgents = nworldagents;
	zlog::logf("Exodus save written (%s): %d creatures, %d eggs, %d world agents, %zu game vars -> %s",
		why, ncreatures, neggs, nworldagents, d.gamevars.size(), (dir / "state.txt").string().c_str());
	return true;
}

namespace {

Agent* restoreCreature(const fs::path& dir, const CreatureRecord& r, std::string& error) {
	auto genome = std::make_shared<genomeFile>();
	{
		FileReader fr(dir / "genomes" / r.genome);
		fr >> *genome;
	}
	if (genome->getVersion() != 3) {
		error = "genome is not version 3";
		return nullptr;
	}
	// NEWC recipe (caosVM_creatures.cpp): DS creatures are
	// SkeletalCreature; appearance comes from genome/breed, not a
	// sprite file.
	SkeletalCreature* a = new SkeletalCreature((unsigned char)r.family);
	c2eCreature* c = nullptr;
	try {
		c = new c2eCreature(genome, r.female, (unsigned char)r.variant, a);
		a->setCreature(c);
	} catch (...) {
		delete a;
		throw;
	}
	a->finishInit();
	a->stopScript(); // restored, not newly constructed (see createAgent)
	// History record under the SAVED moniker from the start
	// (android21): the old generate-then-rename queued script 127
	// (life event) carrying the generated moniker, which no longer
	// existed when it ran -- HIST TYPE asserted in the Life event
	// factory and the DS creature window never refreshed.
	std::string mon = world.history->ensureMoniker(genome, r.moniker);
	if (!mon.empty() && world.history->getMoniker(mon).events.empty()) {
		world.history->getMoniker(mon).addEvent(2, "", "saved");
		world.history->getMoniker(mon).moveToAgent(AgentRef(a));
	}
	if (!mon.empty()) {
		monikerData& m = world.history->getMoniker(mon);
		if (!r.name.empty())
			m.name = r.name;
		m.mother = r.mother;
		m.father = r.father;
		m.moveToCreature(AgentRef(a));
	}
	// Age through stages so each stage's genes switch on, as in
	// life, then mark it born -- quietly, as the C1/C2 world save
	// restore does (WorldSave.cpp buildCreature). Without born()
	// a restored creature's moniker status stayed "creature" (2)
	// instead of "born creature" (3), gender/variant were unset,
	// no born life event fired (script 127, which interface
	// scripts listen for), and tickage stayed false so it never
	// aged: the DS creature window listed none of them after a
	// reload (James, android19 screenshot).
	{
		bool wasquiet = world.history->quiet;
		world.history->quiet = true; // stages/birth reached before, not now
		for (int s = 0; s < r.stage && s < 6; s++)
			c->ageCreature();
		c->born();
		world.history->quiet = wasquiet;
	}
	if (!mon.empty()) {
		monikerData& m = world.history->getMoniker(mon);
		if (m.name.empty())
			m.name = world.history->nextDefaultName(mon);
		zlog::logf("Exodus load: creature %s registered born (status %d, name %s)",
			mon.c_str(), (int)m.getStatus(), m.name.c_str());
	}
	// lobes/tracts that switched on after baby were created by
	// processGenes but never inited (brain->init only ran in the
	// ctor); init exactly those before overwriting learned state
	if (c->getBrain())
		c->getBrain()->init();
	c->restoreLifeCounters(r.ticks, r.age);
	// chemistry / drives: adjust by delta (setters clamp 0..1)
	for (auto& [id, v] : r.chemicals)
		c->adjustChemical((unsigned char)id, v - c->getChemical((unsigned char)id));
	for (int i = 0; i < 20; i++)
		c->adjustDrive(i, r.drives[i] - c->getDrive(i));
	for (size_t i = 0; i < r.organs.size() && i < c->noOrgans(); i++)
		c->getOrgan((unsigned int)i)->restoreLifeforce(r.organs[i][0], r.organs[i][1], r.organs[i][2]);
	// brain: learned neuron/dendrite variables by lobe id / tract index
	if (c2eBrain* brain = c->getBrain()) {
		for (auto& l : r.lobes) {
			auto it = brain->lobes.find(l.id);
			if (it == brain->lobes.end())
				continue;
			c2eLobe* lobe = it->second;
			for (size_t i = 0; i < l.neurons.size() && i < lobe->getNoNeurons(); i++) {
				c2eNeuron* n = lobe->getNeuron((unsigned int)i);
				for (int k = 0; k < 8; k++)
					n->variables[k] = l.neurons[i][k];
				n->input = l.neurons[i][8];
			}
		}
		for (auto& t : r.tracts) {
			if (t.index < 0 || (size_t)t.index >= brain->tracts.size())
				continue;
			c2eTract* tract = brain->tracts[t.index];
			for (size_t i = 0; i < t.dendrites.size() && i < tract->getNoDendrites(); i++) {
				c2eDendrite* dn = tract->getDendrite((unsigned int)i);
				for (int k = 0; k < 8; k++)
					dn->variables[k] = t.dendrites[i][k];
			}
		}
	}
	a->zorder = r.plane;
	a->attr = r.attr;
	a->actv = r.actv;
	a->timerrate = r.timerrate;
	if (r.timerrate) a->setTimerPhase(r.timerphase % r.timerrate);
	// vars/refs applied by caller once every saved agent exists
	for (auto& [slot, file] : r.genomeslots) {
		try {
			auto g = std::make_shared<genomeFile>();
			FileReader fr(dir / "genomes" / file);
			fr >> *g;
			a->genome_slots[slot] = g;
		} catch (std::exception&) {}
	}
	a->moveTo(r.x, r.y, true);
	if (r.asleep)
		c->setAsleep(true);
	if (r.selected)
		world.selectCreature(AgentRef(a).lock());
	zlog::logf("Exodus load: restored creature %s (%s, stage %d, age %u) at %.0f,%.0f",
		mon.c_str(), r.name.empty() ? "unnamed" : r.name.c_str(), r.stage, r.age, r.x, r.y);
	return a;
}

Agent* restoreEgg(const fs::path& dir, const EggRecord& r) {
	auto genome = std::make_shared<genomeFile>();
	{
		FileReader fr(dir / "genomes" / r.genome);
		fr >> *genome;
	}
	SimpleAgent* a = new SimpleAgent((unsigned char)r.family, (unsigned char)r.genus,
		(unsigned short)r.species, r.plane, r.sprite, r.firstimg, r.imagecount);
	a->finishInit();
	a->stopScript();
	a->genome_slots[r.genomeslot] = genome;
	for (auto& [slot, file] : r.genomeslots) {
		try {
			auto g = std::make_shared<genomeFile>();
			FileReader fr(dir / "genomes" / file);
			fr >> *g;
			a->genome_slots[slot] = g;
		} catch (std::exception&) {}
	}
	a->attr = r.attr;
	a->actv = r.actv;
	a->timerrate = r.timerrate;
	if (r.timerrate) a->setTimerPhase(r.timerphase % r.timerrate);
	if (SpritePart* sp = spritePart0(a))
		sp->setPose(r.pose);
	a->moveTo(r.x, r.y, true);
	zlog::logf("Exodus load: restored egg %d %d %d at %.0f,%.0f", r.family, r.genus, r.species, r.x, r.y);
	return a;
}

void setAside(const fs::path& dir, const std::string& why) {
	fs::path kept = dir;
	kept += ".unreadable-" + datestamp();
	std::error_code ec;
	fs::rename(dir, kept, ec);
	zlog::logf("Exodus save unreadable (%s): set aside to %s, starting fresh",
		why.c_str(), ec ? "(could not move it)" : kept.string().c_str());
}

} // namespace

bool loadAfterBootstrap() {
	if (engine.version < 3)
		return false;
	s_sessionStarted = true;
	fs::path dir = saveDir();
	if (!hasSave()) {
		zlog::logf("Exodus load: no save at %s, fresh world", (dir / "state.txt").string().c_str());
		return false;
	}
	SaveData d;
	std::string error;
	{
		std::ifstream in(dir / "state.txt", std::ios::binary);
		if (!in || !parseSave(in, d, error)) {
			setAside(dir, error.empty() ? "could not open" : error);
			return false;
		}
	}
	zlog::logf("Exodus load: save from %s has %zu creatures, %zu eggs, %zu world agents, %zu game vars",
		d.saved.c_str(), d.creatures.size(), d.eggs.size(), d.agents.size(), d.gamevars.size());
	if (d.skippedVarLines)
		zlog::logf("Exodus load: skipped %d malformed variable line(s), first: %s",
			d.skippedVarLines, d.firstSkippedVar.c_str());
	if (d.skippedAgents)
		zlog::logf("Exodus load: skipped %d malformed agent record(s); creatures/eggs still restore",
			d.skippedAgents);
	// Camera first (android21): floated interface agents are saved at
	// absolute world positions (screen offset + saved camera). Moving
	// the camera after applying them shifted every floated agent by
	// the bootstrap->saved camera delta -- the little interface box
	// wandered further across the screen on every reload.
	if (d.hasCamera && engine.camera)
		engine.camera->moveTo(d.cameraX, d.cameraY);
	AgentMap made; // saved id -> live agent, for every reference
	// GAME variables back (bootstrap set its own; saved values win).
	// Agent-valued ones resolve after agents exist, below.
	for (auto& v : d.gamevars) {
		if (v.type == 'a')
			continue;
		caosValue out;
		if (v.type == 'i')
			out.setInt((int)v.i);
		else if (v.type == 'f')
			out.setFloat((float)v.f);
		else if (v.type == 'b') {
			bytestring_t bs;
			for (int b : v.bytes)
				bs.push_back((unsigned char)b);
			out.setByteStr(bs);
		} else if (v.type == 'v')
			out.setVector(Vector<float>((float)v.vx, (float)v.vy));
		else
			out.setString(v.s);
		world.variables[v.name] = out;
	}
	// Bootstrap starter creatures are replaced by the saved
	// population -- and, in a full-world save, by its absence too.
	if (!d.creatures.empty() || !d.agents.empty()) {
		int starters = 0;
		for (auto& ap : world.agents) {
			Agent* a = ap.get();
			if (a && !a->isDying() &&
				(dynamic_cast<CreatureAgent*>(a) || a->family == 4)) {
				a->kill();
				starters++;
			}
		}
		if (starters)
			zlog::logf("Exodus load: removed %d bootstrap starter creature(s)", starters);
	}
	int restored = 0, failed = 0;
	for (auto& r : d.creatures) {
		try {
			std::string err;
			if (Agent* a = restoreCreature(dir, r, err)) {
				restored++;
				if (r.id >= 0)
					made[r.id] = a;
			} else {
				failed++;
				zlog::logf("Exodus load: creature restore failed: %s", err.c_str());
			}
		} catch (std::exception& ex) {
			failed++;
			zlog::logf("Exodus load: creature restore threw: %s", ex.what());
		}
	}
	int eggs = 0;
	for (auto& r : d.eggs) {
		try {
			if (Agent* a = restoreEgg(dir, r)) {
				eggs++;
				if (r.id >= 0)
					made[r.id] = a;
			}
		} catch (std::exception& ex) {
			failed++;
			zlog::logf("Exodus load: egg restore threw: %s", ex.what());
		}
	}
	// Full-world agents (android16): match saved agents to the
	// bootstrapped world by fingerprint/occurrence and update them
	// in place (the DS interface keeps its real parts and scripts);
	// create saved agents with no counterpart; remove bootstrap
	// agents the saved world no longer had. No duplication.
	int agentsRestored = 0, agentsCreated = 0, agentsRemoved = 0, agentsFailed = 0;
	std::vector<Agent*> createdAgents;
	if (!d.agents.empty()) {
		std::vector<Agent*> live;
		std::vector<std::string> livePrints, savedPrints;
		for (auto& ap : world.agents) {
			Agent* a = ap.get();
			if (!a || a->isDying() || kindOf(a).empty())
				continue;
			// restored eggs are simple agents too; they are already
			// in `made` and must not be matched/removed as bootstrap
			bool isRestored = false;
			for (auto& [id, m] : made)
				if (m == a)
					isRestored = true;
			if (isRestored)
				continue;
			live.push_back(a);
			livePrints.push_back(liveFingerprint(a));
		}
		for (auto& r : d.agents)
			savedPrints.push_back(savedFingerprint(r));
		std::vector<int> match = matchSavedAgents(savedPrints, livePrints);
		std::set<Agent*> matchedLive;
		for (size_t i = 0; i < d.agents.size(); i++) {
			AgentRecord& r = d.agents[i];
			Agent* a = nullptr;
			if (match[i] >= 0) {
				a = live[match[i]];
				matchedLive.insert(a);
			} else {
				try {
					a = createAgent(r);
					agentsCreated++;
					createdAgents.push_back(a);
				} catch (std::exception& ex) {
					agentsFailed++;
					zlog::logf("Exodus load: agent %d %d %d create failed: %s",
						r.family, r.genus, r.species, ex.what());
					continue;
				}
			}
			try {
				applyAgentState(a, r, dir);
				agentsRestored++;
				if (r.id >= 0)
					made[r.id] = a;
			} catch (std::exception& ex) {
				agentsFailed++;
				zlog::logf("Exodus load: agent %d %d %d apply failed: %s",
					r.family, r.genus, r.species, ex.what());
				if (r.id >= 0)
					made[r.id] = a; // references still resolve to it
			}
		}
		for (Agent* a : live) {
			if (!matchedLive.count(a) && !a->isDying()) {
				a->kill();
				agentsRemoved++;
			}
		}
		zlog::logf("Exodus load: world agents %d restored (%d created, %d bootstrap removed, %d failed)",
			agentsRestored, agentsCreated, agentsRemoved, agentsFailed);
	}
	// Variables and relationships last, once every agent exists.
	for (auto& r : d.creatures) {
		auto it = made.find(r.id);
		if (it == made.end())
			continue;
		Agent* a = it->second;
		for (int i = 0; i < 100; i++)
			a->var[i].setInt(0);
		a->name_variables.clear();
		applyVars(a, r.vars, r.namevars, made);
		a->carrying = resolveRef(r.carrying, made);
		a->carriedby = r.carriedby == -2 ? AgentRef() : AgentRef(resolveRef(r.carriedby, made));
		a->invehicle = resolveRef(r.invehicle, made);
	}
	for (auto& r : d.eggs) {
		auto it = made.find(r.id);
		if (it == made.end())
			continue;
		Agent* a = it->second;
		for (int i = 0; i < 100; i++)
			a->var[i].setInt(0);
		a->name_variables.clear();
		applyVars(a, r.vars, r.namevars, made);
		a->carrying = resolveRef(r.carrying, made);
		a->carriedby = r.carriedby == -2 ? AgentRef() : AgentRef(resolveRef(r.carriedby, made));
		a->invehicle = resolveRef(r.invehicle, made);
	}
	for (auto& r : d.agents) {
		auto it = made.find(r.id);
		if (it != made.end())
			applyAgentRefs(it->second, r, made);
	}
	// vehicle passengers back aboard
	for (auto& r : d.agents) {
		auto it = made.find(r.id);
		if (it == made.end())
			continue;
		Vehicle* v = dynamic_cast<Vehicle*>(it->second);
		if (!v)
			continue;
		v->passengers.clear();
		for (int pid : r.passengers) {
			Agent* passenger = resolveRef(pid, made);
			if (passenger && !passenger->isDying()) {
				v->passengers.push_back(AgentRef(passenger));
				passenger->invehicle = AgentRef(v);
			}
		}
	}
	for (auto& v : d.gamevars) {
		if (v.type != 'a')
			continue;
		if (Agent* t = resolveRef(v.agent, made)) {
			caosValue out;
			out.setAgent(t);
			world.variables[v.name] = out;
		}
	}
	// Created agents enter scope, as objects made during play do;
	// matched bootstrap agents already did during bootstrap.
	for (Agent* a : createdAgents)
		if (!a->isDying()) {
			if (a->floatable())
				a->floatSetup(); // interface agents follow the camera
			a->queueScript(7);
		}
	s_restored = restored > 0 || eggs > 0 || agentsRestored > 0;
	s_lastRestored = restored;
	s_lastRestoredAgents = agentsRestored;
	if (restored > 0)
		s_welcomeScanTicks = 200; // dismiss DS welcome starter dialog
	zlog::logf("Exodus load done: %d creatures, %d eggs, %d world agents restored, %d failed",
		restored, eggs, agentsRestored, failed + agentsFailed);
	return s_restored;
}

void tickPending() {
	if (s_welcomeScanTicks <= 0)
		return;
	s_welcomeScanTicks--;
	// The DS welcome dialog ("Welcome to DOCKING STATION", starter
	// Norn/egg choices) must not offer starters over a restored
	// population. Identify it by its text parts and kill it, as
	// choosing "Just let me into the game" would dismiss it.
	for (auto& ap : world.agents) {
		Agent* a = ap.get();
		if (!a || a->isDying())
			continue;
		CompoundAgent* ca = dynamic_cast<CompoundAgent*>(a);
		if (!ca)
			continue;
		for (unsigned int i = 0; i < ca->partCount(); i++) {
			TextPart* tp = dynamic_cast<TextPart*>(ca->part(i));
			if (!tp)
				continue;
			const std::string& t = tp->getText();
			if (t.find("DOCKING STATION") != std::string::npos ||
				t.find("Welcome to") != std::string::npos) {
				zlog::logf("Exodus load: dismissing DS welcome dialog agent %s (saved creatures restored)",
					a->identify().c_str());
				a->kill();
				s_welcomeScanTicks = 0;
				return;
			}
		}
	}
}

} // namespace ExodusSave
