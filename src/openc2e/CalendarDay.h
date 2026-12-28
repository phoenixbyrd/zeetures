#pragma once
// Total day count for display: seasons are 4 days, years 4 seasons, so
// day-of-season alone cycles 1-4 and looks like the day reset on relaunch
// (James, c2-android26). The calendar itself (worldtickcount/timeofday/
// dayofseason/season/year) is saved and restored in WorldSave.cpp.
inline unsigned int calendarTotalDay(unsigned int year, unsigned int season, unsigned int dayofseason) {
	return ((year * 4 + (season % 4)) * 4 + (dayofseason % 4)) + 1;
}
