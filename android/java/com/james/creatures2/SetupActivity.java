package com.james.creatures2;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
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
import android.view.Gravity;
import android.view.View;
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
    private boolean busy = false;
    // Daily update check (c2-android30): once per open of this
    // screen; pendingInstallApk waits out the unknown-apps grant.
    private boolean updateCheckStarted = false;
    private boolean updateFetchRunning = false;
    private File pendingInstallApk = null;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prepareEnvironment();
        buildUi();
        refresh();
    }

    @Override
    protected void onResume() {
        super.onResume();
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

    private void maybeCheckForUpdate() {
        // Returning from the unknown-apps settings with a
        // downloaded update waiting: install it now if allowed.
        if (pendingInstallApk != null && pendingInstallApk.exists()
                && canInstallPackages()) {
            File apk = pendingInstallApk;
            pendingInstallApk = null;
            launchInstaller(apk);
            return;
        }
        if (updateCheckStarted || busy)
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
        if (updateFetchRunning)
            return;
        updateCheckStarted = true;
        final String installed;
        try {
            installed = getPackageManager()
                    .getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            return;
        }
        fetchUpdate(installed, false);
    }

    /** Manual check (c2-android32): immediate, ignores daily trigger. */
    private void checkForUpdateManually() {
        if (busy || updateFetchRunning)
            return;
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
        progress.setVisibility(View.VISIBLE);
        progress.setIndeterminate(true);
        fetchUpdate(installed, true);
    }

    private void fetchUpdate(String installed, boolean manual) {
        updateFetchRunning = true;
        new Thread(() -> {
            try {
                UpdateChecker.Release latest = UpdateChecker.fetchLatest();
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
                    if (manual) {
                        progress.setVisibility(View.GONE);
                        refresh();
                    }
                    if (isFinishing() || isDestroyed())
                        return;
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
                        // Offline or GitHub unreachable: silent, baseline
                        // untouched so the next open retries.
                        updateCheckStarted = false;
                        return;
                    }
                    progress.setVisibility(View.GONE);
                    refresh();
                    if (!isFinishing() && !isDestroyed())
                        showUpdateCheckMessage("Couldn't check for updates",
                                "Check your internet connection and try again.");
                });
            }
        }, "zeetures-update-check").start();
    }

    private void showUpdateCheckMessage(String title, String message) {
        new AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(message)
                .setPositiveButton("OK", null)
                .show();
    }

    private void showUpdatePrompt(String installed,
                                  UpdateChecker.Release latest) {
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
                    updatePrefs().edit()
                            .putLong("update_baseline_millis",
                                    System.currentTimeMillis())
                            .apply();
                })
                .setCancelable(false)
                .show();
    }

    private void downloadUpdate(UpdateChecker.Release latest) {
        setBusy(true, "Downloading Zeetures update\u2026");
        new Thread(() -> {
            try {
                File dest = UpdateApkProvider.updateFile(this);
                dest.getParentFile().mkdirs();
                File tmp = new File(dest.getParentFile(), "Zeetures.apk.part");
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
                try (InputStream in = new BufferedInputStream(conn.getInputStream());
                     OutputStream out = new BufferedOutputStream(
                             new FileOutputStream(tmp))) {
                    byte[] buf = new byte[64 * 1024];
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                        done += n;
                        if (total > 0) {
                            final int pct = (int) (done * 100 / total);
                            runOnUiThread(() -> {
                                progress.setVisibility(View.VISIBLE);
                                progress.setIndeterminate(false);
                                progress.setMax(100);
                                progress.setProgress(pct);
                                status.setText("Downloading Zeetures update\u2026 "
                                        + pct + "%");
                            });
                        }
                    }
                } finally {
                    conn.disconnect();
                }
                if (dest.exists())
                    dest.delete();
                if (!tmp.renameTo(dest))
                    throw new java.io.IOException("could not save the update");
                runOnUiThread(() -> {
                    busy = false;
                    progress.setVisibility(View.GONE);
                    refresh();
                    if (canInstallPackages()) {
                        launchInstaller(dest);
                    } else {
                        pendingInstallApk = dest;
                        new AlertDialog.Builder(this)
                                .setTitle("Allow Zeetures to install updates")
                                .setMessage("The update is downloaded. Android "
                                        + "needs your permission for Zeetures to "
                                        + "install it \u2014 allow it on the next "
                                        + "screen, then come back and the "
                                        + "installer opens.")
                                .setPositiveButton("Open settings", (d, w) -> {
                                    Intent intent = new Intent(
                                            Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                            Uri.parse("package:" + getPackageName()));
                                    startActivity(intent);
                                })
                                .setNegativeButton("Later", (d, w) ->
                                        pendingInstallApk = null)
                                .show();
                    }
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    busy = false;
                    progress.setVisibility(View.GONE);
                    refresh();
                    status.setVisibility(View.VISIBLE);
                    status.setText("Update download didn't work: "
                            + e.getMessage()
                            + "\nYou can keep playing this version.");
                });
            }
        }, "zeetures-update-download").start();
    }

    private boolean canInstallPackages() {
        return Build.VERSION.SDK_INT < 26
                || getPackageManager().canRequestPackageInstalls();
    }

    private void launchInstaller(File apk) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setDataAndType(UpdateApkProvider.uriFor(this),
                "application/vnd.android.package-archive");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(intent);
        } catch (Exception e) {
            status.setVisibility(View.VISIBLE);
            status.setText("Could not open the installer: " + e.getMessage());
        }
    }

    // ---- environment the native side expects ----

    private Thread artThread;

    /** HOME and working directory for the engine; also called by Creatures2Activity. */
    static void prepareNativeEnvironment() {
        try {
            BASE.mkdirs();
            Os.setenv("HOME", BASE.getAbsolutePath(), true);
        } catch (Exception ignored) {
        }
    }

    private void prepareEnvironment() {
        prepareNativeEnvironment();
        // (re)try until the marker is there: the first attempt may have
        // run before all-files access was granted
        if ((artThread == null || !artThread.isAlive())
                && !new File(BASE, "zeetures-art/.android-extracted-v2").exists()) {
            artThread = new Thread(this::extractArtIfNeeded, "creatures2-art");
            artThread.start();
        }
    }

    /** Zeetures's own sprites, from APK assets to beside the game data. */
    private void extractArtIfNeeded() {
        try {
            File marker = new File(BASE, "zeetures-art/.android-extracted-v2");
            if (marker.exists())
                return;
            extractAssetTree(getAssets(), "zeetures-art", new File(BASE, "zeetures-art"));
            marker.getParentFile().mkdirs();
            try (OutputStream os = new FileOutputStream(marker)) {
                os.write(1);
            }
        } catch (Exception ignored) {
            // the game runs without its added art; the log will say so
        }
    }

    private void extractAssetTree(AssetManager am, String assetPath, File dest) throws Exception {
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
     * Saved worlds, newest first. The engine keeps them in
     * <data>/Worlds/<name>/ (world.sfc + save/state.txt); "My Worlds"
     * is checked too for hand-copied layouts. (c2-android17: this
     * list drives Continue and the tap-to-load world cards; the old
     * code looked only in My Worlds and never found the real ones.)
     */
    private List<WorldInfo> listWorlds(File data) {
        List<WorldInfo> out = new ArrayList<>();
        for (String folder : new String[] {"Worlds", "My Worlds"}) {
            File worlds = GogInstaller.childIgnoreCase(data, folder);
            if (worlds == null || !worlds.isDirectory())
                continue;
            File[] kids = worlds.listFiles();
            if (kids == null)
                continue;
            for (File world : kids) {
                if (!world.isDirectory() || world.getName().startsWith("."))
                    continue;
                File state = new File(world, "save/state.txt");
                if (!new File(world, "world.sfc").exists() && !state.exists())
                    continue;
                boolean dup = false;
                for (WorldInfo w : out)
                    dup |= w.name.equalsIgnoreCase(world.getName());
                if (dup)
                    continue;
                WorldInfo info = new WorldInfo();
                info.name = world.getName();
                info.mtime = state.exists() ? state.lastModified() : world.lastModified();
                if (state.exists()) {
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

        // Play / repair sit at the bottom (c2-android30, James):
        // a weighted spacer pushes them down; the big instructions
        // block is gone from the screen -- it lives in a popup
        // behind a small offwhite line-drawn ? in a circle.
        View spacer = new View(this);
        root.addView(spacer, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 5f));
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
        // Play screen (c2-android37, James), with the ? help
        // icon at the bottom right on that same line
        // (c2-android38, James). Derived from the
        // versionName's upstream part, before the -c2-androidNN
        // build suffix, so daily upstream syncs update it.
        // FrameLayout keeps the version truly centred while
        // help pins to the right edge independently; the short
        // version text never reaches the help icon.
        android.widget.FrameLayout versionRow =
                new android.widget.FrameLayout(this);
        TextView version = new TextView(this);
        version.setText("Zeetures " + upstreamVersion());
        version.setTextColor(Color.rgb(140, 190, 185));
        version.setTextSize(12);
        version.setGravity(Gravity.CENTER);
        versionRow.addView(version,
                new android.widget.FrameLayout.LayoutParams(
                        android.widget.FrameLayout.LayoutParams.MATCH_PARENT,
                        android.widget.FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER));
        android.widget.FrameLayout.LayoutParams helpLp =
                new android.widget.FrameLayout.LayoutParams(dp(30), dp(30));
        helpLp.gravity = Gravity.RIGHT | Gravity.CENTER_VERTICAL;
        helpLp.rightMargin = dp(8);
        versionRow.addView(makeHelpButton(), helpLp);
        LinearLayout.LayoutParams versionLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        versionLp.topMargin = dp(12);
        root.addView(versionRow, versionLp);

        setContentView(scroll);
    }


    private static final String HELP_TEXT =
            "Joystick bottom-left pans / travels the map\n"
            + "Tap = left click\n"
            + "Double tap = double click\n"
            + "Long hold = grab and carry (lift to drop)\n"
            + "Tap while carrying = drop\n"
            + "Two-finger tap = right click\n"
            + "Hamburger = menu\n"
            + "Power = save & quit (asks first)\n"
            + "+ / - zoom 25-100%\n"
            + "< name > cycles creatures\n"
            + "Tap the name to follow it\n"
            + "Long-hold the name for a list to pick from\n"
            + "Eye button = what the creature is looking at\n"
            + "Tap the world to unfollow\n"
            + "Kits open fullscreen; X or Back closes\n"
            + "Long-press in a kit = right click\n"
            + "Drag kit content or its scrollbar to scroll\n"
            + "Back closes a menu or kit first; otherwise saves and quits";

    /** Small offwhite line-drawn ? in a circle (c2-android30). */
    private View makeHelpButton() {
        View v = new View(this) {
            private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

            @Override
            protected void onDraw(Canvas canvas) {
                super.onDraw(canvas);
                float cx = getWidth() / 2f;
                float cy = getHeight() / 2f;
                float r = Math.min(cx, cy) - dp(3);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Math.max(2f, dp(2)));
                paint.setColor(Color.rgb(244, 241, 232)); // offwhite
                canvas.drawCircle(cx, cy, r, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setTextSize(r * 1.25f);
                Paint.FontMetrics fm = paint.getFontMetrics();
                canvas.drawText("?", cx, cy - (fm.ascent + fm.descent) / 2f, paint);
            }
        };
        v.setContentDescription("Help");
        v.setOnClickListener(x -> showHelpPopup());
        return v;
    }

    /** Guide popup: translucent black rounded box, thin line
     *  outline around the whole element and around Close. */
    private void showHelpPopup() {
        TextView tv = new TextView(this);
        tv.setText(HELP_TEXT);
        tv.setTextColor(Color.rgb(220, 240, 235));
        tv.setTextSize(13);
        tv.setLineSpacing(0, 1.35f);
        tv.setGravity(Gravity.CENTER);
        tv.setPadding(dp(16), dp(14), dp(16), dp(14));
        ScrollView scroll = new ScrollView(this);
        scroll.addView(tv);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable box = new GradientDrawable();
        box.setColor(Color.argb(170, 0, 0, 0));
        box.setCornerRadius(dp(14));
        box.setStroke(Math.max(2, dp(1)), Color.rgb(244, 241, 232));
        root.setBackground(box);
        root.setPadding(dp(8), dp(8), dp(8), dp(8));
        root.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        Button close = new Button(this);
        close.setText("Close");
        close.setAllCaps(false);
        close.setTextSize(15);
        close.setTextColor(Color.rgb(244, 241, 232));
        close.setGravity(Gravity.CENTER);
        close.setMinWidth(dp(140));
        close.setMinimumWidth(dp(140));
        close.setMinHeight(dp(48));
        close.setMinimumHeight(dp(48));
        close.setPadding(dp(24), dp(12), dp(24), dp(12));
        GradientDrawable closeBox = new GradientDrawable();
        closeBox.setColor(Color.TRANSPARENT);
        closeBox.setCornerRadius(dp(14));
        closeBox.setStroke(Math.max(2, dp(1)), Color.rgb(244, 241, 232));
        close.setBackground(closeBox);
        LinearLayout.LayoutParams closeLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        closeLp.gravity = Gravity.CENTER_HORIZONTAL;
        closeLp.topMargin = dp(8);
        root.addView(close, closeLp);

        AlertDialog dialog = new AlertDialog.Builder(this)
                .setView(root)
                .create();
        close.setOnClickListener(v -> dialog.dismiss());
        if (dialog.getWindow() != null)
            dialog.getWindow().setBackgroundDrawable(
                    new android.graphics.drawable.ColorDrawable(Color.TRANSPARENT));
        dialog.show();
    }

    private int dp(int v) {
        return (int) (v * getResources().getDisplayMetrics().density);
    }

    private Button addButton(String label, View.OnClickListener listener) {
        return addButton(label, listener, false);
    }

    /** Material-style filled primary / quiet secondary, no theme needed. */
    private Button addButton(String label, View.OnClickListener listener, boolean primary) {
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
        buttons.addView(b);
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
        if (busy)
            return;
        // The loading progress bar must never linger on the
        // Play screen: launch()/update checks show it, and
        // returning here left its thin track visible as a
        // line under the banner (James, c2-android33/36).
        progress.setVisibility(View.GONE);
        buttons.removeAllViews();

        if (!hasAllFilesAccess()) {
            status.setVisibility(View.VISIBLE);
            status.setText("Creatures 2 keeps your game data and worlds in "
                    + "/sdcard/Creatures2, so it needs all-files access first.");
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
                addButton("Continue \u2014 " + newest.name,
                        v -> launch(new File[] { data }, newest.name), true);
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
                addButton("New world\u2026", v -> launch(new File[] { data }, null));
            } else {
                addButton("Play Zeetures",
                        v -> launch(new File[] { data }, null), true);
            }
            // Smaller Repair + refresh-only update centred as a
            // group under Play (c2-android34, James). The ?
            // help icon lives at the bottom right on the
            // version line (c2-android38).
            android.widget.FrameLayout actionRow =
                    new android.widget.FrameLayout(this);
            LinearLayout centreGroup = new LinearLayout(this);
            centreGroup.setOrientation(LinearLayout.HORIZONTAL);
            centreGroup.setGravity(Gravity.CENTER);
            Button repair = new Button(this);
            repair.setText("\u22ef  Repair / reinstall");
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

        status.setVisibility(View.VISIBLE);
        status.setText("No Creatures 2 data found in /sdcard/Creatures2 yet.\n\n"
                + "Install it from your GOG installer for Creatures: "
                + "The Albian Years \u2014 the Windows .exe or the Linux .sh. "
                + "The app unpacks it, it never runs it. Or copy an installed "
                + "Creatures 2 folder into /sdcard/Creatures2 yourself "
                + "(Eden.sfc beside an Images folder), then tap Re-check.");
        addButton("Install from GOG installer (.exe or .sh)", v -> pickInstaller(), true);
        addButton("Look in Download folder for installers", v -> scanDownloads());
        addButton("Re-check /sdcard/Creatures2", v -> refresh());
        addLogButton();
        addUpdateCheckButton();
    }

    // Diagnostic log (android11, Downloads path android12): the game
    // writes quit/script events to Download/zeetures.log automatically;
    // view it from here, or attach that file directly.
    private File logFile() {
        if (LOG_FILE.exists())
            return LOG_FILE;
        if (LOG_FALLBACK.exists())
            return LOG_FALLBACK;
        return LOG_FILE;
    }

    private void deleteTree(File f) {
        File[] kids = f.listFiles();
        if (kids != null)
            for (File k : kids)
                deleteTree(k);
        f.delete();
    }

    private void addLogButton() {
        File log = logFile();
        if (log.exists())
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
                        + " (Download/zeetures.log was not writable)\n\n";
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
        items.add("Reinstall from GOG installer (.exe or .sh)");
        if (!worlds.isEmpty())
            items.add("Start fresh (delete saved worlds)");
        if (logFile().exists())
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

    private void launch(File[] dataDirs, String worldName) {
        // Native-feeling transition: say what is happening and stop
        // double-taps while the world restores.
        status.setVisibility(View.VISIBLE);
        status.setText("Loading your world\u2026");
        progress.setVisibility(View.VISIBLE);
        progress.setIndeterminate(true);
        for (int i = 0; i < buttons.getChildCount(); i++)
            buttons.getChildAt(i).setEnabled(false);
        for (File dir : dataDirs) {
            try {
                GogInstaller.repairMachineCfg(dir);
            } catch (Exception ignored) {
            }
        }
        prepareEnvironment();
        if (artThread != null) {
            try {
                artThread.join(15000); // art beside the game before it looks for it
            } catch (InterruptedException ignored) {
            }
        }
        String[] paths = new String[dataDirs.length];
        for (int i = 0; i < dataDirs.length; i++)
            paths[i] = dataDirs[i].getAbsolutePath();
        Intent intent = new Intent(this, Creatures2Activity.class);
        intent.putExtra(Creatures2Activity.EXTRA_DATA_PATHS, paths);
        if (worldName != null)
            intent.putExtra(Creatures2Activity.EXTRA_WORLD, worldName);
        startActivity(intent);
    }

    // ---- installer import ----

    private void pickInstaller() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, REQ_PICK_INSTALLER);
    }

    private void scanDownloads() {
        buttons.removeAllViews();
        List<File> found = new ArrayList<>();
        for (File dir : new File[] {
                Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),
                BASE,
        }) {
            File[] kids = dir.listFiles();
            if (kids == null)
                continue;
            for (File k : kids) {
                String name = k.getName().toLowerCase();
                if (k.isFile() && (name.endsWith(".sh")
                        || (name.startsWith("setup_") && name.endsWith(".exe"))))
                    found.add(k);
            }
        }
        if (found.isEmpty()) {
            status.setText("No installers in the Download folder or /sdcard/Creatures2. "
                    + "Download the Windows (.exe) or Linux (.sh) Albian Years "
                    + "installer from your GOG library, or pick the file yourself.");
            addButton("Pick installer file", v -> pickInstaller());
            addButton("Back", v -> refresh());
            return;
        }
        status.setText("Installers found. Tap one to unpack it into /sdcard/Creatures2:");
        for (File f : found) {
            addButton(f.getName() + "  (" + (f.length() / (1024 * 1024)) + " MB)",
                    v -> installFromFile(f));
        }
        addButton("Back", v -> refresh());
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_PICK_INSTALLER || resultCode != RESULT_OK || data == null)
            return;
        Uri uri = data.getData();
        if (uri == null)
            return;
        setBusy(true, "Copying the installer in…");
        new Thread(() -> {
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
                File tmp = new File(BASE, name);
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
                tmp.delete();
            } catch (Exception e) {
                showError(e);
            }
        }, "creatures2-install").start();
    }

    private void installFromFile(File installer) {
        setBusy(true, "Unpacking " + installer.getName() + "…");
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
        GogInstaller.Progress onProgress = (done, total, current) -> runOnUiThread(() -> {
            if (total > 0) {
                progress.setVisibility(View.VISIBLE);
                progress.setIndeterminate(false);
                progress.setMax(1000);
                progress.setProgress((int) (done * 1000 / total));
            }
            status.setText("Unpacking\u2026 " + current);
        });
        GogInstaller.Result result = InnoInstaller.isWindowsExe(installer)
                ? InnoInstaller.install(installer, work, BASE, onProgress)
                : GogInstaller.install(installer, work, BASE, onProgress);
        runOnUiThread(() -> {
            busy = false;
            progress.setVisibility(View.GONE);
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
        status.setText(keep + "\n\n" + status.getText());
    }

    private void setBusy(boolean on, String message) {
        busy = on;
        runOnUiThread(() -> {
            status.setText(message);
            buttons.removeAllViews();
            progress.setVisibility(on ? View.VISIBLE : View.GONE);
            progress.setIndeterminate(on);
        });
    }

    private void showError(Exception e) {
        runOnUiThread(() -> {
            busy = false;
            progress.setVisibility(View.GONE);
            status.setText("That didn't work: " + e.getMessage());
            buttons.removeAllViews();
            addButton("Try another installer", v -> pickInstaller());
            addButton("Back", v -> refresh());
        });
    }
}
