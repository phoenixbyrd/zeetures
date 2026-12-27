#pragma once

#include <filesystem>
#include <string>

// Exodus (C3/DS, version 3) saving (Android port): creatures + eggs
// + GAME variables + camera (Tier A, android14) and every saveable
// world agent -- machines, objects, vehicles, DS interface -- with
// parts, variables, ports and relationships (android16), so
// quit/relaunch resumes the world as left. Script VM mid-script
// state is not saved: scripts restart, timers resume (C2 rule).
// Save lives in $HOME/ExodusSave/ (HOME is /sdcard/Zeetures on
// Android): state.txt + genomes/, written via ExodusSave.new and
// swapped in atomically, like the C1/C2 world save.
namespace ExodusSave {

std::filesystem::path saveDir();
bool hasSave();
// Save now; false with error (caller warns, never silently loses).
bool saveNow(std::string& error, const char* why);
// After bootstrap: restore saved creatures/eggs if a save exists.
// Corrupt save is set aside (ExodusSave.unreadable-<date>), fresh start.
bool loadAfterBootstrap();
// First ticks after load: dismiss DS welcome starter dialog if it
// appears over a restored population. Call from Engine::tick.
void tickPending();
bool restoredThisSession();
int lastSavedCount();
int lastRestoredCount();
int lastSavedAgents();
int lastRestoredAgents();

} // namespace ExodusSave
