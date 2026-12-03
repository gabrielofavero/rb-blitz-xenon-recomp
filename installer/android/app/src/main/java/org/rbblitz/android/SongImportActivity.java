package org.rbblitz.android;

import static org.rbblitz.android.NativeSetup.setupText;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

public final class SongImportActivity extends Activity {
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    private static final int FILE = 200;
    private static final int FOLDER = 201;

    private final AtomicBoolean canceled = new AtomicBoolean();
    private TextView status;
    private Button chooseFile;
    private Button chooseFolder;
    private Button done;
    private boolean running;

    private native String publish(String work);
    private native String gameLocale();

    @SuppressWarnings("unused") // Called before native publication.
    private boolean isCanceled() { return canceled.get(); }

    private void cancelOrClose() {
        if (running) {
            canceled.set(true);
            done.setEnabled(false);
            status.setText(setupText("canceling"));
        } else {
            finish();
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        NativeSetup.setLocale(gameLocale());
        LinearLayout frame = new LinearLayout(this);
        frame.setOrientation(LinearLayout.VERTICAL);
        int padding = Math.round(24 * getResources().getDisplayMetrics().density);
        frame.setPadding(padding, padding, padding, padding);
        frame.setOnApplyWindowInsetsListener((view, insets) -> {
            var safe = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            frame.setPadding(padding + safe.left, padding + safe.top, padding + safe.right, padding + safe.bottom);
            return WindowInsets.CONSUMED;
        });
        status = new TextView(this);
        status.setText(setupText("import_songs"));
        status.setTextSize(20);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        frame.addView(status);
        chooseFile = button(frame, setupText("choose_song_file"), () -> pick(FILE));
        chooseFolder = button(frame, setupText("choose_song_folder"), () -> pick(FOLDER));
        done = button(frame, setupText("back_to_songs"), this::cancelOrClose);
        setContentView(frame);
    }

    private Button button(LinearLayout frame, String label, Runnable action) {
        Button result = new Button(this);
        result.setText(label);
        result.setOnClickListener(view -> action.run());
        frame.addView(result);
        return result;
    }

    private void pick(int request) {
        Intent intent = new Intent(request == FILE ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        if (request == FILE) {
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
        }
        try {
            startActivityForResult(intent, request);
        } catch (android.content.ActivityNotFoundException exception) {
            status.setText(setupText("no_android_picker"));
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (running || (request != FILE && request != FOLDER) || result != RESULT_OK ||
                data == null || data.getData() == null) return;
        Uri selected = data.getData();
        running = true;
        canceled.set(false);
        chooseFile.setEnabled(false);
        chooseFolder.setEnabled(false);
        done.setText(setupText("cancel"));
        status.setText(setupText("copying_songs"));
        WORKER.execute(() -> {
            String message;
            try {
                Path work = getFilesDir().toPath().resolve(".song-import-work");
                SetupFiles.removeTree(work);
                Path content = Files.createDirectories(work.resolve("content"));
                try {
                    SetupFiles.stageSong(getContentResolver(), selected, content, request == FOLDER, canceled::get);
                    SetupFiles.checkCanceled(canceled::get);
                    // The native validator publishes the whole completed source as one directory.
                    String failure = publish(work.toString());
                    message = failure == null ? setupText("songs_imported") : failure;
                } finally {
                    SetupFiles.removeTree(work);
                }
            } catch (Exception | LinkageError error) {
                message = error.getMessage() == null ? setupText("song_import_failed") : error.getMessage();
            }
            String resultMessage = message;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                running = false;
                status.setText(resultMessage);
                chooseFile.setEnabled(true);
                chooseFolder.setEnabled(true);
                done.setEnabled(true);
                done.setText(setupText("back_to_songs"));
            });
        });
    }

    @Override
    public void onBackPressed() {
        cancelOrClose();
    }

    @Override
    protected void onDestroy() {
        canceled.set(true);
        super.onDestroy();
    }
}
