/*
 *  caosVM_world.cpp
 *  openc2e
 *
 *  Created by Alyssa Milburn on Sun Aug 28 2005.
 *  Copyright (c) 2005 Alyssa Milburn. All rights reserved.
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

#include "World.h"
#include "Agent.h"
#include "caosScript.h"
#include "sdlbackend/ZLog.h"
#include "caosVM.h"
#include "Engine.h"
#include "ExodusSave.h" // engine.version (android13 LOAD gate)
#include "common/throw_ifnot.h"

/**
 LOAD (command) worldname (string)
 %status stub

 Leave the current world at the start of the next tick: LOAD "menu"
 returns to the world switcher, LOAD <name> switches worlds. The
 documented quit sequence is SAVE then LOAD menu in an INST (see
 QUIT). Docking Station's quit dialogue is SAVE -> LOAD -> KILL
 self with no QUIT (James's android12 log), so treating LOAD as a
 no-op stub made the game's own quit do nothing.
*/
void c_LOAD(caosVM* vm) {
	VM_PARAM_STRING(worldname)
#ifdef __ANDROID__
	if (caosLoadLeavesWorld(engine.version, worldname.c_str())) {
		// Version 3 (Exodus/C3/DS): this app runs one world, so
		// leaving it exits to the setup screen -- through
		// world.quitting -> engine.done -> the Exodus no-save
		// warning gate on Android. Nothing exits silently, and
		// Exodus still does not save (the preceding SAVE is the
		// no-op stub; Tier A saving plugs into this exit path).
		zlog::logf("CAOS LOAD \"%s\" executed by %s script %d: leaving world (world.quitting=true, quit gate saves creatures)",
			worldname.c_str(),
			vm->owner.get() ? vm->owner.get()->identify().c_str() : "none",
			vm->currentscript ? vm->currentscript->scrp : -1);
		world.quitting = true;
		return;
	}
#endif
	// C1/C2 (and desktop): unchanged stub (Zeetures' own world
	// chooser/saving; the warning gate is Android-only).
	zlog::logf("CAOS LOAD \"%s\" executed by %s script %d (stub: does nothing)",
		worldname.c_str(),
		vm->owner.get() ? vm->owner.get()->identify().c_str() : "none",
		vm->currentscript ? vm->currentscript->scrp : -1);
	// TODO
}

/**
 SAVE (command)
 %status stub

 Save the world at the start of the next tick. Beware; if you don't put this
 in an INST, it might save directly after your SAVE call (meaning upon loading,
 the script will execute the next instruction, often QUIT or LOAD, which is
 bad).
*/
void c_SAVE(caosVM* vm) {
	zlog::logf("CAOS SAVE executed by %s script %d (%s)",
		vm->owner.get() ? vm->owner.get()->identify().c_str() : "none",
		vm->currentscript ? vm->currentscript->scrp : -1,
		vm->currentscript ? vm->currentscript->filename.string().c_str() : "?");
	// Exodus Tier A (android14): SAVE writes the creature save now
	// (Docking Station's quit dialogue is SAVE -> LOAD, so this is
	// the save point). The request also completes at the next world
	// tick (World::tick) so the sequence proceeds to LOAD either way;
	// a failed save is logged and the quit gate will warn.
	if (engine.version >= 3) {
		std::string err;
		if (!ExodusSave::saveNow(err, "CAOS SAVE"))
			zlog::logf("CAOS SAVE: Exodus save failed: %s", err.c_str());
	}
	world.saving.request();
}

/**
 QUIT (command)
 %status maybe

 Quit the game engine at the start of the nexttick
*/
void c_QUIT(caosVM* vm) {
	zlog::logf("CAOS QUIT executed by %s script %d (%s): world.quitting=true",
		vm->owner.get() ? vm->owner.get()->identify().c_str() : "none",
		vm->currentscript ? vm->currentscript->scrp : -1,
		vm->currentscript ? vm->currentscript->filename.string().c_str() : "?");
	world.quitting = true;
}

/**
 WNAM (string)
 %status stub

 Returns the name of the current world.
*/
void v_WNAM(caosVM* vm) {
	// result.setString(world.name);
	vm->result.setString("oh"); // TODO
}

/**
 WUID (string)
 %status stub

 Returns the unique identifier (moniker?) of the current world.
*/
void v_WUID(caosVM* vm) {
	// result.setString(world.moniker);
	vm->result.setString("dock-aaaaa-bbbbb-ccccc-ddddd"); // TODO
}

/**
 WTNT (command) index (integer) red (integer) green (integer) blue (integer) rotation (integer) swap (integer)
 %status stub

 Sets an index in the mysterious global tint table to have the specified values. No, we have no idea what that means either.
*/
void c_WTNT(caosVM* vm) {
	VM_PARAM_INTEGER_UNUSED(swap)
	VM_PARAM_INTEGER_UNUSED(rotation)
	VM_PARAM_INTEGER_UNUSED(blue)
	VM_PARAM_INTEGER_UNUSED(green)
	VM_PARAM_INTEGER_UNUSED(red)
	VM_PARAM_INTEGER_UNUSED(index)

	// TODO
}

/**
 NWLD (integer)
 %status stub
*/
void v_NWLD(caosVM* vm) {
	vm->result.setInt(0); // TODO
}

/**
 WRLD (command) name (string)
 %status stub

 Create a new world directory to prepare for the creation of the specified world.
*/
void c_WRLD(caosVM* vm) {
	VM_PARAM_STRING_UNUSED(name)

	// TODO
}

/**
 WRLD (string) world (integer)
 %status stub

 Return the name of the specified world (zero-indexed, see NWLD).
*/
void v_WRLD(caosVM* vm) {
	VM_PARAM_INTEGER_UNUSED(world)

	THROW_IFNOT(false); // TODO
}

/**
 PSWD (command) password (string)
 %status stub
*/
void c_PSWD(caosVM* vm) {
	VM_PARAM_STRING_UNUSED(password)

	// TODO
}

/**
 PSWD (string) world (integer)
 %status stub

 Return the password for the specified world (zero-indexed, see NWLD), or an empty string for no password.
*/
void v_PSWD(caosVM* vm) {
	VM_PARAM_INTEGER_UNUSED(world)

	vm->result.setString(""); // TODO
}

/**
 WNTI (integer) name (string)
 %status stub

 Return the world identifier for the specified world name, or -1 if it doesn't exist.
*/
void v_WNTI(caosVM* vm) {
	VM_PARAM_STRING_UNUSED(name)

	vm->result.setInt(-1); // TODO
}

/**
 DELW (command) name (string)
 %status stub

 Delete the specified world directory and all contents.
*/
void c_DELW(caosVM* vm) {
	VM_PARAM_STRING_UNUSED(name)

	THROW_IFNOT(false); // TODO
}

/* vim: set noet: */
