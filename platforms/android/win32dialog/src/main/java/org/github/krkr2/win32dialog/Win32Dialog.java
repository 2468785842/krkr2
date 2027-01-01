package org.github.krkr2.win32dialog;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Bitmap;
import android.graphics.drawable.GradientDrawable;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.Log;
import android.util.SparseArray;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.ListView;
import android.widget.RadioButton;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.LinkedBlockingQueue;

/**
 * One native dialog per engine session. Calls from the engine are posted in
 * order. Only the UI thread touches views and only the engine reads events.
 */
public final class Win32Dialog {
    public static final class Host {
        private final Activity activity;
        private final Set<Win32Dialog> sessions = new HashSet<>();
        private boolean resumed;

        public Host(Activity activity) {
            this.activity = activity;
        }

        public synchronized void resume() {
            resumed = true;
        }

        public synchronized void pause() {
            resumed = false;
            // Also wake sessions whose UI creation is still pending. SDL may
            // wait for its engine thread in the Activity's lifecycle callbacks.
            for (Win32Dialog session : new ArrayList<>(sessions)) session.close();
        }

        public synchronized Win32Dialog create(String title, int width, int height, int pointSize) {
            Win32Dialog session = new Win32Dialog(this);
            if (resumed) {
                sessions.add(session);
                session.post(() -> session.createViews(title, width, height, pointSize));
            } else {
                session.close();
            }
            return session;
        }
    }

    public static final class Event {
        public final int id, value;
        public final String text;
        public final boolean cancelled;

        Event(int id, int value, String text, boolean cancelled) {
            this.id = id;
            this.value = value;
            this.text = text;
            this.cancelled = cancelled;
        }
    }

    private final Host host;
    private final Activity activity;
    private final LinkedBlockingQueue<Event> events = new LinkedBlockingQueue<>();
    private volatile boolean closed;

    // UI thread only. Resource IDs such as IDC_STATIC can repeat, so don't
    // use them as Android View IDs or discard duplicate labels.
    private AlertDialog dialog;
    private FrameLayout content;
    private final SparseArray<View> views = new SparseArray<>();
    private float scale, fontPixels;
    private boolean changing;
    private Button defaultButton;
    private View focus;

    private Win32Dialog(Host host) {
        this.host = host;
        activity = host.activity;
    }

    private void post(Runnable action) {
        activity.runOnUiThread(() -> {
            if (closed) return;
            try {
                if (activity.isFinishing() || activity.isDestroyed()) close();
                else action.run();
            } catch (RuntimeException error) {
                Log.e("KrKr2", "Cannot update win32dialog", error);
                close();
            }
        });
    }

    public void close() {
        boolean wasActive;
        synchronized (host) {
            if (closed) return;
            closed = true;
            wasActive = host.sessions.remove(this);
            events.clear();
            events.offer(new Event(0, 0, null, true));
        }
        if (wasActive) activity.runOnUiThread(() -> {
            if (dialog != null) {
                dialog.setOnDismissListener(null);
                dialog.dismiss();
                dialog = null;
            }
            views.clear();
            content = null;
            focus = defaultButton = null;
        });
    }

    private void emit(int id, int value, String text) {
        if (!changing && !closed) events.offer(new Event(id, value, text, false));
    }

    public Event nextEvent(boolean wait) {
        try {
            return wait ? events.take() : events.poll();
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
            close();
            return new Event(0, 0, null, true);
        }
    }

    private int px(int logical) {
        return Math.round(logical * scale);
    }

    private void createViews(String title, int width, int height, int pointSize) {
        float density = activity.getResources().getDisplayMetrics().density;
        scale = density * 1.25f;
        fontPixels = Math.max(12, Math.min(24, pointSize * 4 / 3)) * scale;
        content = new FrameLayout(activity);
        HorizontalScrollView horizontal = new HorizontalScrollView(activity);
        horizontal.addView(content, Math.max(1, px(width)), Math.max(1, px(height)));
        ScrollView vertical = new ScrollView(activity);
        vertical.addView(horizontal);
        dialog = new AlertDialog.Builder(activity).setTitle(title).setView(vertical).create();
        dialog.setCanceledOnTouchOutside(false);
        dialog.setOnDismissListener(ignored -> close());
    }

    private void fitWindow() {
        Window window = dialog.getWindow();
        int available = activity.getWindow().getDecorView().getWidth();
        if (window != null && available > 0) {
            int width = Math.max(px(220), content.getLayoutParams().width + px(36));
            window.setLayout(Math.min(width, available), ViewGroup.LayoutParams.WRAP_CONTENT);
        }
    }

