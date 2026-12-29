package org.vpod.classic;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;

/**
 * Full-screen host for the guest's 320x240 panel.
 *
 * Input parity covers:
 * - Circular drag anywhere on the screen -> wheel detents (e/q).
 * - Single tap anywhere -> center Select (\n / 0).
 * - Android Back button / Back swipe -> Menu/Back (M / m).
 * - Capacitive keyboard / trackpad / mouse omnidirectional scroll
 *   (Clicks Communicator, Unihertz Titan 2, Titan 2 Elite) -> wheel detents.
 * - Hardware keyboard W/A/S/D, arrows, Enter, Space, Backspace/Escape,
 *   plus unassigned printable/physical keys -> Select/OK for compact keyboards.
 */
public class VpodView extends View {
    public interface EventListener {
        void onAudioRate(int rateHz);
        void onVolume(int packedCb);
    }

    private static final int PANEL_W = 320;
    private static final int PANEL_H = 240;
    private static final int FRAME_MAGIC = 0x31465049; // IPF1
    private static final int EVENT_MAGIC = 0x31455049; // IPE1
    private static final int EVENT_VOLUME = 2;
    private static final int EVENT_AUDIO_RATE = 5;
    private static final float STEP_DEG = 22f;
    private static final float TAP_PX = 14f;

    private final Paint paint = new Paint();
    private final RectF dst = new RectF();
    private final Handler main = new Handler(Looper.getMainLooper());
    private EventListener listener;
    private Bitmap bitmap;
    private String status = "Starting vPod…";
    private boolean hasFrame;
    private volatile boolean running = true;

    private boolean tracking;
    private float lastAngle;
    private float accumDeg;
    private float scrollAccum;
    private float downX, downY;
    private boolean dragged;
    private long downAt;

    public VpodView(Context context) {
        super(context);
        setBackgroundColor(Color.BLACK);
        setFocusable(true);
        setFocusableInTouchMode(true);
        paint.setFilterBitmap(false);
        paint.setAntiAlias(true);
    }

    public void setEventListener(EventListener l) {
        this.listener = l;
    }

    public void setStatus(String text) {
        status = text;
        postInvalidate();
    }

    public void startReader(final String fifoPath) {
        running = true;
        Thread t = new Thread(() -> {
            File fifo = new File(fifoPath);
            while (running && !fifo.exists()) {
                try { Thread.sleep(50); } catch (InterruptedException e) { return; }
            }
            if (!running) return;
            try (DataInputStream in = new DataInputStream(new FileInputStream(fifo))) {
                byte[] header = new byte[16];
                byte[] payload = new byte[PANEL_W * PANEL_H * 2];
                int[] argb = new int[PANEL_W * PANEL_H];
                while (running) {
                    in.readFully(header);
                    int magic = (header[0] & 0xff) | ((header[1] & 0xff) << 8)
                            | ((header[2] & 0xff) << 16) | ((header[3] & 0xff) << 24);
                    if (magic == EVENT_MAGIC) {
                        int kind = (header[4] & 0xff) | ((header[5] & 0xff) << 8);
                        int val = (header[8] & 0xff) | ((header[9] & 0xff) << 8)
                                | ((header[10] & 0xff) << 16) | ((header[11] & 0xff) << 24);
                        final EventListener l = listener;
                        if (l != null) {
                            if (kind == EVENT_AUDIO_RATE) main.post(() -> l.onAudioRate(val));
                            else if (kind == EVENT_VOLUME) main.post(() -> l.onVolume(val));
                        }
                        continue;
                    }
                    if (magic != FRAME_MAGIC) continue;
                    in.readFully(payload);
                    for (int i = 0; i < argb.length; i++) {
                        int v = (payload[i * 2] & 0xff) | ((payload[i * 2 + 1] & 0xff) << 8);
                        int r = (v >> 11) & 31;
                        int g = (v >> 5) & 63;
                        int b = v & 31;
                        r = (r << 3) | (r >> 2);
                        g = (g << 2) | (g >> 4);
                        b = (b << 3) | (b >> 2);
                        argb[i] = 0xff000000 | (r << 16) | (g << 8) | b;
                    }
                    final Bitmap frame = Bitmap.createBitmap(argb, PANEL_W, PANEL_H,
                            Bitmap.Config.ARGB_8888);
                    main.post(() -> {
                        if (!running) return;
                        Bitmap old = bitmap;
                        bitmap = frame;
                        hasFrame = true;
                        invalidate();
                        if (old != null && old != frame) old.recycle();
                    });
                }
            } catch (IOException e) {
                if (running) {
                    main.post(() -> setStatus("Frame stream ended.\n" + e.getMessage()));
                }
            }
        }, "vpod-frames");
        t.start();
    }

