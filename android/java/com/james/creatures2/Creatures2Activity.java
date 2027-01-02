package com.james.creatures2;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import org.libsdl.app.SDLActivity;

import java.util.ArrayList;
import java.util.List;

/**
 * The game itself: SDLActivity running libmain.so (the Zeetures engine running Creatures 2 as intended),
 * pointed at the Creatures 2 folder SetupActivity found or installed.
 */
public class Creatures2Activity extends SDLActivity {

    public static final String EXTRA_DATA_PATHS = "dataPaths";
    public static final String EXTRA_WORLD = "world";
    // "New world..." on the Play screen: open the chooser on its
    // new-world form, past any world chosen to open at launch
    public static final String EXTRA_NEW_WORLD = "newWorld";
    // protected world: chooser with it selected, asking its password
    public static final String EXTRA_ASK_WORLD = "askWorld";

    // ---- rocking-egg loading overlay (c2-android44/47, James:
    // "loading egg just rocking, no crack lines") ----
    // Shown by native code (LoadingEgg.h) once a world is chosen,
    // hidden after gameplay's first frame is drawn. It lives on the
    // UI thread, so the pink Zeetures egg keeps rocking while the
    // native thread is busy loading the world.
    private static Creatures2Activity instance;
    private LoadingEggView loadingEgg;

