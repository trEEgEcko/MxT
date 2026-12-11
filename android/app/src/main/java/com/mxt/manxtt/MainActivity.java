package com.mxt.manxtt;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import java.io.File;

public class MainActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("mxt"); }
    native int nativeStart(String exePath);
    native long nativeFrame(int[] out);
    native void nativeKey(int scan, boolean down);
    native String nativeStopped();

    // Game folder on the phone (the user's own files, never in the APK).
    static final String EXE = Environment.getExternalStorageDirectory() + "/Download/Manx_TT_Super_Bike/MANXTT.EXE";

    SurfaceView sv;
    volatile boolean surfaceOk, alive = true;
    volatile boolean started;
    String msg = "";

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        sv = new SurfaceView(this);
        sv.getHolder().addCallback(this);
        setContentView(sv);
        new Thread(this::loop, "present").start();
    }

    @Override protected void onResume() { super.onResume(); tryStart(); }

    void tryStart() {
        if (started) return;
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            msg = "Allow 'All files access' for MxT, then come back.";
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())));
            return;
        }
        if (!new File(EXE).exists()) { msg = "Not found: " + EXE; return; }
        int rc = nativeStart(EXE);
        started = rc == 0;
        msg = started ? "" : "start failed rc=" + rc;
    }

    // Phase 1: any tap = Enter (menus). Real mouse, d-pad and pedals come later.
    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN) nativeKey(0x1c, true);
        else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) nativeKey(0x1c, false);
        return true;
    }

    void loop() {
        int[] px = new int[640 * 480];
        Bitmap bmp = Bitmap.createBitmap(640, 480, Bitmap.Config.ARGB_8888);
        Paint tp = new Paint(); tp.setColor(Color.WHITE); tp.setTextSize(36);
        Paint fp = new Paint(); fp.setFilterBitmap(false);
        long last = -1;
        while (alive) {
            try { Thread.sleep(8); } catch (InterruptedException x) { return; }
            if (!surfaceOk) continue;
            String stop = started ? nativeStopped() : null;
            long n = started ? nativeFrame(px) : 0;
            if (n == last && stop == null && started) continue;
            last = n;
            if (n != 0) bmp.setPixels(px, 0, 640, 0, 0, 640, 480);
            SurfaceHolder h = sv.getHolder();
            Canvas c = h.lockCanvas();
            if (c == null) continue;
            c.drawColor(Color.BLACK);
            if (n != 0) {
                int W = c.getWidth(), H = c.getHeight();
                float s = Math.min(W / 640f, H / 480f);
                int dw = (int) (640 * s), dh = (int) (480 * s);
                int x0 = (W - dw) / 2, y0 = (H - dh) / 2;
                c.drawBitmap(bmp, null, new Rect(x0, y0, x0 + dw, y0 + dh), fp);
            }
            String t = stop != null ? "Stopped: " + stop : msg;
            if (!t.isEmpty()) c.drawText(t, 20, 60, tp);
            h.unlockCanvasAndPost(c);
        }
    }

    @Override public void surfaceCreated(SurfaceHolder h) { surfaceOk = true; }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) { surfaceOk = false; }
    @Override protected void onDestroy() { alive = false; super.onDestroy(); }
}
