package org.vpod.classic;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.TypedValue;
import android.view.HapticFeedbackConstants;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.concurrent.ArrayBlockingQueue;

/**
 * Adaptive Android host for the guest's 320x240 Classic panel.
 *
 * Form factors:
 * - Legacy 240p (minDim <= 240): 1:1 unscaled panel, zero chrome, full-screen wheel.
 * - Portrait / tall phone (h / w >= 1.38): skeumorphic iPod Classic body/fascia
 *   with crisp 4:3 screen and interactive on-screen Click Wheel below.
 * - Square / compact screens (Unihertz Titan 2 / Titan 2 Elite, Titan Pocket,
 *   BlackBerry Passport, Zinwa Q25, Clicks Communicator, Ikko Mind One, closed
 *   cover screens): maximized guest panel + anywhere-on-screen circular scrollwheel
 *   supporting Unihertz Scroll-and-Click capacitive keyboard drags (adaptive
 *   dynamic center for small/medium/large circle radii) and a subtle offset
 *   hairline finger-follow cue.
 */
public class VpodView extends View {
    public interface EventListener {
        void onAudioRate(int rateHz);
        void onVolume(int packedCb);
        void onBacklight(int level);
    }

    private static final int PANEL_W = 320;
    private static final int PANEL_H = 240;
    private static final int FRAME_MAGIC = 0x31465049; // IPF1
    private static final int EVENT_MAGIC = 0x31455049; // IPE1
    private static final int EVENT_VOLUME = 2;
    private static final int EVENT_BACKLIGHT = 3;
    private static final int EVENT_AUDIO_RATE = 5;

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint screenPaint = new Paint();
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Handler main = new Handler(Looper.getMainLooper());
    private EventListener listener;
    private Bitmap bitmap;
    private Bitmap backBitmap;
    private String status = "Starting vPod…";
    private boolean hasFrame;
    private volatile boolean running = true;
    private final ArrayBlockingQueue<int[]> freePixels = new ArrayBlockingQueue<>(2);

    private boolean night = false;
    private boolean holdOn = false;
    private boolean legacy240p = false;
    private boolean phoneHost = false;
    private boolean portraitFascia = false;
    private int backlightLevel = 32;

    private String systemLabel = "RepriseOS";
    private String driveLabel = "";

    private final RectF bodyRect = new RectF();
    private final RectF bezelRect = new RectF();
    private final RectF screenRect = new RectF();
    private final RectF wheelRect = new RectF();
    private final RectF selectRect = new RectF();
    private final RectF holdRect = new RectF();
    private float wheelCx, wheelCy, wheelR, selectR;

    // Subtle offset finger-follow cue (used in compact/square anywhere-wheel mode).
    private float cueCx, cueCy, cueR;
    private float cueDotAngle;
    private float cueAlpha = 0f;
    private long cueHideAt = 0;

    // Active touch/scroll state (supports both on-screen Click Wheel and Titan 2 Scroll-and-Click).
    private boolean wheelTracking;
    private boolean gestureOnFasciaWheel;
    private boolean selectPressed;
    private int fasciaPressSector; // 0 none, 1 menu, 2 next, 3 play, 4 prev, 5 center
    private float dynCx, dynCy;
    private float pathMinX, pathMaxX, pathMinY, pathMaxY;
    private float prevTouchX, prevTouchY;
    private float totalPathPx;
    private float lastAngle;
    private boolean hasAngle;
    private float virtualPhaseDeg;
    private int lastSentWheelPos = -1;
    private float downX, downY;
    private long downAt;
    private boolean dragged;
    private float scrollAccum;

    public VpodView(Context context) {
        super(context);
        android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
        int minDim = Math.min(dm.widthPixels, dm.heightPixels);
        legacy240p = (minDim <= 240);
        phoneHost = (getResources().getConfiguration().smallestScreenWidthDp < 600);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setBackgroundColor(Color.BLACK);
        // Keep Classic 240p pixels crisp and non-antialiased across all screen sizes.
        screenPaint.setFilterBitmap(false);
        screenPaint.setDither(false);
        // Avoid MediaTek FramePolicy / HWUI Gralloc5 issues on Titan 2: software layer.
        setLayerType(LAYER_TYPE_SOFTWARE, null);
        freePixels.offer(new int[PANEL_W * PANEL_H]);
        freePixels.offer(new int[PANEL_W * PANEL_H]);
    }

