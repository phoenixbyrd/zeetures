package com.james.creatures2;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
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

    // ---- hatching-egg loading overlay (c2-android44, James) ----
    // Shown by native code (LoadingEgg.h) once a world is chosen,
    // hidden after gameplay's first frame is drawn. It lives on the
    // UI thread, so the pink Zeetures egg keeps rocking and cracking
    // while the native thread is busy loading the world.
    private static Creatures2Activity instance;
    private LoadingEggView loadingEgg;

    public static void showLoadingEgg(final String world) {
        final Creatures2Activity a = instance;
        if (a == null)
            return;
        a.runOnUiThread(() -> {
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
            // cracks appear across the upper shell over each cycle,
            // then the egg is whole again for the next rock
            float cycle = (t % 2.7f) / 2.7f;
            drawCracks(canvas, size, cycle);
            canvas.restore();

            paint.setColor(Color.rgb(235, 245, 240));
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(Math.min(w, h) * 0.055f);
            String dots = (int) (t * 2) % 3 == 0 ? "." : (int) (t * 2) % 3 == 1 ? ".." : "...";
            String label = world.isEmpty() ? "Loading" + dots
                    : "Loading " + world + dots;
            canvas.drawText(label, cx, cy + size * 0.72f, paint);

            if (running)
                postInvalidateDelayed(16);
        }

        private void drawCracks(Canvas canvas, float size, float cycle) {
            // three jagged cracks, revealed segment by segment
            float[][][] cracks = {
                {{-0.30f, -0.28f}, {-0.18f, -0.20f}, {-0.24f, -0.10f}, {-0.10f, -0.04f}, {-0.14f, 0.06f}},
                {{0.02f, -0.36f}, {0.08f, -0.26f}, {-0.02f, -0.18f}, {0.10f, -0.10f}, {0.04f, 0.0f}},
                {{0.30f, -0.24f}, {0.20f, -0.16f}, {0.28f, -0.06f}, {0.16f, 0.02f}},
            };
            int total = 0;
            for (float[][] c : cracks)
                total += c.length - 1;
            int shown = (int) (cycle * (total + 2));
            paint.setColor(Color.rgb(74, 32, 66));
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(Math.max(2f, size * 0.012f));
            paint.setStrokeCap(Paint.Cap.ROUND);
            paint.setStrokeJoin(Paint.Join.ROUND);
            int seg = 0;
            for (float[][] c : cracks) {
                Path path = new Path();
                path.moveTo(c[0][0] * size, c[0][1] * size);
                boolean any = false;
                for (int i = 1; i < c.length; i++) {
                    if (seg++ >= shown)
                        break;
                    path.lineTo(c[i][0] * size, c[i][1] * size);
                    any = true;
                }
                if (any)
                    canvas.drawPath(path, paint);
            }
            paint.setStyle(Paint.Style.FILL);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        instance = this;
        // before SDL loads and starts the native thread (also covers this
        // activity being restarted on its own after process death)
        SetupActivity.prepareNativeEnvironment();
        super.onCreate(savedInstanceState);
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
        String world = getIntent().getStringExtra(EXTRA_WORLD);
        if (world != null && !world.isEmpty())
            args.add("--world=" + world);
        return args.toArray(new String[0]);
    }
}
