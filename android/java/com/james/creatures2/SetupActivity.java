package com.james.creatures2;

import android.app.Activity;
import android.content.Context;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.res.AssetManager;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.database.Cursor;
import android.os.Environment;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.system.Os;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.File;
import java.io.ByteArrayOutputStream;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.channels.FileLock;
import java.net.HttpURLConnection;
import java.net.URL;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.Locale;
import java.util.List;
import java.util.TimeZone;

/**
 * First-run setup and launcher for Creatures 2.
 *
 * A separate app from the Zeetures Exodus build, installing beside it:
 * the Zeetures engine running Creatures 2 as it was intended (homeostat
 * creature mind, in-window kits, world saving/autosave, zoom +/- buttons),
 * built for Android with the touch scheme and fixes from the Exodus
 * port. Ships no game data: it finds the player's own Creatures 2
 * (The Albian Years) under /sdcard/Creatures2, or installs it from a
 * GOG installer (Windows .exe Inno Setup or Linux .sh) by unpacking
 * it, never running it. Exodus installers are refused plainly.
 *
 * Layout (separate from /sdcard/Zeetures):
 *   /sdcard/Creatures2/Creatures2/   game data (Eden.sfc, Images)
 *   /sdcard/Creatures2/zeetures-art/ engine's own art (from the APK)
 *   /sdcard/Creatures2/.openc2e/     settings; worlds in My Worlds
 *   /sdcard/Download/zeetures.log  diagnostic log
 * HOME is /sdcard/Creatures2 so engine storage lands there.
 */
public class SetupActivity extends Activity {

