package org.rbblitz.android;

import static org.rbblitz.android.NativeSetup.setupText;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

import javax.net.ssl.HttpsURLConnection;

public final class SetupActivity extends Activity {
    private static final int PICK_RETAIL = 100;
    private static final int PICK_RETAIL_FOLDER = 101;
    private static final int PICK_ULTIMATE = 102;
    private static final int PICK_ULTIMATE_FOLDER = 103;
    private static final int EXPORT_SAVE = 104;
    private static final int IMPORT_SAVE = 105;
    private static final int EXPORT_DIAGNOSTICS = 106;
    private static final String ASSET_MODE_KEY = "org.rbblitz.android.ASSET_MODE";
    private static final String MANAGE_DATA = "org.rbblitz.android.MANAGE_DATA";
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    private static boolean transferringData;

    private Path files;
    private Path game;
    private LinearLayout actions;
    private TextView status;
    private ProgressBar progress;
    private ImportJob current;
    private boolean resumed;
    private boolean baseReady;
    private boolean manageData;
    private String readyVersion;
    private Selection pending;

    private record Selection(int request, Uri uri) {}

    @Override
    protected void onCreate(Bundle savedState) {
        super.onCreate(savedState);
        NativeSetup.setLocale(getResources().getConfiguration().getLocales().get(0).toLanguageTag());
        files = getFilesDir().toPath();
        game = files.resolve("game");

        ScrollView scroll = new ScrollView(this);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        int padding = Math.round(24 * getResources().getDisplayMetrics().density);
        content.setPadding(padding, padding, padding, padding);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            var safe = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            content.setPadding(padding + safe.left, padding + safe.top,
                               padding + safe.right, padding + safe.bottom);
            return WindowInsets.CONSUMED;
        });
        scroll.addView(content);

        TextView title = new TextView(this);
        title.setText("Rock Band Blitz");
        title.setTextSize(24);
        content.addView(title);
        status = new TextView(this);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        content.addView(status);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(100);
        content.addView(progress);
        actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.VERTICAL);
        content.addView(actions);
        setContentView(scroll);
        manageData = MANAGE_DATA.equals(getIntent().getAction());
        if (manageData) showDataActions("");
        else {
            addDataShortcut();
            openSetup();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        startReadyGame();
    }

    @Override
    protected void onPause() {
        resumed = false;
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        if (current != null) current.cancel();
        super.onDestroy();
    }

    private void addAction(String label, Runnable action) {
        Button button = new Button(this);
        button.setText(label);
        button.setOnClickListener(view -> action.run());
        actions.addView(button);
    }

    private void showChoices(String message) {
        actions.removeAllViews();
        progress.setVisibility(View.GONE);
        status.setText(message);
        if (baseReady) {
            addAction(setupText("skip_ultimate"), () -> prepare(NativeSetup.SKIP_ULTIMATE, null, false));
            addAction(setupText("choose_ultimate_zip"), () -> pick(PICK_ULTIMATE, false));
            addAction(setupText("choose_ultimate_folder"), () -> pick(PICK_ULTIMATE_FOLDER, true));
            addAction(setupText("download_ultimate"), () -> prepare(NativeSetup.DOWNLOAD_ULTIMATE, null, false));
        } else {
            addAction(setupText("choose_game_file"), () -> pick(PICK_RETAIL, false));
            addAction(setupText("choose_game_folder"), () -> pick(PICK_RETAIL_FOLDER, true));
        }
    }

    private void showBlocked(String message) {
        actions.removeAllViews();
        progress.setVisibility(View.GONE);
        status.setText(message);
        addAction(setupText("retry"), this::openSetup);
    }

    private void addDataShortcut() {
        ShortcutManager shortcuts = getSystemService(ShortcutManager.class);
        if (shortcuts == null || shortcuts.getDynamicShortcuts().stream()
                .anyMatch(entry -> entry.getId().equals("rb-blitz-local-data"))) return;
        var shortcut = new ShortcutInfo.Builder(this, "rb-blitz-local-data")
            .setShortLabel(setupText("manage_data"))
            .setIntent(new Intent(this, SetupActivity.class).setAction(MANAGE_DATA)).build();
        shortcuts.addDynamicShortcuts(List.of(shortcut));
    }

    private void showDataActions(String message) {
        actions.removeAllViews();
        progress.setVisibility(View.GONE);
        if (BlitzActivity.running || transferringData) {
            status.setText(setupText("close_before_managing"));
        } else {
            status.setText(SetupFiles.isBlank(message) ? setupText("manage_data") : message);
            addAction(setupText("export_saves"), () -> pickTransfer(EXPORT_SAVE));
            addAction(setupText("restore_saves"), () -> new AlertDialog.Builder(this)
                .setMessage(setupText("confirm_restore"))
                .setNegativeButton(setupText("cancel"), null)
                .setPositiveButton(setupText("choose_backup"), (dialog, button) -> pickTransfer(IMPORT_SAVE))
                .show());
            addAction(setupText("export_diagnostics"), () -> pickTransfer(EXPORT_DIAGNOSTICS));
        }
        addAction(setupText("close"), this::finish);
    }

    private void pickTransfer(int request) {
        boolean input = request == IMPORT_SAVE;
        Intent intent = new Intent(input ? Intent.ACTION_OPEN_DOCUMENT : Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.addFlags(input ? Intent.FLAG_GRANT_READ_URI_PERMISSION : Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        intent.setType(input ? "*/*" : "application/zip");
        if (!input) intent.putExtra(Intent.EXTRA_TITLE, request == EXPORT_SAVE
            ? "RockBandBlitz-backup.zip" : "RockBandBlitz-diagnostics.zip");
        try {
            startActivityForResult(intent, request);
        } catch (android.content.ActivityNotFoundException exception) {
            showDataActions(setupText("no_android_picker"));
        }
    }

    private void transferData(int request, Uri selected) {
        if (BlitzActivity.running || transferringData) {
            showDataActions("");
            return;
        }
        transferringData = true;
        actions.removeAllViews();
        progress.setVisibility(View.VISIBLE);
        progress.setIndeterminate(true);
        status.setText(request == IMPORT_SAVE ? setupText("restoring_backup") : setupText("writing_export"));
        WORKER.execute(() -> {
            String status;
            try {
                if (request == IMPORT_SAVE) {
                    LocalData.restore(getContentResolver(), selected, files);
                    status = setupText("backup_restored");
                } else {
                    LocalData.export(getContentResolver(), selected, files.resolve("user"),
                                     request == EXPORT_DIAGNOSTICS);
                    status = setupText("export_saved");
                }
            } catch (Exception | LinkageError error) {
                status = error.getMessage() == null ? setupText("transfer_failed") : error.getMessage();
            }
            String message = status;
            runOnUiThread(() -> {
                transferringData = false;
                if (!isFinishing() && !isDestroyed()) showDataActions(message);
            });
        });
    }

    private void openSetup() {
        runJob(setupText("checking_setup"), false, job -> {
            SetupFiles.removeTree(files.resolve(".import-work"));
            Files.createDirectories(files.resolve("user/DLCs"));
            LocalData.recover(files);
            var app = getPackageManager().getApplicationInfo(getPackageName(), PackageManager.GET_META_DATA);
            boolean bundled = "bundled".equals(app.metaData.getString(ASSET_MODE_KEY));
            String revision = Long.toString(getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime);
            SetupFiles.prepareAssets(getAssets(), "runtime", files.resolve("resources"), revision, job::isCanceled);
            if (bundled) SetupFiles.prepareAssets(getAssets(), "game", game, revision, job::isCanceled);
            String[] result = NativeSetup.open(game.toString());
            if (bundled) {
                if (result[0].equals("empty")) throw new IOException(result[2]);
                return new String[]{"ready", "retail", "", ""};
            }
            return result;
        });
    }

    private void pick(int request, boolean folder) {
        Intent intent = new Intent(folder ? Intent.ACTION_OPEN_DOCUMENT_TREE : Intent.ACTION_OPEN_DOCUMENT);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        if (!folder) {
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
        }
        try {
            startActivityForResult(intent, request);
        } catch (android.content.ActivityNotFoundException exception) {
            showChoices(setupText("no_android_picker"));
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (manageData) {
            if (request >= EXPORT_SAVE && request <= EXPORT_DIAGNOSTICS && result == RESULT_OK &&
                    data != null && data.getData() != null) transferData(request, data.getData());
            return;
        }
        if (request < PICK_RETAIL || request > PICK_ULTIMATE_FOLDER || result != RESULT_OK ||
                data == null || data.getData() == null) return;
        Selection selection = new Selection(request, data.getData());
        if (current != null) pending = selection;
        else importSelection(selection);
    }

    private void importSelection(Selection selection) {
        boolean retail = selection.request == PICK_RETAIL || selection.request == PICK_RETAIL_FOLDER;
        boolean folder = selection.request == PICK_RETAIL_FOLDER || selection.request == PICK_ULTIMATE_FOLDER;
        prepare(retail ? NativeSetup.RETAIL : NativeSetup.LOCAL_ULTIMATE, selection.uri, folder);
    }

    private void prepare(int operation, Uri uri, boolean folder) {
        runJob(uri == null ? setupText("preparing_game") : setupText("copying_selection"), true, job -> {
            if (uri == null) return NativeSetup.prepare(game.toString(), null, operation, job);
            Path staging = files.resolve(".import-work");
            Files.createDirectory(staging);
            try {
                Path source = SetupFiles.stageSelection(getContentResolver(), uri, staging, folder,
                                                        operation == NativeSetup.RETAIL, job::isCanceled);
                return NativeSetup.prepare(game.toString(), source.toString(), operation, job);
            } finally {
                SetupFiles.removeTree(staging);
            }
        });
    }

    private void startReadyGame() {
        if (readyVersion == null || !resumed || isFinishing() || transferringData) return;
        Intent launch = new Intent(this, BlitzActivity.class);
        launch.putExtra(BlitzActivity.INITIAL_VERSION, readyVersion);
        startActivity(launch);
        finish();
    }

    private void accept(String[] result) {
        if (result == null || result.length != 4) {
            showBlocked(setupText("cannot_read_setup"));
            return;
        }
        baseReady = !result[0].equals("empty");
        if (result[0].equals("ready")) {
            if (!SetupFiles.isBlank(result[3])) {
                new AlertDialog.Builder(this).setMessage(result[3])
                    .setPositiveButton(setupText("continue"), (dialog, button) -> {
                        readyVersion = result[1];
                        startReadyGame();
                    }).setCancelable(false).show();
            } else {
                readyVersion = result[1];
                startReadyGame();
            }
            return;
        }
        String guide = baseReady ? setupText("choose_version") : setupText("choose_retail");
        if (SetupFiles.isBlank(result[2])) showChoices(guide);
        else showChoices(guide + '\n' + result[2]);
        if (pending != null) {
            Selection selection = pending;
            pending = null;
            importSelection(selection);
        }
    }

    private interface Work {
        String[] run(ImportJob job) throws Exception;
    }

    private void runJob(String message, boolean cancelable, Work work) {
        if (current != null) return;
        ImportJob job = new ImportJob();
        current = job;
        status.setText(message);
        progress.setVisibility(View.VISIBLE);
        progress.setIndeterminate(true);
        actions.removeAllViews();
        if (cancelable) addAction(setupText("cancel"), () -> {
            job.cancel();
            actions.removeAllViews();
            status.setText(setupText("canceling"));
        });
        WORKER.execute(() -> {
            try {
                String[] result = work.run(job);
                complete(job, () -> accept(result));
            } catch (Exception | LinkageError exception) {
                String detail = exception.getMessage();
                String failure = detail == null || SetupFiles.isBlank(detail)
                    ? setupText("setup_failed") : detail;
                complete(job, () -> {
                    if (cancelable) showChoices(failure);
                    else showBlocked(failure);
                });
            }
        });
    }

    private void complete(ImportJob job, Runnable completed) {
        runOnUiThread(() -> {
            if (current != job || isDestroyed() || isFinishing()) return;
            current = null;
            completed.run();
        });
    }

    final class ImportJob {
        private final AtomicBoolean canceled = new AtomicBoolean();

        void cancel() { canceled.set(true); }

        boolean isCanceled() { return canceled.get(); }

        @SuppressWarnings("unused")
        void onProgress(int percent, String detail) {
            runOnUiThread(() -> {
                if (current != this || isFinishing() || isDestroyed() || isCanceled()) return;
                progress.setIndeterminate(false);
                progress.setProgress(percent);
                status.setText(detail);
            });
        }

        @SuppressWarnings("unused")
        String download(String url, long expectedBytes, String output) {
            HttpsURLConnection connection = null;
            try {
                SetupFiles.checkCanceled(this::isCanceled);
                onProgress(0, setupText("downloading_ultimate"));
                connection = HttpsTransfers.open(url, "RockBandBlitz-Android");
                long length = connection.getContentLengthLong();
                if (length >= 0 && length != expectedBytes) return setupText("ultimate_size_mismatch");
                try (InputStream input = connection.getInputStream();
                     OutputStream file = Files.newOutputStream(Paths.get(output))) {
                    if (SetupFiles.copy(input, file, expectedBytes, this::isCanceled) != expectedBytes) {
                        return setupText("ultimate_incomplete");
                    }
                }
                return null;
            } catch (IOException exception) {
                return exception.getMessage() == null ? setupText("ultimate_download_failed") : exception.getMessage();
            } finally {
                if (connection != null) connection.disconnect();
            }
        }
    }
}
