package com.james.creatures2;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.Calendar;
import java.util.TimeZone;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Daily update check (c2-android30, James 2026-12-29).
 *
 * Trigger: on an open after 1:00 AM on the day following the last
 * play baseline, or any later day. Opens before that moment do not
 * move the baseline, so playing at 12:30 AM cannot push the check
 * another day out. The baseline advances when a check completes
 * (no update, or Later); a failed/offline check leaves it alone so
 * the next open retries. Release notes from the fork's latest
 * GitHub release are shown as the changelog before Update/Later.
 */
final class UpdateChecker {
    static final String LATEST_RELEASE_API =
            "https://api.github.com/repos/phoenixbyrd/zeetures/releases/latest";

    static class Release {
        String tag;
        String name;
        String changelog;
        String apkUrl;
        int androidBuild; // c2-androidNN, -1 if absent
    }

    private UpdateChecker() {
    }

    /** Due at/after 1:00 AM local on the day after the baseline day. */
    static boolean isDue(long baselineMillis, long nowMillis, TimeZone tz) {
        if (baselineMillis <= 0)
            return false; // first open sets the baseline, no prompt
        Calendar due = Calendar.getInstance(tz);
        due.setTimeInMillis(baselineMillis);
        due.set(Calendar.HOUR_OF_DAY, 1);
        due.set(Calendar.MINUTE, 0);
        due.set(Calendar.SECOND, 0);
        due.set(Calendar.MILLISECOND, 0);
        due.add(Calendar.DAY_OF_YEAR, 1);
        return nowMillis >= due.getTimeInMillis();
    }

    /** c2-androidNN build number from a versionName/tag, else -1. */
    static int androidBuild(String version) {
        if (version == null)
            return -1;
        Matcher m = Pattern.compile("c2-android(\\d+)").matcher(version);
        return m.find() ? Integer.parseInt(m.group(1)) : -1;
    }

    static boolean isNewer(String installedVersionName, Release latest) {
        int installed = androidBuild(installedVersionName);
        if (installed >= 0 && latest.androidBuild >= 0)
            return latest.androidBuild > installed;
        return false;
    }

    /**
     * Both builds must be known before "newer / up to date" means
     * anything. An unknown tag (no c2-androidNN) or an installed
     * versionName without one is a check error, never "up to
     * date": the caller must not advance the daily baseline, so
     * the next open retries instead of skipping a day.
     */
    static void requireKnownBuilds(String installedVersionName, Release latest)
            throws java.io.IOException {
        if (latest == null || latest.androidBuild < 0)
            throw new java.io.IOException("The latest release tag ("
                    + (latest == null ? "none" : latest.tag)
                    + ") doesn't name a c2-android build, so Zeetures "
                    + "can't tell whether it's newer.");
        if (androidBuild(installedVersionName) < 0)
            throw new java.io.IOException("This Zeetures build ("
                    + installedVersionName
                    + ") doesn't name a c2-android build, so Zeetures "
                    + "can't tell whether an update is newer.");
    }

    /** Fetch + parse the fork's latest release. Throws on any failure. */
    static Release fetchLatest() throws Exception {
        HttpURLConnection conn =
                (HttpURLConnection) new URL(LATEST_RELEASE_API).openConnection();
        conn.setConnectTimeout(10000);
        conn.setReadTimeout(15000);
        conn.setRequestProperty("Accept", "application/vnd.github+json");
        conn.setRequestProperty("User-Agent", "Zeetures-Android");
        int code = conn.getResponseCode();
        if (code != 200)
            throw new java.io.IOException("GitHub release check HTTP " + code);
        StringBuilder sb = new StringBuilder();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(
                conn.getInputStream(), StandardCharsets.UTF_8))) {
            char[] buf = new char[8192];
            int n;
            while ((n = r.read(buf)) > 0)
                sb.append(buf, 0, n);
        } finally {
            conn.disconnect();
        }
        return parseRelease(sb.toString());
    }

    static Release parseRelease(String json) throws Exception {
        Release rel = new Release();
        rel.tag = jsonString(json, "tag_name");
        rel.name = jsonString(json, "name");
        rel.changelog = jsonString(json, "body");
        rel.androidBuild = androidBuild(rel.tag);
        // Prefer Zeetures.apk (c2-android30+); accept the old asset
        // name so an older latest release still updates cleanly.
        rel.apkUrl = assetUrl(json, "Zeetures.apk");
        if (rel.apkUrl == null)
            rel.apkUrl = assetUrl(json, "creatures2.apk");
        if (rel.tag == null || rel.apkUrl == null)
            throw new java.io.IOException("Latest release has no Zeetures.apk asset");
        // Unknown tag = check error, not "up to date" (see
        // requireKnownBuilds): refuse it here so no caller can
        // mistake it for a completed check.
        if (rel.androidBuild < 0)
            throw new java.io.IOException("The latest release tag ("
                    + rel.tag + ") doesn't name a c2-android build, "
                    + "so Zeetures can't tell whether it's newer.");
        if (rel.changelog == null || rel.changelog.trim().isEmpty())
            rel.changelog = "(No changelog in the release notes.)";
        if (rel.name == null || rel.name.trim().isEmpty())
            rel.name = rel.tag;
        return rel;
    }

    private static String assetUrl(String json, String assetName) {
        Matcher m = Pattern.compile(
                "\"browser_download_url\"\\s*:\\s*\"([^\"]*/"
                        + Pattern.quote(assetName) + ")\"").matcher(json);
        return m.find() ? unescapeJson(m.group(1)) : null;
    }

    /** First "key": "value" string in the JSON, unescaped, or null. */
    static String jsonString(String json, String key) {
        Matcher m = Pattern.compile(
                "\"" + Pattern.quote(key) + "\"\\s*:\\s*\"((?:\\\\.|[^\"\\\\])*)\"")
                .matcher(json);
        return m.find() ? unescapeJson(m.group(1)) : null;
    }

    static String unescapeJson(String s) {
        StringBuilder out = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c != '\\' || i + 1 >= s.length()) {
                out.append(c);
                continue;
            }
            char e = s.charAt(++i);
            switch (e) {
                case 'n': out.append('\n'); break;
                case 'r': out.append('\r'); break;
                case 't': out.append('\t'); break;
                case 'b': out.append('\b'); break;
                case 'f': out.append('\f'); break;
                case '/': out.append('/'); break;
                case '\\': out.append('\\'); break;
                case '"': out.append('"'); break;
                case 'u':
                    if (i + 4 < s.length()) {
                        try {
                            out.append((char) Integer.parseInt(
                                    s.substring(i + 1, i + 5), 16));
                            i += 4;
                        } catch (NumberFormatException ex) {
                            out.append('u');
                        }
                    } else {
                        out.append('u');
                    }
                    break;
                default: out.append(e); break;
            }
        }
        return out.toString();
    }
}