    private float dp(float v) {
        return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics());
    }

    public boolean isLegacy240p() {
        return legacy240p;
    }

    public boolean isCompactSquareForm() {
        int w = getWidth(), h = getHeight();
        if (w <= 0 || h <= 0) {
            android.util.DisplayMetrics dm = getResources().getDisplayMetrics();
            w = dm.widthPixels;
            h = dm.heightPixels;
        }
        return !legacy240p && (h < w * 1.38f);
    }

    public void setEventListener(EventListener l) {
        this.listener = l;
    }

    public void setNightMode(boolean n) {
        if (night == n) return;
        night = n;
        textPaint.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        invalidate();
    }

    public void setSystemLabel(String label) {
        if (label != null && !label.isEmpty()) systemLabel = label;
        invalidate();
    }

    public void setDriveLabel(String label) {
        driveLabel = label != null ? label : "";
    }

    public void setBacklightLevel(int level) {
        backlightLevel = level;
        invalidate();
    }

    public void setStatus(String text) {
        status = text;
        invalidate();
    }

    /** Double-buffered RGB565 decode into reusable bitmaps; no per-frame Bitmap allocation. */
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
                            else if (kind == EVENT_BACKLIGHT) main.post(() -> l.onBacklight(val));
                        }
                        continue;
                    }
                    if (magic != FRAME_MAGIC) continue;
                    in.readFully(payload);
                    int[] argb;
                    try {
                        argb = freePixels.take();
                    } catch (InterruptedException e) {
                        return;
                    }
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
                    final int[] framePixels = argb;
                    main.post(() -> {
                        freePixels.offer(framePixels);
                        if (!running) return;
                        if (bitmap == null) {
                            bitmap = Bitmap.createBitmap(PANEL_W, PANEL_H, Bitmap.Config.ARGB_8888);
                            backBitmap = Bitmap.createBitmap(PANEL_W, PANEL_H, Bitmap.Config.ARGB_8888);
                        }
                        if (backBitmap == null || backBitmap.isRecycled()) {
                            backBitmap = Bitmap.createBitmap(PANEL_W, PANEL_H, Bitmap.Config.ARGB_8888);
                        }
                        backBitmap.setPixels(framePixels, 0, PANEL_W, 0, 0, PANEL_W, PANEL_H);
                        Bitmap old = bitmap;
                        bitmap = backBitmap;
                        backBitmap = old;
                        hasFrame = true;
                        invalidate();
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
        computeLayout(w, h);
    }

    private void computeLayout(int w, int h) {
        if (w <= 0 || h <= 0) return;
        portraitFascia = !legacy240p && (h >= w * 1.38f);

        if (legacy240p) {
            int px = Math.max(0, (w - PANEL_W) / 2);
            int py = Math.max(0, (h - PANEL_H) / 2);
            screenRect.set(px, py, px + Math.min(w, PANEL_W), py + Math.min(h, PANEL_H));
            bodyRect.set(screenRect);
            bezelRect.set(screenRect);
            holdRect.setEmpty();
            wheelCx = w / 2f;
            wheelCy = h / 2f;
            wheelR = Math.min(w, h) * 0.42f;
            selectR = wheelR * 0.30f;
            wheelRect.set(wheelCx - wheelR, wheelCy - wheelR, wheelCx + wheelR, wheelCy + wheelR);
            selectRect.set(wheelCx - selectR, wheelCy - selectR, wheelCx + selectR, wheelCy + selectR);
            return;
        }

        if (portraitFascia) {
            float marginX = Math.max(dp(14), w * 0.045f);
            float topPad = Math.max(dp(54), h * 0.075f);
            float botPad = Math.max(dp(18), h * 0.025f);
            bodyRect.set(marginX, topPad, w - marginX, h - botPad);

            float innerPad = Math.max(dp(16), bodyRect.width() * 0.065f);
            float maxScreenW = bodyRect.width() - innerPad * 2f;
            float maxScreenH = bodyRect.height() * 0.40f;
            float scale = Math.min(maxScreenW / PANEL_W, maxScreenH / PANEL_H);
            float pw = PANEL_W * scale;
            float ph = PANEL_H * scale;
            float sx = bodyRect.centerX() - pw / 2f;
            float sy = bodyRect.top + innerPad + dp(6);
            screenRect.set(sx, sy, sx + pw, sy + ph);
            float bPad = dp(6);
            bezelRect.set(sx - bPad, sy - bPad, sx + pw + bPad, sy + ph + bPad);

            // Click wheel centered in lower fascia below screen.
            float lowerTop = bezelRect.bottom + dp(14);
            float lowerBot = bodyRect.bottom - dp(16);
            float availH = Math.max(dp(120), lowerBot - lowerTop);
            float availW = bodyRect.width() - dp(32);
            wheelR = Math.min(availW, availH) * 0.46f;
            wheelCx = bodyRect.centerX();
            wheelCy = lowerTop + availH * 0.50f;
            selectR = wheelR * 0.35f;
            wheelRect.set(wheelCx - wheelR, wheelCy - wheelR, wheelCx + wheelR, wheelCy + wheelR);
            selectRect.set(wheelCx - selectR, wheelCy - selectR, wheelCx + selectR, wheelCy + selectR);

            // Subtle Hold switch pill at top-left above fascia.
            holdRect.set(bodyRect.left + dp(8), topPad - dp(34), bodyRect.left + dp(72), topPad - dp(8));
        } else {
            // Square / compact screen (Titan 2 / Elite, Passport, Q25, Clicks, Z Flip cover):
            // Maximize the 4:3 guest panel edge-to-edge; wheel works anywhere on screen.
            float scale = Math.min(w / (float) PANEL_W, h / (float) PANEL_H);
            int pw = Math.round(PANEL_W * scale);
            int ph = Math.round(PANEL_H * scale);
            int px = (w - pw) / 2;
            int py = (h - ph) / 2;
            screenRect.set(px, py, px + pw, py + ph);
            bodyRect.set(screenRect);
            bezelRect.set(screenRect);
            holdRect.setEmpty();
            wheelCx = w / 2f;
            wheelCy = h / 2f;
            wheelR = Math.min(pw, ph) * 0.42f;
            selectR = wheelR * 0.30f;
            wheelRect.set(wheelCx - wheelR, wheelCy - wheelR, wheelCx + wheelR, wheelCy + wheelR);
            selectRect.set(wheelCx - selectR, wheelCy - selectR, wheelCx + selectR, wheelCy + selectR);
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        if (screenRect.isEmpty()) computeLayout(getWidth(), getHeight());

        if (portraitFascia) {
            drawPortraitFascia(canvas);
        } else {
            canvas.drawColor(Color.BLACK);
            drawGuestPanel(canvas);
            drawSubtleOffsetCue(canvas);
        }

        // Backlight hint on non-phone hosts when guest backlight is low.
        if (!phoneHost && backlightLevel > 0 && backlightLevel <= 8 && !screenRect.isEmpty()) {
            textPaint.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            textPaint.setColor(Color.argb(190, 255, 230, 120));
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setTextSize(Math.max(dp(10), screenRect.width() / 26f));
            canvas.drawText("Backlight low", screenRect.centerX(), screenRect.bottom - dp(6), textPaint);
        }
    }

    private void drawGuestPanel(Canvas canvas) {
        if (hasFrame && bitmap != null && !bitmap.isRecycled() && !screenRect.isEmpty()) {
            canvas.drawBitmap(bitmap, null, screenRect, screenPaint);
        } else if (!screenRect.isEmpty()) {
            paint.setShader(null);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.BLACK);
            canvas.drawRect(screenRect, paint);
            textPaint.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            textPaint.setColor(Color.rgb(206, 212, 220));
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setTextSize(Math.max(dp(12), screenRect.width() / 24f));
            String[] lines = status.split("\n");
            float lineH = textPaint.getFontSpacing();
            float y = screenRect.centerY() - (lines.length - 1) * lineH / 2f;
            for (String line : lines) {
                canvas.drawText(line, screenRect.centerX(), y, textPaint);
                y += lineH;
            }
        }
    }

    private void drawPortraitFascia(Canvas canvas) {
        // Backdrop behind the anodized Classic body.
        canvas.drawColor(night ? Color.rgb(12, 14, 18) : Color.rgb(232, 235, 240));

        // Subtle Hold switch above body.
        if (!holdRect.isEmpty()) {
            paint.setShader(null);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(holdOn ? Color.rgb(224, 114, 34) : (night ? Color.rgb(42, 46, 54) : Color.rgb(202, 206, 214)));
            canvas.drawRoundRect(holdRect, dp(10), dp(10), paint);
            textPaint.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
            textPaint.setColor(holdOn ? Color.WHITE : (night ? Color.rgb(190, 196, 206) : Color.rgb(72, 78, 88)));
            textPaint.setTextAlign(Paint.Align.CENTER);
            textPaint.setTextSize(dp(10));
            canvas.drawText(holdOn ? "HOLD ON" : "HOLD", holdRect.centerX(), holdRect.centerY() + dp(3.5f), textPaint);
        }

        // Anodized Classic body with soft metallic gradient.
        float bodyRad = dp(34);
        int cTop = night ? Color.rgb(44, 47, 54) : Color.rgb(245, 246, 248);
        int cMid = night ? Color.rgb(33, 36, 42) : Color.rgb(224, 227, 232);
        int cBot = night ? Color.rgb(25, 28, 33) : Color.rgb(205, 209, 216);
        paint.setStyle(Paint.Style.FILL);
        paint.setShader(new LinearGradient(bodyRect.left, bodyRect.top, bodyRect.right, bodyRect.bottom,
                new int[]{cTop, cMid, cBot}, new float[]{0f, 0.55f, 1f}, Shader.TileMode.CLAMP));
        canvas.drawRoundRect(bodyRect, bodyRad, bodyRad, paint);
        paint.setShader(null);

        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(dp(1.2f));
        paint.setColor(night ? Color.argb(60, 255, 255, 255) : Color.argb(90, 120, 126, 136));
        canvas.drawRoundRect(bodyRect, bodyRad, bodyRad, paint);

        // Screen bezel + crisp guest LCD.
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.rgb(18, 20, 24));
        canvas.drawRoundRect(bezelRect, dp(8), dp(8), paint);
        drawGuestPanel(canvas);

        // Click Wheel outer ring as a true annulus/donut cutout so the center
        // OK/Select button stays transparent revealing the anodized fascia behind it.
        int wTop = night ? Color.rgb(26, 28, 32) : Color.rgb(250, 251, 252);
        int wBot = night ? Color.rgb(18, 20, 24) : Color.rgb(232, 235, 240);
        android.graphics.Path ringPath = new android.graphics.Path();
        ringPath.setFillType(android.graphics.Path.FillType.EVEN_ODD);
        ringPath.addCircle(wheelCx, wheelCy, wheelR, android.graphics.Path.Direction.CW);
        ringPath.addCircle(wheelCx, wheelCy, selectR, android.graphics.Path.Direction.CW);
        paint.setStyle(Paint.Style.FILL);
        paint.setShader(new LinearGradient(wheelRect.left, wheelRect.top, wheelRect.right, wheelRect.bottom,
                wTop, wBot, Shader.TileMode.CLAMP));
        canvas.drawPath(ringPath, paint);
        paint.setShader(null);

        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(dp(1f));
        paint.setColor(night ? Color.argb(42, 255, 255, 255) : Color.argb(72, 140, 146, 156));
        canvas.drawCircle(wheelCx, wheelCy, wheelR, paint);

        // Highlight active ring sector lightly while pressed (clipped to ring annulus).
        if (fasciaPressSector >= 1 && fasciaPressSector <= 4) {
            float startDeg = fasciaPressSector == 1 ? -135f : fasciaPressSector == 2 ? -45f
                    : fasciaPressSector == 3 ? 45f : 135f;
            canvas.save();
            canvas.clipPath(ringPath);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.argb(38, 42, 132, 244));
            canvas.drawArc(wheelRect, startDeg, 90f, true, paint);
            canvas.restore();
        }

        // Transparent center Select cutout with crisp inner hairline and translucent press tint.
        if (selectPressed) {
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(night ? Color.argb(54, 255, 255, 255) : Color.argb(48, 24, 34, 48));
            canvas.drawCircle(wheelCx, wheelCy, selectR, paint);
        }
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(dp(1f));
        paint.setColor(night ? Color.argb(58, 255, 255, 255) : Color.argb(95, 148, 154, 166));
        canvas.drawCircle(wheelCx, wheelCy, selectR, paint);

        // Clean wheel legends.
        textPaint.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        textPaint.setColor(night ? Color.argb(175, 226, 232, 240) : Color.argb(185, 92, 98, 108));
        textPaint.setTextAlign(Paint.Align.CENTER);
        textPaint.setTextSize(Math.max(dp(11), wheelR * 0.125f));
        float glyphR = (wheelR + selectR) * 0.52f;
        canvas.drawText("MENU", wheelCx, wheelCy - glyphR + dp(4), textPaint);
        canvas.drawText("▶❚❚", wheelCx, wheelCy + glyphR + dp(4), textPaint);
        canvas.drawText("◀◀", wheelCx - glyphR, wheelCy + dp(4), textPaint);
        canvas.drawText("▶▶", wheelCx + glyphR, wheelCy + dp(4), textPaint);
    }

    /**
     * Subtle low-alpha hairline circle cue offset away from the fingertip so the
     * finger never obscures it and it never clutters the Classic screen.
     */
    private void drawSubtleOffsetCue(Canvas canvas) {
        if (cueAlpha <= 0.01f || cueR <= 0f) return;
        paint.setShader(null);
        int ringAlpha = Math.round(cueAlpha * 56f); // very subtle (~22% max opacity)
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(Math.max(1f, dp(0.9f)));
        paint.setColor(Color.argb(ringAlpha, 235, 240, 248));
        canvas.drawCircle(cueCx, cueCy, cueR, paint);

        // Tiny hairline directional indicator dot on the offset ring.
        float dotX = cueCx + (float) Math.sin(cueDotAngle) * cueR;
        float dotY = cueCy - (float) Math.cos(cueDotAngle) * cueR;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.argb(Math.round(cueAlpha * 92f), 235, 240, 248));
        canvas.drawCircle(dotX, dotY, dp(2.2f), paint);

        long now = SystemClock.uptimeMillis();
        if (!wheelTracking) {
            if (now >= cueHideAt) {
                cueAlpha = 0f;
            } else {
                cueAlpha = Math.max(0f, Math.min(1f, (cueHideAt - now) / 2400f));
                postInvalidateDelayed(32);
            }
        }
    }

    private void updateOffsetCuePosition(float fingerX, float fingerY) {
        cueR = dp(18);
        float offset = cueR + dp(32);
        float w = getWidth(), h = getHeight();
        float targetY = (fingerY > h * 0.28f) ? (fingerY - offset) : (fingerY + offset);
        float pad = cueR + dp(8);
        cueCx = Math.max(pad, Math.min(w - pad, fingerX));
        cueCy = Math.max(pad, Math.min(h - pad, targetY));
    }

    private static float norm(float a) {
        while (a > Math.PI) a -= 2 * Math.PI;
        while (a < -Math.PI) a += 2 * Math.PI;
        return a;
    }

    private int hitFasciaSector(float x, float y) {
        double dx = x - wheelCx, dy = y - wheelCy;
        double d = Math.hypot(dx, dy);
        if (d <= selectR * 1.06) return 5;
        if (d > wheelR * 1.06) return 0;
        double deg = Math.atan2(dy, dx) * 180.0 / Math.PI;
        if (deg >= -135.0 && deg < -45.0) return 1; // Menu
        if (deg >= -45.0 && deg < 45.0) return 2;   // Next
        if (deg >= 45.0 && deg < 135.0) return 3;   // Play
        return 4;                                   // Prev
    }

    private void emitPhaseWheelPos() {
        int pos = Math.round(virtualPhaseDeg / 3f) % 120;
        if (pos < 0) pos += 120;
        if (pos != lastSentWheelPos) {
            lastSentWheelPos = pos;
            MainActivity.nativeSendWheelPos(pos);
        }
    }

    private void key(int b) {
        MainActivity.nativeSendKey(b);
    }

    private void keys(String s) {
        MainActivity.nativeSendKeys(s);
    }

    private void select() {
        keys("\n");
        postDelayed(() -> key(0), 60);
    }

    private void button(char press) {
        keys(String.valueOf(press));
        char release = (char) (press >= 'A' && press <= 'Z' ? press + 32 : 0);
        postDelayed(() -> key(release), 90);
    }

    public void sendMenu() {
        if (!holdOn) button('M');
    }

    public void sendPlayPause() {
        if (!holdOn) button('P');
    }

    public void sendNext() {
        if (!holdOn) button('F');
    }

    public void sendPrev() {
        if (!holdOn) button('B');
    }

    public boolean isHoldOn() {
        return holdOn;
    }

    public void toggleHold() {
        holdOn = !holdOn;
        keys(holdOn ? "H" : "L");
        if (holdOn && wheelTracking) {
            MainActivity.nativeWheelLift();
            wheelTracking = false;
            cueAlpha = 0f;
        }
        performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        invalidate();
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (portraitFascia && !holdRect.isEmpty() && holdRect.contains(x, y)) {
                    toggleHold();
                    return true;
                }
                if (holdOn) return true;

                downX = x; downY = y;
                prevTouchX = x; prevTouchY = y;
                pathMinX = x; pathMaxX = x;
                pathMinY = y; pathMaxY = y;
                totalPathPx = 0f;
                downAt = SystemClock.uptimeMillis();
                dragged = false;
                hasAngle = false;
                selectPressed = false;
                fasciaPressSector = 0;
                scrollAccum = 0f;

                if (portraitFascia) {
                    int sec = hitFasciaSector(x, y);
                    if (sec == 5) {
                        selectPressed = true;
                        fasciaPressSector = 5;
                        wheelTracking = false;
                        keys("\n");
                        invalidate();
                        return true;
                    } else if (sec >= 1) {
                        fasciaPressSector = sec;
                        gestureOnFasciaWheel = true;
                        wheelTracking = true;
                        dynCx = wheelCx;
                        dynCy = wheelCy;
                        lastAngle = (float) Math.atan2(x - dynCx, dynCy - y);
                        hasAngle = true;
                        virtualPhaseDeg = (float) (lastAngle * 180.0 / Math.PI);
                        lastSentWheelPos = -1;
                        emitPhaseWheelPos();
                        invalidate();
                        return true;
                    }
                }

                // Compact / square screens (Titan 2 / Scroll-and-Click) or screen-area touch:
                // Start adaptive dynamic-center circular wheel gesture anywhere on screen.
                gestureOnFasciaWheel = false;
                wheelTracking = true;
                dynCx = x;
                dynCy = y;
                lastSentWheelPos = -1;
                updateOffsetCuePosition(x, y);
                cueAlpha = 1f;
                cueHideAt = SystemClock.uptimeMillis() + 2400;
                invalidate();
                return true;

            case MotionEvent.ACTION_MOVE:
                if (selectPressed) return true;
                if (!wheelTracking) return true;

                float stepPx = (float) Math.hypot(x - prevTouchX, y - prevTouchY);
                totalPathPx += stepPx;
                prevTouchX = x;
                prevTouchY = y;
                if (x < pathMinX) pathMinX = x;
                if (x > pathMaxX) pathMaxX = x;
                if (y < pathMinY) pathMinY = y;
                if (y > pathMaxY) pathMaxY = y;

                if (!gestureOnFasciaWheel) {
                    // Adaptive dynamic center handles small (Titan 2 keyboard thumb circles),
                    // medium, and large circles anywhere on the screen without phantom taps.
                    float spanX = pathMaxX - pathMinX;
                    float spanY = pathMaxY - pathMinY;
                    float span = Math.max(spanX, spanY);
                    if (span >= dp(10) || totalPathPx >= dp(14)) {
                        dragged = true;
                    }
                    if (span >= dp(10)) {
                        // Smoothly blend toward bounding-box center so small keyboard circles
                        // stay centered even when the user starts at the circle's perimeter.
                        float boxCx = (pathMinX + pathMaxX) * 0.5f;
                        float boxCy = (pathMinY + pathMaxY) * 0.5f;
                        dynCx = dynCx * 0.72f + boxCx * 0.28f;
                        dynCy = dynCy * 0.72f + boxCy * 0.28f;
                    }
                    updateOffsetCuePosition(x, y);
                    cueAlpha = 1f;
                    cueHideAt = SystemClock.uptimeMillis() + 2400;
                } else {
                    if (totalPathPx > dp(10)) {
                        dragged = true;
                        fasciaPressSector = 0; // circular drag overrides ring sector click
                    }
                }

                float dx = x - dynCx;
                float dy = y - dynCy;
                float dist = (float) Math.hypot(dx, dy);
                float deadZone = gestureOnFasciaWheel ? dp(10) : dp(5);
                if (dist >= deadZone) {
                    float a = (float) Math.atan2(dx, -dy); // 0 = top, +CW
                    if (!hasAngle) {
                        lastAngle = a;
                        hasAngle = true;
                        cueDotAngle = a;
                        if (lastSentWheelPos < 0) {
                            virtualPhaseDeg = (float) (a * 180.0 / Math.PI);
                            emitPhaseWheelPos();
                        }
                    } else {
                        float delta = norm(a - lastAngle);
                        lastAngle = a;
                        cueDotAngle = a;
                        float deltaDeg = delta * 180f / (float) Math.PI;
                        if (Math.abs(deltaDeg) > 0.4f) {
                            dragged = true;
                            virtualPhaseDeg += deltaDeg;
                            emitPhaseWheelPos();
                        }
                    }
                }
                invalidate();
                return true;

            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (selectPressed) {
                    selectPressed = false;
                    fasciaPressSector = 0;
                    key(0);
                    invalidate();
                    return true;
                }
                if (wheelTracking) {
                    long dt = SystemClock.uptimeMillis() - downAt;
                    boolean isUp = (e.getActionMasked() == MotionEvent.ACTION_UP);
                    if (lastSentWheelPos >= 0) {
                        MainActivity.nativeWheelLift();
                        lastSentWheelPos = -1;
                    }
                    wheelTracking = false;
                    scrollAccum = 0f;

                    if (isUp && !holdOn) {
                        if (gestureOnFasciaWheel && !dragged && fasciaPressSector >= 1 && fasciaPressSector <= 4) {
                            char[] map = { 0, 'M', 'F', 'P', 'B' };
                            button(map[fasciaPressSector]);
                        } else if (!gestureOnFasciaWheel && !dragged && totalPathPx < dp(12) && dt < 360) {
                            // Single tap anywhere -> center Select (no phantom taps after keyboard circles).
                            select();
                        }
                    }
                    fasciaPressSector = 0;
                    cueHideAt = SystemClock.uptimeMillis() + 2400;
                    invalidate();
                    return true;
                }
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
            if (holdOn) return true;
            float v = e.getAxisValue(MotionEvent.AXIS_VSCROLL);
            float h = e.getAxisValue(MotionEvent.AXIS_HSCROLL);
            if (v == 0f && h == 0f) {
                v = -e.getAxisValue(MotionEvent.AXIS_RELATIVE_Y);
                h = e.getAxisValue(MotionEvent.AXIS_RELATIVE_X);
            }
            float delta = Math.abs(v) >= Math.abs(h) ? -v : h;
            if (delta != 0f) {
                scrollAccum += delta;
                while (Math.abs(scrollAccum) >= 0.35f) {
                    key(scrollAccum > 0f ? 'e' : 'q');
                    scrollAccum -= scrollAccum > 0f ? 0.35f : -0.35f;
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
        if (holdOn && code != KeyEvent.KEYCODE_VOLUME_UP && code != KeyEvent.KEYCODE_VOLUME_DOWN
                && code != KeyEvent.KEYCODE_BACK) {
            return true;
        }
        boolean first = down && e.getRepeatCount() == 0;
        switch (code) {
            case KeyEvent.KEYCODE_W:
            case KeyEvent.KEYCODE_DPAD_UP:
                if (first) key('q');
                return true;
            case KeyEvent.KEYCODE_S:
            case KeyEvent.KEYCODE_DPAD_DOWN:
                if (first) key('e');
                return true;
            case KeyEvent.KEYCODE_A:
            case KeyEvent.KEYCODE_DPAD_LEFT:
                if (first) key('B');
                if (up) key('b');
                return true;
            case KeyEvent.KEYCODE_D:
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                if (first) key('F');
                if (up) key('f');
                return true;
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_DPAD_CENTER:
                if (first) key('\n');
                if (up) key(0);
                return true;
            case KeyEvent.KEYCODE_SPACE:
            case KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE:
            case KeyEvent.KEYCODE_HEADSETHOOK:
                if (first) key('P');
                if (up) key('p');
                return true;
            case KeyEvent.KEYCODE_DEL:
            case KeyEvent.KEYCODE_ESCAPE:
                if (first) key('M');
                if (up) key('m');
                return true;
            case KeyEvent.KEYCODE_VOLUME_UP:
                if (first) key('V');
                if (up) key('v');
                return true;
            case KeyEvent.KEYCODE_VOLUME_DOWN:
                if (first) key('N');
                if (up) key('n');
                return true;
            default:
                if (!isReservedSystemKey(code)) {
                    if (first) key('\n');
                    if (up) key(0);
                    return true;
                }
                return false;
        }
    }
}