    public void show(boolean visible, boolean modeless) {
        post(() -> {
            if (!visible) {
                dialog.hide();
                return;
            }
            Window window = dialog.getWindow();
            if (modeless && window != null) {
                window.addFlags(WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL);
                window.clearFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            }
            dialog.show();
            fitWindow();
            if (focus != null) focus.requestFocus();
        });
    }

    public void resize(int width, int height) {
        post(() -> {
            ViewGroup.LayoutParams params = content.getLayoutParams();
            params.width = Math.max(1, px(width));
            params.height = Math.max(1, px(height));
            content.setLayoutParams(params);
            if (dialog.isShowing()) fitWindow();
        });
    }

    private FrameLayout.LayoutParams bounds(int x, int y, int width, int height) {
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                Math.max(1, px(width)), Math.max(1, px(height)), Gravity.LEFT | Gravity.TOP);
        params.leftMargin = px(x);
        params.topMargin = px(y);
        return params;
    }

    public void add(int id, String type, int style, String text, int x, int y, int width, int height) {
        post(() -> {
            View view = switch (type) {
                case "button" -> new Button(activity);
                case "radio" -> new RadioButton(activity);
                case "check" -> new CheckBox(activity);
                case "edit" -> new EditText(activity);
                case "bitmap" -> new ImageView(activity);
                case "combo" -> new Spinner(activity);
                case "list" -> new ListView(activity);
                case "slider" -> new SeekBar(activity);
                default -> new TextView(activity);
            };
            if (view instanceof TextView label) {
                label.setMinWidth(0);
                label.setMinHeight(0);
                label.setTextSize(TypedValue.COMPLEX_UNIT_PX, fontPixels);
                label.setIncludeFontPadding(false);
                label.setPadding(px(2), 0, px(2), 0);
                label.setAllCaps(false);
                label.setText(text);
                if (view instanceof EditText edit) {
                    configureEdit(id, edit, style);
                } else if (view instanceof Button button) {
                    if (type.equals("button") && (style & 15) == 1) defaultButton = button;
                    button.setAutoSizeTextTypeUniformWithConfiguration(
                            Math.round(fontPixels * 0.65f), Math.round(fontPixels), 1, TypedValue.COMPLEX_UNIT_PX);
                    button.setOnClickListener(v -> emit(id,
                            v instanceof CompoundButton cb && cb.isChecked() ? 1 : 0, null));
                } else if (type.equals("group")) {
                    GradientDrawable border = new GradientDrawable();
                    border.setStroke(Math.max(1, px(1)), (label.getCurrentTextColor() & 0xFFFFFF) | 0x40000000);
                    border.setCornerRadius(px(3));
                    label.setBackground(border);
                    label.setGravity(Gravity.TOP | Gravity.START);
                } else {
                    label.setGravity(Gravity.CENTER_VERTICAL | switch (style & 31) {
                        case 1 -> Gravity.CENTER_HORIZONTAL;
                        case 2 -> Gravity.END;
                        default -> Gravity.START;
                    });
                }
            } else if (view instanceof ListView list) {
                list.setChoiceMode(ListView.CHOICE_MODE_SINGLE);
                list.setOnItemClickListener((parent, item, at, row) -> emit(id, at, null));
            } else if (view instanceof SeekBar slider) {
                slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                    public void onProgressChanged(SeekBar bar, int value, boolean user) {
                        if (user) emit(id, value, null);
                    }
                    public void onStartTrackingTouch(SeekBar bar) {}
                    public void onStopTrackingTouch(SeekBar bar) {}
                });
            }
            view.setEnabled((style & 0x08000000) == 0); // WS_DISABLED
            // Templates without WS_CHILD use the default visible style.
            if ((style & 0x50000000) == 0x40000000) view.setVisibility(View.INVISIBLE);
            views.put(id, view);
            content.addView(view, type.equals("group") ? 0 : -1, bounds(x, y, width, height));
        });
    }

    private void configureEdit(int id, EditText edit, int style) {
        boolean multiline = (style & 4) != 0; // ES_MULTILINE
        edit.setSingleLine(!multiline);
        if ((style & 0x2000) != 0) edit.setInputType(InputType.TYPE_CLASS_NUMBER);
        if ((style & 32) != 0) {
            edit.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        }
        if ((style & 0x800) != 0) { // ES_READONLY
            edit.setKeyListener(null);
            edit.setTextIsSelectable(true);
        }
        edit.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {}
            public void afterTextChanged(Editable s) {
                if (!changing) emit(id, 0, s.toString());
            }
        });
        if (!multiline) edit.setOnEditorActionListener((view, action, event) ->
                defaultButton != null && defaultButton.isEnabled() && defaultButton.performClick());
    }

    public void setText(int id, String text) {
        post(() -> {
            if (views.get(id) instanceof TextView label) {
                changing = true;
                try {
                    label.setText(text);
                } finally {
                    changing = false;
                }
            }
        });
    }

    public void setEnabled(int id, boolean enabled) {
        post(() -> views.get(id).setEnabled(enabled));
    }

    public void setVisible(int id, boolean visible) {
        post(() -> views.get(id).setVisibility(visible ? View.VISIBLE : View.INVISIBLE));
    }

    public void focus(int id) {
        post(() -> {
            focus = views.get(id);
            if (focus != null) focus.requestFocus();
        });
    }

    public void move(int id, int x, int y, int width, int height) {
        post(() -> views.get(id).setLayoutParams(bounds(x, y, width, height)));
    }

    public void setChecked(int id, boolean checked) {
        post(() -> {
            if (views.get(id) instanceof CompoundButton button) button.setChecked(checked);
        });
    }

    public void limit(int id, int length) {
        post(() -> {
            if (views.get(id) instanceof EditText edit) {
                edit.setFilters(length > 0 ? new InputFilter[]{new InputFilter.LengthFilter(length)}
                        : new InputFilter[0]);
            }
        });
    }

    public void select(int id, int start, int end) {
        post(() -> {
            if (views.get(id) instanceof EditText edit) {
                int last = end < 0 ? edit.length() : Math.min(end, edit.length());
                edit.setSelection(start < 0 ? last : Math.min(start, edit.length()), last);
            }
        });
    }

    public void setList(int id, String[] items, int selection) {
        post(() -> {
            if (views.get(id) instanceof Spinner combo) {
                combo.setOnItemSelectedListener(null);
                ArrayAdapter<String> adapter = new ArrayAdapter<>(activity,
                        android.R.layout.simple_spinner_item, items);
                adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
                combo.setAdapter(adapter);
                combo.setSelection(selection);
                combo.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
                    int last = selection;
                    public void onItemSelected(AdapterView<?> parent, View v, int at, long row) {
                        if (at != last) emit(id, at, null);
                        last = at;
                    }
                    public void onNothingSelected(AdapterView<?> parent) {}
                });
            } else if (views.get(id) instanceof ListView list) {
                list.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_list_item_single_choice, items));
                if (selection >= 0) list.setItemChecked(selection, true);
            }
        });
    }

    public void setRange(int id, int min, int max, int pos) {
        post(() -> {
            if (views.get(id) instanceof SeekBar slider) {
                slider.setMax(max);
                slider.setMin(min);
                slider.setProgress(pos);
            }
        });
    }

    static int[] toArgb(byte[] rgba, int width, int height) {
        if (width <= 0 || height <= 0 || (long) width * height > Integer.MAX_VALUE / 4
                || width * height * 4 != rgba.length) {
            throw new IllegalArgumentException("Invalid RGBA bitmap");
        }
        int[] pixels = new int[width * height];
        for (int i = 0, p = 0; i < pixels.length; i++, p += 4) {
            pixels[i] = (rgba[p + 3] << 24) | ((rgba[p] & 255) << 16)
                    | ((rgba[p + 1] & 255) << 8) | (rgba[p + 2] & 255);
        }
        return pixels;
    }

    public void setBitmap(int id, int width, int height, byte[] rgba) {
        // createBitmap(int[]) takes straight ARGB values, independent of CPU
        // byte order. Do the conversion off the UI thread.
        Bitmap bitmap = Bitmap.createBitmap(toArgb(rgba, width, height),
                width, height, Bitmap.Config.ARGB_8888);
        post(() -> {
            View old = views.get(id);
            ImageView image;
            if (old instanceof ImageView existing) {
                image = existing;
            } else {
                image = new ImageView(activity);
                image.setEnabled(old.isEnabled());
                image.setVisibility(old.getVisibility());
                int at = content.indexOfChild(old);
                content.removeView(old);
                content.addView(image, at, old.getLayoutParams());
                views.put(id, image);
            }
            image.setScaleType(ImageView.ScaleType.FIT_CENTER);
            image.setImageBitmap(bitmap);
        });
    }
}
