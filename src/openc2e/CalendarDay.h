#pragma once
// Total day count for display: seasons are 4 days, years 4 seasons, so
// day-of-season alone cycles every season and looks like the day reset on
// relaunch (James, c2-android26). The calendar itself (worldtickcount/
// timeofday/dayofseason/season/year) is saved and restored in WorldSave.cpp.
inline unsigned int calendarTotalDay(unsigned int year, unsigned int season, unsigned int dayofseason) {
	return ((year * 4 + (season % 4)) * 4 + (dayofseason % 4)) + 1;
}

// The number the in-world tree scroll shows: CAOS DATE, the day in the
// season starting at 0 (0-3). Shown beside the total day so the status bar
// and the tree agree instead of looking contradictory (James, c2-android28:
// status "Day 8", tree "3" = total day 8, Summer day 3).
inline unsigned int calendarSeasonDay(unsigned int dayofseason) {
	return dayofseason % 4;
}
