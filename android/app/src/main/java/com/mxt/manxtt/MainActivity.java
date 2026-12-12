package com.mxt.manxtt;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.SparseIntArray;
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
    native void nativeMouseMove(int x, int y);
    native void nativeMouseButton(int b, boolean down);

    // Game folder on the phone (the user's own files, never in the APK).
    static final String EXE = Environment.getExternalStorageDirectory() + "/Download/Manx_TT_Super_Bike/MANXTT.EXE";

    // ---- on-screen buttons. Sizes/positions are in units of u = screen height / 10 ----
    // shape: 0 = rounded box + label, 1 = circle + label, 2..5 = arrow up/down/left/right
    static final class Btn {
        final String label; final int ax, ay; final float ox, oy, w, h; final int scan, shape;
        Btn(String label, int ax, int ay, float ox, float oy, float w, float h, int scan, int shape) {
            this.label = label; this.ax = ax; this.ay = ay; this.ox = ox; this.oy = oy; this.w = w; this.h = h; this.scan = scan; this.shape = shape;
        }
    }
    // ax: 0 = offset from left edge, 1 = from right edge.  ay: 0 = from top, 1 = from bottom.  (offset to the near edge)
    static final Btn[] BTNS = {
        new Btn("ESC",   1, 0, 0.32f, 0.30f, 1.16f, 1.16f, 0x01, 0),
        new Btn("ENTER", 1, 0, 0.56f, 3.66f, 1.14f, 1.14f, 0x1c, 0),
        new Btn("C",     1, 0, 0.56f, 5.20f, 1.15f, 1.15f, 0x2e, 0),   // change view
        new Btn("X",     1, 1, 2.82f, 0.16f, 2.37f, 2.37f, 0x2d, 1),   // brake
        new Btn("Z",     1, 1, 0.16f, 0.16f, 2.37f, 2.37f, 0x2c, 1),   // throttle
        new Btn("",      0, 1, 1.85f, 3.20f, 1.16f, 1.16f, 0xc8, 2),   // gear up
        new Btn("",      0, 1, 3.43f, 3.20f, 1.16f, 1.16f, 0xd0, 3),   // gear down
        new Btn("",      0, 1, 0.50f, 0.54f, 2.47f, 2.47f, 0xcb, 4),   // tilt left
        new Btn("",      0, 1, 3.40f, 0.54f, 2.47f, 2.47f, 0xcd, 5),   // tilt right
    };
    final boolean[] down = new boolean[BTNS.length];
    final SparseIntArray owner = new SparseIntArray();   // finger id -> button index, -1 = game area (mouse)
    volatile boolean dirty = true;

    static RectF rectOf(Btn b, int W, int H) {
        float u = H / 10f;
        float x = b.ax == 0 ? b.ox * u : W - (b.ox + b.w) * u;
        float y = b.ay == 0 ? b.oy * u : H - (b.oy + b.h) * u;
        return new RectF(x, y, x + b.w * u, y + b.h * u);
    }

    SurfaceView sv;
    final Handler hd = new Handler(Looper.getMainLooper());
    volatile boolean surfaceOk, alive = true;
    volatile boolean started;
    volatile float gs, gx0, gy0;      // where the 640x480 picture sits on screen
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

    // ---- touch: buttons = keys (multi-touch ok), anywhere else = mouse click at that spot ----
    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
            int i = e.getActionIndex(); press(e.getPointerId(i), e.getX(i), e.getY(i));
        } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) {
            release(e.getPointerId(e.getActionIndex()));
        } else if (a == MotionEvent.ACTION_CANCEL) {
            for (int k = owner.size() - 1; k >= 0; k--) release(owner.keyAt(k));
        }
        return true;
    }

    void press(int pid, float x, float y) {
        int W = sv.getWidth(), H = sv.getHeight();
        for (int i = BTNS.length - 1; i >= 0; i--) {
            if (rectOf(BTNS[i], W, H).contains(x, y)) {
                owner.put(pid, i); down[i] = true; dirty = true; nativeKey(BTNS[i].scan, true); return;
            }
        }
        owner.put(pid, -1);
        mouseTap(x, y);
    }

    void release(int pid) {
        int i = owner.get(pid, -2); owner.delete(pid);
        if (i >= 0) { down[i] = false; dirty = true; nativeKey(BTNS[i].scan, false); }
    }

    void mouseTap(float tx, float ty) {
        if (gs <= 0) return;
        int gx = Math.max(0, Math.min(639, (int) ((tx - gx0) / gs)));
        int gy = Math.max(0, Math.min(479, (int) ((ty - gy0) / gs)));
        nativeMouseMove(gx, gy);
        hd.postDelayed(() -> nativeMouseButton(0, true), 150);   // let the game see the move first
        hd.postDelayed(() -> nativeMouseButton(0, false), 400);
    }

    // ---- drawing ----
    void drawButtons(Canvas c, Paint fill, Paint line, Paint txt) {
        int W = c.getWidth(), H = c.getHeight();
        for (int i = 0; i < BTNS.length; i++) {
            Btn b = BTNS[i]; RectF r = rectOf(b, W, H);
            fill.setColor(down[i] ? 0x66FFFFFF : 0x22000000);
            float rad = r.width() * 0.12f;
            if (b.shape == 1) { c.drawCircle(r.centerX(), r.centerY(), r.width() / 2, fill); c.drawCircle(r.centerX(), r.centerY(), r.width() / 2, line); }
            else { c.drawRoundRect(r, rad, rad, fill); c.drawRoundRect(r, rad, rad, line); }
            if (b.shape <= 1) {
                txt.setTextSize(b.label.length() > 1 ? r.height() * 0.30f : r.height() * 0.55f);
                c.drawText(b.label, r.centerX(), r.centerY() + txt.getTextSize() * 0.35f, txt);
            } else {
                float s = Math.min(r.width(), r.height()) * 0.30f, cx = r.centerX(), cy = r.centerY();
                Path p = new Path();                       // a left-pointing arrow ...
                p.moveTo(cx - s, cy); p.lineTo(cx, cy - s); p.lineTo(cx, cy - s * 0.45f); p.lineTo(cx + s, cy - s * 0.45f);
                p.lineTo(cx + s, cy + s * 0.45f); p.lineTo(cx, cy + s * 0.45f); p.lineTo(cx, cy + s); p.close();
                float ang = b.shape == 2 ? 90 : b.shape == 3 ? 270 : b.shape == 5 ? 180 : 0;   // ... turned the right way
                c.save(); c.rotate(ang, cx, cy); c.drawPath(p, txt); c.restore();
            }
        }
    }

    void loop() {
        int[] px = new int[640 * 480];
        Bitmap bmp = Bitmap.createBitmap(640, 480, Bitmap.Config.ARGB_8888);
        Paint tp = new Paint(); tp.setColor(Color.WHITE); tp.setTextSize(36);
        Paint fp = new Paint(); fp.setFilterBitmap(false);
        Paint fill = new Paint(); fill.setStyle(Paint.Style.FILL);
        Paint line = new Paint(); line.setStyle(Paint.Style.STROKE); line.setStrokeWidth(4); line.setColor(0x99FFFFFF); line.setAntiAlias(true);
        Paint txt = new Paint(); txt.setColor(0x99FFFFFF); txt.setTextAlign(Paint.Align.CENTER); txt.setAntiAlias(true);
        long last = -1;
        while (alive) {
            try { Thread.sleep(8); } catch (InterruptedException x) { return; }
            if (!surfaceOk) continue;
            String stop = started ? nativeStopped() : null;
            long n = started ? nativeFrame(px) : 0;
            if (n == last && stop == null && started && !dirty) continue;
            last = n; dirty = false;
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
                gs = s; gx0 = x0; gy0 = y0;
                c.drawBitmap(bmp, null, new Rect(x0, y0, x0 + dw, y0 + dh), fp);
            }
            drawButtons(c, fill, line, txt);
            String t = stop != null ? "Stopped: " + stop : msg;
            if (!t.isEmpty()) c.drawText(t, 20, 60, tp);
            h.unlockCanvasAndPost(c);
        }
    }

    @Override public void surfaceCreated(SurfaceHolder h) { surfaceOk = true; dirty = true; }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) { dirty = true; }
    @Override public void surfaceDestroyed(SurfaceHolder h) { surfaceOk = false; }
    @Override protected void onDestroy() { alive = false; super.onDestroy(); }
}
