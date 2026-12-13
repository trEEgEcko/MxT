package com.mxt.manxtt;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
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
import android.view.DisplayCutout;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import java.io.File;
import java.io.InputStream;
import java.util.HashMap;

public class MainActivity extends Activity implements SurfaceHolder.Callback {
    static { System.loadLibrary("mxt"); }
    native int nativeStart(String exePath);
    native long nativeFrame(int[] out);
    native void nativeKey(int scan, boolean down);
    native String nativeStopped();
    native void nativeMouseMove(int x, int y);
    native void nativeMouseButton(int b, boolean down);
    native boolean nativeRacing();
    native void nativeProf();

    // Game folder on the phone (the user's own files, never in the APK).
    static final String DIR = Environment.getExternalStorageDirectory() + "/Download/Manx_TT_Super_Bike/";
    static final String EXE = DIR + "MANXTT.EXE";
    // optional widescreen builds, tried in this order; the plain MANXTT.EXE is the fallback
    static final String[] WIDE = { "MANXTT_hplus_1024x480.EXE", "MANXTT_hplus_960x432.EXE" };
    static final String VERSION = "v37";

    // ---- on-screen buttons. Sizes/positions are in units of u = screen height / 10 ----
    // shape: 0 = rounded box + label, 2..5 = drawn arrow up/down/left/right, 6 = picture from assets/ui
    // mode: 0 = always, 1 = only while racing, 2 = only in menus
    static final class Btn {
        final String label, art; final int ax, ay, scan, shape, mode; final float ox, oy, w, h;
        Btn(String label, String art, int ax, int ay, float ox, float oy, float w, float h, int scan, int shape, int mode) {
            this.label = label; this.art = art; this.ax = ax; this.ay = ay; this.ox = ox; this.oy = oy; this.w = w; this.h = h;
            this.scan = scan; this.shape = shape; this.mode = mode;
        }
    }
    // ax: 0 = offset from left edge, 1 = from right edge.  ay: 0 = from top, 1 = from bottom.  (offset to the near edge)
    static final Btn[] BTNS = {
        // menus: just ESC and ENTER (everything else is the mouse)
        new Btn("ESC",   null, 1, 0, 0.32f, 0.30f, 1.50f, 1.00f, 0x01, 0, 2),
        new Btn("ENTER", null, 1, 0, 0.32f, 1.55f, 1.50f, 1.00f, 0x1c, 0, 2),
        new Btn("LOG",   null, 0, 0, 0.32f, 0.30f, 1.16f, 0.80f, -1,   0, 2),   // share the log (scan -1 = not a key)
        new Btn("PROF",  null, 0, 0, 0.20f, 5.80f, 1.30f, 0.80f, -2,   0, 0),   // 12 s profile into the log (scan -2), menus and race
        // race: Racing_UI art
        new Btn("", "btn_left",    0, 1, 0.50f, 0.50f, 2.50f, 2.50f, 0xcb, 6, 1),   // tilt left
        new Btn("", "btn_right",   0, 1, 3.20f, 0.50f, 2.50f, 2.50f, 0xcd, 6, 1),   // tilt right
        new Btn("", null,          0, 1, 1.85f, 3.30f, 1.16f, 1.16f, 0xc8, 2, 1),   // gear up
        new Btn("", null,          0, 1, 3.43f, 3.30f, 1.16f, 1.16f, 0xd0, 3, 1),   // gear down
        new Btn("", "pedal_brake", 1, 1, 2.90f, 0.40f, 3.30f, 2.31f, 0x2c, 6, 1),   // brake pedal (left) = key Z
        new Btn("", "pedal_gas",   1, 1, 0.40f, 0.40f, 2.10f, 5.00f, 0x2d, 6, 1),   // gas pedal (far right) = key X
        new Btn("", "btn_view",    1, 0, 0.40f, 0.40f, 1.50f, 1.20f, 0x2e, 6, 1),   // change view (C)
        new Btn("ENTER", null,     1, 0, 0.40f, 1.90f, 1.50f, 1.00f, 0x1c, 0, 1),   // start = Enter
        new Btn("ESC",   null,     1, 0, 0.40f, 3.10f, 1.50f, 1.00f, 0x01, 0, 1),   // coin = Esc (pause / back)
    };
    static final String[] ART = { "btn_left", "btn_right", "pedal_brake", "pedal_gas", "btn_start", "btn_coin" };
    final HashMap<String, Bitmap> art = new HashMap<>();
    final boolean[] down = new boolean[BTNS.length];
    final SparseIntArray owner = new SparseIntArray();   // finger id -> button index, -1 = game area (mouse)
    volatile boolean dirty = true, racing;

