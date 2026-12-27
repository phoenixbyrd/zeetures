// ZLog.h -- phone-readable diagnostic log (Android port, android11;
// Downloads path android12).
//
// James's DS in-game quit still did nothing on android10, and every
// diagnostic the engine produced went to stdout, which nobody can read
// on a phone. This is a small append-only log at a known path that the
// quit paths, CAOS SAVE/QUIT, script errors and hand clicks write to,
// flushed line by line so it survives the app being killed. Game
// events only, no personal data.
//
// android12: James could not share the log from the setup screen, so
// it is saved automatically to the public Downloads folder --
// /sdcard/Download/creatures2.log -- where he can attach it like any
// other downloaded file. If Downloads is unwritable for any reason it
// falls back to /sdcard/Creatures2/creatures2.log (the android11 path);
// the setup screen's log view says which file it found. The parent
// folder is created if needed (the app already holds all-files
// access for its game data).
//
// Off Android it is a no-op unless ZEETURES_LOG_PATH is set (host
// tests set it). The file is capped: a session appends, and if the
// file is already over the cap at first write it starts afresh, so
// one reproduce is never buried under weeks of old sessions.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <sys/stat.h>

namespace zlog {

// Where the log goes on Android: Downloads first, the app's own
// folder as fallback. Kept as named constants (not #ifdef'd away) so
// host tests can pin them.
inline const char* primaryPath() {
	return "/sdcard/Download/creatures2.log";
}

inline const char* fallbackPath() {
	return "/sdcard/Creatures2/creatures2.log";
}

// mkdir -p for the file's parent folder; best effort.
inline void ensureParentDir(const std::string& file) {
	std::string::size_type slash = file.find_last_of('/');
	if (slash == std::string::npos || slash == 0)
		return;
	std::string dir = file.substr(0, slash);
	for (std::string::size_type i = 1; i <= dir.size(); i++) {
		if (i == dir.size() || dir[i] == '/') {
			std::string part = dir.substr(0, i);
			if (!part.empty())
				mkdir(part.c_str(), 0777); // EEXIST is fine
		}
	}
}

// True if the file can be opened for appending (creating the parent
// folder and the file itself if needed).
inline bool writable(const std::string& file) {
	ensureParentDir(file);
	FILE* f = std::fopen(file.c_str(), "a");
	if (!f)
		return false;
	std::fclose(f);
	return true;
}

// First writable candidate wins; empty string if neither is. Pure
// enough for host tests to drive with temp paths.
inline std::string chooseWritablePath(const std::string& primary,
	const std::string& fallback) {
	if (writable(primary))
		return primary;
	if (writable(fallback))
		return fallback;
	return "";
}

inline const char* path() {
	if (const char* p = std::getenv("ZEETURES_LOG_PATH"); p && *p)
		return p;
#ifdef __ANDROID__
	static const std::string chosen =
		chooseWritablePath(primaryPath(), fallbackPath());
	return chosen.empty() ? nullptr : chosen.c_str();
#else
	return nullptr; // desktop: stdout already goes to zeetures-log.txt
#endif
}

inline std::mutex& mutex() {
	static std::mutex m;
	return m;
}

inline void write(const std::string& line) {
	const char* p = path();
	if (!p)
		return;
	std::lock_guard<std::mutex> lock(mutex());
	static bool opened = false;
	static long bytes = 0;
	static bool capped = false;
	const long cap = 512 * 1024;
	if (!opened) {
		opened = true;
		ensureParentDir(p);
		struct stat st;
		if (stat(p, &st) == 0 && st.st_size > cap) {
			if (FILE* f = std::fopen(p, "w"))
				std::fclose(f);
		} else if (stat(p, &st) == 0) {
			bytes = (long)st.st_size;
		}
	}
	if (capped)
		return;
	// timestamped, one line, flushed: the log must survive a kill
	char stamp[32];
	std::time_t t = std::time(nullptr);
	std::tm tmv;
	localtime_r(&t, &tmv);
	std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &tmv);
	FILE* f = std::fopen(p, "a");
	if (!f)
		return;
	int n = std::fprintf(f, "[%s] %s\n", stamp, line.c_str());
	std::fflush(f);
	std::fclose(f);
	if (n > 0)
		bytes += n;
	if (bytes > cap) {
		capped = true;
		if (FILE* f2 = std::fopen(p, "a")) {
			std::fprintf(f2, "[%s] (log capped at %ld bytes; later lines dropped)\n", stamp, cap);
			std::fflush(f2);
			std::fclose(f2);
		}
	}
}

inline void logf(const char* fmt, ...) {
	if (!path())
		return;
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	std::vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	// script errors arrive multi-line; keep the log one event per line
	std::string s(buf);
	for (char& c : s)
		if (c == '\n' || c == '\r')
			c = ' ';
	write(s);
}

} // namespace zlog
