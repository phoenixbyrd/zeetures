package com.james.creatures2;

import android.os.Bundle;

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

    @Override
    protected void onCreate(Bundle savedInstanceState) {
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