    static final File BASE = new File(Environment.getExternalStorageDirectory(), "Creatures2");
    static final File C2_DIR = new File(BASE, "Creatures2");
    // Diagnostic log (android12): saved automatically to the public
    // Downloads folder so it can be attached like any downloaded
    // file; /sdcard/Creatures2/zeetures.log is the fallback if
    // Downloads was unwritable. Must match zlog::primaryPath() /
    // fallbackPath() in zeetures-src/src/sdlbackend/ZLog.h.
    static final File LOG_FILE = new File(
            Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),
            "zeetures.log");
    static final File LOG_FALLBACK = new File(BASE, "zeetures.log");

    private static final int REQ_PICK_INSTALLER = 1;

    private TextView status;
    private ProgressBar progress;
    private LinearLayout buttons;
    private LinearLayout playButtons; // Play (or Install) alone, under the banner (c2-android52)
    // static: recreation must not lose busy state and offer
    // Play/install while work is still running (c2-android74)
    private static boolean busy = false;
    private boolean launching = false;
    // Daily update check (c2-android30): once per qualifying
    // open of this screen, keyed by the baseline that made it
    // due -- when a check completes and the baseline advances,
    // the next qualifying open of this same activity checks
    // again instead of being blocked for its whole lifetime.
    // A failed check clears the key so the next open retries.
    // pendingInstallApk waits out the unknown-apps grant and is
    // persisted (path + tag) so recreation/process death while
    // in Settings does not lose the downloaded update.
    private long updateCheckStartedForBaseline = 0;
    private static boolean updateFetchRunning = false;
    private File pendingInstallApk = null;
    private String pendingInstallTag = null;
    private static String installerLaunchedTag = null; // installer opened for this tag this session
    private String pendingPromptShownTag = null;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prepareEnvironment();
        buildUi();
        refresh();
    }

    @Override
    public void onBackPressed() {
        // c2-android74: leaving mid-install/download and coming
        // back offered Play over half-copied data; stay put
        if (busy) {
            status.setVisibility(View.VISIBLE);
            status.setText("Working\u2026 please wait for this to finish.");
            return;
        }
        super.onBackPressed();
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Back from the game (or a launch that never left):
        // Play is tappable again and the screen rebuilds.
        launching = false;
        if (!busy)
            refresh();
        maybeCheckForUpdate();
    }

    // ---- daily update check (c2-android30) ----
    // Source: James's fork releases only
    // (phoenixbyrd/zeetures, Zeetures.apk asset, changelog from
    // the release notes). Trigger: first open after 1:00 AM on
    // the day following the last-play baseline, or any later day.
    // Offline/failure is silent; the game opens as usual.

    private SharedPreferences updatePrefs() {
        return getSharedPreferences("zeetures_update", MODE_PRIVATE);
    }

    /** Persist the downloaded update waiting on the install grant. */
    private void persistPendingInstall(File apk, String tag) {
        pendingInstallApk = apk;
        pendingInstallTag = tag;
        updatePrefs().edit()
                .putString("pending_install_path", apk.getAbsolutePath())
                .putString("pending_install_tag", tag)
                .apply();
    }

    private void clearPendingInstall() {
        pendingInstallApk = null;
        pendingInstallTag = null;
        pendingPromptShownTag = null;
        updatePrefs().edit()
                .remove("pending_install_path")
                .remove("pending_install_tag")
                .apply();
    }

    /** Restore a persisted pending install (recreation / process death). */
    private void restorePendingInstall() {
        if (pendingInstallApk != null)
            return;
        SharedPreferences prefs = updatePrefs();
        String path = prefs.getString("pending_install_path", null);
        if (path == null || path.isEmpty())
            return;
        File apk = new File(path);
        if (!apk.isFile()) {
            clearPendingInstall();
            return;
        }
        pendingInstallApk = apk;
        pendingInstallTag = prefs.getString("pending_install_tag", null);
    }

    private void maybeCheckForUpdate() {
        if (launching)
            return;
        // Returning from the unknown-apps settings (or a fresh
        // activity) with a downloaded update waiting: recheck
        // the persisted pending install before anything else.
        // Install it now if allowed; if not, ask again (once
        // per activity) rather than checking/downloading anew.
        restorePendingInstall();
        if (pendingInstallApk != null) {
            try {
                String installed = getPackageManager()
                        .getPackageInfo(getPackageName(), 0).versionName;
                if (UpdateChecker.androidBuild(installed) >= 0
                        && UpdateChecker.androidBuild(pendingInstallTag) >= 0
                        && UpdateChecker.androidBuild(installed)
                                >= UpdateChecker.androidBuild(pendingInstallTag)) {
                    clearPendingInstall(); // it installed; done
                    return;
                }
            } catch (Exception ignored) {
            }
            if (String.valueOf(pendingInstallTag).equals(installerLaunchedTag))
                return; // installer already opened this session; user backed out
            if (canInstallPackages()) {
                // c2-android74: prompt, never auto-launch on a
                // fresh open -- Later clears the pending update
                // so a newer release can be offered instead
                if (!String.valueOf(pendingInstallTag)
                        .equals(pendingPromptShownTag))
                    showPendingInstallDialog(pendingInstallApk, pendingInstallTag);
            } else if (!String.valueOf(pendingInstallTag)
                    .equals(pendingPromptShownTag)) {
                showInstallPermissionDialog(pendingInstallApk, pendingInstallTag);
            }
            return;
        }
        if (busy)
            return;
        long now = System.currentTimeMillis();
        SharedPreferences prefs = updatePrefs();
        long baseline = prefs.getLong("update_baseline_millis", 0);
        prefs.edit().putLong("last_play_millis", now).apply();
        if (baseline <= 0) {
            // First open of this version: start the clock, no prompt.
            prefs.edit().putLong("update_baseline_millis", now).apply();
            return;
        }
        if (!UpdateChecker.isDue(baseline, now, TimeZone.getDefault()))
            return;
        if (updateFetchRunning
                || updateCheckStartedForBaseline == baseline)
            return;
        final String installed;
        try {
            installed = getPackageManager()
                    .getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            // Not keyed as started: the next open retries.
            return;
        }
        updateCheckStartedForBaseline = baseline;
        fetchUpdate(installed, false);
    }

    /** Manual check (c2-android32): immediate, ignores daily trigger. */
    private void checkForUpdateManually() {
        if (busy || launching || updateFetchRunning)
            return;
        // A downloaded update already waiting on the install
        // grant is the answer to a manual check: surface it
        // instead of fetching/downloading a second copy.
        restorePendingInstall();
        if (pendingInstallApk != null) {
            pendingPromptShownTag = null;
            installerLaunchedTag = null; // manual check re-offers it
            maybeCheckForUpdate();
            return;
        }
        final String installed;
        try {
            installed = getPackageManager()
                    .getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            showUpdateCheckMessage("Couldn't check for updates",
                    "Zeetures couldn't read its own version.");
            return;
        }
        status.setVisibility(View.VISIBLE);
        status.setText("Checking for updates\u2026");
        // No progress line while merely checking: the bar exists
        // only while an update is actually downloading (James).
        progress.setVisibility(View.GONE);
        fetchUpdate(installed, true);
    }

    private void fetchUpdate(String installed, boolean manual) {
        updateFetchRunning = true;
        new Thread(() -> {
            try {
                UpdateChecker.Release latest = UpdateChecker.fetchLatest();
                // Unknown tag/build is a check error, never
                // "up to date": this throws before the baseline
                // can advance, so the next open retries.
                UpdateChecker.requireKnownBuilds(installed, latest);
                boolean newer = UpdateChecker.isNewer(installed, latest);
                if (!newer) {
                    // Checked, nothing newer: next automatic check tomorrow.
                    updatePrefs().edit()
                            .putLong("update_baseline_millis",
                                    System.currentTimeMillis())
                            .apply();
                }
                runOnUiThread(() -> {
                    updateFetchRunning = false;
                    if (isFinishing() || isDestroyed())
                        return;
                    if (busy || launching) {
                        // No prompt over an install/launch: an
                        // automatic check retries on a later open
                        // (baseline untouched when newer).
                        if (!manual && newer)
                            updateCheckStartedForBaseline = 0;
                        return;
                    }
                    if (manual) {
                        progress.setVisibility(View.GONE);
                        refresh();
                    }
                    if (newer)
                        showUpdatePrompt(installed, latest);
                    else if (manual)
                        showUpdateCheckMessage("You're up to date",
                                "Zeetures " + installed
                                        + " is the latest version.");
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    updateFetchRunning = false;
                    if (!manual) {
                        // Offline, GitHub unreachable, or an
                        // unknown tag: silent, baseline untouched
                        // and the started key cleared, so the
                        // next open retries.
                        updateCheckStartedForBaseline = 0;
                        return;
                    }
                    if (isFinishing() || isDestroyed())
                        return;
                    progress.setVisibility(View.GONE);
                    refresh();
                    String detail = e.getMessage();
                    showUpdateCheckMessage("Couldn't check for updates",
                            detail != null && detail.contains("doesn't name")
                                    ? detail
                                    : "Check your internet connection and try again.");
                });
            }
        }, "zeetures-update-check").start();
    }

    private void showUpdateCheckMessage(String title, String message) {
        if (isFinishing() || isDestroyed())
            return;
        new AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(message)
                .setPositiveButton("OK", null)
                .show();
    }

    private void showUpdatePrompt(String installed,
                                  UpdateChecker.Release latest) {
        if (isFinishing() || isDestroyed())
            return;
        TextView tv = new TextView(this);
        tv.setText("Installed: " + installed + "\nLatest: " + latest.tag
                + "\n\nChangelog\n\n" + latest.changelog);
        tv.setTextSize(14);
        tv.setTextIsSelectable(true);
        int pad = dp(16);
        tv.setPadding(pad, pad, pad, pad);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(tv);
        new AlertDialog.Builder(this)
                .setTitle("Zeetures update available")
                .setView(scroll)
                .setPositiveButton("Update", (d, w) -> downloadUpdate(latest))
                .setNegativeButton("Later", (d, w) -> {
                    // Dismissed for this open; next qualifying open
                    // (after 1 AM tomorrow or later) asks again.
                    // The started key is the old baseline, so the
                    // advanced baseline lets that open check.
                    updatePrefs().edit()
                            .putLong("update_baseline_millis",
                                    System.currentTimeMillis())
                            .apply();
                })
                .setCancelable(false)
                .show();
    }

    /**
     * The downloaded file must be this app, at a higher version
     * than the installed one (and the build the release tag
     * names), before the installer ever sees it.
     */
    private void verifyDownloadedApk(File apk, String expectedTag)
            throws java.io.IOException {
        PackageInfo archive = getPackageManager()
                .getPackageArchiveInfo(apk.getAbsolutePath(), 0);
        if (archive == null)
            throw new java.io.IOException(
                    "the downloaded update isn't a readable APK");
        if (!getPackageName().equals(archive.packageName))
            throw new java.io.IOException("the downloaded update is for "
                    + archive.packageName + ", not Zeetures");
        final PackageInfo installed;
        try {
            installed = getPackageManager().getPackageInfo(getPackageName(), 0);
        } catch (Exception e) {
            throw new java.io.IOException(
                    "Zeetures couldn't read its own version");
        }
        int archiveBuild = UpdateChecker.androidBuild(archive.versionName);
        int installedBuild = UpdateChecker.androidBuild(installed.versionName);
        int expectedBuild = UpdateChecker.androidBuild(expectedTag);
        if (archive.getLongVersionCode() <= installed.getLongVersionCode()
                || archiveBuild < 0 || installedBuild < 0
                || archiveBuild <= installedBuild)
            throw new java.io.IOException("the downloaded update ("
                    + archive.versionName + ") isn't newer than the "
                    + "installed Zeetures (" + installed.versionName + ")");
        if (expectedBuild >= 0 && archiveBuild != expectedBuild)
            throw new java.io.IOException("the downloaded update ("
                    + archive.versionName + ") doesn't match the "
                    + "release tag " + expectedTag);
    }

    private void showPendingInstallDialog(File apk, String tag) {
        if (isFinishing() || isDestroyed())
            return;
        pendingPromptShownTag = String.valueOf(tag);
        new AlertDialog.Builder(this)
                .setTitle("Update downloaded")
                .setMessage("Zeetures " + tag + " is downloaded and "
                        + "ready to install.")
                .setPositiveButton("Install", (d, w) -> launchInstaller(apk, tag))
                .setNegativeButton("Later", (d, w) -> {
                    clearPendingInstall();
                    refresh();
                })
                .show();
    }

    private void showInstallPermissionDialog(File apk, String tag) {
        if (isFinishing() || isDestroyed())
            return;
        pendingPromptShownTag = String.valueOf(tag);
        new AlertDialog.Builder(this)
                .setTitle("Allow Zeetures to install updates")
                .setMessage("The update is downloaded. Android "
                        + "needs your permission for Zeetures to "
                        + "install it \u2014 allow it on the next "
                        + "screen, then come back and the "
                        + "installer opens.")
                .setPositiveButton("Open settings", (d, w) -> {
                    try {
                        Intent intent = new Intent(
                                Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                Uri.parse("package:" + getPackageName()));
                        startActivity(intent);
                    } catch (Exception e) {
                        status.setVisibility(View.VISIBLE);
                        status.setText("Could not open Settings: "
                                + e.getMessage());
                    }
                })
                .setNegativeButton("Later", (d, w) -> clearPendingInstall())
                .show();
    }

    private void downloadUpdate(UpdateChecker.Release latest) {
        if (busy || launching || pendingInstallApk != null)
            return;
        // No progress line yet: it exists only once the download
        // is actually flowing (HTTP 200 + first byte, below).
        setBusy(true, "Downloading Zeetures update\u2026", false);
        new Thread(() -> {
            File tmp = null;
            try {
                File dest = UpdateApkProvider.updateFile(this);
                dest.getParentFile().mkdirs();
                tmp = new File(dest.getParentFile(), "Zeetures.apk.part");
                HttpURLConnection conn = (HttpURLConnection)
                        new URL(latest.apkUrl).openConnection();
                conn.setConnectTimeout(15000);
                conn.setReadTimeout(60000);
                conn.setRequestProperty("User-Agent", "Zeetures-Android");
                int code = conn.getResponseCode();
                if (code != 200)
                    throw new java.io.IOException("download HTTP " + code);
                long total = conn.getContentLengthLong();
                long done = 0;
                boolean progressShown = false;
                int lastPct = -1;
                try (InputStream in = new BufferedInputStream(conn.getInputStream());
                     OutputStream out = new BufferedOutputStream(
                             new FileOutputStream(tmp))) {
                    byte[] buf = new byte[64 * 1024];
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                        done += n;
                        if (total > 0 && done > total)
                            throw new java.io.IOException(
                                    "the update download gave more than "
                                            + "the " + total + " bytes promised");
                        // First byte in hand: only now may the
                        // progress line appear.
                        final int pct = total > 0
                                ? (int) (done * 100 / total) : -1;
                        if (!progressShown || pct != lastPct) {
                            progressShown = true;
                            lastPct = pct;
                            runOnUiThread(() -> {
                                progress.setVisibility(View.VISIBLE);
                                progress.setIndeterminate(pct < 0);
                                if (pct >= 0) {
                                    progress.setMax(100);
                                    progress.setProgress(pct);
                                    status.setText(
                                            "Downloading Zeetures update\u2026 "
                                                    + pct + "%");
                                }
                            });
                        }
                    }
                } finally {
                    conn.disconnect();
                }
                if (done == 0)
                    throw new java.io.IOException("the update download was empty");
                if (total > 0 && done != total)
                    throw new java.io.IOException("the update download was "
                            + "incomplete: " + done + " of " + total + " bytes");
                // Package + higher version verified on the .part
                // file, before it replaces anything or the
                // installer is offered it.
                verifyDownloadedApk(tmp, latest.tag);
                if (dest.exists())
                    dest.delete();
                if (!tmp.renameTo(dest))
                    throw new java.io.IOException("could not save the update");
                // Persisted before the completion UI, so a
                // finishing/destroyed activity still leaves the
                // update waiting for the next open's recheck.
                persistPendingInstall(dest, latest.tag);
                runOnUiThread(() -> {
                    busy = false;
                    progress.setVisibility(View.GONE);
                    if (isFinishing() || isDestroyed())
                        return;
                    refresh();
                    if (canInstallPackages())
                        launchInstaller(dest, latest.tag);
                    else
                        showInstallPermissionDialog(dest, latest.tag);
                });
            } catch (Exception e) {
                // Failed download: the next qualifying open of
                // this activity may offer the update again.
                updateCheckStartedForBaseline = 0;
                runOnUiThread(() -> {
                    busy = false;
                    progress.setVisibility(View.GONE);
                    if (isFinishing() || isDestroyed())
                        return;
                    refresh();
                    status.setVisibility(View.VISIBLE);
                    status.setText("Update download didn't work: "
                            + e.getMessage()
                            + "\nYou can keep playing this version.");
                });
            } finally {
                // A failed download leaves no .part behind (after
                // a successful rename this file no longer exists).
                if (tmp != null && tmp.exists())
                    tmp.delete();
            }
        }, "zeetures-update-download").start();
    }

    private boolean canInstallPackages() {
        return Build.VERSION.SDK_INT < 26
                || getPackageManager().canRequestPackageInstalls();
    }

    private void launchInstaller(File apk, String tag) {
        if (isFinishing() || isDestroyed())
            return; // pending install stays persisted for next open
        try {
            // Verified again at the installer door: the file on
            // disk may not be the one that was downloaded.
            verifyDownloadedApk(apk, tag);
        } catch (Exception e) {
            clearPendingInstall();
            status.setVisibility(View.VISIBLE);
            status.setText("Update not installed: " + e.getMessage()
                    + "\nYou can keep playing this version.");
            return;
        }
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setDataAndType(UpdateApkProvider.uriFor(this),
                "application/vnd.android.package-archive");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(intent);
            // Keep the pending install until the installed version
            // actually advances: backing out of the system
            // installer must not forget the verified download
            // (android72). maybeCheckForUpdate clears it then,
            // and won't relaunch it again this session.
            installerLaunchedTag = tag;
        } catch (Exception e) {
            clearPendingInstall();
            status.setVisibility(View.VISIBLE);
            status.setText("Could not open the installer: " + e.getMessage());
        }
    }

    // ---- environment the native side expects ----

    private static Thread artThread;

    /** HOME and working directory for the engine; also called by Creatures2Activity. */
    static void prepareNativeEnvironment() {
        try {
            BASE.mkdirs();
            Os.setenv("HOME", BASE.getAbsolutePath(), true);
        } catch (Exception ignored) {
        }
    }

    private File artMarker() {
        return artMarker(this);
    }

    private static File artMarker(Context context) {
        // keyed to the APK version: an update with new art must
        // re-extract, not serve the old art forever (android72)
        long vc = 0;
        try {
            vc = context.getPackageManager()
                    .getPackageInfo(context.getPackageName(), 0)
                    .getLongVersionCode();
        } catch (Exception ignored) {
        }
        return new File(BASE, "zeetures-art/.android-extracted-v" + vc);
    }

    private void prepareEnvironment() {
        prepareNativeEnvironment();
        startArtExtraction(this);
    }

    /**
     * Start art extraction if needed. Also called by
     * Creatures2Activity: after an update, relaunching the game
     * from Recents bypasses this screen, and the new art must
     * still arrive (c2-android74).
     */
    static synchronized void startArtExtraction(Context context) {
        // (re)try until the marker is there: the first attempt may have
        // run before all-files access was granted
        if ((artThread == null || !artThread.isAlive())
                && !artMarker(context).exists()) {
            final Context app = context.getApplicationContext();
            artThread = new Thread(() -> extractArtIfNeeded(app),
                    "creatures2-art");
            artThread.start();
        }
    }

    /** Zeetures's own sprites, from APK assets to beside the game data. */
    private static void extractArtIfNeeded(Context context) {
        // Setup and the :game process can both ask; one at a time
        try (RandomAccessFile lockFile = new RandomAccessFile(
                new File(BASE, ".zeetures-art.lock"), "rw");
             FileLock lock = lockFile.getChannel().lock()) {
            File marker = artMarker(context);
            if (marker.exists())
                return;
            // stage beside, then swap: an interrupted extraction
            // never leaves half-written art in place
            File dest = new File(BASE, "zeetures-art");
            File staged = new File(BASE, "zeetures-art.staged");
            File old = new File(BASE, "zeetures-art.old");
            // an interrupted swap may have left the last good art
            // in .old with no dest: put it back before anything
            // is deleted (c2-android74)
            if (!dest.exists() && old.exists())
                old.renameTo(dest);
            if (marker.exists())
                return;
            deleteTree(staged);
            deleteTree(old);
            extractAssetTree(context.getAssets(), "zeetures-art", staged);
            try (OutputStream os = new FileOutputStream(
                    new File(staged, marker.getName()))) {
                os.write(1);
            }
            if (dest.exists() && !dest.renameTo(old))
                deleteTree(dest);
            if (!staged.renameTo(dest)) {
                // swap refused (cross-device etc): fall back in place
                extractAssetTree(context.getAssets(), "zeetures-art", dest);
                try (OutputStream os = new FileOutputStream(marker)) {
                    os.write(1);
                }
            }
            deleteTree(old);
            deleteTree(staged);
        } catch (Exception ignored) {
            // the game runs without its added art; the log will say so
        }
    }

    private static void extractAssetTree(AssetManager am, String assetPath, File dest) throws Exception {
        String[] kids = am.list(assetPath);
        if (kids == null || kids.length == 0) {
            dest.getParentFile().mkdirs();
            try (InputStream in = new BufferedInputStream(am.open(assetPath));
                 OutputStream out = new BufferedOutputStream(new FileOutputStream(dest))) {
                byte[] buf = new byte[64 * 1024];
                int n;
                while ((n = in.read(buf)) > 0)
                    out.write(buf, 0, n);
            }
            return;
        }
        dest.mkdirs();
        for (String kid : kids)
            extractAssetTree(am, assetPath + "/" + kid, new File(dest, kid));
    }

    // ---- what data is here ----

    private boolean hasAllFilesAccess() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }

    private File c2Data() {
        for (File candidate : new File[] {
                C2_DIR,
                new File(BASE, "Creatures 2"),
                BASE,
                new File(BASE, "Creatures The Albian Years/Creatures 2"),
        }) {
            if (GogInstaller.childIgnoreCase(candidate, "Eden.sfc") != null
                    && GogInstaller.childIgnoreCase(candidate, "Images") != null)
                return candidate;
        }
        return null;
    }

    /** One saved world in the engine's Worlds folder. */
    private static class WorldInfo {
        String name;
        int creatures, eggs;
        long mtime;
    }

    /**
     * Saved worlds, newest first, matching the engine's own
     * listing (WorldChooser::ListWorlds): a folder under
     * <data>/Worlds/ holding a regular world.sfc file. "My
     * Worlds" is not where the engine keeps played worlds, and
     * a save/state.txt alone is not a world the engine will
     * list, so neither counts here. state.txt, when present,
     * still supplies the creature/egg counts and save time.
     */
    private List<WorldInfo> listWorlds(File data) {
        List<WorldInfo> out = new ArrayList<>();
        File worlds = GogInstaller.childIgnoreCase(data, "Worlds");
        if (worlds == null || !worlds.isDirectory())
            return out;
        File[] kids = worlds.listFiles();
        if (kids == null)
            return out;
        for (File world : kids) {
            if (!world.isDirectory() || world.getName().startsWith("."))
                continue;
            File worldFile = new File(world, "world.sfc");
            if (!worldFile.isFile())
                continue;
            WorldInfo info = new WorldInfo();
            info.name = world.getName();
            File state = new File(world, "save/state.txt");
            info.mtime = state.isFile()
                    ? state.lastModified() : worldFile.lastModified();
            if (state.isFile()) {
                try (java.io.BufferedReader r = new java.io.BufferedReader(
                        new java.io.FileReader(state))) {
                    String line;
                    while ((line = r.readLine()) != null) {
                        if (line.equals("creature"))
                            info.creatures++;
                        else if (line.equals("egg"))
                            info.eggs++;
                    }
                } catch (Exception ignored) {
                }
            }
            out.add(info);
        }
        out.sort((a, b) -> Long.compare(b.mtime, a.mtime));
        return out;
    }

    // ---- UI ----

    /**
     * Portrait, Creatures 2 themed launcher: Albian forest greens into
     * warm amber-brown, egg-cream hero card -- distinct from the Exodus
     * build's teal. The game itself stays fullscreen landscape.
     */
    private void buildUi() {
        getWindow().setStatusBarColor(Color.rgb(8, 38, 36));
        getWindow().setNavigationBarColor(Color.rgb(6, 22, 26));

        ScrollView scroll = new ScrollView(this);
        GradientDrawable backdrop = new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] { Color.rgb(8, 38, 36), Color.rgb(10, 34, 38),
                        Color.rgb(24, 22, 44) });
        scroll.setBackground(backdrop);
        scroll.setFillViewport(true);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setGravity(Gravity.CENTER_HORIZONTAL);
        int pad = dp(24);
        // Banner is edge-to-edge across the whole top (c2-android14);
        // only system insets pad the root, content below carries its
        // own side margins.
        root.setPadding(0, 0, 0, dp(28));
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            v.setPadding(insets.getSystemWindowInsetLeft(),
                    insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(),
                    dp(28) + insets.getSystemWindowInsetBottom());
            return insets;
        });
        scroll.addView(root, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT,
                ScrollView.LayoutParams.WRAP_CONTENT));

        // Banner dropped to about halfway between its
        // c2-android32 upper position and screen centre
        // (c2-android33): 3:5 spacers put its centre near 34%
        // of a 412x915dp phone screen; buttons stay bottom.
        View topSpacer = new View(this);
        root.addView(topSpacer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 3f));

        ImageView banner = new ImageView(this);
        int logoId = getResources().getIdentifier(
                "creatures2_logo", "drawable", getPackageName());
        if (logoId != 0)
            banner.setImageResource(logoId);
        banner.setAdjustViewBounds(true);
        banner.setScaleType(ImageView.ScaleType.FIT_CENTER);
        // No banner background: its solid band left a visible
        // line under the banner (c2-android34, James). The
        // banner itself stays, over the screen gradient.
        banner.setBackgroundColor(Color.TRANSPARENT);
        banner.setContentDescription("Zeetures");
        root.addView(banner, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));
        status = new TextView(this);
        status.setTextColor(Color.rgb(244, 248, 232));
        status.setTextSize(16);
        status.setLineSpacing(0, 1.3f);
        GradientDrawable card = new GradientDrawable();
        card.setColor(Color.argb(200, 12, 44, 46));
        card.setCornerRadius(dp(18));
        card.setStroke(dp(1), Color.rgb(52, 140, 132));
        status.setBackground(card);
        status.setPadding(dp(18), dp(16), dp(18), dp(16));
        LinearLayout.LayoutParams statusLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        statusLp.topMargin = dp(16);
        status.setVisibility(View.GONE); // c2-android18: nothing between banner and Play when installed
        statusLp.leftMargin = pad;
        statusLp.rightMargin = pad;
        root.addView(status, statusLp);

        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setVisibility(View.GONE);
        progress.setPadding(pad, dp(10), pad, dp(10));
        root.addView(progress);

        // Play alone sits in the area James marked under the
        // banner (c2-android52; c2-android51 had it centred
        // between banner and version, too low); Repair/refresh
        // stay at the bottom where they were. The 5-weight
        // spacer below the banner is split 0.45 above Play /
        // 4.55 below it: total weight (3 + 0.45 + 4.55 = 8) and
        // fixed heights are unchanged, so banner,
        // Repair/refresh and version keep their exact places,
        // and at phone size (412x915dp) the small gap above
        // puts Play's centre near 45% of the screen, just
        // under the banner. The Install button lives in this
        // same container on the install screen, so banner and
        // Install sit in the same area there too. In states
        // with neither, playButtons is empty and the two
        // spacers together act as the old single spacer.
        View playSpacer = new View(this);
        root.addView(playSpacer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 0.45f));
        playButtons = new LinearLayout(this);
        playButtons.setOrientation(LinearLayout.VERTICAL);
        playButtons.setGravity(Gravity.CENTER_HORIZONTAL);
        root.addView(playButtons, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));
        View spacer = new View(this);
        root.addView(spacer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 4.55f));
        scroll.post(() -> root.setMinimumHeight(scroll.getHeight()));

        buttons = new LinearLayout(this);
        buttons.setOrientation(LinearLayout.VERTICAL);
        buttons.setGravity(Gravity.CENTER_HORIZONTAL);
        buttons.setPadding(0, dp(10), 0, 0);
        root.addView(buttons, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        // Upstream Zeetures version (from the official repo,
        // e.g. v0.105.0), centred at the very bottom of the
        // Play screen (c2-android37, James), with repo links
        // on that same line (c2-android40, James): "Zeetures
        // Repo" left, "Android Port Repo" right, labels only
        // (not full URLs), opening in the browser. The ?
        // help button and guide popup were removed entirely
        // (c2-android40, James). Derived from the
        // versionName's upstream part, before the -c2-androidNN
        // build suffix, so daily upstream syncs update it.
        // FrameLayout keeps the version truly centred while
        // the links pin to the edges independently; at phone
        // width the three texts do not reach each other.
        android.widget.FrameLayout versionRow =
                new android.widget.FrameLayout(this);
        TextView version = new TextView(this);
        version.setText("Zeetures " + upstreamVersion());
        version.setTextColor(Color.rgb(140, 190, 185));
        version.setTextSize(12);
        version.setGravity(Gravity.CENTER);
        version.setPadding(0, dp(8), 0, dp(8));
        versionRow.addView(version,
                new android.widget.FrameLayout.LayoutParams(
                        android.widget.FrameLayout.LayoutParams.MATCH_PARENT,
                        android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER));
        // c2-android55 (James: bottom stuff "properly
        // centred and visually centred in relation to each
        // other", no vertical move; banner and Play fine):
        // both link boxes the same width with the text
        // pinned to the outer edge, so the shorter
        // "Zeetures Repo" and the longer "Android Port
        // Repo" sit symmetrically around the centred
        // version instead of leaving unequal inner gaps.
        android.widget.FrameLayout.LayoutParams leftLp =
                new android.widget.FrameLayout.LayoutParams(
                        dp(112),
                        android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.LEFT | Gravity.CENTER_VERTICAL);
        leftLp.leftMargin = dp(8);
        versionRow.addView(makeRepoLink("Zeetures Repo",
                "https://github.com/DotairZee/zeetures",
                Gravity.LEFT | Gravity.CENTER_VERTICAL), leftLp);
        android.widget.FrameLayout.LayoutParams rightLp =
                new android.widget.FrameLayout.LayoutParams(
                        dp(112),
                        android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.RIGHT | Gravity.CENTER_VERTICAL);
        rightLp.rightMargin = dp(8);
        versionRow.addView(makeRepoLink("Android Port Repo",
                "https://github.com/phoenixbyrd/zeetures",
                Gravity.RIGHT | Gravity.CENTER_VERTICAL), rightLp);
        LinearLayout.LayoutParams versionLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        versionLp.topMargin = dp(12);
        root.addView(versionRow, versionLp);

        setContentView(scroll);
    }


    /** Repo link on the version line (c2-android40, James):
     *  label only, underlined, opens the URL in the browser. */
    private TextView makeRepoLink(String label, String url, int gravity) {
        TextView tv = new TextView(this);
        tv.setText(label);
        tv.setGravity(gravity);
        tv.setTextColor(Color.rgb(110, 220, 196));
        tv.setTextSize(12);
        tv.setPaintFlags(tv.getPaintFlags()
                | android.graphics.Paint.UNDERLINE_TEXT_FLAG);
        tv.setPadding(dp(4), dp(8), dp(4), dp(8));
        tv.setContentDescription(label);
        tv.setOnClickListener(v -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
            } catch (Exception ignored) {
                // no browser: stay on the Play screen
            }
        });
        return tv;
    }

    private int dp(int v) {
        return (int) (v * getResources().getDisplayMetrics().density);
    }

    private Button addButton(String label, View.OnClickListener listener) {
        return addButton(label, listener, false);
    }

    /** Material-style filled primary / quiet secondary, no theme needed. */
    private Button addButton(String label, View.OnClickListener listener, boolean primary) {
        return addButton(label, listener, primary, buttons);
    }

    private Button addButton(String label, View.OnClickListener listener,
            boolean primary, LinearLayout target) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(primary ? 20 : 15);
        if (primary)
            b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setTextColor(primary ? Color.WHITE : Color.rgb(220, 245, 238));
        GradientDrawable bg = primary
                ? new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                        new int[] { Color.rgb(18, 140, 128), Color.rgb(74, 170, 72) })
                : new GradientDrawable();
        bg.setCornerRadius(dp(16));
        if (!primary) {
            bg.setColor(Color.argb(180, 16, 52, 56));
            bg.setStroke(dp(1), Color.rgb(64, 150, 140));
        }
        b.setBackground(bg);
        b.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams lp;
        if (primary) {
            // Bigger Play button (c2-android33), centred, with
            // a theme-matched play icon beside the words.
            b.setMinWidth(dp(280));
            b.setMinimumWidth(dp(280));
            b.setMinHeight(dp(64));
            b.setMinimumHeight(dp(64));
            b.setPadding(dp(28), dp(16), dp(28), dp(16));
            if (label.startsWith("Play") || label.startsWith("Continue")) {
                // Play icon on the right side of the words
                // (c2-android34, James).
                b.setCompoundDrawablesWithIntrinsicBounds(
                        null, null, makePlayIcon(), null);
                b.setCompoundDrawablePadding(dp(10));
            }
            lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.gravity = Gravity.CENTER_HORIZONTAL;
        } else {
            b.setMinHeight(dp(52));
            b.setPadding(dp(16), dp(10), dp(16), dp(10));
            lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.leftMargin = dp(24);
            lp.rightMargin = dp(24);
        }
        lp.bottomMargin = dp(10);
        b.setLayoutParams(lp);
        b.setOnClickListener(listener);
        target.addView(b);
        return b;
    }

    /** Tucked-away text action (fresh start, diagnostic log). */
    private Button addTextButton(String label, View.OnClickListener listener) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(13);
        b.setTextColor(Color.rgb(140, 190, 185));
        b.setBackgroundColor(Color.TRANSPARENT);
        b.setGravity(Gravity.CENTER);
        b.setMinHeight(dp(48)); // Android touch target
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = dp(24);
        lp.rightMargin = dp(24);
        b.setLayoutParams(lp);
        b.setOnClickListener(listener);
        buttons.addView(b);
        return b;
    }

    /** Theme-matched filled play triangle beside Play words. */
    private Drawable makePlayIcon() {
        return new Drawable() {
            private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

            @Override
            public void draw(Canvas canvas) {
                android.graphics.Rect b = getBounds();
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.rgb(244, 241, 232)); // offwhite
                Path tri = new Path();
                float insetX = b.width() * 0.22f;
                float insetY = b.height() * 0.14f;
                tri.moveTo(b.left + insetX, b.top + insetY);
                tri.lineTo(b.left + insetX, b.bottom - insetY);
                tri.lineTo(b.right - insetX * 0.55f, b.centerY());
                tri.close();
                canvas.drawPath(tri, paint);
            }

            @Override public void setAlpha(int alpha) { paint.setAlpha(alpha); }
            @Override public void setColorFilter(android.graphics.ColorFilter cf) {
                paint.setColorFilter(cf);
            }
            @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
            @Override public int getIntrinsicWidth() { return dp(24); }
            @Override public int getIntrinsicHeight() { return dp(24); }
        };
    }

    /** Refresh-icon-only manual update button, no words. */
    private View makeUpdateButton() {
        View v = new View(this) {
            private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

            @Override
            protected void onDraw(Canvas canvas) {
                super.onDraw(canvas);
                float cx = getWidth() / 2f;
                float cy = getHeight() / 2f;
                float r = Math.min(cx, cy) - dp(11);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, dp(2)));
                paint.setStrokeCap(Paint.Cap.ROUND);
                paint.setColor(Color.rgb(220, 245, 238));
                RectF arc = new RectF(cx - r, cy - r, cx + r, cy + r);
                canvas.drawArc(arc, -35f, 300f, false, paint);
                // Arrowhead at the arc's open end (upper right).
                float ax = cx + r * 0.82f;
                float ay = cy - r * 0.57f;
                paint.setStyle(Paint.Style.FILL);
                Path head = new Path();
                head.moveTo(ax + dp(5), ay - dp(2));
                head.lineTo(ax - dp(4), ay - dp(5));
                head.lineTo(ax - dp(1), ay + dp(5));
                head.close();
                canvas.drawPath(head, paint);
            }
        };
        GradientDrawable box = new GradientDrawable();
        box.setColor(Color.argb(180, 16, 52, 56));
        box.setCornerRadius(dp(16)); // matches Play button roundness
        box.setStroke(Math.max(2, dp(1)), Color.rgb(64, 150, 140));
        v.setBackground(box);
        v.setContentDescription("Check for update");
        v.setOnClickListener(x -> checkForUpdateManually());
        return v;
    }

    /** Manual update check on its own centred line (other states). */
    private void addUpdateCheckButton() {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER);
        row.addView(makeUpdateButton(),
                new LinearLayout.LayoutParams(dp(44), dp(44)));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(10);
        buttons.addView(row, lp);
    }

    /** Upstream Zeetures version, e.g. "v0.105.0", from the
     *  versionName ("0.105.0-c2-android38") -- the official
     *  repo's version, not the Android build number. */
    private String upstreamVersion() {
        try {
            String name = getPackageManager()
                    .getPackageInfo(getPackageName(), 0).versionName;
            if (name != null) {
                int dash = name.indexOf('-');
                String upstream = dash > 0 ? name.substring(0, dash) : name;
                if (!upstream.isEmpty())
                    return "v" + upstream;
            }
        } catch (Exception ignored) {
        }
        return "";
    }

    private void refresh() {
        if (busy || launching)
            return;
        // The loading progress bar must never linger on the
        // Play screen: launch()/update checks show it, and
        // returning here left its thin track visible as a
        // line under the banner (James, c2-android33/36).
        progress.setVisibility(View.GONE);
        buttons.removeAllViews();
        playButtons.removeAllViews();

        if (!hasAllFilesAccess()) {
            status.setVisibility(View.GONE); // no top text box (James)
            addButton("Grant all-files access", v -> {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            });
            addUpdateCheckButton();
            return;
        }
        BASE.mkdirs();

        File c2 = c2Data();
        if (c2 != null) {
            try {
                GogInstaller.repairMachineCfg(c2);
            } catch (Exception ignored) {
            }
            // Installed is installed (c2-android17): no install
            // prompt in the main UI -- reinstall lives in the
            // quiet repair overflow at the bottom.
            final File data = c2;
            List<WorldInfo> worlds = listWorlds(c2);
            status.setVisibility(View.GONE);
            if (!worlds.isEmpty()) {
                WorldInfo newest = worlds.get(0);
                Button continueButton = addButton("Continue \u2014 " + newest.name,
                        v -> launch(new File[] { data }, newest.name), true);
                // A long world name ellipsizes inside the screen
                // instead of pushing the button off both edges.
                continueButton.setSingleLine(true);
                continueButton.setEllipsize(TextUtils.TruncateAt.END);
                continueButton.setMaxWidth(
                        getResources().getDisplayMetrics().widthPixels - dp(48));
                TextView head = new TextView(this);
                head.setText("Your worlds");
                head.setTextColor(Color.rgb(170, 225, 205));
                head.setTextSize(15);
                head.setTypeface(Typeface.DEFAULT_BOLD);
                head.setPadding(dp(28), dp(10), dp(28), dp(8));
                buttons.addView(head);
                for (WorldInfo w : worlds) {
                    String when = new SimpleDateFormat("MMM d, h:mm a", Locale.US)
                            .format(new Date(w.mtime));
                    String detail = w.creatures + (w.creatures == 1 ? " creature" : " creatures")
                            + (w.eggs > 0 ? ", " + w.eggs + (w.eggs == 1 ? " egg" : " eggs") : "")
                            + " \u00b7 saved " + when;
                    Button card = addButton(w.name + "\n" + detail,
                            v -> launch(new File[] { data }, w.name));
                    card.setGravity(Gravity.CENTER_VERTICAL | Gravity.LEFT);
                    card.setTextSize(16);
                }
                addButton("New world\u2026", v -> launch(new File[] { data }, null, true));
            } else {
                // Play only, in its under-banner container (c2-android52)
                addButton("Play Zeetures",
                        v -> launch(new File[] { data }, null), true, playButtons);
            }
            // Smaller Repair + refresh-only update centred as a
            // group under Play (c2-android34, James).
            android.widget.FrameLayout actionRow =
                    new android.widget.FrameLayout(this);
            LinearLayout centreGroup = new LinearLayout(this);
            centreGroup.setOrientation(LinearLayout.HORIZONTAL);
            centreGroup.setGravity(Gravity.CENTER);
            Button repair = new Button(this);
            repair.setText("Repair / reinstall");
            repair.setAllCaps(false);
            repair.setTextSize(13);
            repair.setTextColor(Color.rgb(140, 190, 185));
            repair.setGravity(Gravity.CENTER);
            repair.setMinWidth(dp(148));
            repair.setMinimumWidth(dp(148));
            repair.setMinHeight(dp(38));
            repair.setMinimumHeight(dp(38));
            repair.setPadding(dp(12), dp(6), dp(12), dp(6));
            GradientDrawable repairBox = new GradientDrawable();
            repairBox.setColor(Color.TRANSPARENT);
            repairBox.setCornerRadius(dp(16)); // matches Play button roundness
            repairBox.setStroke(Math.max(2, dp(1)), Color.rgb(220, 60, 60));
            repair.setBackground(repairBox);
            repair.setOnClickListener(v -> repairMenu(data, worlds));
            // c2-android57 (James): Repair + refresh centred
            // as one group on their line -- the group's outer
            // button edges are equidistant from the screen
            // edges (centreGroup is wrap-content and centred
            // in the full-width row). This undoes the
            // c2-android55 spacer that centred Repair alone.
            // Heights unchanged: nothing moves vertically.
            centreGroup.addView(repair, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, dp(38)));
            LinearLayout.LayoutParams updateLp =
                    new LinearLayout.LayoutParams(dp(38), dp(38));
            updateLp.leftMargin = dp(8);
            centreGroup.addView(makeUpdateButton(), updateLp);
            android.widget.FrameLayout.LayoutParams centreLp =
                    new android.widget.FrameLayout.LayoutParams(
                            android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                            android.widget.FrameLayout.LayoutParams.WRAP_CONTENT);
            centreLp.gravity = Gravity.CENTER;
            actionRow.addView(centreGroup, centreLp);
            buttons.addView(actionRow, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(44)));
            return;
        }

        // No top text box (James, c2-android49): banner,
        // buttons, version/links only. Plain button label,
        // no parenthetical. Install lives in the Play
        // button's container (c2-android52, James): banner
        // and Install sit in the same area as banner and
        // Play on the installed screen.
        status.setVisibility(View.GONE);
        addButton("Install from GOG installer", v -> pickInstaller(), true,
                playButtons);
        // The two buttons that sat under Install ("Look in
        // Download folder for installers", "Re-check
        // /sdcard/Creatures2") were removed (James,
        // c2-android50), and the empty space held for them
        // is gone too (c2-android52): it only existed to
        // pin Install to its old spot. Without it the
        // weighted spacers grow and banner + Install land
        // in the same area as banner + Play (near-exact
        // when no diagnostic log button shows), while
        // Diagnostic log / links stay put -- they are
        // anchored to the bottom of the stack.
        addLogButton();
        // No update/refresh button on the install screen
        // (James, c2-android59); the Play screen keeps its
        // refresh beside Repair. The removed row's exact
        // height (10dp margin + 44dp button) is held as
        // empty space so banner, Install, Diagnostic log
        // and the version/links line keep their places.
        View updateGap = new View(this);
        LinearLayout.LayoutParams gapLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(44));
        gapLp.topMargin = dp(10);
        buttons.addView(updateGap, gapLp);
    }

    // Diagnostic log (android11, Downloads path android12): the game
    // writes quit/script events to Download/zeetures.log automatically;
    // view it from here, or attach that file directly.
    /** The newest regular log file of the two locations. */
    private File logFile() {
        boolean primary = LOG_FILE.isFile();
        boolean fallback = LOG_FALLBACK.isFile();
        if (primary && fallback)
            return LOG_FALLBACK.lastModified() > LOG_FILE.lastModified()
                    ? LOG_FALLBACK : LOG_FILE;
        if (fallback)
            return LOG_FALLBACK;
        return LOG_FILE;
    }

    private static void deleteTree(File f) {
        File[] kids = f.listFiles();
        if (kids != null)
            for (File k : kids)
                deleteTree(k);
        f.delete();
    }

    private void addLogButton() {
        File log = logFile();
        if (log.isFile())
            addTextButton("Diagnostic log", v -> showLog());
    }

    private String readLogTail(int maxBytes) {
        File log = logFile();
        try (FileInputStream in = new FileInputStream(log)) {
            long skip = Math.max(0, log.length() - maxBytes);
            long skipped = 0;
            while (skipped < skip) {
                long n = in.skip(skip - skipped);
                if (n <= 0)
                    break;
                skipped += n;
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0)
                out.write(buf, 0, n);
            return out.toString("UTF-8");
        } catch (Exception e) {
            return "(could not read " + log.getAbsolutePath() + ": " + e + ")";
        }
    }

    private void showLog() {
        File log = logFile();
        String header = log.equals(LOG_FILE)
                ? "Log: Download/zeetures.log\n\n"
                : "Log: " + log.getAbsolutePath()
                        + " (the newest of the two log files)\n\n";
        String text = header + readLogTail(48 * 1024);
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextSize(11);
        tv.setTypeface(android.graphics.Typeface.MONOSPACE);
        tv.setTextIsSelectable(true);
        int pad = dp(12);
        tv.setPadding(pad, pad, pad, pad);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(tv);
        new AlertDialog.Builder(this)
                .setTitle(log.equals(LOG_FILE)
                        ? "Log: Download/zeetures.log"
                        : "Log: " + log.getAbsolutePath())
                .setView(scroll)
                .setPositiveButton("Share", (d, w) -> {
                    Intent send = new Intent(Intent.ACTION_SEND);
                    send.setType("text/plain");
                    send.putExtra(Intent.EXTRA_SUBJECT, "Creatures 2 diagnostic log");
                    send.putExtra(Intent.EXTRA_TEXT, readLogTail(96 * 1024));
                    startActivity(Intent.createChooser(send, "Share diagnostic log"));
                })
                .setNegativeButton("Close", null)
                .show();
        scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
    }

    /** Quiet overflow: reinstall, fresh start, diagnostic log. */
    private void repairMenu(File data, List<WorldInfo> worlds) {
        List<String> items = new ArrayList<>();
        items.add("Reinstall from GOG installer");
        if (!worlds.isEmpty())
            items.add("Start fresh (delete saved worlds)");
        if (logFile().isFile())
            items.add("Diagnostic log");
        new AlertDialog.Builder(this)
                .setTitle("Repair / reinstall")
                .setItems(items.toArray(new String[0]), (d, which) -> {
                    String item = items.get(which);
                    if (item.startsWith("Reinstall"))
                        pickInstaller();
                    else if (item.startsWith("Diagnostic"))
                        showLog();
                    else
                        new AlertDialog.Builder(this)
                                .setTitle("Start fresh?")
                                .setMessage("Delete your saved Creatures 2 worlds? "
                                        + "They will not come back.")
                                .setPositiveButton("Delete", (d2, w2) -> {
                                    for (String folder : new String[] {"Worlds", "My Worlds"}) {
                                        File dir = GogInstaller.childIgnoreCase(data, folder);
                                        if (dir != null)
                                            deleteTree(dir);
                                    }
                                    refresh();
                                })
                                .setNegativeButton("Keep them", null)
                                .show();
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    /** Disable a container and everything tappable inside it. */
    private static void setEnabledRecursive(View view, boolean enabled) {
        view.setEnabled(enabled);
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); i++)
                setEnabledRecursive(group.getChildAt(i), enabled);
        }
    }

    private void launch(File[] dataDirs, String worldName) {
        launch(dataDirs, worldName, false);
    }

    // newWorld: "New world..." -- the chooser's new-world form,
    // past any world chosen to open at launch (EXTRA_NEW_WORLD)
    private void launch(File[] dataDirs, String worldName, boolean newWorld) {
        if (busy || launching)
            return;
        launching = true;
        // Native-feeling transition: say what is happening and stop
        // double-taps while the world restores. Both containers:
        // Play lives in playButtons, the world cards in buttons.
        status.setVisibility(View.VISIBLE);
        status.setText("Loading your world\u2026");
        progress.setVisibility(View.GONE); // bar is update-download only
        setEnabledRecursive(buttons, false);
        setEnabledRecursive(playButtons, false);
        for (File dir : dataDirs) {
            try {
                GogInstaller.repairMachineCfg(dir);
            } catch (Exception ignored) {
            }
        }
        prepareEnvironment();
        String[] paths = new String[dataDirs.length];
        for (int i = 0; i < dataDirs.length; i++)
            paths[i] = dataDirs[i].getAbsolutePath();
        Intent intent = new Intent(this, Creatures2Activity.class);
        intent.putExtra(Creatures2Activity.EXTRA_DATA_PATHS, paths);
        if (worldName != null && isProtectedWorld(dataDirs, worldName))
            // Continue/card must not bypass the password: the
            // chooser opens with it selected, asking (android72)
            intent.putExtra(Creatures2Activity.EXTRA_ASK_WORLD, worldName);
        else if (worldName != null)
            intent.putExtra(Creatures2Activity.EXTRA_WORLD, worldName);
        else if (newWorld)
            intent.putExtra(Creatures2Activity.EXTRA_NEW_WORLD, true);
        Thread art = artThread;
        if (art != null && art.isAlive()) {
            // wait for the art off the UI thread (joining here
            // froze the Play tap, ANR territory), then start
            new Thread(() -> {
                try {
                    art.join(15000);
                } catch (InterruptedException ignored) {
                }
                runOnUiThread(() -> startGame(intent));
            }, "creatures2-launch").start();
        } else {
            startGame(intent);
        }
    }

    static boolean isProtectedWorld(File[] dataDirs, String worldName) {
        for (File dir : dataDirs) {
            File worlds = GogInstaller.childIgnoreCase(dir, "Worlds");
            if (worlds != null
                    && new File(new File(worlds, worldName), "lock.txt").isFile())
                return true;
        }
        return false;
    }

    static boolean isProtectedWorld(String[] dataPaths, String worldName) {
        File[] dirs = new File[dataPaths.length];
        for (int i = 0; i < dataPaths.length; i++)
            dirs[i] = new File(dataPaths[i]);
        return isProtectedWorld(dirs, worldName);
    }

    private void startGame(Intent intent) {
        if (isFinishing() || isDestroyed())
            return; // backed out while art extracted: do not launch
        try {
            startActivity(intent);
        } catch (Exception e) {
            launching = false;
            refresh();
            status.setVisibility(View.VISIBLE);
            status.setText("Could not start Zeetures: " + e.getMessage());
        }
    }

    // ---- installer import ----

    private void pickInstaller() {
        if (busy || launching)
            return;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQ_PICK_INSTALLER);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_PICK_INSTALLER || resultCode != RESULT_OK || data == null)
            return;
        Uri uri = data.getData();
        if (uri == null || busy || launching)
            return;
        setBusy(true, "Copying the installer in\u2026", false);
        new Thread(() -> {
            File tmp = null;
            try {
                // keep the original name: error messages name the
                // missing .bin part after it
                String name = ".installer-tmp.bin";
                try (Cursor cursor = getContentResolver().query(uri,
                        new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
                    if (cursor != null && cursor.moveToFirst()) {
                        String display = cursor.getString(0);
                        if (display != null && !display.isEmpty())
                            name = new File(display).getName();
                    }
                } catch (Exception ignored) {
                }
                tmp = new File(BASE, name);
                if (tmp.exists())
                    tmp = new File(BASE, ".installer-tmp-" + name);
                try (InputStream in = new BufferedInputStream(getContentResolver().openInputStream(uri));
                     OutputStream out = new BufferedOutputStream(new FileOutputStream(tmp))) {
                    byte[] buf = new byte[64 * 1024];
                    int n;
                    while ((n = in.read(buf)) > 0)
                        out.write(buf, 0, n);
                }
                installFromFileSync(tmp);
            } catch (Exception e) {
                showError(e);
            } finally {
                // The copied installer is ours and goes either
                // way: a failed import must not leave a copy in
                // /sdcard/Creatures2 masquerading as game data.
                if (tmp != null)
                    tmp.delete();
            }
        }, "creatures2-install").start();
    }

    private void installFromFile(File installer) {
        if (busy || launching)
            return;
        setBusy(true, "Unpacking " + installer.getName() + "\u2026", false);
        new Thread(() -> {
            try {
                installFromFileSync(installer);
            } catch (Exception e) {
                showError(e);
            }
        }, "creatures2-install").start();
    }

    private void installFromFileSync(File installer) throws Exception {
        File work = new File(BASE, ".install-tmp");
        // dispatch on the file itself, not its name: a picked file
        // may have lost its original name on the way in
        // Status text only: no progress line outside update downloads.
        GogInstaller.Progress onProgress = (done, total, current) -> runOnUiThread(() -> {
            progress.setVisibility(View.GONE);
            status.setText("Unpacking\u2026 " + current);
        });
        final GogInstaller.Result result;
        try {
            result = InnoInstaller.isWindowsExe(installer)
                    ? InnoInstaller.install(installer, work, BASE, onProgress)
                    : GogInstaller.install(installer, work, BASE, onProgress);
        } finally {
            // Work folder emptied on failure too, whichever
            // installer path ran.
            deleteTree(work);
        }
        runOnUiThread(() -> {
            busy = false;
            progress.setVisibility(View.GONE);
            if (isFinishing() || isDestroyed())
                return;
            status.setText("Creatures 2 installed: " + result.filesInstalled
                    + " files into " + result.dataDirs.get(0).getParent() + "."
                    + (result.placeholderExe
                            ? "\n(The installer had no Creatures2.exe; a stand-in was made, "
                                    + "so the word list comes from the engine's own lists.)"
                            : ""));
            refreshKeepStatus();
        });
    }

    private void refreshKeepStatus() {
        String keep = status.getText().toString();
        refresh();
        status.setVisibility(View.VISIBLE);
        status.setText(keep);
    }

    /** showProgress only for an actual update download: the progress
     *  line must never appear anywhere else (James, c2-android62). */
    private void setBusy(boolean on, String message, boolean showProgress) {
        busy = on;
        runOnUiThread(() -> {
            status.setVisibility(View.VISIBLE);
            status.setText(message);
            if (on) {
                // Both containers: Play/Install in playButtons
                // must not stay tappable while busy.
                buttons.removeAllViews();
                playButtons.removeAllViews();
            }
            progress.setVisibility(on && showProgress
                    ? View.VISIBLE : View.GONE);
            progress.setIndeterminate(on && showProgress);
        });
    }

    private void showError(Exception e) {
        runOnUiThread(() -> {
            busy = false;
            progress.setVisibility(View.GONE);
            if (isFinishing() || isDestroyed())
                return;
            status.setVisibility(View.VISIBLE);
            status.setText("That didn't work: " + e.getMessage());
            buttons.removeAllViews();
            playButtons.removeAllViews();
            addButton("Try another installer", v -> pickInstaller());
            addButton("Back", v -> refresh());
        });
    }
}
