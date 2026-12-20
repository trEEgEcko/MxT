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
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.DocumentsContract;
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
import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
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
    native void nativeStop();
    native void nativeInfTime(boolean on);
    native void nativeJoy(boolean on, int x, int y, int z, int buttons);

    // Game folder on the phone (the user's own files, never in the APK).
    static final String DIR = Environment.getExternalStorageDirectory() + "/Download/Manx_TT_Super_Bike/";
    static final String EXE = DIR + "MANXTT.EXE";
    // optional widescreen builds, tried in this order; the plain MANXTT.EXE is the fallback
    static final String[] WIDE = { "MANXTT_hplus_1024x480.EXE", "MANXTT_hplus_960x432.EXE" };
    static final String VERSION = "v67";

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
        // top-right stack (menus and race): settings icon, Esc, Enter - positions measured from the user's mockup
        new Btn("", "btn_menu",    1, 0, 0.26f, 0.19f, 1.09f, 1.08f, -9,   6, 0),
        new Btn("", "btn_esc",     1, 0, 0.26f, 1.32f, 1.10f, 1.15f, 0x01, 6, 0),
        new Btn("", "btn_enter",   1, 0, 0.26f, 2.52f, 1.09f, 1.16f, 0x1c, 6, 0),
        // race: Racing_UI art
        new Btn("", "btn_left",    0, 1, 0.50f, 0.50f, 2.50f, 2.50f, 0xcb, 6, 1),   // tilt left
        new Btn("", "btn_right",   0, 1, 3.20f, 0.50f, 2.50f, 2.50f, 0xcd, 6, 1),   // tilt right
        new Btn("", "btn_cam",     0, 1, 0.35f, 3.19f, 1.25f, 0.97f, 0x2e, 6, 1),   // change view (C), left of the gear buttons
        new Btn("", "btn_up",      0, 1, 1.95f, 3.13f, 1.06f, 1.05f, 0xc8, 6, 1),   // gear up (Up arrow key; manual transmission)
        new Btn("", "btn_down",    0, 1, 3.12f, 3.14f, 1.04f, 1.05f, 0xd0, 6, 1),   // gear down (Down arrow key)
        new Btn("", "pedal_brake", 1, 1, 2.90f, 0.40f, 3.30f, 2.31f, 0x2c, 6, 1),   // brake pedal (left) = key Z
        new Btn("", "pedal_gas",   1, 1, 0.40f, 0.40f, 2.10f, 5.00f, 0x2d, 6, 1),   // gas pedal (far right) = key X
    };
    static final String[] ART = { "btn_left", "btn_right", "pedal_brake", "pedal_gas", "btn_start", "btn_coin" };
    final HashMap<String, Bitmap> art = new HashMap<>();
    final boolean[] down = new boolean[BTNS.length];
    final SparseIntArray owner = new SparseIntArray();   // finger id -> button index, -1 = game area (mouse)
    volatile boolean dirty = true, racing;

    static boolean visible(Btn b, boolean race) { return b.mode == 0 || (b.mode == 1 && race) || (b.mode == 2 && !race); }
    boolean vis(Btn b, boolean race) {
        if (race && padPresent && !touchAlways && b.mode == 1) return false;                       // a connected pad hides the race touch buttons
        if (race && ctl == 1 && b.mode == 1 && (b.scan == 0xcb || b.scan == 0xcd)) return false;   // analog stick replaces the left/right buttons
        return visible(b, race);
    }

    // ---- settings (saved); opened from the SET button as a quick card with four tabs ----
    String verName = VERSION;                       // the real versionName (1.0.0 ...), read from the package in onCreate
    static final String[] FN = { "Nearest", "Sharp", "Bilinear", "Trilinear" };
    static final String[] RN = { "Native", "720p", "480p" };
    static final String[] FPN = { "Off", "60", "45", "30" };
    static final int[] FPV = { 0, 60, 45, 30 };
    static final String[] CN = { "D-pad", "Analog" };
    static final String[] TU = { "Auto", "Always" };
    static final String[] ON = { "Low", "Medium", "High" };
    static final float[] OPA = { 0.45f, 0.75f, 1.0f };
    static final String[] OFFON = { "Off", "On" };
    static final String[] FOLD = { "Choose folder", "Next track" };
    static final String[] TOOLS = { "Share log" };
    static final String[] NONE = {};
    static final String[] TABS = { "Video", "Controls", "Music", "Tools" };
    // group index:            0     1      2     3      4     5     6      7      8     9
    static final String[][] CG = { FPN, FN, RN, ON, CN, TU, OFFON, ON, FOLD, TOOLS, NONE, OFFON };
    static final String[] GL = { "Frame limit (fps)", "Texture filter", "Resolution", "Control opacity", "Steering (touch)", "Touch controls with a pad", "Background music (races only)", "Music volume", "Music folder", "Tools", "Analog sensitivity", "Infinite time (race clock stops)" };
    static final int[] COLUMN = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    static final int[] GTAB = { 0, 0, 0, 0, 1, 1, 2, 2, 2, 3, 1, 3 };
    volatile int filter = 1, res = 0, fpsIdx = 0, ctl = 0, opac = 2, cardTab = 0, musicVol = 1, sens = 33;   // sens 0..100 -> steering gain 0.5x .. 2.0x (33 = 1.0x)
    int sliderPid = -1;
    float sensGain() { return 0.5f + 1.5f * sens / 100f; }
    volatile boolean touchAlways = false, cardOpen = false, musicOn = false, infTime = false;
    String musicDir = "";
    SharedPreferences prefs;
    String labelOf(Btn b) { return b.label; }

    int curVal(int g) {
        switch (g) { case 0: return fpsIdx; case 1: return filter; case 2: return res; case 3: return opac; case 4: return ctl; case 5: return touchAlways ? 1 : 0; case 6: return musicOn ? 1 : 0; case 7: return musicVol; case 11: return infTime ? 1 : 0; default: return -1; }
    }
    void sliderSet(float x) {
        int H = sv.getHeight(); float u = H / 10f;
        for (CardItem it : cardItems(cardRect(sv.getWidth(), H), u)) if (it.g == 101) {
            float tl = it.r.left + 0.4f * u, tr = it.r.right - 0.4f * u;
            sens = Math.max(0, Math.min(100, Math.round((x - tl) / (tr - tl) * 100f)));
            dirty = true;
        }
    }
    void applySetting(int g, int v) {
        if (g == 100) { cardTab = v; if (v == 2 && mp == null) musicScan(); dirty = true; return; }
        if (g == 0) { fpsIdx = v; nativeFpsCap(FPV[v]); }
        else if (g == 1) filter = v;
        else if (g == 2) res = v;
        else if (g == 3) opac = v;
        else if (g == 4) { ctl = v; stickX = 0; stickDX = 0; stickDY = 0; }
        else if (g == 5) touchAlways = v == 1;
        else if (g == 6) { musicOn = v == 1; hd.post(this::musicUpdate); }
        else if (g == 7) { musicVol = v; hd.post(this::musicVolume); }
        else if (g == 8) { if (v == 0) pickMusicFolder(); else hd.post(this::musicNext); }
        else if (g == 9) { cardOpen = false; shareLog(); }
        else if (g == 11) { infTime = v == 1; nativeInfTime(infTime); }
        prefs.edit().putInt("filter", filter).putInt("res", res).putInt("fps", fpsIdx).putInt("ctl", ctl).putInt("opac", opac).putBoolean("touch", touchAlways)
                .putBoolean("music", musicOn).putInt("mvol", musicVol).putInt("sens", sens).putBoolean("inft", infTime).putString("mdir", musicDir).apply();
        hd.post(this::applyDisplay);
        dirty = true;
    }

    // ---- background music: plays only while a race is running; the folder is chosen in the card ----
    static final float[] MV = { 0.25f, 0.5f, 0.85f };
    final ArrayList<File> tracks = new ArrayList<>();
    int trackIdx = -1, musicErr = 0;
    MediaPlayer mp;
    boolean wantPlay, foreground;
    File musicFolder() { return new File(musicDir.isEmpty() ? DIR + "music" : musicDir); }
    void musicScan() {
        tracks.clear(); trackIdx = -1; musicErr = 0;
        File[] fs = musicFolder().listFiles();
        if (fs != null) for (File f : fs) {
            String n = f.getName().toLowerCase();
            if (f.isFile() && (n.endsWith(".mp3") || n.endsWith(".m4a") || n.endsWith(".ogg") || n.endsWith(".wav") || n.endsWith(".flac") || n.endsWith(".aac"))) tracks.add(f);
        }
        Collections.sort(tracks, (x, y) -> x.getName().compareToIgnoreCase(y.getName()));
        Collections.shuffle(tracks);
    }
    String musicStatus() { return tracks.size() + (tracks.size() == 1 ? " track" : " tracks") + " in " + musicFolder().getPath().replace(Environment.getExternalStorageDirectory().getPath(), ""); }
    void releaseMusic() { if (mp != null) { try { mp.release(); } catch (Exception ex) { } mp = null; } }
    void musicUpdate() {                       // UI thread: start / pause by setting, race state and app visibility
        if (musicOn && racing && foreground && tracks.isEmpty()) musicScan();     // e.g. the storage permission was granted after the first scan
        boolean want = musicOn && racing && foreground && !tracks.isEmpty();
        if (want == wantPlay && (!want || mp != null)) return;
        wantPlay = want;
        if (want) { if (mp == null) playNext(); else { try { mp.start(); } catch (Exception ex) { playNext(); } } }
        else if (mp != null) { try { if (mp.isPlaying()) mp.pause(); } catch (Exception ex) { releaseMusic(); } }
    }
    void musicVolume() { if (mp != null) { try { mp.setVolume(MV[musicVol], MV[musicVol]); } catch (Exception ex) { } } }
    void musicNext() { if (musicOn && racing && foreground && !tracks.isEmpty()) { wantPlay = true; playNext(); } }
    void playNext() {
        releaseMusic();
        if (tracks.isEmpty() || musicErr > tracks.size()) return;
        trackIdx = (trackIdx + 1) % tracks.size();
        try {
            final MediaPlayer m = new MediaPlayer();
            mp = m;
            m.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build());
            m.setDataSource(tracks.get(trackIdx).getAbsolutePath());
            m.setVolume(MV[musicVol], MV[musicVol]);
            m.setOnPreparedListener(x -> { musicErr = 0; if (wantPlay && mp == x) x.start(); });
            m.setOnCompletionListener(x -> hd.post(() -> { if (mp == x) { if (wantPlay) playNext(); else releaseMusic(); } }));
            m.setOnErrorListener((x, what, extra) -> { musicErr++; hd.post(() -> { if (mp == x) { if (wantPlay) playNext(); else releaseMusic(); } }); return true; });
            m.prepareAsync();
        } catch (Exception ex) { musicErr++; releaseMusic(); if (wantPlay && musicErr <= tracks.size()) hd.post(this::playNext); }
    }
    void pickMusicFolder() {
        try { startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), 7); }
        catch (Exception ex) { msg = "No folder picker here. Put songs in " + DIR + "music"; dirty = true; }
    }
    static String treeToPath(Uri tree) {
        try {
            String id = DocumentsContract.getTreeDocumentId(tree);          // e.g. "primary:Music/Race"
            int c = id.indexOf(':');
            if (c < 0) return null;
            String vol = id.substring(0, c), rest = id.substring(c + 1);
            String base = vol.equals("primary") ? Environment.getExternalStorageDirectory().getAbsolutePath() : "/storage/" + vol;
            return rest.isEmpty() ? base : base + "/" + rest;
        } catch (Exception ex) { return null; }
    }
    @Override protected void onActivityResult(int req, int resCode, Intent data) {
        super.onActivityResult(req, resCode, data);
        if (req != 7 || resCode != RESULT_OK || data == null || data.getData() == null) return;
        String path = treeToPath(data.getData());
        if (path == null) { msg = "Could not use that folder"; dirty = true; return; }
        musicDir = path;
        prefs.edit().putString("mdir", path).apply();
        releaseMusic(); wantPlay = false; musicScan(); musicUpdate(); dirty = true;
    }

    // ---- the quick card (all drawn on the game canvas; units u = screen height / 10) ----
    static final class CardItem {
        final int g, v; final String text; final RectF r;
        CardItem(int g, int v, String text, RectF r) { this.g = g; this.v = v; this.text = text; this.r = r; }
    }
    static RectF cardRect(int W, int H) {
        float u = H / 10f, cw = Math.min(W * 0.94f, 10.7f * u), ch = Math.min(H * 0.96f, 9.3f * u);
        return new RectF((W - cw) / 2f, (H - ch) / 2f, (W + cw) / 2f, (H + ch) / 2f);
    }
    static RectF closeRect(RectF card, float u) { return new RectF(card.right - 1.4f * u, card.top + 0.25f * u, card.right - 0.35f * u, card.top + 1.05f * u); }
    ArrayList<CardItem> cardItems(RectF card, float u) {
        ArrayList<CardItem> L = new ArrayList<>();
        float pad = 0.5f * u, colW = card.width() - 2f * pad;       // one column: the buttons use the full width of the card
        float tw = (card.width() - 2f * pad - 0.12f * u * (TABS.length - 1)) / TABS.length;
        for (int t = 0; t < TABS.length; t++) {
            float tx = card.left + pad + t * (tw + 0.12f * u);
            L.add(new CardItem(100, t, TABS[t], new RectF(tx, card.top + 1.25f * u, tx + tw, card.top + 2.05f * u)));
        }
        float[] y = { card.top + 2.3f * u, card.top + 2.3f * u };
        for (int g = 0; g < CG.length; g++) {
            if (GTAB[g] != cardTab) continue;
            int col = COLUMN[g];
            float x0 = card.left + pad + col * (colW + pad), by = y[col] + 0.5f * u, gap = 0.12f * u;
            String[] opts = CG[g];
            if (g == 10) L.add(new CardItem(101, 0, "", new RectF(x0, by, x0 + colW, by + 0.85f * u)));        // slider
            float bw = opts.length == 0 ? 0 : (colW - gap * (opts.length - 1)) / opts.length;
            for (int k = 0; k < opts.length; k++) {
                float bx = x0 + k * (bw + gap);
                L.add(new CardItem(g, k, opts[k], new RectF(bx, by, bx + bw, by + 0.85f * u)));
            }
            y[col] += (g == 8 ? 2.05f : 1.55f) * u;
        }
        return L;
    }
    void drawCard(Canvas c, Paint cp) {
        int W = c.getWidth(), H = c.getHeight();
        float u = H / 10f;
        RectF card = cardRect(W, H);
        c.drawColor(0x88000000);
        cp.setStyle(Paint.Style.FILL); cp.setAntiAlias(true);
        cp.setColor(0xFAF6F7FA); c.drawRoundRect(card, 0.5f * u, 0.5f * u, cp);
        cp.setTextAlign(Paint.Align.LEFT);
        cp.setColor(0xFF1C2430); cp.setTextSize(0.55f * u);
        c.drawText("Settings", card.left + 0.5f * u, card.top + 0.95f * u, cp);
        cp.setColor(0xFF8A94A3); cp.setTextSize(0.36f * u);
        c.drawText("MXT Superbike " + verName, card.left + 3.6f * u, card.top + 0.92f * u, cp);
        RectF cl = closeRect(card, u);
        cp.setColor(0xFFE3E7EF); c.drawRoundRect(cl, 0.3f * u, 0.3f * u, cp);
        cp.setTextAlign(Paint.Align.CENTER); cp.setColor(0xFF1C2430); cp.setTextSize(0.5f * u);
        c.drawText("X", cl.centerX(), cl.centerY() + 0.18f * u, cp);
        cp.setTextAlign(Paint.Align.CENTER); cp.setColor(0xFF8A94A3); cp.setTextSize(0.3f * u);
        c.drawText("Official source: github.com/trEEgEcko/MxT", card.centerX(), card.bottom - 0.32f * u, cp);
        for (CardItem it : cardItems(card, u)) {
            boolean tab = it.g == 100;
            if (it.g == 101) {                                                       // analog sensitivity slider
                cp.setTextAlign(Paint.Align.LEFT); cp.setColor(0xFF55606B); cp.setTextSize(0.38f * u);
                c.drawText(GL[10] + "  " + String.format(java.util.Locale.US, "%.1fx", sensGain()), it.r.left, it.r.top - 0.16f * u, cp);
                float tl = it.r.left + 0.4f * u, tr2 = it.r.right - 0.4f * u, cy = it.r.centerY(), kx = tl + (tr2 - tl) * sens / 100f, th = 0.07f * u;
                cp.setColor(0xFFD5DAE3); c.drawRoundRect(new RectF(tl, cy - th, tr2, cy + th), th, th, cp);
                cp.setColor(0xFF2F6FE4); c.drawRoundRect(new RectF(tl, cy - th, kx, cy + th), th, th, cp);
                cp.setColor(0xFFFFFFFF); c.drawRoundRect(new RectF(kx - 0.4f * u, cy - 0.4f * u, kx + 0.4f * u, cy + 0.4f * u), 0.4f * u, 0.4f * u, cp);
                cp.setColor(0xFF2F6FE4); c.drawRoundRect(new RectF(kx - 0.3f * u, cy - 0.3f * u, kx + 0.3f * u, cy + 0.3f * u), 0.3f * u, 0.3f * u, cp);
                continue;
            }
            if (!tab && it.v == 0) {
                cp.setTextAlign(Paint.Align.LEFT); cp.setColor(0xFF55606B); cp.setTextSize(0.38f * u);
                String lb = GL[it.g] + (it.g == 2 && filter == 1 ? "  (Sharp sets it)" : "");
                c.drawText(lb, it.r.left, it.r.top - 0.16f * u, cp);
                if (it.g == 8) {                                                   // status line under the folder buttons
                    cp.setColor(0xFF8A94A3); cp.setTextSize(0.32f * u);
                    String st = musicStatus();
                    while (cp.measureText(st) > card.right - it.r.left - 0.5f * u && st.length() > 8) st = "..." + st.substring(4);
                    c.drawText(st, it.r.left, it.r.bottom + 0.5f * u, cp);
                }
            }
            boolean sel = tab ? cardTab == it.v : ((it.g < 8 || it.g == 11) && curVal(it.g) == it.v);
            boolean dim = it.g == 2 && filter == 1;
            cp.setColor(sel ? (dim ? 0xFF9DB7EE : 0xFF2F6FE4) : 0xFFE3E7EF);
            c.drawRoundRect(it.r, 0.3f * u, 0.3f * u, cp);
            cp.setTextAlign(Paint.Align.CENTER); cp.setColor(sel ? 0xFFFFFFFF : dim ? 0xFF9AA3AF : 0xFF1C2430);
            cp.setTextSize(0.38f * u);
            while (cp.measureText(it.text) > it.r.width() * 0.92f && cp.getTextSize() > 8) cp.setTextSize(cp.getTextSize() * 0.92f);
            c.drawText(it.text, it.r.centerX(), it.r.centerY() + cp.getTextSize() * 0.35f, cp);
        }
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

    // ---- on-screen analog stick (steering only: left / right amount) ----
    volatile float stickX, stickDX, stickDY;       // stickX = steering -1..1; DX/DY = knob offset (-1..1) for drawing
    int stickPid = -1;
    static float[] stickGeom(int W, int H) { float u = H / 10f; return new float[] { 3.3f * u, H - 1.65f * u, 1.5f * u }; }   // centre x, centre y, radius
    boolean stickOn() { return racing && ctl == 1 && !(padPresent && !touchAlways); }
    void stickUpdate(float x, float y) {
        float[] g = stickGeom(sv.getWidth(), sv.getHeight());
        float full = g[2] * 0.8f, dx = (x - g[0]) / full, dy = (y - g[1]) / full, m = (float) Math.sqrt(dx * dx + dy * dy);
        if (m > 1f) { dx /= m; dy /= m; }
        stickDX = dx; stickDY = dy;
        float s = Math.abs(dx) < 0.10f ? 0f : (dx - Math.signum(dx) * 0.10f) / 0.90f;    // small dead zone
        stickX = Math.max(-1f, Math.min(1f, s));
        dirty = true;
    }
    void drawStick(Canvas c, Paint pic) {
        if (!stickOn()) return;
        float[] g = stickGeom(c.getWidth(), c.getHeight());
        float R = g[2], kr = R * 0.5f, kx = g[0] + stickDX * R * 0.5f, ky = g[1] + stickDY * R * 0.5f;
        Bitmap base = art.get("joystick_base"), knob = art.get("joystick_knob");
        pic.setAlpha((int) (170 * OPA[opac]));
        if (base != null) c.drawBitmap(base, null, new RectF(g[0] - R, g[1] - R, g[0] + R, g[1] + R), pic);
        pic.setAlpha((int) (235 * OPA[opac]));
        if (knob != null) c.drawBitmap(knob, null, new RectF(kx - kr, ky - kr, kx + kr, ky + kr), pic);
    }

    float steerAcc;
    // once per game frame: stick / pad stick -> pulses of the left/right keys (duty = amount; the game only reads the keyboard)
    void steerFrame() {
        float s = Math.abs(padX) > 0.01f ? padX : (stickOn() ? Math.max(-1f, Math.min(1f, stickX * sensGain())) : 0f);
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
        try { String vn = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; if (vn != null && !vn.isEmpty()) verName = vn; } catch (Exception ex) { }
        filter = Math.max(0, Math.min(FN.length - 1, prefs.getInt("filter", 1))); res = Math.max(0, Math.min(RN.length - 1, prefs.getInt("res", 0)));
        ctl = Math.max(0, Math.min(CN.length - 1, prefs.getInt("ctl", 0))); touchAlways = prefs.getBoolean("touch", false);
        opac = Math.max(0, Math.min(ON.length - 1, prefs.getInt("opac", 2)));
        sens = Math.max(0, Math.min(100, prefs.getInt("sens", 33)));
        infTime = prefs.getBoolean("inft", false); nativeInfTime(infTime);
        musicOn = prefs.getBoolean("music", false); musicVol = Math.max(0, Math.min(ON.length - 1, prefs.getInt("mvol", 1))); musicDir = prefs.getString("mdir", "");
        musicScan();
        fpsIdx = Math.max(0, Math.min(FPN.length - 1, prefs.getInt("fps", 0)));
        nativeFpsCap(FPV[fpsIdx]);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        for (String n : ART) { load(n + "_idle"); load(n + "_pressed"); }
        load("btn_view");
        for (String n : new String[] { "btn_cam", "btn_up", "btn_down", "btn_enter", "btn_esc", "btn_menu" }) { load(n + "_idle"); load(n + "_pressed"); }
        load("joystick_base"); load("joystick_knob");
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

    @Override protected void onResume() { super.onResume(); tryStart(); foreground = true; musicUpdate(); }
    @Override protected void onPause() { super.onPause(); foreground = false; musicUpdate(); }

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
        if (rc == -1 && nativeStopped() == null) rc = 0;       // the game of this process is still running (only the activity was re-created): re-attach to it
        started = rc == 0;
        msg = started ? "" : rc == -1 ? "The game already ended in this process. Swipe the app away and open it again." : "start failed rc=" + rc;
    }

    // ---- touch: buttons = keys (multi-touch ok), anywhere else = mouse click at that spot ----
    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
            int i = e.getActionIndex(); press(e.getPointerId(i), e.getX(i), e.getY(i));
        } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) {
            release(e.getPointerId(e.getActionIndex()));
        } else if (a == MotionEvent.ACTION_MOVE) {
            if (stickPid >= 0) { int ix = e.findPointerIndex(stickPid); if (ix >= 0) stickUpdate(e.getX(ix), e.getY(ix)); }
            if (sliderPid >= 0) { int ix = e.findPointerIndex(sliderPid); if (ix >= 0) sliderSet(e.getX(ix)); }
        } else if (a == MotionEvent.ACTION_CANCEL) {
            for (int k = owner.size() - 1; k >= 0; k--) release(owner.keyAt(k));
        }
        return true;
    }

    void press(int pid, float x, float y) {
        int W = sv.getWidth(), H = sv.getHeight();
        if (cardOpen) {                                              // the quick card swallows every touch while it is open
            float u = H / 10f; RectF card = cardRect(W, H);
            owner.put(pid, -1);
            if (!card.contains(x, y) || closeRect(card, u).contains(x, y)) { cardOpen = false; dirty = true; return; }
            for (CardItem it : cardItems(card, u)) {
                if (it.g == 101 && new RectF(it.r.left, it.r.top - 0.3f * u, it.r.right, it.r.bottom + 0.2f * u).contains(x, y)) { sliderPid = pid; sliderSet(x); return; }
                if (it.g != 101 && it.r.contains(x, y)) { applySetting(it.g, it.v); return; }
            }
            return;
        }
        for (int i = BTNS.length - 1; i >= 0; i--) {
            if (vis(BTNS[i], racing) && rectOf(BTNS[i], W, H).contains(x, y)) {
                owner.put(pid, i); down[i] = true; dirty = true;
                if (BTNS[i].scan == -9) { cardOpen = true; dirty = true; } else if (BTNS[i].scan >= 0) setSrc(BTNS[i].scan, SRC_TOUCH, true);
                return;
            }
        }
        if (stickOn()) {
            float[] g = stickGeom(W, H);
            if (Math.hypot(x - g[0], y - g[1]) <= g[2] * 1.15f) { stickPid = pid; owner.put(pid, -3); stickUpdate(x, y); return; }
        }
        owner.put(pid, -1);
        if (!racing) mouseTap(x, y);
    }

    void release(int pid) {
        int i = owner.get(pid, -2); owner.delete(pid);
        if (pid == sliderPid) { sliderPid = -1; prefs.edit().putInt("sens", sens).apply(); }
        if (pid == stickPid) { stickPid = -1; stickX = 0; stickDX = 0; stickDY = 0; dirty = true; }
        if (i >= 0) { down[i] = false; dirty = true; if (BTNS[i].scan >= 0) setSrc(BTNS[i].scan, SRC_TOUCH, false); }
    }

    // ---- share the log: the last part of mxt_log.txt (written by the native side next to the exe) as plain text ----
    void shareLog() {
        try {
            StringBuilder sb = new StringBuilder();
            sb.append("MXT Superbike ").append(verName).append(" (").append(VERSION).append(") | ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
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
            i.putExtra(Intent.EXTRA_SUBJECT, "MXT Superbike log " + VERSION);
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
        float oa = OPA[opac];
        line.setAlpha((int) (0x99 * oa)); txt.setAlpha((int) (0x99 * oa));
        for (int i = 0; i < BTNS.length; i++) {
            Btn b = BTNS[i];
            if (!vis(b, race)) continue;
            RectF r = rectOf(b, W, H);
            if (b.shape == 6) {
                Bitmap bm = art.get(b.art + (down[i] ? "_pressed" : "_idle"));
                if (bm == null) bm = art.get(b.art);
                if (bm != null) { pic.setAlpha((int) ((down[i] && !art.containsKey(b.art + "_pressed") ? 110 : 215) * oa)); c.drawBitmap(bm, null, r, pic); }
                continue;
            }
            fill.setColor(down[i] ? 0x66FFFFFF : 0x22000000); fill.setAlpha((int) ((down[i] ? 0x66 : 0x22) * oa));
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
        Paint cardP = new Paint();
        long last = -1, lastSteer = -1, lastTick = 0; 
        while (alive) {
            try { Thread.sleep(8); } catch (InterruptedException x) { return; }
            if (!surfaceOk) continue;
            String stop = started ? nativeStopped() : null;
            if (stop != null && stop.startsWith("ExitProcess")) { hd.post(this::finish); return; }   // the game quit by itself
            boolean r = started && nativeRacing();
            if (r != racing) { racing = r; dirty = true; hd.post(this::musicUpdate); }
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
            drawStick(c, pic);
            if (padPresent && !r) {                                   // pad cursor
                float px0 = cx0 + curX * cw / vw, py0 = curY * c.getHeight() / vh, q = c.getHeight() * 0.03f;
                c.drawLine(px0 - q, py0, px0 + q, py0, line); c.drawLine(px0, py0 - q, px0, py0 + q, line);
            }
            String t = stop != null ? "Stopped: " + stop : msg;
            if (!t.isEmpty()) c.drawText(t, 20, 60, tp);
            if (cardOpen) drawCard(c, cardP);
            if (hw) sf.unlockCanvasAndPost(c); else h.unlockCanvasAndPost(c);
        }
    }

    @Override public void surfaceCreated(SurfaceHolder h) { surfaceOk = true; dirty = true; }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) { dirty = true; }
    @Override public void surfaceDestroyed(SurfaceHolder h) { surfaceOk = false; }
    @Override protected void onDestroy() {
        alive = false; releaseMusic();
        if (isFinishing() && started) {      // the game loader maps at fixed addresses (one game per process): end the process so the next launch starts clean
            nativeStop();
            try { for (int k = 0; k < 15 && nativeStopped() == null; k++) Thread.sleep(60); } catch (Exception ex) { }
            super.onDestroy();
            android.os.Process.killProcess(android.os.Process.myPid());
            return;
        }
        super.onDestroy();
    }
}
