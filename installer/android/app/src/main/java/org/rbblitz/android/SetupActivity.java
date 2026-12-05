package org.rbblitz.android;

import static org.rbblitz.android.NativeSetup.setupText;
import static org.rbblitz.android.NativeSetup.text;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.View;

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
import java.util.function.BiConsumer;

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
    private static final long START_DELAY_MS = 8_000;
    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    private static boolean transferringData;

    private Path files;
    private Path game;
    private Path importWork;
    private StartupPanel panel;
    private Runnable backAction;
    private ImportJob current;
    private boolean resumed;
    private boolean baseReady;
    private boolean completedSetup;
    private boolean manageData;
    private boolean launchRequested;
    private String readyVersion;
    private Selection pending;
    private StagedRetail retailSource;

    private record Selection(int request, Uri uri) {
        boolean ultimate() { return request == PICK_ULTIMATE || request == PICK_ULTIMATE_FOLDER; }
        boolean folder() { return request == PICK_RETAIL_FOLDER || request == PICK_ULTIMATE_FOLDER; }
    }

    private record StagedRetail(Path workspace, Path source) {}

    @Override
    protected void onCreate(Bundle savedState) {
        super.onCreate(savedState);
        NativeSetup.setLocale(getResources().getConfiguration().getLocales().get(0).toLanguageTag());
        files = getFilesDir().toPath();
        game = files.resolve("game");
        importWork = files.resolve(".import-work");
        manageData = MANAGE_DATA.equals(getIntent().getAction());
        panel = new StartupPanel(this);
        setContentView(panel.root);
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
        releaseRetailSource();
        super.onDestroy();
    }

    @SuppressWarnings("deprecation")
    @Override
    public void onBackPressed() {
        if (backAction != null) backAction.run();
        else super.onBackPressed();
    }

    private void addAction(String label, Runnable action) {
        panel.addAction(label, action);
    }

    private void showPage(String message, String detail) {
        backAction = null;
        panel.clearActions();
        panel.progress.setVisibility(View.GONE);
        panel.heading.setText(manageData ? setupText("manage_data") : text("recomp.xbox.setup.title"));
        panel.message.setText(message);
        panel.message.setVisibility(SetupFiles.isBlank(message) ? View.GONE : View.VISIBLE);
        panel.detail.setText(detail);
        panel.detail.setVisibility(SetupFiles.isBlank(detail) ? View.GONE : View.VISIBLE);
    }

    private void releaseRetailSource() {
        if (retailSource == null) return;
        Path workspace = retailSource.workspace;
        retailSource = null;
        WORKER.execute(() -> removeSelection(workspace));
    }

    private static void removeSelection(Path workspace) {
        try {
            SetupFiles.removeTree(workspace);
        } catch (IOException error) {
            Log.w("BlitzSetup", "Could not clean up the temporary selection", error);
        }
    }

    private void showSources() { showSources(""); }

    private void showSources(String detail) {
        releaseRetailSource();
        showPage(setupText("choose_retail"), baseReady ? setupText("base_preserved") : detail);
        if (baseReady) addAction(setupText("continue"), this::showOffer);
        addAction(setupText("choose_game_file"), () -> pick(PICK_RETAIL, false));
        addAction(setupText("choose_game_folder"), () -> pick(PICK_RETAIL_FOLDER, true));
    }

    private void addBack(Runnable action) {
        backAction = action;
        addAction(setupText("back"), action);
    }

    private void skipUltimate() { install(NativeSetup.SKIP_ULTIMATE, null); }

    private void showOffer() {
        showPage(setupText("offer_ultimate_mobile"), "");
        addAction(setupText("download_ultimate"), () -> install(NativeSetup.DOWNLOAD_ULTIMATE, null));
        addAction(setupText("skip_ultimate"), this::skipUltimate);
        addAction(setupText("install_ultimate_manually"), this::showManual);
        addBack(this::showSources);
    }

    private void showManual() {
        showPage("", "");
        panel.heading.setText(setupText("install_ultimate_manually"));
        addAction(setupText("choose_ultimate_zip"), () -> pick(PICK_ULTIMATE, false));
        addAction(setupText("choose_ultimate_folder"), () -> pick(PICK_ULTIMATE_FOLDER, true));
        addBack(this::showOffer);
    }

    private void showFailure(String detail, boolean canceled, Runnable retry, boolean canSkip, boolean offer) {
        showPage(setupText(canceled ? "game_setup_canceled" : "setup_failed"), canceled ? "" : detail);
        if (retry != null) addAction(setupText("retry"), retry);
        if (canSkip) addAction(setupText("skip_ultimate"), this::skipUltimate);
        if (offer) addAction(setupText("mobile_options"), this::showOffer);
        addBack(this::showSources);
    }

    private void showBlocked(String detail) {
        showPage(setupText("setup_failed"), detail);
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
        if (BlitzActivity.running || transferringData) {
            showPage(setupText("close_before_managing"), "");
        } else {
            showPage(message, "");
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
        showWorking(setupText(request == IMPORT_SAVE ? "restoring_backup" : "writing_export"));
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
            SetupFiles.removeTree(importWork);
            Files.createDirectories(files.resolve("user/DLCs"));
            LocalData.recover(files);
            var app = getPackageManager().getApplicationInfo(getPackageName(), PackageManager.GET_META_DATA);
            boolean bundled = "bundled".equals(app.metaData.getString(ASSET_MODE_KEY));
            String revision = Long.toString(getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime);
            SetupFiles.prepareAssets(getAssets(), "runtime", files.resolve("resources"), revision, job::isCanceled);
            if (bundled) SetupFiles.prepareAssets(getAssets(), "game", game, revision, job::isCanceled);
            String[] result = checkedResult(NativeSetup.open(game.toString()));
            if (bundled) {
                if (result[0].equals("empty")) throw new IOException(result[2]);
                return new String[]{"ready", "retail", "", ""};
            }
            return result;
        }, (job, result) -> {
            baseReady = !result[0].equals("empty");
            if (result[0].equals("ready")) {
                readyVersion = result[1];
                requestLaunch();
                return;
            }
            if (baseReady) showOffer();
            else showSources(Files.exists(game) ? result[2] : "");
            if (pending != null) {
                Selection selection = pending;
                pending = null;
                acceptSelection(selection);
            }
        }, (job, error) -> showBlocked(error));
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
            panel.detail.setText(setupText("no_android_picker"));
            panel.detail.setVisibility(View.VISIBLE);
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
        else acceptSelection(selection);
    }

    private void acceptSelection(Selection selection) {
        if (!selection.ultimate()) {
            probeRetail(selection);
        } else if (baseReady || retailSource != null) {
            install(NativeSetup.LOCAL_ULTIMATE, selection);
        }
    }

    private void probeRetail(Selection selection) {
        runJob(setupText("copying_selection"), true, job -> {
            Path workspace = newWorkspace("retail-");
            boolean retained = false;
            try {
                Path source = stageSelection(selection, workspace, job);
                job.onProgress(-1, setupText("checking_setup"));
                String error = NativeSetup.probe(source.toString());
                if (error != null) throw new IOException(error);
                SetupFiles.checkCanceled(job::isCanceled);
                job.pendingRetail = new StagedRetail(workspace, source);
                retained = true;
                return job.pendingRetail;
            } finally {
                if (!retained) removeSelection(workspace);
            }
        }, (job, source) -> {
            if (job.isCanceled()) {
                WORKER.execute(() -> removeSelection(source.workspace));
                showFailure("", true, () -> probeRetail(selection), false, false);
                return;
            }
            releaseRetailSource();
            retailSource = source;
            showOffer();
        }, (job, error) -> showFailure(error, job.isCanceled(),
                                      () -> probeRetail(selection), false, false));
    }

    private Path newWorkspace(String prefix) throws IOException {
        Files.createDirectories(importWork);
        return Files.createTempDirectory(importWork, prefix);
    }

    private Path stageSelection(Selection selection, Path workspace, ImportJob job) throws IOException {
        return SetupFiles.stageSelection(getContentResolver(), selection.uri, workspace,
                                         selection.folder(), !selection.ultimate(), job::isCanceled);
    }

    private String[] checkedResult(String[] result) throws IOException {
        if (result == null || result.length != 4 || result[0] == null || result[1] == null ||
                result[2] == null || result[3] == null) {
            throw new IOException(setupText("cannot_read_setup"));
        }
        return result;
    }

    private void install(int operation, Selection ultimate) {
        StagedRetail retail = retailSource;
        if (retail == null && !baseReady) return;

        runJob(setupText("installing_data"), true, job -> {
            if (retail != null) {
                String[] result = checkedResult(NativeSetup.prepare(game.toString(), retail.source.toString(),
                                                                    NativeSetup.RETAIL, job));
                if (!result[0].equals("base") || !SetupFiles.isBlank(result[2])) return result;
                // The verified base is durable. Release its staging space before working on Ultimate.
                job.committedRetail = true;
                removeSelection(retail.workspace);
            }
            if (ultimate == null) {
                job.onProgress(-1, setupText("verifying_import"));
                return checkedResult(NativeSetup.prepare(game.toString(), null, operation, job));
            }
            Path workspace = newWorkspace("ultimate-");
            try {
                job.onProgress(-1, setupText("copying_selection"));
                Path source = stageSelection(ultimate, workspace, job);
                job.onProgress(-1, setupText("installing_ultimate"));
                return checkedResult(NativeSetup.prepare(game.toString(), source.toString(), operation, job));
            } finally {
                removeSelection(workspace);
            }
        }, (job, result) -> {
            if (job.committedRetail) retailSource = null;
            baseReady = !result[0].equals("empty");
            if (result[0].equals("ready") && SetupFiles.isBlank(result[2])) {
                showReady(result[1], result[3]);
            } else {
                showInstallFailure(job, result[2], operation, ultimate);
            }
        }, (job, error) -> {
            if (job.committedRetail) {
                retailSource = null;
                baseReady = true;
            }
            showInstallFailure(job, error, operation, ultimate);
        });
    }

    private void showInstallFailure(ImportJob job, String detail, int operation, Selection ultimate) {
        boolean retryable = baseReady || retailSource != null;
        showFailure(detail, job.isCanceled(), retryable ? () -> install(operation, ultimate) : null,
                    retryable && operation != NativeSetup.SKIP_ULTIMATE,
                    retryable);
    }

    private void showReady(String version, String warning) {
        readyVersion = version;
        completedSetup = true;
        showPage(setupText("mobile_installed"), warning);
        addAction(text("recomp.xbox.setup.start_game"), this::requestLaunch);
        if (SetupFiles.isBlank(warning)) panel.root.postDelayed(this::requestLaunch, START_DELAY_MS);
    }

    private void requestLaunch() {
        launchRequested = true;
        startReadyGame();
    }

    private void startReadyGame() {
        if (!launchRequested || readyVersion == null || !resumed || isFinishing() || transferringData) return;
        Intent launch = new Intent(this, BlitzActivity.class);
        launch.putExtra(BlitzActivity.INITIAL_VERSION, readyVersion);
        launch.putExtra(BlitzActivity.COMPLETED_SETUP, completedSetup);
        startActivity(launch);
        finish();
    }

    private void showWorking(String message) {
        showPage(message, "");
        panel.progress.setVisibility(View.VISIBLE);
        panel.progress.setIndeterminate(true);
    }

    private interface Work<T> {
        T run(ImportJob job) throws Exception;
    }

    private <T> void runJob(String message, boolean cancelable, Work<T> work,
                            BiConsumer<ImportJob, T> completed, BiConsumer<ImportJob, String> failed) {
        if (current != null) return;
        ImportJob job = new ImportJob();
        current = job;
        showWorking(message);
        if (cancelable) {
            Runnable cancel = () -> {
                job.cancel();
                panel.clearActions();
                panel.message.setText(setupText("canceling"));
            };
            backAction = cancel;
            addAction(setupText("cancel"), cancel);
        }
        WORKER.execute(() -> {
            try {
                T result = work.run(job);
                complete(job, () -> completed.accept(job, result));
            } catch (Exception | LinkageError exception) {
                String detail = exception.getMessage();
                complete(job, () -> failed.accept(job, detail == null ? "" : detail));
            }
        });
    }

    private void complete(ImportJob job, Runnable completed) {
        runOnUiThread(() -> {
            if (current != job || isDestroyed() || isFinishing()) {
                if (job.pendingRetail != null) {
                    Path workspace = job.pendingRetail.workspace;
                    WORKER.execute(() -> removeSelection(workspace));
                }
                return;
            }
            current = null;
            completed.run();
        });
    }

    final class ImportJob {
        private final AtomicBoolean canceled = new AtomicBoolean();
        private boolean committedRetail;
        private StagedRetail pendingRetail;

        void cancel() { canceled.set(true); }

        boolean isCanceled() { return canceled.get(); }

        @SuppressWarnings("unused")
        void onProgress(int percent, String detail) {
            runOnUiThread(() -> {
                if (current != this || isFinishing() || isDestroyed() || isCanceled()) return;
                panel.progress.setIndeterminate(percent < 0);
                if (percent >= 0) panel.progress.setProgress(percent);
                panel.message.setText(detail);
            });
        }

        @SuppressWarnings("unused")
        String download(String url, long expectedBytes, String output) {
            HttpsURLConnection connection = null;
            try {
                SetupFiles.checkCanceled(this::isCanceled);
                String downloading = setupText("downloading_ultimate");
                onProgress(0, downloading);
                connection = HttpsTransfers.open(url, "RockBandBlitz-Android");
                long length = connection.getContentLengthLong();
                if (length >= 0 && length != expectedBytes) return setupText("ultimate_size_mismatch");
                try (InputStream input = connection.getInputStream();
                     OutputStream file = Files.newOutputStream(Paths.get(output))) {
                    int[] previous = {0};
                    long received = SetupFiles.copy(input, file, expectedBytes, this::isCanceled, bytes -> {
                        int percent = (int) (bytes * 40 / expectedBytes);
                        if (percent != previous[0]) {
                            previous[0] = percent;
                            onProgress(percent, downloading);
                        }
                    });
                    if (received != expectedBytes) {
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