    public static void showLoadingEgg(final String world) {
        final Creatures2Activity a = instance;
        if (a == null)
            return;
        a.runOnUiThread(() -> {
            if (instance != a || a.isFinishing() || a.isDestroyed())
                return;
            if (a.loadingEgg == null) {
                a.loadingEgg = new LoadingEggView(a);
                a.addContentView(a.loadingEgg, new FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT));
            }
            a.loadingEgg.start(world);
        });
    }

    public static void hideLoadingEgg() {
        final Creatures2Activity a = instance;
        if (a == null)
            return;
        a.runOnUiThread(() -> {
            if (a.loadingEgg != null) {
                a.loadingEgg.stop();
                ViewGroup parent = (ViewGroup) a.loadingEgg.getParent();
                if (parent != null)
                    parent.removeView(a.loadingEgg);
                a.loadingEgg = null;
            }
        });
    }

    private static class LoadingEggView extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Bitmap egg;
        private String world = "";
        private long startedAt;
        private boolean running;

        LoadingEggView(Context context) {
            super(context);
            int id = context.getResources().getIdentifier(
                    "ic_launcher_foreground", "drawable", context.getPackageName());
            egg = id != 0 ? BitmapFactory.decodeResource(context.getResources(), id) : null;
            setClickable(true); // swallow touches while loading
        }

        void start(String worldName) {
            world = worldName == null ? "" : worldName;
            startedAt = SystemClock.uptimeMillis();
            running = true;
            setVisibility(VISIBLE);
            invalidate();
        }

        void stop() {
            running = false;
        }

        @Override
        protected void onDraw(Canvas canvas) {
            int w = getWidth(), h = getHeight();
            if (w == 0 || h == 0)
                return;
            float t = (SystemClock.uptimeMillis() - startedAt) / 1000f;
            // chooser backdrop: teal-to-purple gradient + soft glows
            paint.setShader(new LinearGradient(0, 0, 0, h,
                    Color.rgb(8, 38, 36), Color.rgb(24, 22, 44), Shader.TileMode.CLAMP));
            canvas.drawRect(0, 0, w, h, paint);
            paint.setShader(null);
            paint.setColor(Color.argb(42, 20, 120, 110));
            canvas.drawCircle(w * 0.12f, h * 0.82f, h * 0.34f, paint);
            paint.setColor(Color.argb(38, 90, 70, 160));
            canvas.drawCircle(w * 0.90f, h * 0.18f, h * 0.30f, paint);

            float cx = w / 2f, cy = h / 2f;
            float size = Math.min(w, h) * 0.42f;
            // rocking side to side, pivoting near the egg's base,
            // with a small hop as it tips
            float rock = (float) Math.sin(t * Math.PI * 2 / 0.9) * 11f;
            float hop = Math.abs((float) Math.sin(t * Math.PI * 2 / 0.9)) * size * 0.03f;
            canvas.save();
            canvas.translate(cx, cy - hop);
            canvas.rotate(rock, 0, size * 0.42f);
            RectF dst = new RectF(-size / 2, -size / 2, size / 2, size / 2);
            if (egg != null) {
                paint.setColor(Color.WHITE);
                canvas.drawBitmap(egg, null, dst, paint);
            }
            canvas.restore();

            paint.setColor(Color.rgb(235, 245, 240));
            paint.setTextAlign(Paint.Align.CENTER);
            float baseTextSize = Math.min(w, h) * 0.055f;
            paint.setTextSize(baseTextSize);
            String dots = (int) (t * 2) % 3 == 0 ? "." : (int) (t * 2) % 3 == 1 ? ".." : "...";
            String label = world.isEmpty() ? "Loading" + dots
                    : "Loading " + world + dots;
            // A long world name shrinks to fit the screen, then
            // ellipsizes: it must never run off both edges.
            float maxWidth = w * 0.92f;
            float measured = paint.measureText(label);
            if (measured > maxWidth) {
                float shrunk = Math.max(baseTextSize * 0.55f,
                        baseTextSize * maxWidth / measured);
                paint.setTextSize(shrunk);
                if (paint.measureText(label) > maxWidth) {
                    int fit = paint.breakText(label, true,
                            maxWidth - paint.measureText("\u2026"), null);
                    label = label.substring(0, Math.max(0, fit)) + "\u2026";
                }
            }
            canvas.drawText(label, cx, cy + size * 0.72f, paint);

            if (running)
                postInvalidateDelayed(16);
        }

    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        instance = this;
        // before SDL loads and starts the native thread (also covers this
        // activity being restarted on its own after process death)
        SetupActivity.prepareNativeEnvironment();
        // after an update, a Recents relaunch bypasses the Play
        // screen: new art must still extract (c2-android74)
        SetupActivity.startArtExtraction(this);
        super.onCreate(savedInstanceState);
    }

    @Override
    protected void onDestroy() {
        boolean finishing = isFinishing();
        // No egg overlay or stale instance may outlive this
        // activity: native code calls show/hide through the
        // static instance.
        if (instance == this)
            instance = null;
        if (loadingEgg != null) {
            loadingEgg.stop();
            ViewGroup parent = (ViewGroup) loadingEgg.getParent();
            if (parent != null)
                parent.removeView(loadingEgg);
            loadingEgg = null;
        }
        super.onDestroy();
        // The game runs in its own process and SDL/native state
        // cannot restart cleanly inside it: a finishing destroy
        // ends the process so the next Play starts fresh. A
        // non-finishing destroy (recreation) must not.
        if (finishing)
            System.exit(0);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL3",
            "main"
        };
    }

    @Override
    protected String[] getArguments() {
        String[] paths = getIntent().getStringArrayExtra(EXTRA_DATA_PATHS);
        if (paths == null || paths.length == 0)
            paths = new String[] { SetupActivity.C2_DIR.getAbsolutePath() };
        List<String> args = new ArrayList<>();
        for (String p : paths) {
            args.add("-d");
            args.add(p);
        }
        String askWorld = getIntent().getStringExtra(EXTRA_ASK_WORLD);
        String world = getIntent().getStringExtra(EXTRA_WORLD);
        // c2-android74: recheck protection now -- a world given
        // a password in-game, then relaunched from Recents with
        // the retained intent, must still ask
        if ((askWorld == null || askWorld.isEmpty())
                && world != null && !world.isEmpty()
                && SetupActivity.isProtectedWorld(paths, world))
            askWorld = world;
        if (askWorld != null && !askWorld.isEmpty())
            args.add("--ask-world=" + askWorld);
        else if (world != null && !world.isEmpty())
            args.add("--world=" + world);
        else if (getIntent().getBooleanExtra(EXTRA_NEW_WORLD, false))
            args.add("--new-world");
        return args.toArray(new String[0]);
    }
}
