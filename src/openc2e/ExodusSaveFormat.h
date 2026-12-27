#pragma once

// Exodus (C3/DS, version 3) save format: creatures + eggs + GAME
// variables + camera (Tier A, android14) and, since android16, every
// saveable world agent -- machines, objects, vehicles and the DS
// interface -- with parts, variables (including agent references),
// ports and carrying/vehicle relationships, in the same text
// conventions as the C1/C2 world save (WorldSave.cpp). Pure record
// structs + write/parse, no engine dependencies, so host tests can
// round-trip synthetic records. Engine glue is in ExodusSave.cpp.
// Script VM mid-script state is not saved: scripts restart and
// timers resume from their saved phase (the C2 rule).

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace exodussave {

// CAOS null comparison (android21): DS/C3 scripts keep agent
// references in OV variables that start as integer 0, then test
// "doif ov16 = null" / "ov00 ne null". Null IS agent 0, so int 0
// equals a null agent and any nonzero int / live agent does not.
// Throwing here killed Ant/Bee/Wasp/Bacteria/etc timer scripts.
inline bool caosIntEqualsAgent(long long i, bool agentIsNull) {
	return i == 0 && agentIsNull;
}
// TRCK log dedupe (android21): a creature-cam script TRCKs the
// same agent every tick (4426 identical lines in James's log).
// Log only when the tracked classifier/style actually changes.
struct TrckLogDedupe {
	int family = -1, genus = -1, species = -1, style = -1;
	bool shouldLog(int f, int g, int s, int st) {
		if (f == family && g == genus && s == species && st == style)
			return false;
		family = f; genus = g; species = s; style = st;
		return true;
	}
};

inline const char* magic() { return "zeetures-exodus-save 1"; }

struct Var {
	int index = 0; // OV index, or -1 for a named/GAME variable
	std::string name; // GAME/name variable name (index == -1)
	char type = 'i'; // i, f, s, a (agent id), b (bytestring), v (vector)
	long long i = 0;
	double f = 0;
	std::string s;
	int agent = -1; // type a: saved-agent id, -2 = the Hand
	std::vector<int> bytes; // type b
	double vx = 0, vy = 0; // type v
};

struct Lobe {
	std::string id;
	// per neuron: variables[8] + input
	std::vector<std::array<float, 9>> neurons;
};

struct Tract {
	int index = 0;
	std::vector<std::array<float, 8>> dendrites;
};

struct CreatureRecord {
	int id = -1;
	int carrying = -1, carriedby = -1, invehicle = -1;
	std::string genome; // file name under genomes/
	int family = 4, genus = 1, species = 1;
	unsigned int plane = 0;
	std::string sprite;
	unsigned int firstimg = 0, imagecount = 0;
	bool female = false;
	unsigned int variant = 0;
	int stage = 0;
	unsigned int age = 0, ticks = 0;
	bool asleep = false, selected = false;
	float x = 0, y = 0;
	unsigned int attr = 0;
	int actv = 0;
	unsigned int timerrate = 0, timerphase = 0;
	std::string moniker, name, mother, father;
	std::vector<std::pair<int, float>> chemicals; // nonzero only
	std::array<float, 20> drives{};
	std::vector<std::array<float, 3>> organs; // lifeforce, short, long
	std::vector<Lobe> lobes;
	std::vector<Tract> tracts;
	std::vector<Var> vars;
	std::vector<Var> namevars;
	std::vector<std::pair<int, std::string>> genomeslots;
};

struct EggRecord {
	int id = -1;
	int carrying = -1, carriedby = -1, invehicle = -1;
	std::string genome;
	int genomeslot = 0;
	int family = 3, genus = 4, species = 0;
	unsigned int plane = 0;
	std::string sprite;
	unsigned int firstimg = 0, imagecount = 0, pose = 0;
	float x = 0, y = 0;
	unsigned int attr = 0;
	int actv = 0;
	unsigned int timerrate = 0, timerphase = 0;
	std::vector<Var> vars;
	std::vector<Var> namevars;
	std::vector<std::pair<int, std::string>> genomeslots;
};

struct PartRecord {
	int id = 0;
	std::string type = "dull"; // dull button fixed textentry camera graph
	int x = 0, y = 0, z = 0;
	int alpha = 255;
	std::string sprite;
	unsigned int firstimg = 0, imagecount = 0;
	unsigned int base = 0, pose = 0, frameno = 0;
	int framerate = 1;
	unsigned int framedelay = 0;
	std::vector<int> animation;
	std::vector<int> hoveranimation; // button
	int messageid = 0, option = 0; // button / textentry
	std::string text, fontsprite; // text parts
	unsigned int page = 0, caretpos = 0;
	int margins[4] = {8, 8, 8, 8};
	int linespacing = 0, charspacing = 0, horzalign = 0, vertalign = 0, lastpagescroll = 0;
	unsigned int viewwidth = 0, viewheight = 0, camerawidth = 0, cameraheight = 0; // camera
	unsigned int novalues = 0; // graph
	bool transparent = true;
};

struct PortRecord {
	int id = 0;
	bool input = true;
	int x = 0, y = 0;
	std::string name, description;
	int messageno = 0; // input
	int source = -1, sourceid = -1; // input connection
	std::vector<std::pair<int, int>> dests; // output: agent id, port id
};

struct AgentRecord {
	int id = -1;
	std::string kind = "simp"; // simp comp vhcl call
	int family = 0, genus = 0, species = 0;
	unsigned int plane = 0;
	std::string sprite; // compound base sprite
	unsigned int firstimg = 0, imagecount = 0;
	float x = 0, y = 0, velx = 0, vely = 0;
	unsigned int attr = 0;
	int actv = 0;
	int clac[3] = {-1, -1, -1};
	int clik = -1, category = 0;
	unsigned int timerrate = 0, timerphase = 0;
	float accg = 0, range = 0;
	int aero = 0, rest = 0, size = 0, thrt = 0;
	float avel = 0, fvel = 0, svel = 0, admp = 0, fdmp = 0, sdmp = 0, spin = 0;
	unsigned int spritesperrotation = 0, numberrotations = 0, friction = 0;
	int perm = 0, elas = 0;
	bool falling = false, paused = false, visible = true;
	int bhvr = 0, imsk = 0;
	int emitca_index = -1;
	float emitca_amount = 0;
	bool core = false;
	float coretop = 0, corebottom = 0, coreleft = 0, coreright = 0;
	std::vector<std::pair<int, std::pair<int, int>>> puhl, pupt;
	int carrying = -1, carriedby = -1, invehicle = -1, floating = -1, objp = -1;
	std::vector<std::pair<int, std::string>> genomeslots; // slot, file
	std::vector<Var> vars, namevars;
	std::vector<PartRecord> parts;
	std::vector<PortRecord> ports;
	// vehicle
	bool hasCabin = false;
	int cabin[5] = {0, 0, 0, 0, 1};
	unsigned int capacity = 0, bump = 0;
	int xvec = 0, yvec = 0;
	std::vector<int> passengers;
	// call button
	int lift = -1, buttonid = 0;
	bool bad = false; // malformed on read: skipped, never fatal
};

struct SaveData {
	std::string saved;
	bool hasCamera = false;
	int cameraX = 0, cameraY = 0;
	float cameraZoom = 1;
	unsigned int worldtick = 0;
	std::vector<Var> gamevars;
	std::vector<CreatureRecord> creatures;
	std::vector<EggRecord> eggs;
	std::vector<AgentRecord> agents; // android16 full-world agents
	int skippedAgents = 0;
	// reader tolerance (android15): malformed var lines are skipped,
	// never a reason to reject the whole save
	int skippedVarLines = 0;
	std::string firstSkippedVar;
};

inline std::string escapeLine(const std::string& t) {
	std::string o;
	for (char ch : t) {
		if (ch == '\\')
			o += "\\\\";
		else if (ch == '\n')
			o += "\\n";
		else if (ch == '\r')
			o += "\\r";
		else
			o += ch;
	}
	return o;
}

inline std::string unescapeLine(const std::string& t) {
	std::string o;
	for (size_t i = 0; i < t.size(); i++) {
		if (t[i] == '\\' && i + 1 < t.size()) {
			char n = t[++i];
			o += (n == 'n' ? '\n' : n == 'r' ? '\r' : n == 's' ? ' ' : n == 't' ? '\t' : n);
		} else
			o += t[i];
	}
	return o;
}

// Single-token escaping for fields the parser reads with >> (variable
// names above all): spaces/tabs must not split the token. android14
// wrote GAME variable names raw -- DS names contain spaces
// ("gamevar DS norn count i 3"), so its own save was rejected as a
// "bad gamevar line" and set aside. Empty strings encode as \e
// (a literal backslash-e in the value encodes as \\e, distinct).
inline std::string escapeToken(const std::string& t) {
	if (t.empty())
		return "\\e";
	std::string o;
	for (char ch : t) {
		if (ch == '\\')
			o += "\\\\";
		else if (ch == ' ')
			o += "\\s";
		else if (ch == '\t')
			o += "\\t";
		else if (ch == '\n')
			o += "\\n";
		else if (ch == '\r')
			o += "\\r";
		else
			o += ch;
	}
	return o;
}

inline std::string unescapeToken(const std::string& t) {
	if (t == "\\e")
		return "";
	return unescapeLine(t);
}

inline std::string fmtFloat(double v) {
	if (!std::isfinite(v))
		v = 0;
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%.9g", v);
	return buf;
}

inline void writeVar(std::ostream& out, const char* key, const Var& v) {
	out << key << ' ';
	if (v.index >= 0)
		out << v.index;
	else
		out << escapeToken(v.name);
	out << ' ' << v.type << ' ';
	if (v.type == 'i')
		out << v.i;
	else if (v.type == 'f')
		out << fmtFloat(v.f);
	else if (v.type == 'a')
		out << v.agent;
	else if (v.type == 'v')
		out << fmtFloat(v.vx) << ' ' << fmtFloat(v.vy);
	else if (v.type == 'b') {
		out << v.bytes.size();
		for (int b : v.bytes)
			out << ' ' << b;
	} else
		out << escapeLine(v.s);
	out << '\n';
}

inline void writeSave(std::ostream& out, const SaveData& d) {
	out << magic() << '\n';
	out << "saved " << d.saved << '\n';
	if (d.hasCamera)
		out << "camera " << d.cameraX << ' ' << d.cameraY << ' ' << fmtFloat(d.cameraZoom) << '\n';
	out << "worldtick " << d.worldtick << '\n';
	for (auto& v : d.gamevars)
		writeVar(out, "gamevar", v);
	for (auto& c : d.creatures) {
		out << "creature\n";
		out << "id " << c.id << " refs " << c.carrying << ' ' << c.carriedby << ' ' << c.invehicle << '\n';
		out << "genome " << c.genome << '\n';
		out << "classifier " << c.family << ' ' << c.genus << ' ' << c.species << '\n';
		out << "plane " << c.plane << '\n';
		out << "sprite " << escapeToken(c.sprite) << ' ' << c.firstimg << ' ' << c.imagecount << '\n';
		out << "sex " << (c.female ? 2 : 1) << " variant " << c.variant << " stage " << c.stage << '\n';
		out << "age " << c.age << " ticks " << c.ticks << " asleep " << (c.asleep ? 1 : 0)
			<< " selected " << (c.selected ? 1 : 0) << '\n';
		out << "pos " << fmtFloat(c.x) << ' ' << fmtFloat(c.y) << '\n';
		out << "attr " << c.attr << " actv " << c.actv << " timer " << c.timerrate << " phase " << c.timerphase << '\n';
		out << "moniker " << (c.moniker.empty() ? "-" : escapeToken(c.moniker)) << '\n';
		out << "name " << escapeLine(c.name) << '\n';
		out << "parents " << (c.mother.empty() ? "-" : escapeToken(c.mother)) << ' '
			<< (c.father.empty() ? "-" : escapeToken(c.father)) << '\n';
		for (auto& [id, val] : c.chemicals)
			out << "chem " << id << ' ' << fmtFloat(val) << '\n';
		out << "drives";
		for (float v : c.drives)
			out << ' ' << fmtFloat(v);
		out << '\n';
		for (auto& o : c.organs)
			out << "organ " << fmtFloat(o[0]) << ' ' << fmtFloat(o[1]) << ' ' << fmtFloat(o[2]) << '\n';
		for (auto& l : c.lobes) {
			out << "lobe " << escapeToken(l.id) << ' ' << l.neurons.size() << '\n';
			for (auto& n : l.neurons) {
				out << "neuron";
				for (float v : n)
					out << ' ' << fmtFloat(v);
				out << '\n';
			}
		}
		for (auto& t : c.tracts) {
			out << "tract " << t.index << ' ' << t.dendrites.size() << '\n';
			for (auto& dn : t.dendrites) {
				out << "dendrite";
				for (float v : dn)
					out << ' ' << fmtFloat(v);
				out << '\n';
			}
		}
		for (auto& v : c.vars)
			writeVar(out, "var", v);
		for (auto& v : c.namevars)
			writeVar(out, "namevar", v);
		for (auto& [slot, file] : c.genomeslots)
			out << "genomeslot " << slot << ' ' << escapeToken(file) << '\n';
		out << "end\n";
	}
	for (auto& e : d.eggs) {
		out << "egg\n";
		out << "id " << e.id << " refs " << e.carrying << ' ' << e.carriedby << ' ' << e.invehicle << '\n';
		out << "genome " << e.genome << " slot " << e.genomeslot << '\n';
		out << "classifier " << e.family << ' ' << e.genus << ' ' << e.species << '\n';
		out << "plane " << e.plane << '\n';
		out << "sprite " << escapeToken(e.sprite) << ' ' << e.firstimg << ' ' << e.imagecount
			<< " pose " << e.pose << '\n';
		out << "pos " << fmtFloat(e.x) << ' ' << fmtFloat(e.y) << '\n';
		out << "attr " << e.attr << " actv " << e.actv << " timer " << e.timerrate << " phase " << e.timerphase << '\n';
		for (auto& v : e.vars)
			writeVar(out, "var", v);
		for (auto& v : e.namevars)
			writeVar(out, "namevar", v);
		for (auto& [slot, file] : e.genomeslots)
			out << "genomeslot " << slot << ' ' << escapeToken(file) << '\n';
		out << "end\n";
	}
	for (auto& a : d.agents) {
		out << "agent\n";
		out << "id " << a.id << " kind " << a.kind << '\n';
		out << "classifier " << a.family << ' ' << a.genus << ' ' << a.species << '\n';
		out << "plane " << a.plane << '\n';
		out << "sprite " << escapeToken(a.sprite) << ' ' << a.firstimg << ' ' << a.imagecount << '\n';
		out << "pos " << fmtFloat(a.x) << ' ' << fmtFloat(a.y) << " vel " << fmtFloat(a.velx) << ' ' << fmtFloat(a.vely) << '\n';
		out << "attr " << a.attr << " actv " << a.actv << " timer " << a.timerrate << " phase " << a.timerphase << '\n';
		out << "clac " << a.clac[0] << ' ' << a.clac[1] << ' ' << a.clac[2] << " clik " << a.clik
			<< " category " << a.category << '\n';
		out << "physics " << fmtFloat(a.accg) << ' ' << a.aero << ' ' << a.rest << ' ' << a.size << ' '
			<< a.thrt << ' ' << fmtFloat(a.range) << ' ' << (a.falling ? 1 : 0) << ' '
			<< (a.paused ? 1 : 0) << ' ' << (a.visible ? 1 : 0) << '\n';
		out << "motion " << fmtFloat(a.avel) << ' ' << fmtFloat(a.fvel) << ' ' << fmtFloat(a.svel) << ' '
			<< fmtFloat(a.admp) << ' ' << fmtFloat(a.fdmp) << ' ' << fmtFloat(a.sdmp) << ' '
			<< fmtFloat(a.spin) << ' ' << a.spritesperrotation << ' ' << a.numberrotations << ' '
			<< a.friction << ' ' << a.perm << ' ' << a.elas << '\n';
		out << "flags " << a.bhvr << ' ' << a.imsk << " emitca " << a.emitca_index << ' '
			<< fmtFloat(a.emitca_amount) << '\n';
		if (a.core)
			out << "core " << fmtFloat(a.coretop) << ' ' << fmtFloat(a.corebottom) << ' '
				<< fmtFloat(a.coreleft) << ' ' << fmtFloat(a.coreright) << '\n';
		for (auto& [pose, pt] : a.puhl)
			out << "puhl " << pose << ' ' << pt.first << ' ' << pt.second << '\n';
		for (auto& [pose, pt] : a.pupt)
			out << "pupt " << pose << ' ' << pt.first << ' ' << pt.second << '\n';
		out << "refs " << a.carrying << ' ' << a.carriedby << ' ' << a.invehicle << ' '
			<< a.floating << ' ' << a.objp << '\n';
		for (auto& [slot, file] : a.genomeslots)
			out << "genomeslot " << slot << ' ' << escapeToken(file) << '\n';
		if (a.hasCabin)
			out << "cabin " << a.cabin[0] << ' ' << a.cabin[1] << ' ' << a.cabin[2] << ' ' << a.cabin[3]
				<< ' ' << a.cabin[4] << ' ' << a.capacity << ' ' << a.bump << ' ' << a.xvec << ' ' << a.yvec << '\n';
		for (int r : a.passengers)
			out << "passenger " << r << '\n';
		if (a.kind == "call")
			out << "call " << a.lift << ' ' << a.buttonid << '\n';
		for (auto& v : a.vars)
			writeVar(out, "var", v);
		for (auto& v : a.namevars)
			writeVar(out, "namevar", v);
		for (auto& pt : a.parts) {
			out << "part " << pt.id << ' ' << pt.type << ' ' << pt.x << ' ' << pt.y << ' ' << pt.z
				<< ' ' << pt.alpha << ' ' << escapeToken(pt.sprite) << ' ' << pt.firstimg << ' '
				<< pt.imagecount << ' ' << pt.base << ' ' << pt.pose << ' ' << pt.framerate << ' '
				<< pt.framedelay << ' ' << pt.frameno << ' ' << (pt.transparent ? 1 : 0) << '\n';
			if (!pt.animation.empty()) {
				out << "partanim " << pt.animation.size();
				for (int f : pt.animation) out << ' ' << f;
				out << '\n';
			}
			if (pt.type == "button") {
				out << "partbutton " << pt.messageid << ' ' << pt.option << ' ' << pt.hoveranimation.size();
				for (int f : pt.hoveranimation) out << ' ' << f;
				out << '\n';
			}
			if (pt.type == "fixed" || pt.type == "textentry") {
				out << "parttext " << escapeToken(pt.fontsprite) << ' ' << pt.messageid << ' ' << pt.page
					<< ' ' << pt.caretpos << ' ' << pt.margins[0] << ' ' << pt.margins[1] << ' '
					<< pt.margins[2] << ' ' << pt.margins[3] << ' ' << pt.linespacing << ' '
					<< pt.charspacing << ' ' << pt.horzalign << ' ' << pt.vertalign << ' '
					<< pt.lastpagescroll << '\n';
				out << "parttextbody " << escapeLine(pt.text) << '\n';
			}
			if (pt.type == "camera")
				out << "partcamera " << pt.viewwidth << ' ' << pt.viewheight << ' '
					<< pt.camerawidth << ' ' << pt.cameraheight << '\n';
			if (pt.type == "graph")
				out << "partgraph " << pt.novalues << '\n';
		}
		for (auto& po : a.ports) {
			out << "port " << (po.input ? "in" : "out") << ' ' << po.id << ' ' << po.x << ' ' << po.y
				<< ' ' << po.messageno << ' ' << po.source << ' ' << po.sourceid << ' '
				<< escapeToken(po.name) << ' ' << escapeLine(po.description) << '\n';
			for (auto& [dest, destid] : po.dests)
				out << "portdest " << dest << ' ' << destid << '\n';
		}
		out << "end\n";
	}

}

inline bool parseVarValue(std::istringstream& l, Var& v) {
	// stream is positioned just after the type token
	if (v.type == 'i' || v.type == 'f') {
		std::string tok;
		if (!(l >> tok))
			return false;
		char* end = nullptr;
		if (v.type == 'i') {
			v.i = std::strtoll(tok.c_str(), &end, 10);
		} else {
			v.f = std::strtod(tok.c_str(), &end);
			if (!std::isfinite(v.f))
				v.f = 0; // inf/nan never round-trip; clamp, don't reject
		}
		return end && *end == '\0';
	}
	if (v.type == 'a') {
		return bool(l >> v.agent);
	}
	if (v.type == 'v') {
		return bool(l >> v.vx >> v.vy);
	}
	if (v.type == 'b') {
		size_t n = 0;
		if (!(l >> n) || n > 100000)
			return false;
		v.bytes.clear();
		for (size_t i = 0; i < n; i++) {
			int b;
			if (!(l >> b))
				return false;
			v.bytes.push_back(b & 255);
		}
		return true;
	}
	if (v.type == 's') {
		// rest of line is the value (may be empty, may contain spaces)
		std::string rest;
		std::getline(l, rest);
		if (!rest.empty() && rest[0] == ' ')
			rest.erase(0, 1);
		v.s = unescapeLine(rest);
		return true;
	}
	return false;
}

inline bool readVar(std::istringstream& l, bool named, Var& v, const std::string& line) {
	std::string idtok, typetok;
	if (!(l >> idtok >> typetok) || typetok.size() != 1)
		return false;
	v.type = typetok[0];
	if (v.type != 'i' && v.type != 'f' && v.type != 's' && v.type != 'a' && v.type != 'b' && v.type != 'v')
		return false;
	if (named) {
		v.index = -1;
		v.name = unescapeToken(idtok);
	} else {
		char* end = nullptr;
		long idx = std::strtol(idtok.c_str(), &end, 10);
		if (!end || *end != '\0')
			return false;
		v.index = (int)idx;
	}
	(void)line;
	return parseVarValue(l, v);
}

// Recovery for android14 saves, which wrote named-variable names with
// raw spaces: "gamevar DS norn count i 3". For i/f the type+value are
// the last two tokens and everything between key and type is the name;
// for s the first standalone "s" token after the key splits name/value
// (a name containing a standalone "s" word is ambiguous and may
// recover imperfectly -- still better than losing the whole save).
inline bool readVarLegacyNamed(const std::string& line, Var& v) {
	std::istringstream l(line);
	std::string key;
	if (!(l >> key))
		return false;
	std::vector<std::string> toks;
	std::string tok;
	while (l >> tok)
		toks.push_back(tok);
	if (toks.size() < 3)
		return false;
	auto join = [&](size_t a, size_t b) {
		std::string o;
		for (size_t i = a; i < b; i++) {
			if (!o.empty())
				o += ' ';
			o += toks[i];
		}
		return unescapeLine(o);
	};
	v.index = -1;
	// i/f: last two tokens are type and value
	if ((toks[toks.size() - 2] == "i" || toks[toks.size() - 2] == "f")) {
		v.type = toks[toks.size() - 2][0];
		v.name = join(0, toks.size() - 2);
		std::istringstream val(toks.back());
		return parseVarValue(val, v);
	}
	for (size_t i = 1; i + 1 <= toks.size(); i++) {
		if (toks[i] != "s")
			continue;
		v.type = 's';
		v.name = join(0, i);
		// value is the raw rest of the line after "<name> s"
		size_t p = line.find(" s ");
		if (p == std::string::npos) {
			if (line.size() >= 2 && line.compare(line.size() - 2, 2, " s") == 0)
				v.s = "";
			else
				continue;
		} else
			v.s = unescapeLine(line.substr(p + 3));
		return true;
	}
	return false;
}

// Empty-save guard (android15): a save with no creatures and no eggs
// must never overwrite a previous save that has some -- quitting a
// fresh world before anything hatched would otherwise throw the
// saved population away. existing counts are -1 when no save exists.
inline bool emptySaveWouldClobber(int newCreatures, int newEggs,
	int existingCreatures, int existingEggs) {
	return newCreatures == 0 && newEggs == 0 &&
		(existingCreatures > 0 || existingEggs > 0);
}

// Creature classification decision (android15), host-testable: the
// engine glue feeds it one agent's checks and logs the counts, so a
// log proves which check a live creature failed. family 4 is the
// creature family (World::creaturesNow); CreatureAgent+c2eCreature
// is the saveable form. Dead creatures are counted, not saved.
enum class AgentClass {
	Other, // not creature-like at all
	Family4Only, // family 4 but no CreatureAgent (cannot save)
	CreatureAgentOnly, // CreatureAgent but creature missing/not c2e
	DeadCreature,
	NoGenome,
	SaveableCreature,
	EggCandidate, // genome-carrying non-creature
};

inline AgentClass classifyAgent(bool family4, bool creatureAgent,
	bool c2e, bool alive, bool genome, bool genomeSlots) {
	if (creatureAgent && c2e) {
		if (!alive)
			return AgentClass::DeadCreature;
		if (!genome)
			return AgentClass::NoGenome;
		return AgentClass::SaveableCreature;
	}
	if (creatureAgent)
		return AgentClass::CreatureAgentOnly;
	if (family4)
		return AgentClass::Family4Only;
	if (genomeSlots)
		return AgentClass::EggCandidate;
	return AgentClass::Other;
}

// HIST NEXT / HIST PREV (android20): the DS creature window walks
// the history monikers with these; they were stubs returning "".
// next: the moniker after `current` in history order ("" = first),
// "" when there is none. prev: the one before ("" = last).
inline std::string nextMoniker(const std::vector<std::string>& monikers,
	const std::string& current) {
	if (monikers.empty())
		return "";
	if (current.empty())
		return monikers.front();
	for (size_t i = 0; i + 1 < monikers.size(); i++)
		if (monikers[i] == current)
			return monikers[i + 1];
	return "";
}
inline std::string prevMoniker(const std::vector<std::string>& monikers,
	const std::string& current) {
	if (monikers.empty())
		return "";
	if (current.empty())
		return monikers.back();
	for (size_t i = 1; i < monikers.size(); i++)
		if (monikers[i] == current)
			return monikers[i - 1];
	return "";
}

// Parse; false with error on structural malformation (caller sets
// save aside). Malformed variable lines are skipped and counted in
// SaveData::skippedVarLines, never a rejection reason.
inline bool parseSave(std::istream& in, SaveData& d, std::string& error) {
	std::string line;
	if (!std::getline(in, line) || line != magic()) {
		error = "not an Exodus save (bad header)";
		return false;
	}
	CreatureRecord* c = nullptr;
	EggRecord* e = nullptr;
	AgentRecord* a = nullptr;
	PartRecord* part = nullptr;
	PortRecord* port = nullptr;
	Lobe* lobe = nullptr;
	Tract* tract = nullptr;
	size_t lobeLeft = 0, tractLeft = 0;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty())
			continue;
		std::istringstream l(line);
		std::string key;
		l >> key;
		auto rest = [&]() {
			std::string r;
			std::getline(l, r);
			if (!r.empty() && r[0] == ' ')
				r.erase(0, 1);
			return unescapeLine(r);
		};
		if (key == "saved") {
			d.saved = rest();
		} else if (key == "camera") {
			if (!(l >> d.cameraX >> d.cameraY >> d.cameraZoom)) { error = "bad camera line"; return false; }
			d.hasCamera = true;
		} else if (key == "worldtick") {
			l >> d.worldtick;
		} else if (key == "gamevar") {
			Var v;
			if (readVar(l, true, v, line) || readVarLegacyNamed(line, v))
				d.gamevars.push_back(v);
			else {
				// one malformed variable never rejects the whole save
				if (d.skippedVarLines == 0)
					d.firstSkippedVar = line;
				d.skippedVarLines++;
			}
		} else if (key == "creature") {
			d.creatures.push_back(CreatureRecord());
			c = &d.creatures.back();
			e = nullptr;
			a = nullptr;
		} else if (key == "egg") {
			d.eggs.push_back(EggRecord());
			e = &d.eggs.back();
			c = nullptr;
			a = nullptr;
		} else if (key == "agent") {
			d.agents.push_back(AgentRecord());
			a = &d.agents.back();
			c = nullptr;
			e = nullptr;
			part = nullptr;
			port = nullptr;
		} else if (key == "end") {
			if (a && a->bad) {
				d.agents.pop_back();
				d.skippedAgents++;
			}
			c = nullptr;
			e = nullptr;
			a = nullptr;
			part = nullptr;
			port = nullptr;
			lobe = nullptr;
			tract = nullptr;
		} else if (key == "id" && (c || e)) {
			std::string rk;
			int id = -1, r1 = -1, r2 = -1, r3 = -1;
			l >> id >> rk >> r1 >> r2 >> r3;
			if (c) { c->id = id; c->carrying = r1; c->carriedby = r2; c->invehicle = r3; }
			else { e->id = id; e->carrying = r1; e->carriedby = r2; e->invehicle = r3; }
		} else if (key == "genome" && (c || e)) {
			std::string g;
			l >> g;
			if (c)
				c->genome = g;
			else {
				e->genome = g;
				std::string slot;
				l >> slot >> e->genomeslot;
			}
		} else if (key == "classifier" && (c || e || a)) {
			int f, g, s;
			if (!(l >> f >> g >> s)) {
				if (a) { a->bad = true; continue; }
				error = "bad classifier"; return false;
			}
			if (c) { c->family = f; c->genus = g; c->species = s; }
			else if (e) { e->family = f; e->genus = g; e->species = s; }
			else { a->family = f; a->genus = g; a->species = s; }
		} else if (key == "plane" && (c || e || a)) {
			unsigned int p = 0;
			l >> p;
			if (c) c->plane = p; else if (e) e->plane = p; else a->plane = p;
		} else if (key == "sprite" && (c || e)) {
			std::string sp;
			unsigned int fi = 0, ic = 0;
			if (!(l >> sp >> fi >> ic)) { error = "bad sprite line"; return false; }
			if (c) { c->sprite = unescapeToken(sp); c->firstimg = fi; c->imagecount = ic; }
			else {
				e->sprite = unescapeToken(sp); e->firstimg = fi; e->imagecount = ic;
				std::string pose;
				l >> pose >> e->pose;
			}
		} else if (key == "sex" && c) {
			int sex = 1;
			std::string vk, sk;
			l >> sex >> vk >> c->variant >> sk >> c->stage;
			c->female = (sex == 2);
		} else if (key == "age" && c) {
			std::string tk, ak, selk;
			int asleep = 0, selected = 0;
			l >> c->age >> tk >> c->ticks >> ak >> asleep >> selk >> selected;
			c->asleep = asleep != 0;
			c->selected = selected != 0;
		} else if (key == "pos" && (c || e)) {
			float x = 0, y = 0;
			if (!(l >> x >> y)) { error = "bad pos line"; return false; }
			if (c) { c->x = x; c->y = y; } else { e->x = x; e->y = y; }
		} else if (key == "attr" && (c || e)) {
			unsigned int attr = 0, timer = 0, phase = 0;
			int actv = 0;
			std::string ak, tk, pk;
			l >> attr >> ak >> actv >> tk >> timer >> pk >> phase;
			if (c) { c->attr = attr; c->actv = actv; c->timerrate = timer; c->timerphase = phase; }
			else { e->attr = attr; e->actv = actv; e->timerrate = timer; e->timerphase = phase; }
		} else if (key == "moniker" && c) {
			std::string m = rest();
			c->moniker = (m == "-") ? "" : m;
		} else if (key == "name" && c) {
			c->name = rest();
		} else if (key == "parents" && c) {
			std::string m, f;
			l >> m >> f;
			c->mother = (m == "-") ? "" : unescapeToken(m);
			c->father = (f == "-") ? "" : unescapeToken(f);
		} else if (key == "chem" && c) {
			int id;
			float v;
			if (!(l >> id >> v) || id < 0 || id > 255) { error = "bad chem line"; return false; }
			c->chemicals.push_back({id, v});
		} else if (key == "drives" && c) {
			for (int i = 0; i < 20; i++)
				if (!(l >> c->drives[i])) { error = "bad drives line"; return false; }
		} else if (key == "organ" && c) {
			std::array<float, 3> o{};
			if (!(l >> o[0] >> o[1] >> o[2])) { error = "bad organ line"; return false; }
			c->organs.push_back(o);
		} else if (key == "lobe" && c) {
			std::string id;
			size_t n = 0;
			if (!(l >> id >> n)) { error = "bad lobe line"; return false; }
			c->lobes.push_back(Lobe());
			lobe = &c->lobes.back();
			lobe->id = unescapeToken(id);
			lobeLeft = n;
		} else if (key == "neuron" && lobe && lobeLeft > 0) {
			std::array<float, 9> n{};
			for (int i = 0; i < 9; i++)
				if (!(l >> n[i])) { error = "bad neuron line"; return false; }
			lobe->neurons.push_back(n);
			lobeLeft--;
		} else if (key == "tract" && c) {
			int idx = 0;
			size_t n = 0;
			if (!(l >> idx >> n)) { error = "bad tract line"; return false; }
			c->tracts.push_back(Tract());
			tract = &c->tracts.back();
			tract->index = idx;
			tractLeft = n;
		} else if (key == "dendrite" && tract && tractLeft > 0) {
			std::array<float, 8> dn{};
			for (int i = 0; i < 8; i++)
				if (!(l >> dn[i])) { error = "bad dendrite line"; return false; }
			tract->dendrites.push_back(dn);
			tractLeft--;
		} else if ((key == "var" || key == "namevar") && (c || e)) {
			Var v;
			bool ok = readVar(l, key == "namevar", v, line) ||
				(key == "namevar" && readVarLegacyNamed(line, v));
			if (ok && key == "var" && (v.index < 0 || v.index > 99))
				ok = false;
			if (!ok) {
				if (d.skippedVarLines == 0)
					d.firstSkippedVar = line;
				d.skippedVarLines++;
			} else if (key == "var")
				(c ? c->vars : e->vars).push_back(v);
			else
				(c ? c->namevars : e->namevars).push_back(v);
		} else if (a && key == "id") {
			std::string kk;
			if (!(l >> a->id >> kk >> a->kind)) a->bad = true;
		} else if (a && key == "sprite") {
			std::string sp;
			if (!(l >> sp >> a->firstimg >> a->imagecount)) a->bad = true;
			else a->sprite = unescapeToken(sp);
		} else if (a && key == "pos") {
			std::string vk;
			if (!(l >> a->x >> a->y >> vk >> a->velx >> a->vely)) a->bad = true;
		} else if (a && key == "attr") {
			std::string ak, tk, pk;
			if (!(l >> a->attr >> ak >> a->actv >> tk >> a->timerrate >> pk >> a->timerphase)) a->bad = true;
		} else if (a && key == "clac") {
			std::string ck, catk;
			if (!(l >> a->clac[0] >> a->clac[1] >> a->clac[2] >> ck >> a->clik >> catk >> a->category)) a->bad = true;
		} else if (a && key == "physics") {
			int falling = 0, paused = 0, visible = 1;
			if (!(l >> a->accg >> a->aero >> a->rest >> a->size >> a->thrt >> a->range >> falling >> paused >> visible)) a->bad = true;
			a->falling = falling != 0; a->paused = paused != 0; a->visible = visible != 0;
		} else if (a && key == "motion") {
			if (!(l >> a->avel >> a->fvel >> a->svel >> a->admp >> a->fdmp >> a->sdmp >> a->spin
					>> a->spritesperrotation >> a->numberrotations >> a->friction >> a->perm >> a->elas)) a->bad = true;
		} else if (a && key == "flags") {
			std::string ek;
			if (!(l >> a->bhvr >> a->imsk >> ek >> a->emitca_index >> a->emitca_amount)) a->bad = true;
		} else if (a && key == "core") {
			a->core = bool(l >> a->coretop >> a->corebottom >> a->coreleft >> a->coreright);
			if (!a->core) a->bad = true;
		} else if (a && (key == "puhl" || key == "pupt")) {
			int pose, px, py;
			if (l >> pose >> px >> py)
				(key == "puhl" ? a->puhl : a->pupt).push_back({pose, {px, py}});
			else a->bad = true;
		} else if (a && key == "refs") {
			if (!(l >> a->carrying >> a->carriedby >> a->invehicle >> a->floating >> a->objp)) a->bad = true;
		} else if ((c || e) && key == "genomeslot") {
			int slot; std::string file;
			if (l >> slot >> file)
				(c ? c->genomeslots : e->genomeslots).push_back({slot, unescapeToken(file)});
		} else if (a && key == "genomeslot") {
			int slot; std::string file;
			if (l >> slot >> file) a->genomeslots.push_back({slot, unescapeToken(file)});
			else a->bad = true;
		} else if (a && key == "cabin") {
			a->hasCabin = bool(l >> a->cabin[0] >> a->cabin[1] >> a->cabin[2] >> a->cabin[3] >> a->cabin[4]
				>> a->capacity >> a->bump >> a->xvec >> a->yvec);
			if (!a->hasCabin) a->bad = true;
		} else if (a && key == "passenger") {
			int r; if (l >> r) a->passengers.push_back(r); else a->bad = true;
		} else if (a && key == "call") {
			if (!(l >> a->lift >> a->buttonid)) a->bad = true;
		} else if (a && (key == "var" || key == "namevar")) {
			Var v;
			bool ok = readVar(l, key == "namevar", v, line) ||
				(key == "namevar" && readVarLegacyNamed(line, v));
			if (ok && key == "var" && (v.index < 0 || v.index > 99)) ok = false;
			if (!ok) {
				if (d.skippedVarLines == 0) d.firstSkippedVar = line;
				d.skippedVarLines++;
			} else if (key == "var") a->vars.push_back(v);
			else a->namevars.push_back(v);
		} else if (a && key == "part") {
			a->parts.push_back(PartRecord());
			part = &a->parts.back();
			port = nullptr;
			std::string sp;
			int transparent = 1;
			if (!(l >> part->id >> part->type >> part->x >> part->y >> part->z >> part->alpha >> sp
					>> part->firstimg >> part->imagecount >> part->base >> part->pose >> part->framerate
					>> part->framedelay >> part->frameno >> transparent)) a->bad = true;
			else { part->sprite = unescapeToken(sp); part->transparent = transparent != 0; }
		} else if (a && part && key == "partanim") {
			size_t n = 0;
			if (!(l >> n) || n > 100000) a->bad = true;
			else for (size_t i = 0; i < n; i++) { int f; if (l >> f) part->animation.push_back(f & 255); else a->bad = true; }
		} else if (a && part && key == "partbutton") {
			size_t n = 0;
			if (!(l >> part->messageid >> part->option >> n) || n > 100000) a->bad = true;
			else for (size_t i = 0; i < n; i++) { int f; if (l >> f) part->hoveranimation.push_back(f & 255); else a->bad = true; }
		} else if (a && part && key == "parttext") {
			std::string font;
			if (!(l >> font >> part->messageid >> part->page >> part->caretpos >> part->margins[0]
					>> part->margins[1] >> part->margins[2] >> part->margins[3] >> part->linespacing
					>> part->charspacing >> part->horzalign >> part->vertalign >> part->lastpagescroll)) a->bad = true;
			else part->fontsprite = unescapeToken(font);
		} else if (a && part && key == "parttextbody") {
			part->text = rest();
		} else if (a && part && key == "partcamera") {
			if (!(l >> part->viewwidth >> part->viewheight >> part->camerawidth >> part->cameraheight)) a->bad = true;
		} else if (a && part && key == "partgraph") {
			if (!(l >> part->novalues)) a->bad = true;
		} else if (a && key == "port") {
			a->ports.push_back(PortRecord());
			port = &a->ports.back();
			part = nullptr;
			std::string dir, name;
			if (!(l >> dir >> port->id >> port->x >> port->y >> port->messageno >> port->source
					>> port->sourceid >> name)) a->bad = true;
			else {
				port->input = dir != "out";
				port->name = unescapeToken(name);
				port->description = rest();
			}
		} else if (a && port && key == "portdest") {
			int dest, destid;
			if (l >> dest >> destid) port->dests.push_back({dest, destid});
			else a->bad = true;
		} else {
			error = "unknown line: " + key;
			return false;
		}
	}
	if (a) { // truncated last agent: skip it, keep the rest
		d.agents.pop_back();
		d.skippedAgents++;
		a = nullptr;
	}
	if (c || e) {
		error = "truncated save (missing end)";
		return false;
	}
	for (auto& cr : d.creatures)
		if (cr.genome.empty()) {
			error = "creature record missing genome/sprite";
			return false;
		}
	for (auto& eg : d.eggs)
		if (eg.genome.empty() || eg.sprite.empty()) {
			error = "egg record missing genome/sprite";
			return false;
		}
	return true;
}

// Bootstrap matching (android16): saved agents are matched to the
// freshly bootstrapped world's agents by fingerprint (kind +
// classifier + part ids/types), occurrence by occurrence, so the DS
// interface is updated in place instead of duplicated. Saved agents
// with no live counterpart are created; live agents with no saved
// counterpart are removed. Returns, per saved agent, the live index
// or -1.
inline std::vector<int> matchSavedAgents(const std::vector<std::string>& saved,
	const std::vector<std::string>& live) {
	std::map<std::string, std::vector<int>> byPrint;
	for (size_t i = 0; i < live.size(); i++)
		byPrint[live[i]].push_back((int)i);
	std::map<std::string, size_t> used;
	std::vector<int> out;
	for (auto& fp : saved) {
		auto it = byPrint.find(fp);
		size_t& n = used[fp];
		if (it != byPrint.end() && n < it->second.size())
			out.push_back(it->second[n++]);
		else
			out.push_back(-1);
	}
	return out;
}

} // namespace exodussave
