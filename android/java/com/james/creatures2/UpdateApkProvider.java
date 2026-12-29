package com.james.creatures2;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;

import java.io.File;
import java.io.FileNotFoundException;

/**
 * Serves the downloaded Zeetures.apk update to the Android package
 * installer (c2-android30). Only the one file in cacheDir/updates
 * is exposed, read-only, via a granted content URI -- no file://
 * exposure, no broad storage access for the installer.
 */
public class UpdateApkProvider extends ContentProvider {
    static final String AUTHORITY = "com.james.creatures2.updateprovider";

    static Uri uriFor(android.content.Context ctx) {
        return new Uri.Builder()
                .scheme("content")
                .authority(AUTHORITY)
                .appendPath("Zeetures.apk")
                .build();
    }

    static File updateFile(android.content.Context ctx) {
        return new File(new File(ctx.getCacheDir(), "updates"), "Zeetures.apk");
    }

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public ParcelFileDescriptor openFile(Uri uri, String mode)
            throws FileNotFoundException {
        if (!"Zeetures.apk".equals(uri.getLastPathSegment()))
            throw new FileNotFoundException("unknown update file");
        File f = updateFile(getContext());
        if (!f.exists())
            throw new FileNotFoundException("no downloaded update");
        return ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override
    public String getType(Uri uri) {
        return "application/vnd.android.package-archive";
    }

    @Override
    public Cursor query(Uri uri, String[] p, String s, String[] a, String o) {
        return null;
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int delete(Uri uri, String s, String[] a) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int update(Uri uri, ContentValues v, String s, String[] a) {
        throw new UnsupportedOperationException();
    }
}