    public void stopReader() {
        running = false;
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0) return;
        float scale = Math.min((float) w / PANEL_W, (float) h / PANEL_H);
        float pw = PANEL_W * scale;
        float ph = PANEL_H * scale;
        dst.set((w - pw) / 2f, (h - ph) / 2f, (w + pw) / 2f, (h + ph) / 2f);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        canvas.drawColor(Color.BLACK);
        if (hasFrame && bitmap != null && !bitmap.isRecycled()) {
            paint.setFilterBitmap(false);
            canvas.drawBitmap(bitmap, null, dst, paint);
            return;
        }
        paint.setColor(Color.rgb(200, 206, 214));
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(Math.max(24f, getWidth() / 22f));
        String[] lines = status.split("\n");
        float lineH = paint.getFontSpacing();
        float y = getHeight() / 2f - (lines.length - 1) * lineH / 2f;
        for (String line : lines) {
            canvas.drawText(line, getWidth() / 2f, y, paint);
            y += lineH;
        }
    }

    private static float norm(float a) {
        while (a > Math.PI) a -= 2 * Math.PI;
        while (a < -Math.PI) a += 2 * Math.PI;
        return a;
    }

    private float angle(float x, float y) {
        return (float) Math.atan2(y - getHeight() / 2f, x - getWidth() / 2f);
    }

    private void key(int b) {
        MainActivity.nativeSendKey(b);
    }

    private void select() {
        key('\n');
        postDelayed(() -> key(0), 60);
    }

    private void button(char press) {
        key(press);
        final char release = (char) (press >= 'A' && press <= 'Z' ? press + 32 : 0);
        postDelayed(() -> key(release), 90);
    }

    public void sendMenu() {
        button('M');
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                tracking = true;
                lastAngle = angle(e.getX(), e.getY());
                accumDeg = 0;
                downX = e.getX();
                downY = e.getY();
                dragged = false;
                downAt = SystemClock.uptimeMillis();
                return true;
            case MotionEvent.ACTION_MOVE:
                if (tracking) {
                    float x = e.getX(), y = e.getY();
                    float dx = x - downX, dy = y - downY;
                    if (Math.hypot(dx, dy) > TAP_PX) dragged = true;
                    float cx = getWidth() / 2f, cy = getHeight() / 2f;
                    if (Math.hypot(x - cx, y - cy) > 24f) {
                        float a = angle(x, y);
                        float delta = norm(a - lastAngle);
                        lastAngle = a;
                        accumDeg += delta * 180f / (float) Math.PI;
                        while (Math.abs(accumDeg) >= STEP_DEG) {
                            float dir = accumDeg > 0 ? 1f : -1f;
                            key(dir > 0 ? 'e' : 'q');
                            accumDeg -= dir * STEP_DEG;
                            dragged = true;
                        }
                    }
                }
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (tracking && e.getActionMasked() == MotionEvent.ACTION_UP) {
                    long dt = SystemClock.uptimeMillis() - downAt;
                    if (!dragged && dt < 600 && Math.hypot(e.getX() - downX, e.getY() - downY) <= TAP_PX) {
                        select();
                    }
                }
                tracking = false;
                return true;
            default:
                return super.onTouchEvent(e);
        }
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent e) {
        int src = e.getSource();
        boolean scrollSrc = (src & (InputDevice.SOURCE_MOUSE
                | InputDevice.SOURCE_TOUCHPAD
                | InputDevice.SOURCE_TRACKBALL
                | InputDevice.SOURCE_CLASS_POINTER)) != 0;
        if (scrollSrc && (e.getActionMasked() == MotionEvent.ACTION_SCROLL
                || e.getActionMasked() == MotionEvent.ACTION_MOVE)) {
            float v = e.getAxisValue(MotionEvent.AXIS_VSCROLL);
            float h = e.getAxisValue(MotionEvent.AXIS_HSCROLL);
            if (v == 0f && h == 0f) {
                v = -e.getAxisValue(MotionEvent.AXIS_RELATIVE_Y);
                h = e.getAxisValue(MotionEvent.AXIS_RELATIVE_X);
            }
            /* Combine omnidirectional capacitive keyboard/trackpad motion into wheel detents */
            float delta = Math.abs(v) >= Math.abs(h) ? -v : h;
            if (delta != 0f) {
                scrollAccum += delta;
                while (Math.abs(scrollAccum) >= 0.45f) {
                    key(scrollAccum > 0f ? 'e' : 'q');
                    scrollAccum -= scrollAccum > 0f ? 0.45f : -0.45f;
                }
                return true;
            }
        }
        return super.onGenericMotionEvent(e);
    }

    private static boolean isReservedSystemKey(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_HOME:
            case KeyEvent.KEYCODE_BACK:
            case KeyEvent.KEYCODE_APP_SWITCH:
            case KeyEvent.KEYCODE_POWER:
            case KeyEvent.KEYCODE_SLEEP:
            case KeyEvent.KEYCODE_WAKEUP:
            case KeyEvent.KEYCODE_CAMERA:
            case KeyEvent.KEYCODE_MENU:
            case KeyEvent.KEYCODE_SETTINGS:
            case KeyEvent.KEYCODE_VOLUME_MUTE:
            case KeyEvent.KEYCODE_SHIFT_LEFT:
            case KeyEvent.KEYCODE_SHIFT_RIGHT:
            case KeyEvent.KEYCODE_ALT_LEFT:
            case KeyEvent.KEYCODE_ALT_RIGHT:
            case KeyEvent.KEYCODE_CTRL_LEFT:
            case KeyEvent.KEYCODE_CTRL_RIGHT:
            case KeyEvent.KEYCODE_META_LEFT:
            case KeyEvent.KEYCODE_META_RIGHT:
            case KeyEvent.KEYCODE_CAPS_LOCK:
            case KeyEvent.KEYCODE_NUM_LOCK:
            case KeyEvent.KEYCODE_SCROLL_LOCK:
            case KeyEvent.KEYCODE_SYM:
            case KeyEvent.KEYCODE_LANGUAGE_SWITCH:
            case KeyEvent.KEYCODE_SEARCH:
            case KeyEvent.KEYCODE_UNKNOWN:
                return true;
            default:
                return false;
        }
    }

    public boolean handleKeyEvent(KeyEvent e) {
        int code = e.getKeyCode();
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        boolean up = e.getAction() == KeyEvent.ACTION_UP;
        if (!down && !up) return false;
        switch (code) {
            case KeyEvent.KEYCODE_W:
            case KeyEvent.KEYCODE_DPAD_UP:
                if (down) key('q');
                return true;
            case KeyEvent.KEYCODE_S:
            case KeyEvent.KEYCODE_DPAD_DOWN:
                if (down) key('e');
                return true;
            case KeyEvent.KEYCODE_A:
            case KeyEvent.KEYCODE_DPAD_LEFT:
                if (down && e.getRepeatCount() == 0) key('B');
                if (up) key('b');
                return true;
            case KeyEvent.KEYCODE_D:
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                if (down && e.getRepeatCount() == 0) key('F');
                if (up) key('f');
                return true;
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
                if (down && e.getRepeatCount() == 0) key('\n');
                if (up) key(0);
                return true;
            case KeyEvent.KEYCODE_SPACE:
            case KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE:
            case KeyEvent.KEYCODE_HEADSETHOOK:
                if (down && e.getRepeatCount() == 0) key('P');
                if (up) key('p');
                return true;
            case KeyEvent.KEYCODE_DEL:
            case KeyEvent.KEYCODE_ESCAPE:
                if (down && e.getRepeatCount() == 0) key('M');
                if (up) key('m');
                return true;
            case KeyEvent.KEYCODE_VOLUME_UP:
                if (down && e.getRepeatCount() == 0) key('V');
                if (up) key('v');
                return true;
            case KeyEvent.KEYCODE_VOLUME_DOWN:
                if (down && e.getRepeatCount() == 0) key('N');
                if (up) key('n');
                return true;
            default:
                /* Compact keyboards (Clicks Communicator, Titan 2): unassigned physical keys act as OK/Select */
                if (!isReservedSystemKey(code)) {
                    if (down && e.getRepeatCount() == 0) key('\n');
                    if (up) key(0);
                    return true;
                }
                return false;
        }
    }
}