    static boolean visible(Btn b, boolean race) { return b.mode == 0 || (b.mode == 1 && race) || (b.mode == 2 && !race); }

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
    volatile int align;               // which side the camera notch is on: -1 left, 1 right, 0 none (the picture is pushed to that side)
    volatile int ix0, iw = 1;         // where the 4:3 picture sits on screen
    String msg = "";

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        for (String n : ART) { load(n + "_idle"); load(n + "_pressed"); }
        load("btn_view");
        sv = new SurfaceView(this);
        sv.getHolder().addCallback(this);
        sv.setOnApplyWindowInsetsListener((v, ins) -> {
            if (Build.VERSION.SDK_INT >= 28) {
                DisplayCutout dc = ins.getDisplayCutout();
                align = dc == null ? 0 : dc.getSafeInsetLeft() > 0 ? -1 : dc.getSafeInsetRight() > 0 ? 1 : 0;
                dirty = true;
            }
            return ins;
        });
        setContentView(sv);
        goFullscreen();
        new Thread(this::loop, "present").start();
    }

    void load(String n) {
        try (InputStream is = getAssets().open("ui/" + n + ".png")) { art.put(n, BitmapFactory.decodeStream(is)); } catch (Exception e) { }
    }

    @SuppressWarnings("deprecation")
    void goFullscreen() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
    }
    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) goFullscreen(); }

    @Override protected void onResume() { super.onResume(); tryStart(); }

    void tryStart() {
        if (started) return;
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            msg = "Allow 'All files access' for MxT, then come back.";
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())));
            return;
        }
        String exe = EXE;
        if (!new File(EXE).exists()) for (String w : WIDE) if (new File(DIR + w).exists()) { exe = DIR + w; break; }   // stock exe first: the wide patches are applied in memory
        if (!new File(exe).exists()) { msg = "Not found: " + exe; return; }
        int rc = nativeStart(exe);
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
            if (visible(BTNS[i], racing) && rectOf(BTNS[i], W, H).contains(x, y)) {
                owner.put(pid, i); down[i] = true; dirty = true;
                if (BTNS[i].scan == -1) shareLog(); else if (BTNS[i].scan == -2) nativeProf(); else nativeKey(BTNS[i].scan, true);
                return;
            }
        }
        owner.put(pid, -1);
        if (!racing) mouseTap(x, y);
    }

    void release(int pid) {
        int i = owner.get(pid, -2); owner.delete(pid);
        if (i >= 0) { down[i] = false; dirty = true; if (BTNS[i].scan >= 0) nativeKey(BTNS[i].scan, false); }
    }

    // ---- share the log: the last part of mxt_log.txt (written by the native side next to the exe) as plain text ----
    void shareLog() {
        try {
            StringBuilder sb = new StringBuilder();
            sb.append("Manx TT ").append(VERSION).append(" | ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
              .append(" | Android ").append(Build.VERSION.RELEASE).append(" (SDK ").append(Build.VERSION.SDK_INT).append(")\n");
            if (msg != null && !msg.isEmpty()) sb.append("app message: ").append(msg).append('\n');
            String st = started ? nativeStopped() : null;
            if (st != null) sb.append("game stopped: ").append(st).append('\n');
            File f = new File(DIR + "mxt_log.txt");
            if (f.exists()) {
                long len = f.length(), max = 60000;
                try (java.io.RandomAccessFile r = new java.io.RandomAccessFile(f, "r")) {
                    r.seek(Math.max(0, len - max));
                    byte[] b = new byte[(int) Math.min(len, max)];
                    r.readFully(b);
                    sb.append("---- mxt_log.txt (last ").append(b.length).append(" bytes) ----\n").append(new String(b, "UTF-8"));
                }
            } else sb.append("(no mxt_log.txt yet)\n");
            Intent i = new Intent(Intent.ACTION_SEND);
            i.setType("text/plain");
            i.putExtra(Intent.EXTRA_SUBJECT, "Manx TT log " + VERSION);
            i.putExtra(Intent.EXTRA_TEXT, sb.toString());
            startActivity(Intent.createChooser(i, "Share log"));
        } catch (Exception ex) { msg = "log share failed: " + ex; dirty = true; }
    }

    volatile int fw = 640, fh = 480;   // size of the game's current picture
    volatile int vw = 640, vh = 480;   // size of the part of it that is shown on screen

    void mouseTap(float tx, float ty) {
        if (tx < ix0 || tx >= ix0 + iw) return;                      // tapped on the black side
        int gx = Math.max(0, Math.min(vw - 1, (int) ((tx - ix0) * vw / iw)));
        int gy = Math.max(0, Math.min(vh - 1, (int) (ty * vh / sv.getHeight())));
        nativeMouseMove(gx, gy);
        hd.postDelayed(() -> nativeMouseButton(0, true), 150);   // let the game see the move first
        hd.postDelayed(() -> nativeMouseButton(0, false), 400);
    }

    // ---- drawing ----
    void drawButtons(Canvas c, Paint fill, Paint line, Paint txt, Paint pic, boolean race) {
        int W = c.getWidth(), H = c.getHeight();
        for (int i = 0; i < BTNS.length; i++) {
            Btn b = BTNS[i];
            if (!visible(b, race)) continue;
            RectF r = rectOf(b, W, H);
            if (b.shape == 6) {
                Bitmap bm = art.get(b.art + (down[i] ? "_pressed" : "_idle"));
                if (bm == null) bm = art.get(b.art);
                if (bm != null) { pic.setAlpha(down[i] && !art.containsKey(b.art + "_pressed") ? 110 : 215); c.drawBitmap(bm, null, r, pic); }
                continue;
            }
            fill.setColor(down[i] ? 0x66FFFFFF : 0x22000000);
            float rad = r.width() * 0.12f;
            c.drawRoundRect(r, rad, rad, fill); c.drawRoundRect(r, rad, rad, line);
            if (b.shape == 0) {
                txt.setTextSize(b.label.length() > 1 ? r.height() * 0.30f : r.height() * 0.55f);
                while (txt.measureText(b.label) > r.width() * 0.82f && txt.getTextSize() > 8) txt.setTextSize(txt.getTextSize() * 0.92f);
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
        int[] px = new int[2 + 1024 * 768];
        Bitmap bmp = Bitmap.createBitmap(640, 480, Bitmap.Config.ARGB_8888);
        Paint tp = new Paint(); tp.setColor(Color.WHITE); tp.setTextSize(36);
        Paint fp = new Paint(); fp.setFilterBitmap(false);
        Paint pic = new Paint(); pic.setFilterBitmap(true);
        Paint fill = new Paint(); fill.setStyle(Paint.Style.FILL);
        Paint line = new Paint(); line.setStyle(Paint.Style.STROKE); line.setStrokeWidth(4); line.setColor(0x99FFFFFF); line.setAntiAlias(true);
        Paint txt = new Paint(); txt.setColor(0x99FFFFFF); txt.setTextAlign(Paint.Align.CENTER); txt.setAntiAlias(true);
        long last = -1;
        while (alive) {
            try { Thread.sleep(8); } catch (InterruptedException x) { return; }
            if (!surfaceOk) continue;
            String stop = started ? nativeStopped() : null;
            if (stop != null && stop.startsWith("ExitProcess")) { hd.post(this::finish); return; }   // the game quit by itself
            boolean r = started && nativeRacing();
            if (r != racing) { racing = r; dirty = true; }
            long n = started ? nativeFrame(px) : 0;
            if (n == last && stop == null && started && !dirty) continue;
            last = n; dirty = false;
            if (n != 0) {
                int pw = px[0], ph = px[1];
                if (pw > 0 && ph > 0 && pw * ph <= 1024 * 768) {
                    if (pw != bmp.getWidth() || ph != bmp.getHeight()) bmp = Bitmap.createBitmap(pw, ph, Bitmap.Config.ARGB_8888);
                    bmp.setPixels(px, 2, pw, 0, 0, pw, ph);
                    fw = pw; fh = ph;
                }
            }
            SurfaceHolder h = sv.getHolder();
            Canvas c = h.lockCanvas();
            if (c == null) continue;
            c.drawColor(Color.BLACK);
            {   // wide race: the whole (already 20:9) picture fills the screen; menus and 4:3 builds: 640x480 part, 4:3, centred
                int W = c.getWidth(), H = c.getHeight();
                boolean wide = r && fw * 10 > fh * 17;
                if (wide) {
                    ix0 = 0; iw = W; vw = fw; vh = fh;
                    if (n != 0) c.drawBitmap(bmp, null, new Rect(0, 0, W, H), fp);
                } else {
                    int sw = Math.min(640, fw), sh = Math.min(480, fh);
                    int dw = H * 4 / 3, x0 = (W - dw) / 2;
                    ix0 = x0; iw = dw; vw = sw; vh = sh;
                    if (n != 0) c.drawBitmap(bmp, new Rect(0, 0, sw, sh), new Rect(x0, 0, x0 + dw, H), fp);
                }
            }
            drawButtons(c, fill, line, txt, pic, r);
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
