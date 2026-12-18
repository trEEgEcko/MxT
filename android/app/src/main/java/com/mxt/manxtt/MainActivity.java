package com.mxt.manxtt;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.SparseIntArray;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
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
    native void nativeFpsCap(int fps);
    native void nativeJoy(boolean on, int x, int y, int z, int buttons);

    // Game folder on the phone (the user's own files, never in the APK).
    static final String DIR = Environment.getExternalStorageDirectory() + "/Download/Manx_TT_Super_Bike/";
    static final String EXE = DIR + "MANXTT.EXE";
    // optional widescreen builds, tried in this order; the plain MANXTT.EXE is the fallback
    static final String[] WIDE = { "MANXTT_hplus_1024x480.EXE", "MANXTT_hplus_960x432.EXE" };
    static final String VERSION = "v59";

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
        // settings (menus only; the label is built from the current value, scan -3.. = setting buttons)
        new Btn("FILTER", null, 0, 0, 0.32f, 1.40f, 3.60f, 0.80f, -3,  0, 2),
        new Btn("RES",    null, 0, 0, 0.32f, 2.40f, 3.60f, 0.80f, -4,  0, 2),
        new Btn("STEER",  null, 0, 0, 0.32f, 3.40f, 3.60f, 0.80f, -5,  0, 2),
        new Btn("TOUCH",  null, 0, 0, 0.32f, 4.40f, 3.60f, 0.80f, -6,  0, 2),
        new Btn("FPS",    null, 0, 0, 4.10f, 1.40f, 3.60f, 0.80f, -7,  0, 2),    // second column
        new Btn("TILTSENS", null, 0, 0, 4.10f, 2.40f, 3.60f, 0.80f, -8,  0, 2),
        // race: Racing_UI art
        new Btn("", "btn_left",    0, 1, 0.50f, 0.50f, 2.50f, 2.50f, 0xcb, 6, 1),   // tilt left
        new Btn("", "btn_right",   0, 1, 3.20f, 0.50f, 2.50f, 2.50f, 0xcd, 6, 1),   // tilt right
        new Btn("", null,          0, 1, 1.85f, 3.30f, 1.16f, 1.16f, 0xc8, 2, 0),   // Up arrow: menu up / gear up (manual transmission), menus and race
        new Btn("", null,          0, 1, 3.43f, 3.30f, 1.16f, 1.16f, 0xd0, 3, 0),   // Down arrow: menu down / gear down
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
    boolean vis(Btn b, boolean race) { if (padPresent && !touchAlways && race && (b.mode == 1 || b.scan == 0xc8 || b.scan == 0xd0)) return false; return visible(b, race); }   // a connected pad hides the race touch buttons

    // ---- settings (saved) ----
    static final String[] FN = { "NEAREST", "SHARP", "BILINEAR", "TRILINEAR" };
    static final String[] RN = { "NATIVE", "720p", "480p" };
    static final String[] SN = { "BUTTONS", "TILT", "TILT+JOY (test)" };
    static final String[] FPN = { "OFF", "60", "45", "30" };
    static final int[] FPV = { 0, 60, 45, 30 };
    static final String[] TN = { "SOFT", "NORMAL", "STRONG" };
    static final float[] TFULL = { 42f, 28f, 18f };       // degrees of wheel turn for full lock
    volatile int filter = 1, res = 0, steer = 0, fpsIdx = 0, tsens = 1;
    volatile boolean touchAlways = false;
    SharedPreferences prefs;
    String labelOf(Btn b) {
        switch (b.scan) {
            case -3: return "FILTER: " + FN[filter];
            case -4: return "RES: " + (filter == 1 ? "AUTO" : RN[res]);
            case -5: return "STEER: " + SN[steer];
            case -6: return "TOUCH UI: " + (touchAlways ? "ALWAYS" : "AUTO");
            case -7: return "FPS LIMIT: " + FPN[fpsIdx];
            case -8: return "TILT: " + TN[tsens];
            default: return b.label;
        }
    }
    void setting(int which) {
        if (which == -3) filter = (filter + 1) % FN.length;
        else if (which == -4) res = (res + 1) % RN.length;
        else if (which == -5) { steer = (steer + 1) % SN.length; hd.post(this::sensorUpdate); }
        else if (which == -6) touchAlways = !touchAlways;
        else if (which == -7) { fpsIdx = (fpsIdx + 1) % FPN.length; nativeFpsCap(FPV[fpsIdx]); }
        else if (which == -8) tsens = (tsens + 1) % TN.length;
        prefs.edit().putInt("filter", filter).putInt("res", res).putInt("steer", steer).putBoolean("touch", touchAlways).putInt("fps", fpsIdx).putInt("tsens", tsens).apply();
        hd.post(this::applyDisplay);
        dirty = true;
    }

    // ---- input mixer: several sources (touch, gamepad, steering) can hold the same game key ----
    static final int SRC_TOUCH = 1, SRC_PAD = 2, SRC_STEER = 4, SRC_PAD2 = 8;
    final int[] srcMask = new int[256];
    synchronized void setSrc(int scan, int bit, boolean on) {
        if (scan < 0 || scan > 255) return;
        int old = srcMask[scan], m = on ? (old | bit) : (old & ~bit);
        if (m == old) return;
        srcMask[scan] = m;
        if ((m != 0) != (old != 0)) nativeKey(scan, m != 0);
    }

    // ---- gamepad ----
    volatile boolean padPresent, padEvt;
    volatile float padX, padY, tilt;      // left stick / hat (-1..1), tilt steering (-1..1)
    volatile int dpadX, dpadY;
    float curX = 320, curY = 240;         // menu cursor (game pixels) driven by the pad
    long lastPadScan;
    static float dz(float v) { return Math.abs(v) < 0.14f ? 0f : v; }

    boolean padKey(int code, boolean dn, boolean first) {
        int scan;
        switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A: case KeyEvent.KEYCODE_BUTTON_R2: scan = 0x2d; break;          // gas (X)
            case KeyEvent.KEYCODE_BUTTON_B: case KeyEvent.KEYCODE_BUTTON_L2: scan = 0x2c; break;          // brake (Z)
            case KeyEvent.KEYCODE_BUTTON_X: scan = 0x2e; break;                                           // change view (C)
            case KeyEvent.KEYCODE_BUTTON_R1: case KeyEvent.KEYCODE_DPAD_UP: scan = 0xc8; break;           // gear up
            case KeyEvent.KEYCODE_BUTTON_L1: case KeyEvent.KEYCODE_DPAD_DOWN: scan = 0xd0; break;         // gear down
            case KeyEvent.KEYCODE_DPAD_LEFT: scan = 0xcb; break;
            case KeyEvent.KEYCODE_DPAD_RIGHT: scan = 0xcd; break;
            case KeyEvent.KEYCODE_BUTTON_START: case KeyEvent.KEYCODE_BUTTON_Y: scan = 0x1c; break;       // Enter
            case KeyEvent.KEYCODE_BUTTON_SELECT: scan = 0x01; break;                                      // Esc
            default: return false;
        }
        padPresent = true; padEvt = true;
        setSrc(scan, SRC_PAD, dn);
        if (code == KeyEvent.KEYCODE_DPAD_LEFT) dpadX = dn ? -1 : (dpadX < 0 ? 0 : dpadX);
        if (code == KeyEvent.KEYCODE_DPAD_RIGHT) dpadX = dn ? 1 : (dpadX > 0 ? 0 : dpadX);
        if (code == KeyEvent.KEYCODE_DPAD_UP) dpadY = dn ? -1 : (dpadY < 0 ? 0 : dpadY);
        if (code == KeyEvent.KEYCODE_DPAD_DOWN) dpadY = dn ? 1 : (dpadY > 0 ? 0 : dpadY);
        if (dn && first && !racing && code == KeyEvent.KEYCODE_BUTTON_A) clickAt((int) curX, (int) curY);
        return true;
    }
    @Override public boolean onKeyDown(int code, KeyEvent e) {
        if (padKey(code, true, e.getRepeatCount() == 0)) return true;
        return super.onKeyDown(code, e);
    }
    @Override public boolean onKeyUp(int code, KeyEvent e) { if (padKey(code, false, true)) return true; return super.onKeyUp(code, e); }
    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if ((e.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK && e.getActionMasked() == MotionEvent.ACTION_MOVE) {
            padPresent = true; padEvt = true;
            float x = dz(e.getAxisValue(MotionEvent.AXIS_X)), y = dz(e.getAxisValue(MotionEvent.AXIS_Y));
            float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
            float lt = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE));
            float rt = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS));
            padX = Math.abs(hx) > 0.5f ? hx : x;
            padY = Math.abs(hy) > 0.5f ? hy : y;
            setSrc(0x2c, SRC_PAD2, lt > 0.35f);
            setSrc(0x2d, SRC_PAD2, rt > 0.35f);
            setSrc(0xc8, SRC_PAD2, hy < -0.5f);
            setSrc(0xd0, SRC_PAD2, hy > 0.5f);
            return true;
        }
        return super.onGenericMotionEvent(e);
    }
    static boolean scanPad() {
        try {
            for (int id : InputDevice.getDeviceIds()) {
                InputDevice d = InputDevice.getDevice(id);
                if (d == null || d.isVirtual()) continue;
                int src = d.getSources();
                if ((src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD || (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) return true;
            }
        } catch (Exception ex) { }
        return false;
    }

    // ---- tilt steering (accelerometer): the phone is turned like a steering wheel ----
    SensorManager sm;
    Sensor accel;
    boolean sensing;
    final SensorEventListener sl = new SensorEventListener() {
        @Override public void onSensorChanged(SensorEvent ev) {
            float gx = ev.values[0], gy = ev.values[1];
            int rot = getWindowManager().getDefaultDisplay().getRotation();
            float sx, sy;                                        // the "up" vector in screen coordinates (x right, y up)
            if (rot == Surface.ROTATION_90) { sx = -gy; sy = gx; } else if (rot == Surface.ROTATION_270) { sx = gy; sy = -gx; } else { sx = gx; sy = gy; }
            float deg = (float) Math.toDegrees(Math.atan2(-sx, sy));     // + = turned clockwise = steer right
            float a = Math.min(1f, Math.max(0f, (Math.abs(deg) - 5f) / (TFULL[tsens] - 5f)));
            float v = deg < 0 ? -a : a;
            tilt = tilt * 0.65f + v * 0.35f;
        }
        @Override public void onAccuracyChanged(Sensor s, int acc) { }
    };
    void sensorUpdate() {
        boolean want = steer >= 1 && alive;
        if (want == sensing) return;
        if (sm == null) { sm = (SensorManager) getSystemService(Context.SENSOR_SERVICE); accel = sm == null ? null : sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER); }
        if (sm == null || accel == null) { sensing = false; return; }
        if (want) sm.registerListener(sl, accel, SensorManager.SENSOR_DELAY_GAME); else { sm.unregisterListener(sl); tilt = 0; }
        sensing = want;
    }
    float steerAcc; boolean joySent; int lastJoyX = -1;
    // once per game frame: tilt / stick -> either pulses of the left/right keys (duty = lean amount, works with the keyboard-only game) or the WinMM joystick axis
    void steerFrame() {
        float s = Math.abs(padX) > 0.01f ? padX : (steer >= 1 ? tilt : 0f);
        if (steer == 2) {
            int jx = Math.round((s + 1f) * 32767.5f);
            if (!joySent || jx != lastJoyX) { nativeJoy(true, jx, 32767, 0, 0); joySent = true; lastJoyX = jx; }
            setSrc(0xcb, SRC_STEER, false); setSrc(0xcd, SRC_STEER, false);
            return;
        }
        if (joySent) { nativeJoy(false, 32767, 32767, 0, 0); joySent = false; }
        float a = Math.abs(s);
        boolean pulse = false;
        if (a < 0.03f) steerAcc = 0f; else { steerAcc += a; if (steerAcc >= 1f) { steerAcc -= 1f; pulse = true; } }
        setSrc(0xcb, SRC_STEER, pulse && s < 0);
        setSrc(0xcd, SRC_STEER, pulse && s > 0);
    }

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
    volatile int cx0, cw = 1;         // the same, in canvas pixels (for drawing)
    volatile int ix0, iw = 1;         // where the 4:3 picture sits on screen
    String msg = "";

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("mxt", MODE_PRIVATE);
        filter = Math.max(0, Math.min(FN.length - 1, prefs.getInt("filter", 1))); res = Math.max(0, Math.min(RN.length - 1, prefs.getInt("res", 0)));
        steer = Math.max(0, Math.min(SN.length - 1, prefs.getInt("steer", 0))); touchAlways = prefs.getBoolean("touch", false);
        fpsIdx = Math.max(0, Math.min(FPN.length - 1, prefs.getInt("fps", 0))); tsens = Math.max(0, Math.min(TN.length - 1, prefs.getInt("tsens", 1)));
        nativeFpsCap(FPV[fpsIdx]);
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
        sv.addOnLayoutChangeListener((v, l, t, r, bt, ol, ot, or2, ob) -> { if (r - l != or2 - ol || bt - t != ob - ot) applyDisplay(); });
        setContentView(sv);
        applyDisplay();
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

    @Override protected void onResume() { super.onResume(); tryStart(); sensing = false; sensorUpdate(); }
    @Override protected void onPause() { super.onPause(); if (sensing && sm != null) { sm.unregisterListener(sl); sensing = false; tilt = 0; } }

    // ---- output scaling: the surface can be smaller than the screen (the system scales it up with its own bilinear filter) ----
    boolean useHw = true;
    void applyDisplay() {
        if (sv == null) return;
        int W = sv.getWidth(), H = sv.getHeight();
        if (W <= 0 || H <= 0) return;
        int hf;
        if (filter == 1) hf = 480 * Math.max(1, H / 480);          // SHARP: draw with nearest at a whole multiple of the 480-line picture, the system then scales the last bit smoothly
        else hf = res == 0 ? H : res == 1 ? 720 : 480;
        if (hf >= H) { sv.getHolder().setSizeFromLayout(); return; }
        int wf = Math.round(hf * (float) W / H);
        sv.getHolder().setFixedSize(wf, hf);
    }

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
            if (vis(BTNS[i], racing) && rectOf(BTNS[i], W, H).contains(x, y)) {
                owner.put(pid, i); down[i] = true; dirty = true;
                if (BTNS[i].scan == -1) shareLog(); else if (BTNS[i].scan == -2) nativeProf(); else if (BTNS[i].scan <= -3) setting(BTNS[i].scan); else setSrc(BTNS[i].scan, SRC_TOUCH, true);
                return;
            }
        }
        owner.put(pid, -1);
        if (!racing) mouseTap(x, y);
    }

    void release(int pid) {
        int i = owner.get(pid, -2); owner.delete(pid);
        if (i >= 0) { down[i] = false; dirty = true; if (BTNS[i].scan >= 0) setSrc(BTNS[i].scan, SRC_TOUCH, false); }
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
        clickAt(gx, gy);
    }
    void clickAt(int gx, int gy) {
        nativeMouseMove(gx, gy);
        hd.postDelayed(() -> nativeMouseButton(0, true), 150);   // let the game see the move first
        hd.postDelayed(() -> nativeMouseButton(0, false), 400);
    }

    // ---- drawing ----
    void drawButtons(Canvas c, Paint fill, Paint line, Paint txt, Paint pic, boolean race) {
        int W = c.getWidth(), H = c.getHeight();
        for (int i = 0; i < BTNS.length; i++) {
            Btn b = BTNS[i];
            if (!vis(b, race)) continue;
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
                String lb = labelOf(b);
                txt.setTextSize(lb.length() > 1 ? r.height() * 0.30f : r.height() * 0.55f);
                while (txt.measureText(lb) > r.width() * 0.82f && txt.getTextSize() > 8) txt.setTextSize(txt.getTextSize() * 0.92f);
                c.drawText(lb, r.centerX(), r.centerY() + txt.getTextSize() * 0.35f, txt);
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
        long last = -1, lastSteer = -1, lastTick = 0; 
        while (alive) {
            try { Thread.sleep(8); } catch (InterruptedException x) { return; }
            if (!surfaceOk) continue;
            String stop = started ? nativeStopped() : null;
            if (stop != null && stop.startsWith("ExitProcess")) { hd.post(this::finish); return; }   // the game quit by itself
            boolean r = started && nativeRacing();
            if (r != racing) { racing = r; dirty = true; }
            long n = started ? nativeFrame(px) : 0;
            long nowMs = System.currentTimeMillis();
            if (nowMs - lastPadScan > 1000) { lastPadScan = nowMs; boolean pp = scanPad() || padEvt; padEvt = false; if (pp != padPresent) { padPresent = pp; dirty = true; } }
            if (n != 0 && n != lastSteer) { lastSteer = n; if (started) steerFrame(); }
            if (padPresent && !r && nowMs - lastTick >= 25) {      // menus: the stick / d-pad moves the mouse cursor
                lastTick = nowMs;
                float vx = Math.abs(padX) > 0.01f ? padX : dpadX, vy = Math.abs(padY) > 0.01f ? padY : dpadY;
                if (vx != 0f || vy != 0f) {
                    curX = Math.max(0, Math.min(vw - 1, curX + vx * 14f)); curY = Math.max(0, Math.min(vh - 1, curY + vy * 14f));
                    nativeMouseMove((int) curX, (int) curY); dirty = true;
                }
            }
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
            Surface sf = h.getSurface();
            Canvas c = null; boolean hw = false;
            if (useHw && Build.VERSION.SDK_INT >= 26) { try { c = sf.lockHardwareCanvas(); hw = c != null; } catch (Exception ex) { useHw = false; c = null; } }
            if (c == null) c = h.lockCanvas();
            if (c == null) continue;
            fp.setFilterBitmap(filter >= 2);
            if (bmp.hasMipMap() != (filter == 3)) bmp.setHasMipMap(filter == 3);
            c.drawColor(Color.BLACK);
            {   // wide race: the whole (already 20:9) picture fills the screen; menus and 4:3 builds: 640x480 part, 4:3, centred
                int W = c.getWidth(), H = c.getHeight();
                boolean wide = r && fw * 10 > fh * 17;
                if (wide) {
                    ix0 = 0; iw = Math.max(1, sv.getWidth()); vw = fw; vh = fh; cx0 = 0; cw = W;
                    if (n != 0) c.drawBitmap(bmp, null, new Rect(0, 0, W, H), fp);
                } else {
                    int sw = Math.min(640, fw), sh = Math.min(480, fh);
                    int dw = H * 4 / 3, x0 = (W - dw) / 2;
                    float kx = sv.getWidth() / (float) W;
                    ix0 = Math.round(x0 * kx); iw = Math.max(1, Math.round(dw * kx)); vw = sw; vh = sh; cx0 = x0; cw = dw;
                    if (n != 0) c.drawBitmap(bmp, new Rect(0, 0, sw, sh), new Rect(x0, 0, x0 + dw, H), fp);
                }
            }
            drawButtons(c, fill, line, txt, pic, r);
            if (padPresent && !r) {                                   // pad cursor
                float px0 = cx0 + curX * cw / vw, py0 = curY * c.getHeight() / vh, q = c.getHeight() * 0.03f;
                c.drawLine(px0 - q, py0, px0 + q, py0, line); c.drawLine(px0, py0 - q, px0, py0 + q, line);
            }
            String t = stop != null ? "Stopped: " + stop : msg;
            if (!t.isEmpty()) c.drawText(t, 20, 60, tp);
            if (hw) sf.unlockCanvasAndPost(c); else h.unlockCanvasAndPost(c);
        }
    }

    @Override public void surfaceCreated(SurfaceHolder h) { surfaceOk = true; dirty = true; }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) { dirty = true; }
    @Override public void surfaceDestroyed(SurfaceHolder h) { surfaceOk = false; }
    @Override protected void onDestroy() { alive = false; super.onDestroy(); }
}
