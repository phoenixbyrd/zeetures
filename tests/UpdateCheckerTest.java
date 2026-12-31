package com.james.creatures2;

import java.util.Calendar;
import java.util.TimeZone;

/**
 * Host tests for the c2-android30 daily update trigger + release
 * parsing. Run:
 *   javac -d /tmp/updatetest \
 *     android/java/com/james/creatures2/UpdateChecker.java \
 *     tests/UpdateCheckerTest.java
 *   java -cp /tmp/updatetest com.james.creatures2.UpdateCheckerTest
 */
public class UpdateCheckerTest {
    private static int passed = 0, failed = 0;

    private static void check(String name, boolean cond) {
        if (cond) {
            passed++;
        } else {
            failed++;
            System.out.println("FAIL: " + name);
        }
    }

    private static long at(TimeZone tz, int y, int mo, int d, int h, int mi) {
        Calendar c = Calendar.getInstance(tz);
        c.set(y, mo - 1, d, h, mi, 0);
        c.set(Calendar.MILLISECOND, 0);
        return c.getTimeInMillis();
    }

    public static void main(String[] args) throws Exception {
        TimeZone tz = TimeZone.getTimeZone("America/New_York");
        long play = at(tz, 2026, 12, 29, 20, 0); // played Dec 29 evening

        check("first open (no baseline) not due",
                !UpdateChecker.isDue(0, play, tz));
        check("same day later not due",
                !UpdateChecker.isDue(play, at(tz, 2026, 12, 29, 23, 59), tz));
        check("next day 12:30 AM not due (before 1 AM)",
                !UpdateChecker.isDue(play, at(tz, 2026, 12, 30, 0, 30), tz));
        check("next day 12:59 AM not due",
                !UpdateChecker.isDue(play, at(tz, 2026, 12, 30, 0, 59), tz));
        check("next day 1:00 AM due",
                UpdateChecker.isDue(play, at(tz, 2026, 12, 30, 1, 0), tz));
        check("next day morning due",
                UpdateChecker.isDue(play, at(tz, 2026, 12, 30, 9, 0), tz));
        check("any later day due",
                UpdateChecker.isDue(play, at(tz, 2027, 1, 5, 0, 30), tz));
        // Played just after midnight: due 1 AM the following day,
        // not 1 AM an hour later the same morning.
        long afterMidnight = at(tz, 2026, 12, 30, 0, 30);
        check("played 12:30 AM, same morning 1 AM not due",
                !UpdateChecker.isDue(afterMidnight, at(tz, 2026, 12, 30, 1, 0), tz));
        check("played 12:30 AM, next day 1 AM due",
                UpdateChecker.isDue(afterMidnight, at(tz, 2026, 12, 31, 1, 0), tz));
        // DST spring-forward day still triggers at 1 AM local.
        long beforeDst = at(tz, 2027, 3, 13, 20, 0);
        check("DST weekend next day 1 AM due",
                UpdateChecker.isDue(beforeDst, at(tz, 2027, 3, 14, 1, 0), tz));

        check("androidBuild parses", UpdateChecker.androidBuild(
                "0.105.0-c2-android30") == 30);
        check("androidBuild tag", UpdateChecker.androidBuild(
                "v0.105.0-c2-android31") == 31);
        check("androidBuild absent", UpdateChecker.androidBuild("v1.0") == -1);

        String json = "{"
                + "\"tag_name\":\"v0.106.0-c2-android31\","
                + "\"name\":\"Zeetures Android c2-android31\","
                + "\"body\":\"Changelog line one\\n- fixed \\\"thing\\\"\\n\","
                + "\"assets\":["
                + "{\"name\":\"creatures2.apk\",\"browser_download_url\":"
                + "\"https://github.com/phoenixbyrd/zeetures/releases/download/"
                + "v0.106.0-c2-android31/creatures2.apk\"},"
                + "{\"name\":\"Zeetures.apk\",\"browser_download_url\":"
                + "\"https://github.com/phoenixbyrd/zeetures/releases/download/"
                + "v0.106.0-c2-android31/Zeetures.apk\"}]}";
        UpdateChecker.Release rel = UpdateChecker.parseRelease(json);
        check("tag parsed", "v0.106.0-c2-android31".equals(rel.tag));
        check("build parsed", rel.androidBuild == 31);
        check("Zeetures.apk preferred over creatures2.apk",
                rel.apkUrl.endsWith("/Zeetures.apk"));
        check("changelog unescaped",
                rel.changelog.contains("Changelog line one\n- fixed \"thing\""));
        check("newer than android30",
                UpdateChecker.isNewer("0.105.0-c2-android30", rel));
        check("not newer than android31",
                !UpdateChecker.isNewer("0.106.0-c2-android31", rel));
        check("not newer than android32",
                !UpdateChecker.isNewer("0.106.0-c2-android32", rel));

        String oldJson = "{\"tag_name\":\"v0.105.0-c2-android29\","
                + "\"body\":\"\",\"assets\":[{\"name\":\"creatures2.apk\","
                + "\"browser_download_url\":\"https://example.invalid/creatures2.apk\"}]}";
        UpdateChecker.Release old = UpdateChecker.parseRelease(oldJson);
        check("old asset name still accepted",
                old.apkUrl.endsWith("/creatures2.apk"));
        check("empty changelog gets placeholder",
                old.changelog.contains("No changelog"));

        boolean threw = false;
        try {
            UpdateChecker.parseRelease("{\"tag_name\":\"v1\",\"assets\":[]}");
        } catch (Exception e) {
            threw = true;
        }
        check("release without APK asset rejected", threw);

        // Unknown tag (no c2-androidNN) is a check error, never
        // "up to date": parseRelease refuses it even with an APK
        // asset present, so no caller can advance the baseline.
        threw = false;
        try {
            UpdateChecker.parseRelease("{\"tag_name\":\"v0.107.0\","
                    + "\"body\":\"notes\",\"assets\":[{\"name\":\"Zeetures.apk\","
                    + "\"browser_download_url\":\"https://example.invalid/Zeetures.apk\"}]}");
        } catch (Exception e) {
            threw = e.getMessage() != null
                    && e.getMessage().contains("doesn't name a c2-android build");
        }
        check("unknown tag rejected as check error", threw);

        // requireKnownBuilds: unknown on either side throws;
        // known builds on both sides pass.
        UpdateChecker.Release unknown = new UpdateChecker.Release();
        unknown.tag = "v0.107.0";
        unknown.androidBuild = -1;
        threw = false;
        try {
            UpdateChecker.requireKnownBuilds("0.106.0-c2-android31", unknown);
        } catch (Exception e) {
            threw = true;
        }
        check("requireKnownBuilds rejects unknown tag", threw);
        check("unknown tag is not newer (and not up-to-date either)",
                !UpdateChecker.isNewer("0.106.0-c2-android31", unknown));
        threw = false;
        try {
            UpdateChecker.requireKnownBuilds("0.106.0", rel);
        } catch (Exception e) {
            threw = true;
        }
        check("requireKnownBuilds rejects unknown installed build", threw);
        boolean knownOk = true;
        try {
            UpdateChecker.requireKnownBuilds("0.105.0-c2-android30", rel);
        } catch (Exception e) {
            knownOk = false;
        }
        check("requireKnownBuilds accepts known builds", knownOk);

        System.out.println("UpdateCheckerTest: " + passed + "/" + (passed + failed));
        if (failed > 0)
            System.exit(1);
    }
}
