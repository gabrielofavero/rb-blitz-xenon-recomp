package org.rbblitz.android;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

/** The setup and recovery menus share the same frame and action styles. */
final class StartupPanel {
    private static final int FRAME = 0xffffb3a6;
    private static final int PANEL = 0xfa060405;
    private static final int BUTTON = 0xff2e1f29;
    private static final int FOCUSED = 0xff522e40;
    private static final int PRESSED = 0xff3d2433;
    private static final int DISABLED = 0xff20181d;

    final View root;
    final TextView heading;
    final TextView message;
    final TextView detail;
    final ProgressBar progress;

    private final Activity activity;
    private final float density;
    private final ScrollView scroll;
    private final LinearLayout actions;

    StartupPanel(Activity activity) {
        this.activity = activity;
        density = activity.getResources().getDisplayMetrics().density;
        scroll = new ScrollView(activity);
        root = scroll;
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(Color.BLACK);
        scroll.setClipToPadding(true);
        int margin = dp(16);
        scroll.setPadding(margin, margin, margin, margin);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            var safe = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            view.setPadding(margin + safe.left, margin + safe.top,
                            margin + safe.right, margin + safe.bottom);
            return WindowInsets.CONSUMED;
        });

        FrameLayout viewport = new FrameLayout(activity);
        scroll.addView(viewport, new FrameLayout.LayoutParams(-1, -2));
        LinearLayout panel = new LinearLayout(activity) {
            @Override
            protected void onMeasure(int width, int height) {
                super.onMeasure(MeasureSpec.makeMeasureSpec(
                    Math.min(MeasureSpec.getSize(width), dp(500)), MeasureSpec.EXACTLY), height);
            }
        };
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(new Frame());
        panel.setPadding(dp(22), dp(22), dp(22), dp(22));
        viewport.addView(panel, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));

        heading = addText(panel, 25, Color.WHITE, 0);
        heading.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        heading.setAccessibilityHeading(true);
        message = addText(panel, 17, Color.WHITE, 12);
        message.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        detail = addText(panel, 15, 0xfff0ebea, 10);
        detail.setVisibility(View.GONE);
        progress = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(100);
        progress.setProgressTintList(ColorStateList.valueOf(FRAME));
        progress.setIndeterminateTintList(ColorStateList.valueOf(FRAME));
        progress.setProgressBackgroundTintList(ColorStateList.valueOf(0xff3d2433));
        var progressParams = new LinearLayout.LayoutParams(-1, dp(14));
        progressParams.topMargin = dp(12);
        panel.addView(progress, progressParams);
        progress.setVisibility(View.GONE);

        actions = new LinearLayout(activity);
        actions.setOrientation(LinearLayout.VERTICAL);
        panel.addView(actions, new LinearLayout.LayoutParams(-1, -2));
    }

    private TextView addText(LinearLayout parent, int size, int color, int spacing) {
        TextView view = new TextView(activity);
        view.setTextSize(size);
        view.setTextColor(color);
        var params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(spacing);
        parent.addView(view, params);
        return view;
    }

    void clearActions() {
        actions.removeAllViews();
        scroll.scrollTo(0, 0);
    }

    Button addAction(String label, Runnable action) {
        var button = new Button(activity);
        button.setText(label);
        button.setTextSize(17);
        button.setAllCaps(false);
        button.setSingleLine(false);
        button.setMinHeight(dp(48));
        button.setPadding(dp(12), dp(10), dp(12), dp(10));
        int[][] states = {
            {-android.R.attr.state_enabled}, {android.R.attr.state_pressed},
            {android.R.attr.state_focused}, {android.R.attr.state_hovered}, {}
        };
        button.setTextColor(new ColorStateList(states,
            new int[]{0xffada2a8, Color.WHITE, Color.WHITE, Color.WHITE, Color.WHITE}));
        GradientDrawable surface = new GradientDrawable();
        surface.setCornerRadius(dp(5));
        surface.setColor(new ColorStateList(states, new int[]{DISABLED, PRESSED, FOCUSED, FOCUSED, BUTTON}));
        button.setBackgroundTintList(null);
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x28ffffff), surface, null));
        button.setOnClickListener(view -> action.run());
        var params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(actions.getChildCount() == 0 ? 12 : 8);
        actions.addView(button, params);
        return button;
    }

    private int dp(float pixels) {
        return Math.round(pixels * density);
    }

    private final class Frame extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

        @Override
        public void draw(Canvas canvas) {
            var bounds = getBounds();
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(PANEL);
            canvas.drawRoundRect(bounds.left, bounds.top, bounds.right, bounds.bottom,
                                 dp(10), dp(10), paint);
            paint.setStyle(Paint.Style.STROKE);
            for (int rail = 0; rail < 3; ++rail) {
                float inset = density * (2 + rail * 3);
                float radius = density * (8 - rail * 2);
                if (bounds.width() <= 2 * inset || bounds.height() <= 2 * inset) break;
                paint.setStrokeWidth(density * 3);
                paint.setColor(0x40ff1520);
                canvas.drawRoundRect(bounds.left + inset, bounds.top + inset,
                                     bounds.right - inset, bounds.bottom - inset, radius, radius, paint);
                paint.setStrokeWidth(density * 0.75f);
                paint.setColor(FRAME);
                canvas.drawRoundRect(bounds.left + inset, bounds.top + inset,
                                     bounds.right - inset, bounds.bottom - inset, radius, radius, paint);
            }
        }

        @Override public void setAlpha(int alpha) {}
        @Override public void setColorFilter(ColorFilter filter) {}
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
}
