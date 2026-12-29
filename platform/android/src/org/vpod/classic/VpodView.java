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
 * The whole view is a wheel surface: a circular drag around the centre sends
 * wheel detents anywhere on the screen, and a tap confirms (Select). The
 * Android back button or back swipe sends Menu/Back. A hardware keyboard uses
 * W/A/S/D, arrow keys, Enter and Backspace with the same key bytes.
 */
public class VpodView extends View {
    private static final int PANEL_W = 320;
    private static final int PANEL_H = 240;
    private static final int FRAME_MAGIC = 0x31465049; // IPF1
    private static final int EVENT_MAGIC = 0x31455049; // IPE1
    private static final float STEP_DEG = 22f;
    private static final float TAP_PX = 14f;

    private final Paint paint = new Paint();
    private final RectF dst = new RectF();
    private final Handler main = new Handler(Looper.getMainLooper());
    private Bitmap bitmap;
    private String status = "Starting vPod…";
    private boolean hasFrame;
    private volatile boolean running = true;

    private boolean tracking;
    private float lastAngle;
    private float accumDeg;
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

    public void setStatus(String text) {
        status = text;
        postInvalidate();
    }

    public void startReader(final String fifoPath) {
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
                    if (magic == EVENT_MAGIC) continue;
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
        float vw = w;
        float vh = h;
        float scale = Math.min(vw / PANEL_W, vh / PANEL_H);
        float dw = PANEL_W * scale;
        float dh = PANEL_H * scale;
        dst.set((vw - dw) / 2f, (vh - dh) / 2f, (vw + dw) / 2f, (vh + dh) / 2f);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (hasFrame && bitmap != null) {
            canvas.drawBitmap(bitmap, null, dst, paint);
        } else {
            paint.setColor(Color.rgb(210, 214, 220));
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(getResources().getDisplayMetrics().density * 16f);
            String[] lines = status.split("\n");
            float y = getHeight() / 2f - (lines.length - 1) * 14f;
            for (String line : lines) {
                canvas.drawText(line, getWidth() / 2f, y, paint);
                y += 28f;
            }
            paint.setTextAlign(Paint.Align.LEFT);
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
                return false;
        }
    }
}
